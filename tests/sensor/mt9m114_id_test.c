// SPDX-License-Identifier: GPL-2.0-only
#include <linux/acpi.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/version.h>
#include <asm/unaligned.h>

#include "mt9m114_managed.h"

#define MT9M114_EXPECTED_ID 0x2481
#define MT9M114_COMMAND 0x0080
#define MT9M114_COMMAND_SET_STATE BIT(1)
#define MT9M114_COMMAND_OK BIT(15)
#define MT9M114_HEARTBEAT 0x8006
#define MT9M114_NEXT_STATE 0xdc00
#define MT9M114_CURRENT_STATE 0xdc01
#define MT9M114_COMMAND_STATUS 0xdc02
#define MT9M114_PORT_OUTPUT_CONTROL 0xc984
#define MT9M114_CONTINUOUS_CLOCK BIT(6)
#define MT9M114_OUTPUT_WIDTH 0xc868
#define MT9M114_OUTPUT_HEIGHT 0xc86a
#define MT9M114_SMALL_SIZE 48
#define MT9M114_HD_WIDTH 1280
#define MT9M114_HD_HEIGHT 720
#define MT9M114_4_3_HEIGHT 960
#define MT9M114_VGA_HEIGHT 480
#define MT9M114_AE_TRACK_ALGO 0xa804
#define MT9M114_VIRTUAL_COARSE 0xc83c
#define MT9M114_VIRTUAL_GAIN 0xc836
#define MT9M114_CONFIG_FRAME_LINES 0xc812
#define MT9M114_VGA_FRAME_LINES 1280
#define MT9M114_HD_FRAME_LINES 775
#define MT9M114_4_3_FRAME_LINES 997
#define MT9M114_DEFAULT_EXPOSURE_LINES 450
#define MT9M114_SENSOR_FRAME_LINES 0x300a
#define MT9M114_SENSOR_COARSE 0x3012
#define MT9M114_SENSOR_GAIN 0x305e
#define MT9M114_CHANGE_CONFIG 0x28
#define MT9M114_STREAMING 0x31
#define MT9M114_ENTER_STANDBY 0x50
#define MT9M114_STANDBY 0x52

static bool reset_gpio;
module_param(reset_gpio, bool, 0444);
MODULE_PARM_DESC(reset_gpio, "Pulse the sole firmware GPIO when verified as active-low reset");

static bool stream_test;
module_param(stream_test, bool, 0444);
MODULE_PARM_DESC(stream_test, "Run a bounded RAW10 color-bar and frame heartbeat test");

static bool managed;
module_param(managed, bool, 0444);
MODULE_PARM_DESC(managed, "Let the supervised capture driver start and stop the sensor");

static DEFINE_MUTEX(managed_lock);
static struct i2c_client *managed_sensor;
static bool managed_streaming;

static bool small_frame;
module_param(small_frame, bool, 0444);
MODULE_PARM_DESC(small_frame, "Use a 48 x 48 crop in the bounded stream test");

static bool scene;
module_param(scene, bool, 0444);
MODULE_PARM_DESC(scene, "Opt in to the live scene instead of the built-in color bars");

static bool scene_manual;
module_param(scene_manual, bool, 0444);
MODULE_PARM_DESC(scene_manual, "Set a bounded manual exposure in live-scene mode");

static unsigned short scene_exposure_lines = MT9M114_DEFAULT_EXPOSURE_LINES;

static int mt9m114_set_exposure_lines(const char *value, const struct kernel_param *param)
{
	unsigned short *exposure = param->arg;
	unsigned short lines;
	int ret;

	ret = kstrtou16(value, 0, &lines);
	if (ret)
		return ret;
	if (!lines)
		return -EINVAL;
	if (lines > MT9M114_VGA_FRAME_LINES - 2)
		return -ERANGE;
	WRITE_ONCE(*exposure, lines);
	return 0;
}

static const struct kernel_param_ops mt9m114_exposure_ops = {
	.set = mt9m114_set_exposure_lines,
	.get = param_get_ushort,
};

module_param_cb(scene_exposure_lines, &mt9m114_exposure_ops, &scene_exposure_lines, 0644);
MODULE_PARM_DESC(scene_exposure_lines, "Manual exposure for the next stream (default 450 lines)");

static unsigned int stream_observe_ms = 250;
module_param(stream_observe_ms, uint, 0444);
MODULE_PARM_DESC(stream_observe_ms, "Sensor streaming interval in milliseconds (250 to 2000)");

struct mt9m114_test_register {
	u16 reg;
	u16 value;
	u8 width;
};

