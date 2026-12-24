// SPDX-License-Identifier: GPL-2.0-only
#include <linux/acpi.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/version.h>

#define MT9M114_EXPECTED_ID 0x2481

static bool reset_gpio;
module_param(reset_gpio, bool, 0444);
MODULE_PARM_DESC(reset_gpio, "Pulse the sole firmware GPIO when verified as active-low reset");

struct mt9m114_reset {
	struct gpio_desc *gpio;
	int original_level;
};

static void mt9m114_restore_reset(void *context)
{
	struct mt9m114_reset *reset = context;

	gpiod_set_raw_value_cansleep(reset->gpio, reset->original_level);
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

	gpiod_set_raw_value_cansleep(reset->gpio, 0);
	msleep(60);
	gpiod_set_raw_value_cansleep(reset->gpio, 1);
	return 0;
}

static int mt9m114_id_probe(struct i2c_client *client)
{
	u8 chip_id_register[] = { 0x00, 0x00 };
	u8 data[2];
	struct i2c_msg messages[] = {
		{
			.addr = client->addr,
			.len = sizeof(chip_id_register),
			.buf = chip_id_register,
		}, {
			.addr = client->addr,
			.flags = I2C_M_RD,
			.len = sizeof(data),
			.buf = data,
		},
	};
	unsigned int chip_id;
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -EOPNOTSUPP;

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
	ret = i2c_transfer(client->adapter, messages, ARRAY_SIZE(messages));
	if (ret != ARRAY_SIZE(messages)) {
		ret = ret < 0 ? ret : -EIO;
		return dev_err_probe(&client->dev, ret, "chip ID read failed\n");
	}

	chip_id = (data[0] << 8) | data[1];
	if (chip_id != MT9M114_EXPECTED_ID)
		return dev_err_probe(&client->dev, -ENODEV,
				     "unexpected chip ID %#06x\n", chip_id);

	dev_info(&client->dev, "chip ID matched %#06x\n", chip_id);
	return 0;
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
#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 3, 0)
	.probe_new = mt9m114_id_probe,
#else
	.probe = mt9m114_id_probe,
#endif
};

module_i2c_driver(mt9m114_id_driver);

MODULE_DESCRIPTION("Temporary MT9M114 chip identification test");
MODULE_LICENSE("GPL");