#include "mt9m114_test_mode.h"

struct mt9m114_reset {
	struct gpio_desc *gpio;
	int original_level;
};

static void mt9m114_restore_reset(void *context)
{
	struct mt9m114_reset *reset = context;

	gpiod_set_raw_value_cansleep(reset->gpio, reset->original_level);
}

static void mt9m114_toggle_reset(struct mt9m114_reset *reset)
{
	gpiod_set_raw_value_cansleep(reset->gpio, 0);
	msleep(60);
	gpiod_set_raw_value_cansleep(reset->gpio, 1);
}

static int mt9m114_pulse_reset(struct device *device)
{
	struct mt9m114_reset *reset;
	int ret;

	if (gpiod_count(device, NULL) != 1)
		return -ENODEV;

	reset = devm_kzalloc(device, sizeof(*reset), GFP_KERNEL);
	if (!reset)
		return -ENOMEM;

	reset->gpio = devm_gpiod_get_index(device, NULL, 0, GPIOD_ASIS);
	if (IS_ERR(reset->gpio))
		return PTR_ERR(reset->gpio);

	ret = gpiod_get_direction(reset->gpio);
	if (ret)
		return ret < 0 ? ret : -EINVAL;

	reset->original_level = gpiod_get_raw_value_cansleep(reset->gpio);
	if (reset->original_level < 0)
		return reset->original_level;

	ret = devm_add_action_or_reset(device, mt9m114_restore_reset, reset);
	if (ret)
		return ret;

	dev_set_drvdata(device, reset);
	mt9m114_toggle_reset(reset);
	return 0;
}

static int mt9m114_read(struct i2c_client *client, u16 reg, u8 width, u16 *value)
{
	u8 address[2];
	u8 data[2];
	struct i2c_msg messages[] = {
		{
			.addr = client->addr,
			.len = sizeof(address),
			.buf = address,
		}, {
			.addr = client->addr,
			.flags = I2C_M_RD,
			.len = width,
			.buf = data,
		},
	};
	int ret;

	put_unaligned_be16(reg, address);
	ret = i2c_transfer(client->adapter, messages, ARRAY_SIZE(messages));
	if (ret != ARRAY_SIZE(messages))
		return ret < 0 ? ret : -EIO;
	*value = width == 1 ? data[0] : get_unaligned_be16(data);
	return 0;
}

static int mt9m114_write(struct i2c_client *client, u16 reg, u8 width, u16 value)
{
	u8 data[4];
	int ret;

	put_unaligned_be16(reg, data);
	if (width == 1)
		data[2] = value;
	else
		put_unaligned_be16(value, data + 2);
	ret = i2c_master_send(client, data, 2 + width);
	return ret == 2 + width ? 0 : (ret < 0 ? ret : -EIO);
}

static int mt9m114_wait_command(struct i2c_client *client, bool require_ok)
{
	u16 command;
	int ret;

	for (unsigned int attempt = 0; attempt < 100; attempt++) {
		ret = mt9m114_read(client, MT9M114_COMMAND, 2, &command);
		if (ret)
			return ret;
		if (!(command & MT9M114_COMMAND_SET_STATE))
			return !require_ok || (command & MT9M114_COMMAND_OK) ? 0 : -EIO;
		usleep_range(5000, 6000);
	}
	return -ETIMEDOUT;
}

static int mt9m114_set_state(struct i2c_client *client, u8 next, u8 expected)
{
	u16 state, status;
	int ret;

	ret = mt9m114_wait_command(client, false);
	if (!ret)
		ret = mt9m114_write(client, MT9M114_NEXT_STATE, 1, next);
	if (!ret)
		ret = mt9m114_write(client, MT9M114_COMMAND, 2,
				    MT9M114_COMMAND_OK | MT9M114_COMMAND_SET_STATE);
	if (!ret)
		ret = mt9m114_wait_command(client, true);
	if (ret)
		return ret;
	ret = mt9m114_read(client, MT9M114_COMMAND_STATUS, 1, &status);
	if (ret || status)
		return ret ? ret : -EIO;

	for (unsigned int attempt = 0; attempt < 100; attempt++) {
		ret = mt9m114_read(client, MT9M114_CURRENT_STATE, 1, &state);
		if (ret || state == expected)
			return ret;
		usleep_range(2000, 2500);
	}
	return -ETIMEDOUT;
}

static int mt9m114_scene_exposure(struct i2c_client *client, u16 coarse)
{
	const u16 analogue_gain = 64;
	u16 configured_lines;
	int ret;

	ret = mt9m114_read(client, MT9M114_CONFIG_FRAME_LINES, 2, &configured_lines);
	if (ret)
		return ret;
	if (configured_lines < coarse + 2) {
		dev_err(&client->dev, "exposure of %u lines exceeds frame length %u minus two lines\n",
			coarse, configured_lines);
		return -ERANGE;
	}
	ret = mt9m114_write(client, MT9M114_AE_TRACK_ALGO, 2, 0);
	if (!ret)
		ret = mt9m114_write(client, MT9M114_VIRTUAL_COARSE, 2, coarse);
	if (!ret)
		ret = mt9m114_write(client, MT9M114_VIRTUAL_GAIN, 2, analogue_gain);
	if (!ret)
		dev_info(&client->dev, "live exposure requested %u lines within configured frame length %u\n",
			 coarse, configured_lines);
	return ret;
}

static int mt9m114_scene_exposure_readback(struct i2c_client *client)
{
	u16 virtual_coarse, virtual_gain, frame_lines, actual_coarse, actual_gain;
	int ret;

	ret = mt9m114_read(client, MT9M114_VIRTUAL_COARSE, 2, &virtual_coarse);
	if (!ret)
		ret = mt9m114_read(client, MT9M114_VIRTUAL_GAIN, 2, &virtual_gain);
	if (!ret)
		ret = mt9m114_read(client, MT9M114_SENSOR_FRAME_LINES, 2, &frame_lines);
	if (!ret)
		ret = mt9m114_read(client, MT9M114_SENSOR_COARSE, 2, &actual_coarse);
	if (!ret)
		ret = mt9m114_read(client, MT9M114_SENSOR_GAIN, 2, &actual_gain);
	if (!ret)
		dev_info(&client->dev, "live exposure readback: virtual=%u lines gain=%u physical=%u/%u lines gain code %#06x\n",
			 virtual_coarse, virtual_gain, actual_coarse, frame_lines, actual_gain);
	return ret;
}

static int mt9m114_write_mode(struct i2c_client *client,
			      const struct mt9m114_test_register *mode, size_t count)
{
	for (size_t index = 0; index < count; index++) {
		const struct mt9m114_test_register *entry = &mode[index];
		int ret = mt9m114_write(client, entry->reg, entry->width, entry->value);

		if (ret) {
			dev_err(&client->dev, "RAW10 setup write failed at %#06x (%d)\n",
				entry->reg, ret);
			return ret;
		}
	}
	return 0;
}

static int mt9m114_start_stream(struct i2c_client *client, u16 capture_height, u16 exposure_lines)
{
	static const struct mt9m114_test_register crop[] = {
		{ 0xc858, MT9M114_SMALL_SIZE, 2 },
		{ 0xc85a, MT9M114_SMALL_SIZE, 2 },
		{ MT9M114_OUTPUT_WIDTH, MT9M114_SMALL_SIZE, 2 },
		{ MT9M114_OUTPUT_HEIGHT, MT9M114_SMALL_SIZE, 2 },
		{ 0xc914, 0, 2 }, { 0xc916, 0, 2 },
		{ 0xc918, MT9M114_SMALL_SIZE - 1, 2 },
		{ 0xc91a, MT9M114_SMALL_SIZE - 1, 2 },
		{ 0xc91c, 0, 2 }, { 0xc91e, 0, 2 },
		{ 0xc920, MT9M114_SMALL_SIZE / 5 - 1, 2 },
		{ 0xc922, MT9M114_SMALL_SIZE / 5 - 1, 2 },
	};
	struct device *dev = &client->dev;
	u16 output, width, height, mode;
	int ret;

	ret = mt9m114_wait_command(client, false);
	if (ret)
		return ret;
	ret = mt9m114_write_mode(client, mt9m114_vga_raw10, ARRAY_SIZE(mt9m114_vga_raw10));
	if (!ret && capture_height == MT9M114_HD_HEIGHT)
		ret = mt9m114_write_mode(client, mt9m114_hd_raw10, ARRAY_SIZE(mt9m114_hd_raw10));
	if (!ret && capture_height == MT9M114_4_3_HEIGHT)
		ret = mt9m114_write_mode(client, mt9m114_4_3_raw10, ARRAY_SIZE(mt9m114_4_3_raw10));
	if (!ret && small_frame)
		ret = mt9m114_write_mode(client, crop, ARRAY_SIZE(crop));
	if (ret)
		return ret;
	/* Choose the test pattern or normal mode before issuing Change-Config. */
	if (!scene)
		ret = mt9m114_write(client, 0xc84d, 1, 0x04);
	if (!ret)
		ret = mt9m114_write(client, 0xc84c, 1, scene ? 0x00 : 0x02);
	if (!ret && exposure_lines)
		ret = mt9m114_scene_exposure(client, exposure_lines);
	if (!ret)
		ret = mt9m114_set_state(client, MT9M114_CHANGE_CONFIG, MT9M114_STREAMING);
	if (ret)
		return ret;
	ret = mt9m114_read(client, 0xc84c, 1, &mode);
	if (ret || mode != (scene ? 0x00 : 0x02)) {
		return ret ? ret : -EIO;
	}
	if (exposure_lines) {
		ret = mt9m114_scene_exposure_readback(client);
		if (ret)
			return ret;
	}

	ret = mt9m114_read(client, MT9M114_PORT_OUTPUT_CONTROL, 2, &output);
	if (ret)
		return ret;
	if ((output & 0x7) != 1 || (output & MT9M114_CONTINUOUS_CLOCK))
		return -EIO;
	ret = mt9m114_read(client, MT9M114_OUTPUT_WIDTH, 2, &width);
	if (!ret)
		ret = mt9m114_read(client, MT9M114_OUTPUT_HEIGHT, 2, &height);
	if (ret)
		return ret;
	if (width != (capture_height > MT9M114_VGA_HEIGHT ? MT9M114_HD_WIDTH :
				 small_frame ? MT9M114_SMALL_SIZE : 640) ||
	    height != (small_frame ? MT9M114_SMALL_SIZE : capture_height))
		return -EIO;
	dev_info(dev, "sensor reported streaming state 0x31 in %ux%u RAW10 %s mode, port control %#06x\n",
		 width, height, scene ? "live-scene" : "color-bar", output);
	return 0;
}

static int mt9m114_test_stream(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	u16 before, after, standby_counter, standby_later;
	int ret, stop;

	ret = mt9m114_start_stream(client, MT9M114_VGA_HEIGHT, scene_manual ? READ_ONCE(scene_exposure_lines) : 0);
	if (ret)
		goto standby;
	ret = mt9m114_read(client, MT9M114_HEARTBEAT, 2, &before);
	if (ret)
		goto standby;
	msleep(stream_observe_ms);
	ret = mt9m114_read(client, MT9M114_HEARTBEAT, 2, &after);
	if (!ret && before == after)
		ret = -ENODATA;
	if (!ret)
		dev_info(dev, "sensor frame heartbeat advanced by %u in %u ms\n",
			 (u16)(after - before), stream_observe_ms);

standby:
	stop = mt9m114_set_state(client, MT9M114_ENTER_STANDBY, MT9M114_STANDBY);
	if (stop) {
		dev_err(dev, "standby was not verified (%d), releasing the ACPI power domain\n", stop);
		return stop;
	}
	dev_info(dev, "sensor reported standby state 0x52\n");
	if (ret)
		return ret;
	ret = mt9m114_read(client, MT9M114_HEARTBEAT, 2, &standby_counter);
	if (ret)
		return ret;
	msleep(100);
	ret = mt9m114_read(client, MT9M114_HEARTBEAT, 2, &standby_later);
	if (!ret && standby_counter != standby_later)
		ret = -EIO;
	if (!ret)
		dev_info(dev, "sensor frame heartbeat remained stopped in standby\n");
	return ret;
}

int mt9m114_managed_prepare(u16 height, u16 *exposure_lines)
{
	const u16 lines = scene_manual ? READ_ONCE(scene_exposure_lines) : 0;
	int ret = 0;

	mutex_lock(&managed_lock);
	if (!managed_sensor)
		ret = -ENODEV;
	else if (height > MT9M114_VGA_HEIGHT && scene && !scene_manual)
		ret = -EOPNOTSUPP;
	else if ((height == MT9M114_HD_HEIGHT && lines > MT9M114_HD_FRAME_LINES - 2) ||
		 (height == MT9M114_4_3_HEIGHT && lines > MT9M114_4_3_FRAME_LINES - 2))
		ret = -ERANGE;
	else
		*exposure_lines = lines;
	mutex_unlock(&managed_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(mt9m114_managed_prepare);

int mt9m114_managed_start(u16 height, u16 exposure_lines)
{
	int ret = -ENODEV;

	mutex_lock(&managed_lock);
	if (managed_sensor) {
		if (managed_streaming) {
			ret = -EBUSY;
		} else {
			mt9m114_toggle_reset(i2c_get_clientdata(managed_sensor));
			msleep(50);
			ret = mt9m114_start_stream(managed_sensor, height, exposure_lines);
			if (ret)
				mt9m114_set_state(managed_sensor, MT9M114_ENTER_STANDBY, MT9M114_STANDBY);
			else
				managed_streaming = true;
		}
	}
	mutex_unlock(&managed_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(mt9m114_managed_start);

int mt9m114_managed_stop(void)
{
	int ret = -ENODEV;

	mutex_lock(&managed_lock);
	if (managed_sensor && managed_streaming) {
		ret = mt9m114_set_state(managed_sensor, MT9M114_ENTER_STANDBY, MT9M114_STANDBY);
		if (!ret) {
			managed_streaming = false;
			dev_info(&managed_sensor->dev, "managed capture verified sensor standby\n");
		}
	}
	mutex_unlock(&managed_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(mt9m114_managed_stop);

static int mt9m114_id_probe(struct i2c_client *client)
{
	u16 chip_id;
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -EOPNOTSUPP;
	if (stream_test && !reset_gpio)
		return dev_err_probe(&client->dev, -EINVAL, "stream test requires verified reset GPIO\n");
	if (managed && (!reset_gpio || stream_test || small_frame))
		return dev_err_probe(&client->dev, -EINVAL, "managed mode requires verified reset and the full-size sensor mode\n");
	if (scene && ((!stream_test && !managed) || small_frame))
		return dev_err_probe(&client->dev, -EINVAL, "live scene requires the full-size stream test\n");
	if (scene_manual && !scene)
		return dev_err_probe(&client->dev, -EINVAL, "manual exposure requires live-scene mode\n");
	if (!scene_manual && READ_ONCE(scene_exposure_lines) != MT9M114_DEFAULT_EXPOSURE_LINES)
		return dev_err_probe(&client->dev, -EINVAL, "exposure lines require manual exposure mode\n");
	if (stream_test && (stream_observe_ms < 250 || stream_observe_ms > 2000))
		return dev_err_probe(&client->dev, -EINVAL, "stream observation must be between 250 and 2000 ms\n");

	if (reset_gpio) {
		ret = mt9m114_pulse_reset(&client->dev);
		if (ret)
			return dev_err_probe(&client->dev, ret, "reset GPIO unavailable\n");
	}

	/*
	 * I2C core attaches the ACPI power domain before probe. Wait for
	 * sensor power-on reset before the combined register-address write
	 * and data read. No sensor register contents are written.
	 */
	msleep(50);
	ret = mt9m114_read(client, 0x0000, 2, &chip_id);
	if (ret)
		return dev_err_probe(&client->dev, ret, "chip ID read failed\n");

	if (chip_id != MT9M114_EXPECTED_ID)
		return dev_err_probe(&client->dev, -ENODEV,
				     "unexpected chip ID %#06x\n", chip_id);

	dev_info(&client->dev, "chip ID matched %#06x\n", chip_id);
	if (stream_test) {
		ret = mt9m114_test_stream(client);
		if (ret)
			return dev_err_probe(&client->dev, ret, "bounded stream test failed\n");
	}
	if (managed) {
		mutex_lock(&managed_lock);
		if (managed_sensor)
			ret = -EBUSY;
		else
			managed_sensor = client;
		mutex_unlock(&managed_lock);
		return ret;
	}
	return 0;
}

static void mt9m114_id_remove(struct i2c_client *client)
{
	mutex_lock(&managed_lock);
	if (managed_sensor == client) {
		if (managed_streaming)
			mt9m114_set_state(client, MT9M114_ENTER_STANDBY, MT9M114_STANDBY);
		managed_streaming = false;
		managed_sensor = NULL;
	}
	mutex_unlock(&managed_lock);
}

static const struct acpi_device_id mt9m114_id_matches[] = {
	{ "INT33F0", 0 },
	{ }
};

static struct i2c_driver mt9m114_id_driver = {
	.driver = {
		.name = "mt9m114-id-test",
		.acpi_match_table = mt9m114_id_matches,
		.probe_type = PROBE_FORCE_SYNCHRONOUS,
	},
	.remove = mt9m114_id_remove,
#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 3, 0)
	.probe_new = mt9m114_id_probe,
#else
	.probe = mt9m114_id_probe,
#endif
};

module_i2c_driver(mt9m114_id_driver);

MODULE_DESCRIPTION("Temporary MT9M114 chip identification test");
MODULE_LICENSE("GPL");
