// SPDX-License-Identifier: GPL-2.0-only
#include <linux/acpi.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/dmi.h>
#include <linux/firmware.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/ioport.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pci.h>
#include <linux/platform_device.h>
#include <linux/sizes.h>

#include <asm/iosf_mbi.h>
#include <asm/cacheflush.h>
#include <asm/unaligned.h>

#include "byt_pm_backend.h"
#include "window_probe.h"

#define BYT_GRAPHICS_ID 0x0f31
#define BYT_ISP_ID 0x0f38
#define BYT_ISP_ALT_ID 0x0f39
#define BYT_ISP_CONFIG_PORT 0x1c
#define BYT_ISP_CSI_CONTROL 0xe8
#define BYT_PMC_ISP_POWER 0x39
#define BYT_ISP_POWER_MASK 0x3
#define BYT_ISP_STATUS_SHIFT 24
#define BYT_ISP_DISABLED BIT(26)
#define BYT_ISP_POWER_ON 0
#define BYT_ISP_POWER_OFF 3
#define BYT_IUNIT_CONTROL 0xfc
#define BYT_ISP_STATUS_OFFSET 0x20000
#define BYT_SCP_STATUS_OFFSET 0x10000
#define BYT_SCP_STATUS_RESET 0x000000a0
#define BYT_SCP_RESET BIT(0)
#define BYT_SCP_START BIT(1)
#define BYT_SCP_RUN BIT(3)
#define BYT_PROCESSOR_IDLE BIT(5)
#define BYT_SCP_INVALIDATE_ICACHE BIT(12)
#define BYT_SCP_ENTRY_REGISTER 0x04
#define BYT_SCP_ICACHE_REGISTER 0x14
#define BYT_SCP_DMEM_BASE 0x300000
#define BYT_DATA_MMU_BASE_REGISTER 0x70004
#define BYT_ICACHE_MMU_BASE_REGISTER 0xa0004
#define BYT_DMA_COMMAND_STATUS 0x40000
#define BYT_DMA_COMMAND_IDLE 0x00000001
#define BYT_MMU_VALID_ENTRY BIT(31)
#define BYT_MMU_INVALID_ENTRY 0x7fffffffU
#define BYT_MMU_ENTRIES (SZ_4K / sizeof(u32))
#define BYT_SCRATCH_MARKER 0x41544f4dU
/* Software state in the validated shisp_2400b0_v21.bin release. */
#define BYT_SCP_FW_STATE_OFFSET (BYT_SCP_DMEM_BASE + 0x62ac)
#define BYT_SCP_FW_CONFIG_OFFSET (BYT_SCP_DMEM_BASE + 0x62b0)
#define BYT_FW_NAME "atomisp-camera-tests/shisp_2400b0_v21.bin"
#define BYT_FW_RELEASE "irci_stable_candrpv_0415_20150423_1753"
#define BYT_FW_SIZE 10972768
#define BYT_FW_PAYLOAD_OFFSET 80640
#define BYT_FW_PAYLOAD_SIZE 230136
#define BYT_FW_DATA_OFFSET 229376
#define BYT_FW_DATA_SIZE 760
#define BYT_FW_BSS_SIZE 25644
#define BYT_FW_PAGES DIV_ROUND_UP(BYT_FW_PAYLOAD_SIZE, SZ_4K)
#define BYT_FW_GROUP_ADDRESS ((BYT_FW_PAGES + 1) * SZ_4K)
#define BYT_FW_GROUP_DMEM 0x4208
#define BYT_FW_COPY_PIPE_OFFSET 440
#define BYT_FW_COPY_STAGES 40
#define BYT_FW_COPY_RUNNING 44
#define BYT_FW_COPY_STAGE_OFFSET 2048
#define BYT_FW_COPY_STAGE_ADDRESS (BYT_FW_GROUP_ADDRESS + BYT_FW_COPY_STAGE_OFFSET)
#define BYT_FW_ENTRY 0x453
#define BYT_FW_PER_FRAME 0x41f0
#define BYT_FW_QUEUES_READY 0x410c
#define BYT_FW_INVALIDATE_TLB 0x5bf4
#define BYT_FW_STATE 0x62ac
#define BYT_FW_INITIALIZED 1
#define BYT_FW_TERMINATED 0
#define BYT_FW_START_TIMEOUT_US 500000
#define BYT_FW_STOP_TIMEOUT_US 100000
#define BYT_FW_HOST_COMM 0x4114
#define BYT_FW_ISP_STARTED 0x5bfc
#define BYT_FW_SLEEP_MODE 0x4110
#define BYT_FW_STOP_COPY_PREVIEW 0x6290
#define BYT_FW_HOST_QUEUE 0x511c
#define BYT_FW_PSYS_DESC (BYT_FW_HOST_QUEUE + 1760)
#define BYT_FW_PSYS_ELEMENTS (BYT_FW_HOST_QUEUE + 1764)
#define BYT_FW_PSYS_QUEUE_SIZE 13
#define BYT_FW_MIPI_FRAME_PORT1 (BYT_FW_HOST_COMM + 132)
#define BYT_FW_MIPI_METADATA_PORT1 (BYT_FW_HOST_COMM + 156)
#define BYT_FW_MIPI_COUNT (BYT_FW_HOST_COMM + 172)
#define BYT_FW_MIPI_BUFFER_ADDRESS (BYT_FW_GROUP_ADDRESS + SZ_4K)
#define BYT_FW_MIPI_BUFFER_PAGES 2
#define BYT_FW_MIPI_READY_EVENT 0x05010100U
/* Linux 6.1 host_sp_queues layout for thread 0, queue C. */
#define BYT_FW_OUTPUT_DESC (BYT_FW_HOST_QUEUE + 8)
#define BYT_FW_OUTPUT_ELEMENTS (BYT_FW_HOST_QUEUE + 208)
#define BYT_FW_OUTPUT_QUEUE_SIZE 6
#define BYT_FW_OUTPUT_EVENT 0x00000200U
#define BYT_FW_OUTPUT_DESCRIPTOR_ADDRESS (BYT_FW_GROUP_ADDRESS + SZ_4K)
#define BYT_FW_OUTPUT_FRAME_ADDRESS (BYT_FW_OUTPUT_DESCRIPTOR_ADDRESS + SZ_4K)
/* 48 rows of 128 samples (two 64-sample vectors) stored as 16-bit words. */
#define BYT_FW_OUTPUT_FRAME_PAGES 3
#define BYT_FW_OUTPUT_PAGES (1 + BYT_FW_OUTPUT_FRAME_PAGES)
#define BYT_FW_OUTPUT_MARKER 0xa5
#define BYT_FW_COPY_INPUT_COUNT 2
#define BYT_FW_COPY_INPUT_PAGES (BYT_FW_COPY_INPUT_COUNT * BYT_FW_MIPI_BUFFER_PAGES)
#define BYT_FW_COPY_INPUT_EVENT 0x05010200U
#define BYT_FW_COPY_START_EVENT 0x03000000U
#define BYT_FW_COPY_STOP_EVENT 0x04000000U
#define BYT_FW_COPY_EVENT_DRAINED 0x02000000U
#define BYT_FW_COPY_OUTPUT_DRAINED 0x01000200U
#define BYT_FW_RETURN_OUTPUT_DESC (BYT_FW_HOST_QUEUE + 1128)
#define BYT_FW_RETURN_OUTPUT_ELEMENTS (BYT_FW_HOST_QUEUE + 1304)
#define BYT_FW_RETURN_EVENT_DESC (BYT_FW_HOST_QUEUE + 1816)
#define BYT_FW_RETURN_EVENT_ELEMENTS (BYT_FW_HOST_QUEUE + 1820)
#define BYT_FW_COPY_FRAME_MS 1400
#define BYT_FW_COPY_BURST_MS 1750
#define BYT_FW_COPY_BURST_FRAMES 24
#define BYT_FW_COPY_FRAME_WIDTH 48
#define BYT_FW_COPY_FRAME_HEIGHT 48
#define BYT_FW_COPY_FRAME_STRIDE 256
/* Native packet layout needs 98 pages at this resolution. Leave room for extra packets. */
#define BYT_FW_VGA_INPUT_BUFFER_PAGES 128
#define BYT_FW_HD_INPUT_BUFFER_PAGES 384
#define BYT_FW_4_3_INPUT_BUFFER_PAGES 448
#define BYT_FW_VGA_PREVIEW_WIDTH 64
#define BYT_FW_VGA_PREVIEW_HEIGHT 48
#define BYT_FW_HOST_COMMAND_READY 1
#define BYT_FW_HOST_COMMAND_DUMMY 2
#define BYT_FW_HOST_COMMAND_TERMINATE 4
#define BYT_FW_TERMINATE_TIMEOUT_US 200000
#define BYT_FW_QUEUE_TIMEOUT_US 250000
#define BYT_CSI_PORT_READY 0x80100
#define BYT_CSI_PORT_STATUS 0x80104
#define BYT_CSI_PORT_TIMEOUT 0x8010c
#define BYT_CSI_PORT_INIT 0x80110
#define BYT_CSI_PORT_SYNC 0x8013c
#define BYT_CSI_PORT_RX 0x80140
#define BYT_CSI_BACKEND_SELECT 0x8081c
#define BYT_CSI_ROUTE_A 0x8a000
#define BYT_CSI_ROUTE_MUX 0x8a00c
#define BYT_CSI_IRQ_EDGE 0x8c000
#define BYT_CSI_IRQ_MASK 0x8c004
#define BYT_CSI_IRQ_STATUS 0x8c008
#define BYT_CSI_IRQ_CLEAR 0x8c00c
#define BYT_CSI_IRQ_ENABLE 0x8c010
#define BYT_ROOT_IRQ_ENABLE 0x510
#define BYT_CSI_IRQ_SOF BIT(0)
#define BYT_CSI_IRQ_EOF BIT(1)
#define BYT_CSI_FRAME_IRQS (BYT_CSI_IRQ_SOF | BYT_CSI_IRQ_EOF)
#define BYT_CSI_PORT_STRIDE 0x100
#define BYT_CSI_PORT_COUNT 3
#define BYT_CSI_PHY_FIELDS 0x000f03ff
#define BYT_CSI_LANE_TIMING_MASK 0xff
#define BYT_CSI_OBSERVE_MS 3000

static DEFINE_MUTEX(owner_lock);
static DEFINE_MUTEX(scene_lock);
static struct debugfs_blob_wrapper scene_frame;
static struct dentry *scene_file;
static struct atomisp_byt_pm *owner;
static struct {
	struct resource *window;
	struct atomisp_power_handoff state;
	int domain;
	u8 bus, devfn;
} saved_owner;

static int read_power(u32 *state)
{
	return iosf_mbi_read(BT_MBI_UNIT_PMC, MBI_REG_READ, BYT_PMC_ISP_POWER, state);
}

static bool power_matches(u32 state, u32 desired)
{
	return !(state & BYT_ISP_DISABLED) &&
	       (state & BYT_ISP_POWER_MASK) == desired &&
	       ((state >> BYT_ISP_STATUS_SHIFT) & BYT_ISP_POWER_MASK) == desired;
}

static int byt_read_csi(void *context, atomisp_reg_t *value)
{
	return iosf_mbi_read(BYT_ISP_CONFIG_PORT, MBI_REG_READ, BYT_ISP_CSI_CONTROL,
			     value);
}

static int byt_write_csi(void *context, atomisp_reg_t value)
{
	return iosf_mbi_write(BYT_ISP_CONFIG_PORT, MBI_REG_WRITE, BYT_ISP_CSI_CONTROL,
			      value);
}

static int byt_check_identity(void *context)
{
	u32 identity;
	int result;

	result = iosf_mbi_read(BYT_ISP_CONFIG_PORT, MBI_REG_READ, PCI_VENDOR_ID,
			       &identity);
	if (result)
		return result;
	return identity == ((BYT_ISP_ID << 16) | PCI_VENDOR_ID_INTEL) ? 0 : -ENODEV;
}

static int byt_set_power(void *context, bool on)
{
	u32 desired = on ? BYT_ISP_POWER_ON : BYT_ISP_POWER_OFF;
	u32 state;
	int result, read_result;

	result = iosf_mbi_modify(BT_MBI_UNIT_PMC, MBI_REG_READ, BYT_PMC_ISP_POWER,
				 desired, BYT_ISP_POWER_MASK);
	if (result)
		return result;
	/* Only poll the PMC while the ISP configuration port may be gated. */
	result = read_poll_timeout(read_power, read_result,
				   read_result || power_matches(state, desired),
				   1000, 50000, false, &state);
	return read_result ? read_result : result;
}

static const struct atomisp_power_ops byt_power_ops = {
	.check_identity = byt_check_identity,
	.read_csi = byt_read_csi,
	.write_csi = byt_write_csi,
	.set_power = byt_set_power,
};

static int find_firmware_window(struct pci_dev *graphics, struct resource *window)
{
	struct pci_dev *discrete_isp;
	struct acpi_device *device;
	struct resource_entry *entry;
	LIST_HEAD(resources);
	unsigned long long adr, status;
	acpi_handle child;
	int result;

	if (!dmi_match(DMI_BOARD_NAME, "815D") ||
	    graphics->vendor != PCI_VENDOR_ID_INTEL ||
	    graphics->device != BYT_GRAPHICS_ID || !ACPI_HANDLE(&graphics->dev))
		return -ENODEV;

	discrete_isp = pci_get_device(PCI_VENDOR_ID_INTEL, BYT_ISP_ID, NULL);
	if (!discrete_isp)
		discrete_isp = pci_get_device(PCI_VENDOR_ID_INTEL, BYT_ISP_ALT_ID, NULL);
	if (discrete_isp) {
		pci_dev_put(discrete_isp);
		return -ENODEV;
	}

	if (ACPI_FAILURE(acpi_get_handle(ACPI_HANDLE(&graphics->dev), "ISP0", &child)) ||
	    ACPI_FAILURE(acpi_evaluate_integer(child, "_ADR", NULL, &adr)) ||
	    adr != BYT_ISP_ID ||
	    ACPI_FAILURE(acpi_evaluate_integer(child, "_STA", NULL, &status)) ||
	    !(status & ACPI_STA_DEVICE_PRESENT))
		return -ENODEV;

	device = acpi_fetch_acpi_dev(child);
	if (!device)
		return -ENODEV;
	result = acpi_dev_get_resources(device, &resources, NULL, NULL);
	if (result < 0)
		return result;

	result = -ENXIO;
	resource_list_for_each_entry(entry, &resources) {
		if (resource_type(entry->res) != IORESOURCE_MEM)
			continue;
		if (!result || !entry->res->start || entry->res->end < entry->res->start ||
		    entry->res->end > U32_MAX || resource_size(entry->res) != SZ_4M ||
		    !IS_ALIGNED(entry->res->start, SZ_4M)) {
			result = -EINVAL;
			break;
		}
		window->start = entry->res->start;
		window->end = entry->res->end;
		result = 0;
	}
	acpi_dev_free_resource_list(&resources);
	return result;
}

int atomisp_byt_pm_claim(struct atomisp_byt_pm *pm, struct pci_dev *graphics)
{
	struct atomisp_power_model model = {
		.ops = &byt_power_ops,
		.state = ATOMISP_COLD,
	};
	struct resource window = {};
	u32 state;
	int result;

	if (!iosf_mbi_available())
		return -ENODEV;
	result = find_firmware_window(graphics, &window);
	if (result)
		return result;

	mutex_lock(&owner_lock);
	result = -EBUSY;
	if (owner)
		goto unlock;
	if (saved_owner.window) {
		if (saved_owner.domain != pci_domain_nr(graphics->bus) ||
		    saved_owner.bus != graphics->bus->number ||
		    saved_owner.devfn != graphics->devfn ||
		    saved_owner.window->start != window.start ||
		    saved_owner.window->end != window.end)
			goto unlock;
		result = atomisp_handoff_in(&model, &saved_owner.state);
		if (result)
			goto unlock;
	}

	iosf_mbi_punit_acquire();
	result = read_power(&state);
	if (!result && !power_matches(state, BYT_ISP_POWER_OFF)) {
		if (saved_owner.window)
			saved_owner.state.state = ATOMISP_FAULT;
		result = -EBUSY;
	}
	iosf_mbi_punit_release();
	if (result)
		goto unlock;

	if (saved_owner.window) {
		pm->window = saved_owner.window;
		saved_owner.window = NULL;
	} else {
		/* Keep the backend alive while a claim or handoff exists. */
		if (!try_module_get(THIS_MODULE)) {
			result = -ENODEV;
			goto unlock;
		}
		pm->window = request_mem_region(window.start, resource_size(&window),
						"atomisp-byt-pm");
		if (!pm->window) {
			module_put(THIS_MODULE);
			result = -EBUSY;
			goto unlock;
		}
	}
	pm->graphics = pci_dev_get(graphics);
	pm->child = NULL;
	model.context = pm;
	pm->model = model;
	owner = pm;
unlock:
	mutex_unlock(&owner_lock);
	return result;
}

int atomisp_byt_pm_attach(struct atomisp_byt_pm *pm, struct platform_device *child)
{
	int result = -EBUSY;

	mutex_lock(&owner_lock);
	if (owner == pm && child->dev.parent == &pm->graphics->dev) {
		result = atomisp_attach_child(&pm->model);
		if (!result) {
			get_device(&child->dev);
			pm->child = child;
		}
	}
	mutex_unlock(&owner_lock);
	return result;
}

static int transition_locked(struct atomisp_byt_pm *pm, u32 expected_power,
			     int (*operation)(struct atomisp_power_model *))
{
	u32 state;
	int result;

	iosf_mbi_punit_acquire();
	result = read_power(&state);
	if (!result && !power_matches(state, expected_power)) {
		pm->model.state = ATOMISP_FAULT;
		result = -EIO;
	}
	if (!result)
		result = operation(&pm->model);
	iosf_mbi_punit_release();
	return result;
}

int atomisp_byt_pm_detach(struct atomisp_byt_pm *pm, struct platform_device *child)
{
	int result = -ENODEV;
	bool detached = false;

	mutex_lock(&owner_lock);
	if (owner != pm || pm->child != child)
		goto unlock;
	if (pm->model.state == ATOMISP_ACTIVE) {
		result = transition_locked(pm, BYT_ISP_POWER_ON, atomisp_detach_child);
		if (result && pm->model.child_attached) {
			/* A failed preflight still has to let the child detach. */
			pm->model.state = ATOMISP_FAULT;
			atomisp_detach_child(&pm->model);
		}
	} else {
		result = atomisp_detach_child(&pm->model);
	}
	pm->child = NULL;
	detached = true;
unlock:
	mutex_unlock(&owner_lock);
	if (detached)
		put_device(&child->dev);
	return result;
}

static int transition(struct atomisp_byt_pm *pm, enum atomisp_power_state expected,
		      int (*operation)(struct atomisp_power_model *))
{
	u32 expected_power = expected == ATOMISP_ACTIVE ? BYT_ISP_POWER_ON : BYT_ISP_POWER_OFF;
	int result = -EBUSY;

	mutex_lock(&owner_lock);
	if (owner == pm && pm->child && pm->model.state == expected) {
		result = transition_locked(pm, expected_power, operation);
		if (!result && expected == ATOMISP_ACTIVE)
			pci_info(pm->graphics, "AtomISP CSI suspend verified, saved port mask %#x\n",
				 pm->model.saved_port_bits);
		if (!result && expected == ATOMISP_SUSPENDED)
			pci_info(pm->graphics, "AtomISP CSI resume verified, restored port mask %#x\n",
				 pm->model.saved_port_bits);
	}
	mutex_unlock(&owner_lock);
	return result;
}

int atomisp_byt_pm_start(struct atomisp_byt_pm *pm)
{
	return transition(pm, ATOMISP_COLD, atomisp_start);
}

int atomisp_byt_pm_suspend(struct atomisp_byt_pm *pm)
{
	return transition(pm, ATOMISP_ACTIVE, atomisp_suspend);
}

int atomisp_byt_pm_resume(struct atomisp_byt_pm *pm)
{
	return transition(pm, ATOMISP_SUSPENDED, atomisp_resume);
}

static int byt_read_config(void *context, unsigned int offset, atomisp_reg_t *value)
{
	return iosf_mbi_read(BYT_ISP_CONFIG_PORT, MBI_REG_READ, offset, value);
}

static int byt_write_config(void *context, unsigned int offset, atomisp_reg_t value)
{
	return iosf_mbi_write(BYT_ISP_CONFIG_PORT, MBI_REG_WRITE, offset, value);
}

static int byt_read_window_word(struct atomisp_byt_pm *pm, u32 offset, u32 *value)
{
	void __iomem *word;

	word = ioremap(pm->window->start + offset, sizeof(*value));
	if (!word)
		return -ENOMEM;
	pci_info(pm->graphics, "AtomISP reading one word at window offset %#x\n", offset);
	*value = readl(word);
	iounmap(word);
	return *value == U32_MAX ? -ENODATA : 0;
}

static int byt_read_status_word(void *context, atomisp_reg_t *value)
{
	struct atomisp_byt_pm *pm = context;
	int ret;

	ret = byt_read_window_word(pm, BYT_ISP_STATUS_OFFSET, value);
	if (!ret)
		pci_info(pm->graphics, "AtomISP status read returned %#010x\n", *value);
	return ret;
}

static int byt_require_scp_reset(struct atomisp_byt_pm *pm)
{
	u32 status;
	int ret;

	ret = byt_read_window_word(pm, BYT_SCP_STATUS_OFFSET, &status);
	if (ret)
		return ret;
	pci_info(pm->graphics, "AtomISP scalar processor status %#010x\n", status);
	/* Only proceed from the documented reset value, with RUN and START clear. */
	return status == BYT_SCP_STATUS_RESET ? 0 : -EBUSY;
}

static int byt_read_fw_state_word(void *context, atomisp_reg_t *value)
{
	struct atomisp_byt_pm *pm = context;
	int ret;

	ret = byt_require_scp_reset(pm);
	if (ret)
		return ret;
	ret = byt_read_window_word(pm, BYT_SCP_FW_STATE_OFFSET, value);
	if (!ret)
		pci_info(pm->graphics, "AtomISP firmware state read returned %#010x\n", *value);
	return ret;
}

static int byt_read_mmu_bases(void *context, atomisp_reg_t *icache_base)
{
	struct atomisp_byt_pm *pm = context;
	u32 data_base;
	int ret;

	ret = byt_require_scp_reset(pm);
	if (ret)
		return ret;
	ret = byt_read_window_word(pm, BYT_DATA_MMU_BASE_REGISTER, &data_base);
	if (ret)
		return ret;
	ret = byt_read_window_word(pm, BYT_ICACHE_MMU_BASE_REGISTER, icache_base);
	if (!ret)
		/* Report reset-state comparisons without exposing host page numbers. */
		pci_info(pm->graphics, "AtomISP MMU page-table bases: data zero=%u, instruction cache zero=%u\n",
			 data_base == 0, *icache_base == 0);
	return ret;
}

static const struct atomisp_window_ops byt_window_ops = {
	.read_config = byt_read_config,
	.write_config = byt_write_config,
	.read_status = byt_read_status_word,
};

static const struct atomisp_window_ops byt_fw_state_ops = {
	.read_config = byt_read_config,
	.write_config = byt_write_config,
	.read_status = byt_read_fw_state_word,
};

static const struct atomisp_window_ops byt_mmu_base_ops = {
	.read_config = byt_read_config,
	.write_config = byt_write_config,
	.read_status = byt_read_mmu_bases,
};

struct byt_fw_copy_layout {
	unsigned int width;
	unsigned int height;
	unsigned int stride;
	unsigned int frame_pages;
	unsigned int input_pages;
	u32 input;
	u32 second_descriptor;
};

static struct byt_fw_copy_layout byt_copy_layout(bool vga, u16 height, bool streaming)
{
	struct byt_fw_copy_layout layout = {
		.width = vga ? ATOMISP_VGA_WIDTH : BYT_FW_COPY_FRAME_WIDTH,
		.height = vga ? ATOMISP_VGA_HEIGHT : BYT_FW_COPY_FRAME_HEIGHT,
		.stride = vga ? ATOMISP_VGA_STRIDE : BYT_FW_COPY_FRAME_STRIDE,
		.input_pages = vga ? BYT_FW_VGA_INPUT_BUFFER_PAGES : BYT_FW_MIPI_BUFFER_PAGES,
	};

	if (height > ATOMISP_VGA_HEIGHT) {
		layout.width = ATOMISP_HD_WIDTH;
		layout.height = height;
		layout.stride = ATOMISP_HD_STRIDE;
		layout.input_pages = height == ATOMISP_4_3_HEIGHT ?
			BYT_FW_4_3_INPUT_BUFFER_PAGES : BYT_FW_HD_INPUT_BUFFER_PAGES;
	}
	layout.frame_pages = DIV_ROUND_UP(layout.height * layout.stride, SZ_4K);
	layout.input = BYT_FW_OUTPUT_FRAME_ADDRESS + layout.frame_pages * SZ_4K;
	layout.second_descriptor = layout.input + BYT_FW_COPY_INPUT_COUNT * layout.input_pages * SZ_4K;
	if (height > ATOMISP_VGA_HEIGHT && streaming) {
		/* Keep each output buffer within one leaf and the input pair in the next. */
		layout.second_descriptor = layout.input;
		if (height == ATOMISP_4_3_HEIGHT)
			layout.second_descriptor = ALIGN(layout.second_descriptor,
							 BYT_MMU_ENTRIES * SZ_4K);
		layout.input = ALIGN(layout.second_descriptor + (1 + layout.frame_pages) * SZ_4K,
				     BYT_MMU_ENTRIES * SZ_4K);
	}
	return layout;
}

struct byt_mmu_trial {
	struct atomisp_byt_pm *pm;
	struct page *page;
	const u32 *startup;
	unsigned int data_pages;
	bool run_firmware;
	bool buffer_handoff;
	bool output_queue;
	bool copy_idle;
	bool copy_frame;
	bool copy_vga;
	bool copy_pair;
	bool copy_burst;
	bool copy_scene;
	struct byt_fw_copy_layout layout;
	const struct atomisp_vga_capture *capture;
	bool sensor_started;
	bool capture_stopped;
	unsigned int burst_completed;
	void *burst_descriptors[2];
	struct page **burst_frames[2];
	bool frame_returned;
	bool second_frame_returned;
	bool stream_stop_consumed;
	void __iomem *frame_receiver;
	bool retain_pages;
};

struct byt_mmu_registers {
	struct byt_mmu_trial *trial;
	void __iomem *bases[2];
	void __iomem *startup;
};

static atomisp_reg_t byt_mmu_read(void *context, unsigned int unit)
{
	struct byt_mmu_registers *registers = context;

	return readl(registers->bases[unit]);
}

static void byt_mmu_write(void *context, unsigned int unit, atomisp_reg_t value)
{
	struct byt_mmu_registers *registers = context;

	writel(value, registers->bases[unit]);
}

static int byt_verify_command(struct atomisp_byt_pm *pm, u32 command)
{
	u32 observed;
	int ret;

	ret = byt_write_config(pm, ATOMISP_PROBE_COMMAND, command);
	if (ret)
		return ret;
	ret = byt_read_config(pm, ATOMISP_PROBE_COMMAND, &observed);
	if (ret)
		return ret;
	return (observed & ATOMISP_PROBE_COMMAND_MASK) == command ? 0 : -EIO;
}

static const u32 byt_handoff_offsets[] = {
	BYT_FW_HOST_COMM, BYT_FW_ISP_STARTED, BYT_FW_SLEEP_MODE, BYT_FW_STOP_COPY_PREVIEW,
	BYT_FW_MIPI_FRAME_PORT1, BYT_FW_MIPI_FRAME_PORT1 + sizeof(u32),
	BYT_FW_MIPI_METADATA_PORT1, BYT_FW_MIPI_COUNT,
};

struct byt_fw_ring_entry {
	void __iomem *address;
	u32 saved;
};

struct byt_fw_ring_state {
	u32 descriptor;
	struct byt_fw_ring_entry entries[BYT_FW_PSYS_QUEUE_SIZE];
	u8 old_index;
	u8 new_index;
};

struct byt_handoff_state {
	u32 saved[ARRAY_SIZE(byt_handoff_offsets)];
	struct byt_fw_ring_state events;
	struct byt_fw_ring_state output;
	u32 return_event_desc;
	u32 return_output_desc;
};

static int byt_fw_enqueue(void __iomem *desc, void __iomem *elements, u8 capacity,
			  u32 value, struct byt_fw_ring_state *ring, bool allow_pending_output)
{
	u8 size = readb(desc);
	u8 start = readb(desc + 2);
	u8 end = readb(desc + 3);
	void __iomem *entry;

	/* Firmware initializes the descriptor. Only the producer end is host-owned. */
	if (size != capacity || start >= size || end >= size ||
	    (start != end && !(allow_pending_output && (start + 1) % size == end)))
		return -EPROTO;
	ring->old_index = end;
	ring->new_index = (end + 1) % size;
	entry = elements + end * sizeof(u32);
	/* Keep the pre-trial value only once when the event queue wraps. */
	if (!ring->entries[end].address) {
		ring->entries[end].address = entry;
		ring->entries[end].saved = readl(entry);
	}
	writel(value, entry);
	if (readl(entry) != value)
		return -EIO;
	writeb(ring->new_index, desc + 3);
	return readb(desc + 3) == ring->new_index ? 0 : -EIO;
}

static bool byt_fw_restore_ring(void __iomem *desc, const struct byt_fw_ring_state *ring)
{
	bool restored = true;

	for (unsigned int index = ARRAY_SIZE(ring->entries); index; index--) {
		const struct byt_fw_ring_entry *entry = &ring->entries[index - 1];

		if (!entry->address)
			continue;
		writel(entry->saved, entry->address);
		restored &= readl(entry->address) == entry->saved;
	}
	writel(ring->descriptor, desc);
	return (readl(desc) == ring->descriptor) && restored;
}

static int byt_fw_notify(void __iomem *dmem, struct byt_fw_ring_state *events, u32 event)
{
	u8 consumed;
	int ret;

	ret = byt_fw_enqueue(dmem + BYT_FW_PSYS_DESC, dmem + BYT_FW_PSYS_ELEMENTS,
			     BYT_FW_PSYS_QUEUE_SIZE, event, events, false);
	if (ret)
		return ret;
	ret = readb_poll_timeout(dmem + BYT_FW_PSYS_DESC + 2, consumed,
				 consumed == events->new_index || consumed == U8_MAX,
				 100, BYT_FW_QUEUE_TIMEOUT_US);
	return ret ? ret : (consumed == events->new_index ? 0 : -EIO);
}

static int byt_fw_dequeue(void __iomem *desc, void __iomem *elements, u8 capacity, u32 *value)
{
	u8 size = readb(desc);
	u8 start = readb(desc + 2);
	u8 end = readb(desc + 3);

	if (size != capacity || start >= size || end >= size)
		return -EPROTO;
	if (start == end)
		return -EAGAIN;
	*value = readl(elements + start * sizeof(u32));
	start = (start + 1) % size;
	writeb(start, desc + 2);
	return readb(desc + 2) == start ? 0 : -EIO;
}

/* Read-only snapshots of ISP2400 port 1, capture B, acquisition and queue state. */
static void byt_fw_trace_copy(struct byt_mmu_trial *trial, void __iomem *dmem, const char *point)
{
	void __iomem *rx = trial->frame_receiver;

	pci_info(trial->pm->graphics,
		 "AtomISP raw-copy trace %s: receiver=%#x capture=%u/%u capture_ack=%#010x/%#010x acquisition=%u/%u acquisition_ack=%#010x ctrl=%#010x output=%u/%u returned=%u/%u\n",
		 point, readl(rx + 0x0204), readl(rx + 0x2024), readl(rx + 0x2028),
		 readl(rx + 0x2034), readl(rx + 0x2038), readl(rx + 0x4010),
		 readl(rx + 0x4014), readl(rx + 0x4020), readl(rx + 0x9044),
		 readb(dmem + BYT_FW_OUTPUT_DESC + 2), readb(dmem + BYT_FW_OUTPUT_DESC + 3),
		 readb(dmem + BYT_FW_RETURN_OUTPUT_DESC + 2),
		 readb(dmem + BYT_FW_RETURN_OUTPUT_DESC + 3));
}

static int byt_fw_report_frame(struct atomisp_byt_pm *pm, struct page **frame, bool returned,
			       const struct byt_fw_copy_layout *layout, unsigned int frame_number,
			       bool scene, bool quiet);
static void byt_fw_copy_scene(u8 *target, struct page **pages, const struct byt_fw_copy_layout *layout);

static void byt_fw_prepare_frame(struct page **frame, unsigned int page_count)
{
	for (unsigned int index = 0; index < page_count; index++) {
		void *address = page_address(frame[index]);

		memset(address, BYT_FW_OUTPUT_MARKER, PAGE_SIZE);
		clflush_cache_range(address, PAGE_SIZE);
	}
}

static int byt_fw_wait_for_frame(struct byt_mmu_trial *trial, void __iomem *dmem,
				 struct byt_handoff_state *handoff)
{
	const struct byt_fw_copy_layout *layout = &trial->layout;
	const u32 descriptors[] = { BYT_FW_OUTPUT_DESCRIPTOR_ADDRESS, layout->second_descriptor };
	struct atomisp_byt_pm *pm = trial->pm;
	struct byt_fw_ring_state *events = &handoff->events;
	const bool streaming = trial->capture && trial->capture->should_stop;
	const bool hd_streaming = streaming && trial->capture->height > ATOMISP_VGA_HEIGHT;
	unsigned int target = trial->copy_burst ? BYT_FW_COPY_BURST_FRAMES : (trial->copy_pair ? 2 : 1);
	unsigned int timeout_ms = trial->copy_burst ? BYT_FW_COPY_BURST_MS : BYT_FW_COPY_FRAME_MS;
	unsigned long deadline = jiffies + msecs_to_jiffies(timeout_ms);
	unsigned long next_snapshot = jiffies;
	unsigned long stream_limit = streaming ? jiffies + trial->capture->stream_seconds * HZ : 0;
	unsigned int count = 0, timer_events = 0, completed = 0;
	u64 first_done = 0, last_done = 0;
	u32 previous_packets = U32_MAX, previous_status = U32_MAX;
	u32 event, descriptor;
	bool frame_event = false;
	int ret;

	pci_info(pm->graphics, "AtomISP raw-copy receiver ready for the bounded sensor test\n");
	/* Allow the sensor module's ACPI power transitions while the ISP owns the window. */
	iosf_mbi_punit_release();
	if (trial->capture) {
		ret = trial->capture->start_sensor(trial->capture->height,
						  trial->capture->exposure_lines);
		if (ret)
			goto stop_waiting;
		trial->sensor_started = true;
	}
	do {
		if (streaming && trial->capture->should_stop(trial->capture->context)) {
			trial->capture_stopped = true;
			ret = 0;
			break;
		}
		if (streaming && time_after_eq(jiffies, stream_limit)) {
			ret = -ETIME;
			break;
		}
		if (!streaming && time_after_eq(jiffies, next_snapshot)) {
			u32 packets = readl(trial->frame_receiver + 0x2028);
			u32 status = readl(trial->frame_receiver + 0x0204);

			if (packets != previous_packets || status != previous_status)
				byt_fw_trace_copy(trial, dmem, "activity");
			previous_packets = packets;
			previous_status = status;
			next_snapshot = jiffies + msecs_to_jiffies(20);
		}
		ret = byt_fw_dequeue(dmem + BYT_FW_RETURN_EVENT_DESC,
				     dmem + BYT_FW_RETURN_EVENT_ELEMENTS, 26, &event);
		if (!ret) {
			u8 event_type = event & 0xff;

			count++;
			if (event_type == 12)
				timer_events++;
			else if (!streaming)
				pci_info(pm->graphics, "AtomISP raw-copy received firmware event %#010x\n", event);
			ret = byt_fw_notify(dmem, events, BYT_FW_COPY_EVENT_DRAINED);
			if (ret)
				break;
			if (!streaming && event_type == 13)
				byt_fw_trace_copy(trial, dmem, "end-of-frame");
			frame_event |= event_type == 0;
		} else if (ret != -EAGAIN) {
			break;
		}
		if (frame_event) {
			unsigned int slot = completed % ARRAY_SIZE(descriptors);

			ret = byt_fw_dequeue(dmem + BYT_FW_RETURN_OUTPUT_DESC,
					     dmem + BYT_FW_RETURN_OUTPUT_ELEMENTS, 19, &descriptor);
			if (ret != -EAGAIN) {
				if (!ret && descriptor != descriptors[slot])
					ret = -EPROTO;
				if (!ret) {
					if (slot)
						trial->second_frame_returned = true;
					else
						trial->frame_returned = true;
					ret = byt_fw_notify(dmem, events, BYT_FW_COPY_OUTPUT_DRAINED);
				}
				if (!streaming || ret)
					pci_info(pm->graphics, "AtomISP raw-copy returned output descriptor, matched=%u frame=%u\n",
						 !ret, completed + 1);
				if (ret)
					break;
				last_done = ktime_get_ns();
				if (!completed)
					first_done = last_done;
				if (!hd_streaming && (streaming || completed + 1 < target)) {
					u32 next = descriptors[(slot + 1) % ARRAY_SIZE(descriptors)];

					ret = byt_fw_enqueue(dmem + BYT_FW_OUTPUT_DESC,
							     dmem + BYT_FW_OUTPUT_ELEMENTS,
							     BYT_FW_OUTPUT_QUEUE_SIZE, next, &handoff->output, false);
					if (!ret)
						ret = byt_fw_notify(dmem, events, BYT_FW_OUTPUT_EVENT);
					if (ret)
						break;
				}
				if (trial->copy_burst) {
					struct page **returned = trial->burst_frames[slot];

					/* Only the other buffer can be owned by the firmware now. */
					for (unsigned int index = 0; index < layout->frame_pages; index++)
						clflush_cache_range(page_address(returned[index]), PAGE_SIZE);
					ret = byt_fw_report_frame(pm, returned, true, layout, completed + 1,
								  trial->copy_scene, streaming);
					if (ret)
						break;
					if (streaming) {
						struct atomisp_vga_destination frame = {};
						const struct atomisp_vga_capture *capture = trial->capture;

						capture->get_frame(capture->context, &frame);
						if (frame.pixels) {
							byt_fw_copy_scene(frame.pixels, returned, layout);
							capture->frame_ready(capture->context, frame.cookie,
									     completed, last_done);
						}
						deadline = jiffies + msecs_to_jiffies(timeout_ms);
					}
					if (streaming || completed + ARRAY_SIZE(descriptors) < target) {
						void *buffer = trial->burst_descriptors[slot];
						u32 address = slot ? layout->second_descriptor + SZ_4K :
								     BYT_FW_OUTPUT_FRAME_ADDRESS;

						byt_fw_prepare_frame(returned, layout->frame_pages);
						memset(buffer, 0, PAGE_SIZE);
						put_unaligned_le32(address, buffer);
						clflush_cache_range(buffer, PAGE_SIZE);
						if (hd_streaming) {
							ret = byt_fw_enqueue(dmem + BYT_FW_OUTPUT_DESC,
									     dmem + BYT_FW_OUTPUT_ELEMENTS,
									     BYT_FW_OUTPUT_QUEUE_SIZE, descriptors[slot],
									     &handoff->output, true);
							if (!ret)
								ret = byt_fw_notify(dmem, events, BYT_FW_OUTPUT_EVENT);
							if (ret)
								break;
						}
					}
				}
				trial->burst_completed = ++completed;
				if (!streaming && completed == target)
					break;
				frame_event = false;
			}
		}
		ret = -ETIMEDOUT;
		usleep_range(500, 1000);
	} while (time_before(jiffies, deadline));
stop_waiting:
	iosf_mbi_punit_acquire();
	byt_fw_trace_copy(trial, dmem, "before-stop");
	pci_info(pm->graphics, "AtomISP raw-copy wait result %d, events=%u timers=%u, output consumer=%u\n",
		 ret, count, timer_events, readb(dmem + BYT_FW_OUTPUT_DESC + 2));
	if (streaming)
		pci_info(pm->graphics, "AtomISP streaming completed %u frames over %llu us, result %d\n",
			 completed, first_done ? (last_done - first_done) / NSEC_PER_USEC : 0, ret);
	else if (trial->copy_burst)
		pci_info(pm->graphics, "AtomISP raw-copy burst completed %u/%u frames, first-to-last %llu us\n",
			 completed, target, first_done ? (last_done - first_done) / NSEC_PER_USEC : 0);
	return ret;
}

static int byt_fw_test_copy(struct byt_mmu_trial *trial, void __iomem *dmem,
			    struct byt_handoff_state *handoff)
{
	struct atomisp_byt_pm *pm = trial->pm;
	struct byt_fw_ring_state *events = &handoff->events;
	void __iomem *pipe = dmem + BYT_FW_GROUP_DMEM + BYT_FW_COPY_PIPE_OFFSET;
	u32 started, stages, running;
	int ret, stop;

	ret = byt_fw_notify(dmem, events, BYT_FW_COPY_INPUT_EVENT);
	if (ret)
		return ret;
	ret = byt_fw_notify(dmem, events, BYT_FW_COPY_START_EVENT);
	if (ret) {
		pci_err(pm->graphics, "AtomISP raw-copy start event was not verified: %d\n", ret);
		return ret;
	}
	ret = readl_poll_timeout(dmem + BYT_FW_ISP_STARTED, started,
				 started == 1 || started == U32_MAX, 100, BYT_FW_QUEUE_TIMEOUT_US);
	if (!ret && started != 1)
		ret = -EIO;
	stages = readl(pipe + BYT_FW_COPY_STAGES);
	running = readl(pipe + BYT_FW_COPY_RUNNING);
	pci_info(pm->graphics, "AtomISP raw-copy start event consumed, started=%#x stages=%u running=%u, output consumer=%u\n",
		 started, stages, running, readb(dmem + BYT_FW_OUTPUT_DESC + 2));
	if (!ret && stages != 1)
		ret = -EPROTO;
	if (!ret && trial->copy_frame)
		ret = byt_fw_wait_for_frame(trial, dmem, handoff);
	stop = byt_fw_notify(dmem, events, BYT_FW_COPY_STOP_EVENT);
	if (stop) {
		pci_err(pm->graphics, "AtomISP raw-copy stop event not consumed: %d\n", stop);
	} else {
		trial->stream_stop_consumed = true;
		pci_info(pm->graphics, "AtomISP raw-copy stop event consumed\n");
		stop = readl_poll_timeout(pipe + BYT_FW_COPY_STAGES, stages,
					  stages == 0, 100, BYT_FW_QUEUE_TIMEOUT_US);
		if (stop)
			pci_err(pm->graphics, "AtomISP raw-copy stage count stayed at %u: %d\n", stages, stop);
		else
			pci_info(pm->graphics, "AtomISP raw-copy stop event consumed and stage count cleared\n");
	}
	return ret ? ret : stop;
}

static int byt_test_buffer_handoff(struct byt_mmu_trial *trial, void __iomem *dmem,
				   struct byt_handoff_state *state)
{
	struct atomisp_byt_pm *pm = trial->pm;
	const bool output_queue = trial->output_queue;
	u32 input = trial->layout.input;
	u32 input_pages = trial->layout.input_pages;
	const u32 values[] = {
		BYT_FW_HOST_COMMAND_READY, 0, 0, 0,
		trial->copy_idle ? input :
				  (output_queue ? 0 : BYT_FW_MIPI_BUFFER_ADDRESS),
		trial->copy_idle ? input + input_pages * SZ_4K : 0,
		0, trial->copy_idle ? BYT_FW_COPY_INPUT_COUNT : (output_queue ? 0 : 1),
	};
	u32 response;
	int ret;

	for (unsigned int index = 0; index < ARRAY_SIZE(values); index++) {
		writel(values[index], dmem + byt_handoff_offsets[index]);
		if (readl(dmem + byt_handoff_offsets[index]) != values[index])
			return -EIO;
	}
	writel(0, dmem + BYT_FW_INVALIDATE_TLB);
	writel(1, dmem + BYT_FW_QUEUES_READY);
	if (readl(dmem + BYT_FW_QUEUES_READY) != 1)
		return -EIO;

	writel(BYT_FW_HOST_COMMAND_DUMMY, dmem + BYT_FW_HOST_COMM);
	ret = readl_poll_timeout(dmem + BYT_FW_HOST_COMM, response,
				 response == BYT_FW_HOST_COMMAND_READY || response == U32_MAX,
				 100, BYT_FW_QUEUE_TIMEOUT_US);
	pci_info(pm->graphics, "AtomISP firmware mailbox response %#010x\n", response);
	if (ret || response != BYT_FW_HOST_COMMAND_READY)
		return ret ? ret : -EIO;

	if (output_queue) {
		ret = byt_fw_enqueue(dmem + BYT_FW_OUTPUT_DESC, dmem + BYT_FW_OUTPUT_ELEMENTS,
				     BYT_FW_OUTPUT_QUEUE_SIZE, BYT_FW_OUTPUT_DESCRIPTOR_ADDRESS,
				     &state->output, false);
		if (ret) {
			pci_err(pm->graphics, "AtomISP output descriptor enqueue failed: %d\n", ret);
			return ret;
		}
	}
	ret = byt_fw_notify(dmem, &state->events,
			    output_queue ? BYT_FW_OUTPUT_EVENT : BYT_FW_MIPI_READY_EVENT);
	if (ret) {
		pci_err(pm->graphics, "AtomISP event enqueue failed: %d\n", ret);
		return ret;
	}
	if (output_queue)
		pci_info(pm->graphics, "AtomISP firmware consumed the output-buffer event (event queue %u -> %u, output queue %u -> %u)\n",
			 state->events.old_index, state->events.new_index, state->output.old_index,
			 readb(dmem + BYT_FW_OUTPUT_DESC + 2));
	else
		pci_info(pm->graphics, "AtomISP firmware consumed the port 1 MIPI buffer-ready event (queue %u -> %u)\n",
			 state->events.old_index, state->events.new_index);
	if (trial->capture && trial->capture->height > ATOMISP_VGA_HEIGHT && trial->capture->should_stop) {
		/* Preload the second output into the fresh ring before the pipeline starts. */
		ret = byt_fw_enqueue(dmem + BYT_FW_OUTPUT_DESC, dmem + BYT_FW_OUTPUT_ELEMENTS,
				     BYT_FW_OUTPUT_QUEUE_SIZE, trial->layout.second_descriptor,
				     &state->output, true);
		if (!ret)
			ret = byt_fw_notify(dmem, &state->events, BYT_FW_OUTPUT_EVENT);
		if (ret) {
			pci_err(pm->graphics, "AtomISP second output preload failed: %d\n", ret);
			return ret;
		}
		byt_fw_trace_copy(trial, dmem, "before-pipeline-start");
	}
	return trial->copy_idle ? byt_fw_test_copy(trial, dmem, state) : 0;
}

static int byt_fw_terminate_copy(struct atomisp_byt_pm *pm, void __iomem *ctrl,
				 void __iomem *dmem, void __iomem *dma)
{
	void __iomem *isp;
	u32 state, scalar_status, isp_status, dma_status;
	int ret;

	isp = ioremap(pm->window->start + BYT_ISP_STATUS_OFFSET, sizeof(u32));
	if (!isp)
		return -ENOMEM;
	if (readl(dmem + BYT_FW_HOST_COMM) != BYT_FW_HOST_COMMAND_READY) {
		ret = -EBUSY;
		goto unmap;
	}

	writel(BYT_FW_HOST_COMMAND_TERMINATE, dmem + BYT_FW_HOST_COMM);
	pci_info(pm->graphics, "AtomISP requested firmware termination before reset\n");
	ret = readl_poll_timeout(dmem + BYT_FW_STATE, state,
				 state == BYT_FW_TERMINATED || state == U32_MAX,
				 100, BYT_FW_TERMINATE_TIMEOUT_US);
	if (!ret && state != BYT_FW_TERMINATED)
		ret = -EIO;
	if (!ret)
		ret = readl_poll_timeout(ctrl, scalar_status,
					 scalar_status != U32_MAX && (scalar_status & BYT_PROCESSOR_IDLE),
					 100, BYT_FW_TERMINATE_TIMEOUT_US);
	if (!ret)
		ret = readl_poll_timeout(isp, isp_status,
					 isp_status != U32_MAX && (isp_status & BYT_PROCESSOR_IDLE),
					 100, BYT_FW_TERMINATE_TIMEOUT_US);
	if (!ret)
		ret = readl_poll_timeout(dma, dma_status, (dma_status & 0xf) == BYT_DMA_COMMAND_IDLE,
					 100, BYT_FW_TERMINATE_TIMEOUT_US);
	pci_info(pm->graphics, "AtomISP firmware termination result %d, state=%#010x scalar=%#010x isp=%#010x dma=%#010x mailbox=%#010x\n",
		 ret, state, readl(ctrl), readl(isp), readl(dma), readl(dmem + BYT_FW_HOST_COMM));
unmap:
	if (ret)
		pci_err(pm->graphics, "AtomISP firmware termination incomplete; applying hardware reset (%d)\n", ret);
	iounmap(isp);
	return ret;
}

static int byt_start_firmware(struct byt_mmu_trial *trial, bool *retain_bases)
{
	struct atomisp_byt_pm *pm = trial->pm;
	resource_size_t base = pm->window->start;
	const u32 dmem_offsets[] = {
		BYT_FW_STATE, BYT_FW_PER_FRAME, BYT_FW_QUEUES_READY, BYT_FW_INVALIDATE_TLB,
	};
	const u32 dmem_values[] = { 0, BYT_FW_GROUP_ADDRESS, 0, 1 };
	u32 saved[ARRAY_SIZE(dmem_offsets)], cache_base, entry, command, status, state = 0;
	struct byt_handoff_state handoff = {};
	void __iomem *ctrl, *dmem, *dma, *data_tlb, *icache_tlb;
	int ret = -ENOMEM, stop_ret = 0, command_ret;
	bool restored = true;
	unsigned int index;

	ctrl = ioremap(base + BYT_SCP_STATUS_OFFSET, BYT_SCP_ICACHE_REGISTER + sizeof(u32));
	dmem = ioremap(base + BYT_SCP_DMEM_BASE, SZ_32K);
	dma = ioremap(base + BYT_DMA_COMMAND_STATUS, sizeof(u32));
	data_tlb = ioremap(base + BYT_DATA_MMU_BASE_REGISTER - sizeof(u32), sizeof(u32));
	icache_tlb = ioremap(base + BYT_ICACHE_MMU_BASE_REGISTER - sizeof(u32), sizeof(u32));
	if (!ctrl || !dmem || !dma || !data_tlb || !icache_tlb)
		goto unmap;

	ret = byt_read_config(pm, ATOMISP_PROBE_COMMAND, &command);
	if (ret)
		goto unmap;
	command &= ATOMISP_PROBE_COMMAND_MASK;
	if (!(command & PCI_COMMAND_MEMORY) || (command & PCI_COMMAND_MASTER)) {
		ret = -EBUSY;
		goto unmap;
	}

	cache_base = readl(ctrl + BYT_SCP_ICACHE_REGISTER);
	entry = readl(ctrl + BYT_SCP_ENTRY_REGISTER);
	if (trial->buffer_handoff) {
		for (index = 0; index < ARRAY_SIZE(handoff.saved); index++)
			handoff.saved[index] = readl(dmem + byt_handoff_offsets[index]);
		handoff.events.descriptor = readl(dmem + BYT_FW_PSYS_DESC);
		if (trial->output_queue)
			handoff.output.descriptor = readl(dmem + BYT_FW_OUTPUT_DESC);
		if (trial->copy_frame) {
			handoff.return_event_desc = readl(dmem + BYT_FW_RETURN_EVENT_DESC);
			handoff.return_output_desc = readl(dmem + BYT_FW_RETURN_OUTPUT_DESC);
		}
	}
	for (index = 0; index < ARRAY_SIZE(saved); index++)
		saved[index] = readl(dmem + dmem_offsets[index]);
	for (index = 0; index < ARRAY_SIZE(saved); index++) {
		writel(dmem_values[index], dmem + dmem_offsets[index]);
		restored &= readl(dmem + dmem_offsets[index]) == dmem_values[index];
	}
	writel(SZ_4K, ctrl + BYT_SCP_ICACHE_REGISTER);
	writel(BYT_FW_ENTRY, ctrl + BYT_SCP_ENTRY_REGISTER);
	if (!restored || readl(ctrl + BYT_SCP_ICACHE_REGISTER) != SZ_4K ||
	    readl(ctrl + BYT_SCP_ENTRY_REGISTER) != BYT_FW_ENTRY) {
		ret = -EIO;
		goto restore;
	}

	writel(1, data_tlb);
	writel(1, icache_tlb);
	writel(BYT_SCP_INVALIDATE_ICACHE, ctrl);
	readl(ctrl);
	pci_info(pm->graphics, "AtomISP enabling bus mastering for one scalar firmware start\n");
	ret = byt_verify_command(pm, command | PCI_COMMAND_MASTER | PCI_COMMAND_INTX_DISABLE);
	if (!ret) {
		pci_info(pm->graphics, "AtomISP issuing scalar firmware RUN and START\n");
		writel(BYT_SCP_RUN, ctrl);
		writel(BYT_SCP_RUN | BYT_SCP_START, ctrl);
		ret = readl_poll_timeout(dmem + BYT_FW_STATE, state,
					 state == BYT_FW_INITIALIZED || state == U32_MAX,
					 100, BYT_FW_START_TIMEOUT_US);
		if (!ret && state != BYT_FW_INITIALIZED)
			ret = -EIO;
		status = readl(ctrl);
		pci_info(pm->graphics, "AtomISP firmware start state %#010x, scalar status %#010x, DMA status %#010x\n",
			 state, status, readl(dma));
		if (!ret)
			pci_info(pm->graphics, "AtomISP scalar firmware reported initialized\n");
		if (!ret && trial->buffer_handoff)
			ret = byt_test_buffer_handoff(trial, dmem, &handoff);
		if (trial->copy_vga && (trial->frame_returned || trial->capture_stopped) &&
		    trial->stream_stop_consumed) {
			int terminate_ret = byt_fw_terminate_copy(pm, ctrl, dmem, dma);

			/* The application path accepts the verified termination fallback. */
			if (trial->capture && ret == -ETIMEDOUT &&
			    (trial->capture_stopped ||
			     (!trial->capture->should_stop &&
			      trial->burst_completed == (trial->copy_burst ? BYT_FW_COPY_BURST_FRAMES : 1))) &&
			    !terminate_ret)
				ret = 0;
			else if (!ret)
				ret = terminate_ret;
		}

		writel(0, ctrl);
		writel(BYT_SCP_RESET, ctrl);
		readl(ctrl);
		writel(0, ctrl);
		stop_ret = readl_poll_timeout(ctrl, status, status == BYT_SCP_STATUS_RESET,
					      50, BYT_FW_STOP_TIMEOUT_US);
		if (!stop_ret)
			stop_ret = readl_poll_timeout(dma, status, (status & 0xf) == BYT_DMA_COMMAND_IDLE,
						      50, BYT_FW_STOP_TIMEOUT_US);
	}
	command_ret = byt_verify_command(pm, command);
	if (stop_ret || command_ret) {
		*retain_bases = true;
		pci_err(pm->graphics, "AtomISP quiescence unverified after firmware start (%d, %d)\n",
			stop_ret, command_ret);
		ret = stop_ret ? stop_ret : command_ret;
		goto unmap;
	}
	pci_info(pm->graphics, "AtomISP scalar processor stopped and bus mastering disabled\n");
	writel(1, data_tlb);
	writel(1, icache_tlb);
	writel(BYT_SCP_INVALIDATE_ICACHE, ctrl);
	readl(ctrl);
	writel(0, ctrl);

restore:
	writel(cache_base, ctrl + BYT_SCP_ICACHE_REGISTER);
	writel(entry, ctrl + BYT_SCP_ENTRY_REGISTER);
	restored = readl(ctrl + BYT_SCP_ICACHE_REGISTER) == cache_base;
	restored &= readl(ctrl + BYT_SCP_ENTRY_REGISTER) == entry;
	for (index = 0; index < ARRAY_SIZE(saved); index++) {
		writel(saved[index], dmem + dmem_offsets[index]);
		restored &= readl(dmem + dmem_offsets[index]) == saved[index];
	}
	if (trial->buffer_handoff) {
		for (index = 0; index < ARRAY_SIZE(handoff.saved); index++) {
			writel(handoff.saved[index], dmem + byt_handoff_offsets[index]);
			restored &= readl(dmem + byt_handoff_offsets[index]) == handoff.saved[index];
		}
		restored &= byt_fw_restore_ring(dmem + BYT_FW_PSYS_DESC, &handoff.events);
		if (trial->output_queue)
			restored &= byt_fw_restore_ring(dmem + BYT_FW_OUTPUT_DESC, &handoff.output);
		if (trial->copy_frame) {
			writel(handoff.return_event_desc, dmem + BYT_FW_RETURN_EVENT_DESC);
			writel(handoff.return_output_desc, dmem + BYT_FW_RETURN_OUTPUT_DESC);
			restored &= readl(dmem + BYT_FW_RETURN_EVENT_DESC) == handoff.return_event_desc;
			restored &= readl(dmem + BYT_FW_RETURN_OUTPUT_DESC) == handoff.return_output_desc;
		}
	}
	if (!restored) {
		trial->retain_pages = true;
		pm->model.state = ATOMISP_FAULT;
		pci_err(pm->graphics, "AtomISP scalar startup register rollback unverified\n");
		ret = -EIO;
	}
unmap:
	if (icache_tlb)
		iounmap(icache_tlb);
	if (data_tlb)
		iounmap(data_tlb);
	if (dma)
		iounmap(dma);
	if (dmem)
		iounmap(dmem);
	if (ctrl)
		iounmap(ctrl);
	return ret;
}

static int byt_csi_phy_write_verify(struct atomisp_byt_pm *pm, u32 value);

/* The ISP2400 input-buffer geometry and its mirrored controller registers. */
static const struct {
	u32 offset;
	u32 value;
	u32 mask;
} byt_copy_receiver_settings[] = {
	{ 0x81004, 0, U32_MAX }, { 0x81008, 32, U32_MAX }, { 0x8100c, 6, U32_MAX },
	{ 0x82004, 192, U32_MAX }, { 0x82008, 16, U32_MAX }, { 0x8200c, 3, U32_MAX },
	{ 0x83004, 240, U32_MAX }, { 0x83008, 32, U32_MAX }, { 0x8300c, 3, U32_MAX },
	{ 0x84000, 336, U32_MAX }, { 0x84004, 24, U32_MAX }, { 0x84008, 2, U32_MAX },
	{ 0x89000, 0, U32_MAX }, { 0x89004, 192, U32_MAX }, { 0x89008, 240, U32_MAX },
	{ 0x8900c, 32, U32_MAX }, { 0x89010, 16, U32_MAX }, { 0x89014, 32, U32_MAX },
	{ 0x89018, 6, U32_MAX }, { 0x8901c, 3, U32_MAX }, { 0x89020, 3, U32_MAX },
	{ 0x89024, 336, U32_MAX }, { 0x89028, 24, U32_MAX }, { 0x8902c, 2, U32_MAX },
	{ 0x89058, 0, BIT(0) },
	{ BYT_CSI_ROUTE_A + 4, 2, 0x3 },
	{ BYT_CSI_ROUTE_MUX, 3, 0x3 },
	{ BYT_CSI_BACKEND_SELECT, 1, BIT(0) },
	{ BYT_CSI_PORT_TIMEOUT + BYT_CSI_PORT_STRIDE, 0x7ffff, 0x7ffff },
	{ BYT_CSI_PORT_INIT + BYT_CSI_PORT_STRIDE, 0, 0xffff },
	{ BYT_CSI_PORT_SYNC + BYT_CSI_PORT_STRIDE, 0x28, BYT_CSI_LANE_TIMING_MASK },
	{ BYT_CSI_PORT_RX + BYT_CSI_PORT_STRIDE, 0x04, BYT_CSI_LANE_TIMING_MASK },
	{ BYT_CSI_PORT_READY + BYT_CSI_PORT_STRIDE, 1, BIT(0) },
};

static void byt_copy_reset_receiver(void __iomem *receiver)
{
	/* ISP2400 capture A/B/C, acquisition, and input-controller INIT strobes. */
	const u32 init[] = { 0x1010, 0x2010, 0x3010, 0x400c, 0x9030 };

	for (unsigned int index = 0; index < ARRAY_SIZE(init); index++)
		writel(1, receiver + init[index]);
	readl(receiver + 0x9044);
}

static int byt_start_firmware_with_receiver(struct byt_mmu_trial *trial, bool *retain_bases)
{
	struct atomisp_byt_pm *pm = trial->pm;
	const u32 map_start = 0x80000;
	u32 saved[ARRAY_SIZE(byt_copy_receiver_settings)], saved_phy, phy;
	unsigned int touched = 0;
	void __iomem *receiver;
	int ret;
	bool restored = true;

	ret = byt_read_config(pm, BYT_ISP_CSI_CONTROL, &saved_phy);
	if (ret || saved_phy == U32_MAX)
		return ret ? ret : -ENODATA;
	receiver = ioremap(pm->window->start + map_start, SZ_64K);
	if (!receiver)
		return -ENOMEM;
	for (unsigned int index = 0; index < ARRAY_SIZE(saved); index++) {
		saved[index] = readl(receiver + byt_copy_receiver_settings[index].offset - map_start);
		if (saved[index] == U32_MAX) {
			ret = -ENODATA;
			goto unmap;
		}
	}
	phy = (saved_phy & ~BYT_CSI_PHY_FIELDS) | BIT(7) | BIT(0) | BIT(2);
	ret = byt_csi_phy_write_verify(pm, phy);
	if (ret)
		goto restore;
	byt_copy_reset_receiver(receiver);

	for (unsigned int index = 0; index < ARRAY_SIZE(saved); index++) {
		void __iomem *reg = receiver + byt_copy_receiver_settings[index].offset - map_start;
		u32 mask = byt_copy_receiver_settings[index].mask;
		u32 value = (saved[index] & ~mask) | (byt_copy_receiver_settings[index].value & mask);

		writel(value, reg);
		touched++;
		if (readl(reg) != value) {
			pci_err(pm->graphics, "AtomISP raw-copy receiver setting %#x did not read back\n",
				byt_copy_receiver_settings[index].offset);
			ret = -EIO;
			goto restore;
		}
	}
	trial->frame_receiver = receiver;
	ret = byt_start_firmware(trial, retain_bases);
	trial->frame_receiver = NULL;
	pci_info(pm->graphics, "AtomISP raw-copy port 1 status %#010x, capture B short=%u long=%u\n",
		 readl(receiver + BYT_CSI_PORT_STATUS + BYT_CSI_PORT_STRIDE - map_start),
		 readl(receiver + 0x82024 - map_start), readl(receiver + 0x82028 - map_start));
restore:
	/* The receiver-enable word is last in the table and first to be restored. */
	if (touched == ARRAY_SIZE(saved) && !*retain_bases) {
		void __iomem *enable = receiver + BYT_CSI_PORT_READY + BYT_CSI_PORT_STRIDE - map_start;
		u32 status;

		writel(saved[touched - 1], enable);
		restored = readl(enable) == saved[touched - 1];
		touched--;
		if (restored)
			byt_copy_reset_receiver(receiver);
		if (!restored ||
		    readl_poll_timeout(receiver + 0x8203c - map_start, status,
				       status != U32_MAX && !(status & (GENMASK(11, 9) | GENMASK(3, 2))),
				       100, BYT_FW_STOP_TIMEOUT_US)) {
			*retain_bases = true;
			pci_err(pm->graphics, "AtomISP raw-copy receiver quiescence unverified (capture=%#x acquisition=%#x controller=%#x)\n",
				readl(receiver + 0x203c), readl(receiver + 0x4028),
				readl(receiver + 0x9044));
			ret = -EIO;
			goto unmap;
		}
	}
	while (touched) {
		void __iomem *reg;

		--touched;
		reg = receiver + byt_copy_receiver_settings[touched].offset - map_start;
		writel(saved[touched], reg);
		restored &= readl(reg) == saved[touched];
		if (*retain_bases)
			break;
	}
	if (!*retain_bases)
		restored &= !byt_csi_phy_write_verify(pm, saved_phy);
	if (!restored) {
		trial->retain_pages = true;
		pm->model.state = ATOMISP_FAULT;
		pci_err(pm->graphics, "AtomISP raw-copy receiver restoration unverified\n");
		ret = -EIO;
	}
unmap:
	iounmap(receiver);
	return ret;
}

static int byt_probe_startup_words(void *context, bool *retain_bases)
{
	struct byt_mmu_registers *registers = context;
	struct byt_mmu_trial *trial = registers->trial;
	u32 saved[6];
	bool staged = true, restored = true;
	unsigned int index;
	int ret = 0;

	if (!registers->startup)
		return 0;
	for (index = 0; index < ARRAY_SIZE(saved); index++)
		saved[index] = readl(registers->startup + index * sizeof(u32));
	pci_info(trial->pm->graphics, "AtomISP staging six firmware startup words\n");
	for (index = 0; index < ARRAY_SIZE(saved); index++)
		writel(trial->startup[index], registers->startup + index * sizeof(u32));
	for (index = 0; index < ARRAY_SIZE(saved); index++)
		staged &= readl(registers->startup + index * sizeof(u32)) == trial->startup[index];
	if (staged && trial->run_firmware) {
		ret = trial->copy_frame ? byt_start_firmware_with_receiver(trial, retain_bases) :
					  byt_start_firmware(trial, retain_bases);
		if (*retain_bases)
			return ret;
	}
	for (index = 0; index < ARRAY_SIZE(saved); index++)
		writel(saved[index], registers->startup + index * sizeof(u32));
	for (index = 0; index < ARRAY_SIZE(saved); index++)
		restored &= readl(registers->startup + index * sizeof(u32)) == saved[index];
	if (!restored) {
		trial->retain_pages = true;
		trial->pm->model.state = ATOMISP_FAULT;
		pci_err(trial->pm->graphics, "AtomISP startup word rollback unverified\n");
	}
	if (!staged || !restored)
		return -EIO;
	pci_info(trial->pm->graphics, "AtomISP six firmware startup words verified and restored\n");
	return ret;
}

static const struct atomisp_mmu_base_ops byt_mmu_register_ops = {
	.read = byt_mmu_read,
	.write = byt_mmu_write,
	.check = byt_probe_startup_words,
};

static int byt_require_dma_idle(struct atomisp_byt_pm *pm, bool pristine)
{
	u32 status;
	int ret;

	ret = byt_read_window_word(pm, BYT_DMA_COMMAND_STATUS, &status);
	if (ret)
		return ret;
	pci_info(pm->graphics, "AtomISP DMA command status %#010x\n", status);
	return (status & (pristine ? U32_MAX : 0xf)) == BYT_DMA_COMMAND_IDLE ? 0 : -EBUSY;
}

static int byt_probe_mmu_page(void *context, atomisp_reg_t *unused)
{
	struct byt_mmu_trial *trial = context;
	struct atomisp_byt_pm *pm = trial->pm;
	struct byt_mmu_registers registers = { .trial = trial };
	bool restore_failed;
	int ret;

	ret = byt_require_scp_reset(pm);
	if (ret)
		return ret;
	if (trial->data_pages) {
		ret = byt_require_dma_idle(pm, true);
		if (ret)
			return ret;
	}
	if (trial->copy_idle) {
		u32 enabled;

		ret = byt_read_window_word(pm, BYT_ROOT_IRQ_ENABLE, &enabled);
		if (ret || enabled)
			return ret ? ret : -EBUSY;
		for (unsigned int port = 0; port < BYT_CSI_PORT_COUNT; port++) {
			ret = byt_read_window_word(pm, BYT_CSI_PORT_READY + port * BYT_CSI_PORT_STRIDE,
						  &enabled);
			if (ret || enabled)
				return ret ? ret : -EBUSY;
		}
	}
	registers.bases[0] = ioremap(pm->window->start + BYT_DATA_MMU_BASE_REGISTER, sizeof(u32));
	if (!registers.bases[0])
		return -ENOMEM;
	ret = -ENOMEM;
	registers.bases[1] = ioremap(pm->window->start + BYT_ICACHE_MMU_BASE_REGISTER, sizeof(u32));
	if (!registers.bases[1])
		goto unmap_data;
	if (trial->startup) {
		registers.startup = ioremap(pm->window->start + BYT_SCP_FW_CONFIG_OFFSET, 6 * sizeof(u32));
		if (!registers.startup)
			goto unmap_icache;
	}

	pci_info(pm->graphics, "AtomISP testing both MMU bases with %u data pages\n", trial->data_pages);
	ret = atomisp_probe_mmu_bases(&byt_mmu_register_ops, &registers, page_to_pfn(trial->page),
				     &restore_failed);
	if (restore_failed) {
		trial->retain_pages = true;
		pm->model.state = ATOMISP_FAULT;
		pci_err(pm->graphics, "AtomISP MMU rollback unverified, trial pages retained until reboot\n");
	} else if (!ret) {
		pci_info(pm->graphics, "AtomISP both MMU bases accepted the trial page and were restored\n");
	}
	if (registers.startup)
		iounmap(registers.startup);
	if (trial->data_pages && !restore_failed) {
		int dma_ret = byt_require_dma_idle(pm, !trial->run_firmware);

		if (!dma_ret && trial->startup)
			dma_ret = byt_require_scp_reset(pm);
		if (dma_ret) {
			trial->retain_pages = true;
			pm->model.state = ATOMISP_FAULT;
			pci_err(pm->graphics, "AtomISP quiescent state unverified, trial pages retained until reboot\n");
			ret = dma_ret;
		}
	}
unmap_icache:
	iounmap(registers.bases[1]);
unmap_data:
	iounmap(registers.bases[0]);
	return ret;
}

static const struct atomisp_window_ops byt_mmu_trial_ops = {
	.read_config = byt_read_config,
	.write_config = byt_write_config,
	.read_status = byt_probe_mmu_page,
};

struct byt_csi_trial {
	struct atomisp_byt_pm *pm;
	unsigned int port;
	bool single_lane;
};

static int byt_csi_phy_write_verify(struct atomisp_byt_pm *pm, u32 value)
{
	u32 observed;
	int ret;

	ret = byt_write_config(pm, BYT_ISP_CSI_CONTROL, value);
	if (!ret)
		ret = byt_read_config(pm, BYT_ISP_CSI_CONTROL, &observed);
	if (ret)
		return ret;
	return observed == value ? 0 : -EIO;
}

static int byt_observe_csi_frames(void *context, atomisp_reg_t *seen)
{
	struct byt_csi_trial *trial = context;
	struct atomisp_byt_pm *pm = trial->pm;
	unsigned int port = trial->port;
	u32 port_offset = port * BYT_CSI_PORT_STRIDE;
	/* Bay Trail lane layouts 1-1-0, 4-1-0 and 3-1-1, respectively. */
	static const u32 single_lane_phy[BYT_CSI_PORT_COUNT] = {
		(3U << 16) | BIT(3) | BIT(1) | BIT(2),
		BIT(7) | BIT(0) | BIT(2),
		(8U << 16) | BIT(8) | BIT(0) | BIT(1),
	};
	const u32 lane_timing_mask = trial->single_lane ? BYT_CSI_LANE_TIMING_MASK : U32_MAX;
	const struct {
		u32 offset;
		u32 value;
		u32 mask;
	} settings[] = {
		{ BYT_CSI_PORT_TIMEOUT + port_offset, 0x7ffff, 0x7ffff },
		{ BYT_CSI_PORT_INIT + port_offset, 0, 0xffff },
		{ BYT_CSI_PORT_SYNC + port_offset, 0x28282828, lane_timing_mask },
		{ BYT_CSI_PORT_RX + port_offset, 0x04040404, lane_timing_mask },
		{ BYT_CSI_ROUTE_A + port * sizeof(u32), 1, 0x3 },
		{ BYT_CSI_ROUTE_MUX, port, 0x3 },
		{ BYT_CSI_BACKEND_SELECT, 1, BIT(0) },
		{ BYT_CSI_IRQ_EDGE, BYT_CSI_FRAME_IRQS, BYT_CSI_FRAME_IRQS },
		{ BYT_CSI_IRQ_ENABLE, BYT_CSI_FRAME_IRQS, BYT_CSI_FRAME_IRQS },
		{ BYT_CSI_IRQ_MASK, BYT_CSI_FRAME_IRQS, BYT_CSI_FRAME_IRQS },
		{ BYT_CSI_PORT_READY + port_offset, 1, BIT(0) },
	};
	u32 saved[ARRAY_SIZE(settings)], root_enable, status, receiver_before, receiver_after;
	u32 phy_saved, phy_trial;
	unsigned int index, touched = 0;
	unsigned long deadline;
	void __iomem *window;
	int ret;
	bool restored = true, phy_touched = false;

	ret = byt_require_scp_reset(pm);
	if (ret)
		return ret;
	ret = byt_read_window_word(pm, BYT_ROOT_IRQ_ENABLE, &root_enable);
	if (ret || root_enable)
		return ret ? ret : -EBUSY;
	ret = byt_read_config(pm, BYT_ISP_CSI_CONTROL, &phy_saved);
	if (ret || phy_saved == U32_MAX)
		return ret ? ret : -ENODATA;
	window = ioremap(pm->window->start + BYT_CSI_PORT_READY,
			 BYT_CSI_IRQ_ENABLE - BYT_CSI_PORT_READY + sizeof(u32));
	if (!window)
		return -ENOMEM;

	/* Keep host interrupts disabled. Never attach to a configured receiver. */
	if (readl(window) || readl(window + 0x100) || readl(window + 0x200) ||
	    readl(window + BYT_CSI_IRQ_ENABLE - BYT_CSI_PORT_READY) ||
	    readl(window + BYT_CSI_IRQ_MASK - BYT_CSI_PORT_READY) ||
	    readl(window + BYT_CSI_IRQ_STATUS - BYT_CSI_PORT_READY)) {
		ret = -EBUSY;
		goto unmap;
	}
	for (index = 0; index < ARRAY_SIZE(saved); index++)
		saved[index] = readl(window + settings[index].offset - BYT_CSI_PORT_READY);
	receiver_before = readl(window + BYT_CSI_PORT_STATUS + port_offset - BYT_CSI_PORT_READY);
	if (receiver_before == U32_MAX) {
		ret = -ENODATA;
		goto unmap;
	}
	if (trial->single_lane) {
		phy_trial = (phy_saved & ~BYT_CSI_PHY_FIELDS) | single_lane_phy[port];
		pci_info(pm->graphics, "AtomISP CSI port %u PHY lane fields %#x -> %#x\n",
			 port, phy_saved & BYT_CSI_PHY_FIELDS, phy_trial & BYT_CSI_PHY_FIELDS);
		phy_touched = true;
		ret = byt_csi_phy_write_verify(pm, phy_trial);
		if (ret)
			goto restore;
	}
	for (index = 0; index < ARRAY_SIZE(saved); index++) {
		void __iomem *reg = window + settings[index].offset - BYT_CSI_PORT_READY;
		u32 value = (saved[index] & ~settings[index].mask) |
			    (settings[index].value & settings[index].mask);

		writel(value, reg);
		touched++;
		if (readl(reg) != value) {
			ret = -EIO;
			pci_err(pm->graphics, "AtomISP CSI setting at offset %#x failed readback\n",
				settings[index].offset);
			goto restore;
		}
	}
	status = readl(window + BYT_CSI_IRQ_STATUS - BYT_CSI_PORT_READY);
	if (status & BYT_CSI_FRAME_IRQS) {
		ret = -EBUSY;
		goto restore;
	}

	*seen = 0;
	ret = 0;
	pci_info(pm->graphics, "AtomISP CSI port %u armed for frame boundaries\n", port);
	/* Keep ownership and the window while allowing the sensor's ACPI power calls. */
	iosf_mbi_punit_release();
	deadline = jiffies + msecs_to_jiffies(BYT_CSI_OBSERVE_MS);
	do {
		status = readl(window + BYT_CSI_IRQ_STATUS - BYT_CSI_PORT_READY);
		if (status == U32_MAX) {
			ret = -ENODATA;
			break;
		}
		*seen |= status & BYT_CSI_FRAME_IRQS;
		usleep_range(500, 1000);
	} while (time_before(jiffies, deadline));
	iosf_mbi_punit_acquire();
	receiver_after = readl(window + BYT_CSI_PORT_STATUS + port_offset - BYT_CSI_PORT_READY);
	pci_info(pm->graphics, "AtomISP CSI port %u frame start=%u end=%u receiver status %#010x -> %#010x\n",
		 port, !!(*seen & BYT_CSI_IRQ_SOF), !!(*seen & BYT_CSI_IRQ_EOF),
		 receiver_before, receiver_after);
	if (!ret && *seen != BYT_CSI_FRAME_IRQS)
		ret = -ENODATA;
restore:
	/* Disable reception first, then mask and disable the frame event inputs. */
	while (touched) {
		void __iomem *reg;

		--touched;
		reg = window + settings[touched].offset - BYT_CSI_PORT_READY;
		writel(saved[touched], reg);
		restored &= readl(reg) == saved[touched];
	}
	/* Only acknowledge the two event bits owned by this trial. */
	writel(BYT_CSI_FRAME_IRQS, window + BYT_CSI_IRQ_CLEAR - BYT_CSI_PORT_READY);
	readl(window + BYT_CSI_IRQ_STATUS - BYT_CSI_PORT_READY);
	if (phy_touched && byt_csi_phy_write_verify(pm, phy_saved))
		restored = false;
	if (!restored) {
		pm->model.state = ATOMISP_FAULT;
		pci_err(pm->graphics, "AtomISP CSI frame-observer rollback unverified\n");
		ret = -EIO;
	} else {
		pci_info(pm->graphics, "AtomISP CSI frame-observer registers restored\n");
	}
unmap:
	iounmap(window);
	return ret;
}

static const struct atomisp_window_ops byt_csi_frame_ops = {
	.read_config = byt_read_config,
	.write_config = byt_write_config,
	.read_status = byt_observe_csi_frames,
};

int atomisp_byt_pm_inspect_config(struct atomisp_byt_pm *pm)
{
	u32 power, control, command, base;
	int result = -EBUSY;

	mutex_lock(&owner_lock);
	if (owner != pm || !pm->child || pm->model.state != ATOMISP_ACTIVE)
		goto unlock;
	iosf_mbi_punit_acquire();
	result = read_power(&power);
	if (!result && !power_matches(power, BYT_ISP_POWER_ON)) {
		pm->model.state = ATOMISP_FAULT;
		result = -EIO;
	}
	if (!result) {
		result = byt_check_identity(pm);
		if (result)
			pm->model.state = ATOMISP_FAULT;
	}
	if (!result)
		result = byt_read_config(pm, BYT_IUNIT_CONTROL, &control);
	if (!result) {
		pci_info(pm->graphics, "AtomISP sideband IUNIT_CONTROL %#010x\n", control);
		result = byt_read_config(pm, PCI_COMMAND, &command);
	}
	if (!result) {
		pci_info(pm->graphics, "AtomISP sideband Command/Status %#010x\n", command);
		result = byt_read_config(pm, PCI_BASE_ADDRESS_0, &base);
	}
	if (!result)
		pci_info(pm->graphics, "AtomISP sideband base %#010x\n", base);
	iosf_mbi_punit_release();
unlock:
	mutex_unlock(&owner_lock);
	return result;
}

static int byt_probe_window_locked(struct atomisp_byt_pm *pm,
				   const struct atomisp_window_ops *ops, void *context)
{
	u32 power, control, status;
	bool restore_failed;
	int result = -EBUSY;

	lockdep_assert_held(&owner_lock);
	if (owner != pm || !pm->child || pm->model.state != ATOMISP_ACTIVE)
		return -EBUSY;
	iosf_mbi_punit_acquire();
	result = read_power(&power);
	if (!result && !power_matches(power, BYT_ISP_POWER_ON)) {
		pm->model.state = ATOMISP_FAULT;
		result = -EIO;
	}
	if (!result) {
		result = byt_check_identity(pm);
		if (result)
			pm->model.state = ATOMISP_FAULT;
	}
	if (!result) {
		result = byt_read_config(pm, BYT_IUNIT_CONTROL, &control);
		if (!result) {
			pci_info(pm->graphics, "AtomISP IUNIT_CONTROL read %#010x\n", control);
			result = atomisp_window_access_check(control);
		}
	}
	if (!result) {
		result = atomisp_probe_window(ops, context, pm->window->start,
					      &status, &restore_failed);
		if (restore_failed) {
			pm->model.state = ATOMISP_FAULT;
			pci_err(pm->graphics, "AtomISP register-window restoration failed (%d)\n",
				result);
		} else if (!result || result == -ENODATA) {
			pci_info(pm->graphics, "AtomISP Command and base address restored\n");
		}
	}
	iosf_mbi_punit_release();
	return result;
}

static int byt_probe_window(struct atomisp_byt_pm *pm,
			    const struct atomisp_window_ops *ops, void *context)
{
	int ret;

	mutex_lock(&owner_lock);
	ret = byt_probe_window_locked(pm, ops, context);
	mutex_unlock(&owner_lock);
	return ret;
}

int atomisp_byt_pm_read_status(struct atomisp_byt_pm *pm)
{
	return byt_probe_window(pm, &byt_window_ops, pm);
}

int atomisp_byt_pm_read_fw_state(struct atomisp_byt_pm *pm)
{
	return byt_probe_window(pm, &byt_fw_state_ops, pm);
}

int atomisp_byt_pm_read_mmu_bases(struct atomisp_byt_pm *pm)
{
	return byt_probe_window(pm, &byt_mmu_base_ops, pm);
}

int atomisp_byt_pm_observe_csi(struct atomisp_byt_pm *pm, unsigned int port,
			       bool single_lane)
{
	struct byt_csi_trial trial = { .pm = pm, .port = port, .single_lane = single_lane };

	if (port >= BYT_CSI_PORT_COUNT)
		return -EINVAL;
	return byt_probe_window(pm, &byt_csi_frame_ops, &trial);
}

static int byt_verify_fw_mapping(struct page **pages, const u8 *payload,
				 unsigned int data_pages, unsigned int leaves)
{
	const u32 *root = page_address(pages[0]);
	struct page **data = &pages[1 + leaves];
	unsigned int index;

	for (index = 0; index < BYT_MMU_ENTRIES; index++) {
		u32 expected = BYT_MMU_INVALID_ENTRY;

		if (index < leaves)
			expected = BYT_MMU_VALID_ENTRY | page_to_pfn(pages[index + 1]);
		if (root[index] != expected)
			return -EIO;
	}
	for (index = 0; index < leaves; index++) {
		const u32 *leaf = page_address(pages[index + 1]);

		for (unsigned int entry = 0; entry < BYT_MMU_ENTRIES; entry++) {
			unsigned int virtual_page = index * BYT_MMU_ENTRIES + entry;
			u32 expected = BYT_MMU_INVALID_ENTRY;

			if (virtual_page && virtual_page <= data_pages)
				expected = BYT_MMU_VALID_ENTRY | page_to_pfn(data[virtual_page - 1]);
			if (leaf[entry] != expected)
				return -EIO;
		}
	}
	for (index = 0; index < BYT_FW_PAGES; index++) {
		const u8 *contents = page_address(data[index]);
		size_t offset = index * PAGE_SIZE;
		size_t length = min_t(size_t, PAGE_SIZE, BYT_FW_PAYLOAD_SIZE - offset);

		if (memcmp(contents, payload + offset, length) ||
		    memchr_inv(contents + length, 0, PAGE_SIZE - length))
			return -EIO;
	}
	for (index = BYT_FW_PAGES; index < data_pages; index++)
		if (memchr_inv(page_address(data[index]), 0, PAGE_SIZE))
			return -EIO;
	return 0;
}

static void byt_fw_prepare_copy_idle(u8 *group, const struct byt_fw_copy_layout *layout)
{
	/* Linux 6.1 sh_css_sp_group, sh_css_sp_pipeline and sh_css_sp_stage. */
	u8 *pipe = group + BYT_FW_COPY_PIPE_OFFSET;
	u8 *stage = group + BYT_FW_COPY_STAGE_OFFSET;
	/* Native single-pixel formatter for GRBG RAW10 on port 1. */
	u8 *formatter = group + 112;
	unsigned int width = layout->width;
	unsigned int height = layout->height;
	unsigned int padded_width = ALIGN(width, 128);
	unsigned int vectors_per_line = DIV_ROUND_UP(width, 64);
	const u32 formatter_words[] = {
		0, 0, 0, height, width, 1, 8 * 74, 0, 1, (74 - vectors_per_line) * 128, 0, 1,
	};
	const u16 unused_buffers[] = { 36, 124, 176, 220, 228, 236 };

	group[0] = 1;      /* no_isp_sync */
	group[4] = 1;      /* input_formatter.a_changed */
	for (unsigned int index = 0; index < ARRAY_SIZE(formatter_words); index++)
		put_unaligned_le32(formatter_words[index], formatter + index * sizeof(u32));
	put_unaligned_le32(6, group + 384);       /* input_circuit.fmt_type: RAW10 */
	put_unaligned_le32(5, group + 392);       /* input_circuit.input_mode: buffered sensor */
	group[396] = 1;                           /* input_circuit_cfg_changed */

	put_unaligned_le32(1, pipe);              /* pipe_id: copy */
	put_unaligned_le32(BIT(31), pipe + 12);   /* pipe_config: acquire ISP for each stage */
	put_unaligned_le32(U32_MAX, pipe + 16);   /* pipe_qos_config: invalid */
	put_unaligned_le32(0x11, pipe + 20);      /* inout_port_config: host input and output */
	put_unaligned_le32(5, pipe + 32);         /* input_system_mode: buffered sensor */
	put_unaligned_le32(1, pipe + 36);         /* port_id */
	put_unaligned_le32(1, pipe + BYT_FW_COPY_STAGES);
	put_unaligned_le32(BYT_FW_COPY_STAGE_ADDRESS, pipe + 48);
	put_unaligned_le32(U32_MAX, pipe + 88);   /* num_execs: unlimited */
	put_unaligned_le32(2, pipe + 116);        /* output_frame_queue_id: C */
	put_unaligned_le32(height, pipe + 120);   /* copy.raw.height */
	put_unaligned_le32(width, pipe + 124);    /* copy.raw.width */
	put_unaligned_le32(padded_width, pipe + 128);
	put_unaligned_le32(74 * 64, pipe + 132);  /* copy.raw.max_input_width */
	put_unaligned_le32(10, pipe + 136);       /* copy.raw.raw_bit_depth */

	stage[8] = 1;       /* program_input_circuit */
	stage[9] = 2;       /* func: input-system copy */
	for (unsigned int index = 0; index < ARRAY_SIZE(unused_buffers); index++) {
		u8 *attr = stage + unused_buffers[index];

		put_unaligned_le32(U32_MAX, attr);
		put_unaligned_le32(U32_MAX, attr + sizeof(u32));
	}
	put_unaligned_le16(width, stage + 68);    /* frames.out[0].info.res.width */
	put_unaligned_le16(height, stage + 70);   /* frames.out[0].info.res.height */
	put_unaligned_le16(padded_width, stage + 72);
	stage[74] = 17;                          /* frames.out[0].info.format: unpacked raw */
	stage[75] = 10;                          /* frames.out[0].info.raw_bit_depth */
	put_unaligned_le32(2, stage + 80);        /* frames.out[0].buf_attr: queue C */
	put_unaligned_le32(4, stage + 84);        /* frames.out[0].buf_attr: output frame */
	stage[278] = 1;                          /* if_config_index: port 1 */
}

static u16 byt_fw_frame_sample(struct page **frame, unsigned int stride, unsigned int row,
			       unsigned int column)
{
	unsigned int offset = row * stride + column * sizeof(u16);
	const u8 *page = page_address(frame[offset / PAGE_SIZE]);

	return get_unaligned_le16(page + offset % PAGE_SIZE);
}

static int byt_fw_report_frame(struct atomisp_byt_pm *pm, struct page **frame, bool returned,
			       const struct byt_fw_copy_layout *layout, unsigned int frame_number,
			       bool scene, bool quiet)
{
	unsigned int unchanged = 0, out_of_range = 0, complete_rows = 0;
	unsigned int width = layout->width;
	unsigned int height = layout->height;
	unsigned int stride = layout->stride;
	unsigned int preview_width = min_t(unsigned int, BYT_FW_VGA_PREVIEW_WIDTH, width);
	unsigned int preview_height = min_t(unsigned int, BYT_FW_VGA_PREVIEW_HEIGHT, height);
	u16 minimum = U16_MAX, maximum = 0;
	u8 samples[BYT_FW_VGA_PREVIEW_WIDTH * sizeof(u16)];
	char hex[sizeof(samples) * 2 + 1];

	for (unsigned int row = 0; row < height; row++) {
		bool complete = true;

		for (unsigned int column = 0; column < width; column++) {
			u16 sample = byt_fw_frame_sample(frame, stride, row, column);

			if (sample == (BYT_FW_OUTPUT_MARKER * 0x101)) {
				unchanged++;
				complete = false;
				continue;
			}
			if (sample > 1023) {
				out_of_range++;
				complete = false;
				continue;
			}
			minimum = min(minimum, sample);
			maximum = max(maximum, sample);
		}
		complete_rows += complete;
	}
	if (!quiet || complete_rows != height)
		pci_info(pm->graphics, "AtomISP %s output: %ux%u returned=%u complete_rows=%u unchanged=%u out-of-range=%u min=%u max=%u frame=%u\n",
			 scene ? "scene" : "color-bar", width, height, returned, complete_rows, unchanged, out_of_range,
			 minimum, maximum, frame_number);
	for (unsigned int row = 0; !scene && frame_number == 1 && row < preview_height; row++) {
		unsigned int source_row = (row & ~1U) * (height / preview_height) + (row & 1);

		/* Keep adjacent Bayer samples together when reducing the preview. */
		for (unsigned int column = 0; column < preview_width; column++) {
			unsigned int source_column = (column & ~1U) * (width / preview_width) + (column & 1);
			u16 sample = byt_fw_frame_sample(frame, stride, source_row, source_column);

			put_unaligned_le16(sample, samples + column * sizeof(sample));
		}
		*bin2hex(hex, samples, preview_width * sizeof(u16)) = '\0';
		pci_info(pm->graphics, "AtomISP color-bar row %02u %s\n", row, hex);
	}
	return returned && complete_rows == height && (scene || minimum != maximum) ? 0 : -ENODATA;
}

static void byt_fw_copy_scene(u8 *target, struct page **pages, const struct byt_fw_copy_layout *layout)
{
	size_t remaining = layout->height * layout->stride;

	for (unsigned int index = 0; index < layout->frame_pages; index++) {
		void *page = page_address(pages[index]);
		size_t bytes = min_t(size_t, remaining, PAGE_SIZE);

		clflush_cache_range(page, PAGE_SIZE);
		memcpy(target + index * PAGE_SIZE, page, bytes);
		remaining -= bytes;
	}
}

static int byt_fw_export_scene(struct atomisp_byt_pm *pm, struct page **pages,
			       const struct byt_fw_copy_layout *layout)
{
	const size_t size = layout->height * layout->stride;
	struct dentry *file;
	u8 *frame;
	int ret = 0;

	mutex_lock(&scene_lock);
	if (scene_file) {
		ret = -EEXIST;
		goto unlock;
	}
	frame = kvmalloc(size, GFP_KERNEL);
	if (!frame) {
		ret = -ENOMEM;
		goto unlock;
	}
	byt_fw_copy_scene(frame, pages, layout);
	scene_frame.data = frame;
	scene_frame.size = size;
	file = debugfs_create_blob("atomisp_scene_raw", 0400, NULL, &scene_frame);
	if (IS_ERR(file)) {
		ret = PTR_ERR(file);
		scene_frame.data = NULL;
		scene_frame.size = 0;
		kvfree(frame);
		goto unlock;
	}
	scene_file = file;
	pci_info(pm->graphics, "AtomISP exported one 640x480 raw scene frame after cleanup\n");
unlock:
	mutex_unlock(&scene_lock);
	return ret;
}

static int byt_trial_mmu_bases(struct atomisp_byt_pm *pm, unsigned int data_pages,
			       const u8 *payload, const u32 *startup, enum atomisp_fw_trial operation,
			       const struct atomisp_vga_capture *capture)
{
	bool copy_scene = operation == ATOMISP_FW_COPY_VGA_SCENE;
	bool copy_burst = operation == ATOMISP_FW_COPY_VGA_BURST || copy_scene;
	bool copy_pair = operation == ATOMISP_FW_COPY_VGA_PAIR || copy_burst;
	bool copy_vga = operation == ATOMISP_FW_COPY_VGA || copy_pair;
	bool copy_frame = operation == ATOMISP_FW_COPY_FRAME || copy_vga;
	struct byt_mmu_trial trial = {
		.pm = pm, .startup = startup, .data_pages = data_pages,
		.run_firmware = operation != ATOMISP_FW_STAGE,
		.buffer_handoff = operation == ATOMISP_FW_BUFFER_HANDOFF ||
				  operation == ATOMISP_FW_OUTPUT_QUEUE ||
				  operation == ATOMISP_FW_COPY_IDLE || copy_frame,
		.output_queue = operation == ATOMISP_FW_OUTPUT_QUEUE || operation == ATOMISP_FW_COPY_IDLE ||
				copy_frame,
		.copy_idle = operation == ATOMISP_FW_COPY_IDLE || copy_frame,
		.copy_frame = copy_frame,
		.copy_vga = copy_vga,
		.copy_pair = copy_pair,
		.copy_burst = copy_burst,
		.copy_scene = copy_scene,
		.capture = capture,
		.layout = byt_copy_layout(copy_vga, capture ? capture->height : 0,
					  capture && capture->should_stop),
	};
	const struct byt_fw_copy_layout *layout = &trial.layout;
	struct page **pages, **data;
	const unsigned int descriptor_page = BYT_FW_OUTPUT_DESCRIPTOR_ADDRESS / SZ_4K - 1;
	const unsigned int frame_pages = layout->frame_pages;
	const unsigned int frame_end = descriptor_page + 1 + frame_pages;
	const unsigned int second_descriptor_page = layout->second_descriptor / SZ_4K - 1;
	unsigned int leaves, count;
	unsigned int allocated;
	int ret;

	if (PAGE_SIZE != SZ_4K)
		return -EOPNOTSUPP;
	if (data_pages >= BYT_MMU_ENTRIES * BYT_MMU_ENTRIES)
		return -EINVAL;
	leaves = data_pages ? DIV_ROUND_UP(data_pages + 1, BYT_MMU_ENTRIES) : 0;
	count = 1 + leaves + data_pages;
	pages = kcalloc(count, sizeof(*pages), GFP_KERNEL);
	if (!pages)
		return -ENOMEM;

	data = &pages[1 + leaves];
	for (allocated = 0; allocated < count; allocated++) {
		pages[allocated] = alloc_page(GFP_KERNEL | GFP_DMA32 | __GFP_ZERO);
		if (!pages[allocated]) {
			ret = -ENOMEM;
			goto free_pages;
		}
	}
	trial.page = pages[0];
	if (data_pages) {
		u32 *root = page_address(pages[0]);
		unsigned int index;

		/* Reserve virtual page zero and start the payload at ISP address 0x1000. */
		memset32(root, BYT_MMU_INVALID_ENTRY, BYT_MMU_ENTRIES);
		for (index = 0; index < leaves; index++) {
			u32 *leaf = page_address(pages[index + 1]);

			memset32(leaf, BYT_MMU_INVALID_ENTRY, BYT_MMU_ENTRIES);
			root[index] = BYT_MMU_VALID_ENTRY | page_to_pfn(pages[index + 1]);
		}
		for (index = 0; index < data_pages; index++) {
			unsigned int virtual_page = index + 1;
			u32 *leaf = page_address(pages[1 + virtual_page / BYT_MMU_ENTRIES]);

			leaf[virtual_page % BYT_MMU_ENTRIES] = BYT_MMU_VALID_ENTRY | page_to_pfn(data[index]);
		}
		if (payload) {
			for (index = 0; index < BYT_FW_PAGES; index++) {
				size_t offset = index * PAGE_SIZE;
				size_t length = min_t(size_t, PAGE_SIZE, BYT_FW_PAYLOAD_SIZE - offset);

				memcpy(page_address(data[index]), payload + offset, length);
			}
		} else {
			*(u32 *)page_address(data[0]) = BYT_SCRATCH_MARKER;
		}
	}
	for (unsigned int index = 0; index < count; index++)
		clflush_cache_range(page_address(pages[index]), PAGE_SIZE);
	if (payload) {
		ret = byt_verify_fw_mapping(pages, payload, data_pages, leaves);
		if (ret)
			goto free_pages;
	}
	if (trial.output_queue) {
		void *descriptor = page_address(data[descriptor_page]);

		/* sh_css_hmm_buffer: the first word is payload.frame.frame_data. */
		put_unaligned_le32(BYT_FW_OUTPUT_FRAME_ADDRESS, descriptor);
		clflush_cache_range(descriptor, PAGE_SIZE);
		byt_fw_prepare_frame(&data[descriptor_page + 1], frame_pages);
		trial.burst_descriptors[0] = descriptor;
		trial.burst_frames[0] = &data[descriptor_page + 1];
	}
	if (trial.copy_idle) {
		void *group = page_address(data[descriptor_page - 1]);

		byt_fw_prepare_copy_idle(group, layout);
		clflush_cache_range(group, PAGE_SIZE);
	}
	if (copy_pair) {
		void *descriptor = page_address(data[second_descriptor_page]);

		put_unaligned_le32(layout->second_descriptor + SZ_4K, descriptor);
		clflush_cache_range(descriptor, PAGE_SIZE);
		byt_fw_prepare_frame(&data[second_descriptor_page + 1], frame_pages);
		trial.burst_descriptors[1] = descriptor;
		trial.burst_frames[1] = &data[second_descriptor_page + 1];
	}
	if (capture) {
		ret = byt_probe_window_locked(pm, &byt_mmu_trial_ops, &trial);
		if (trial.sensor_started) {
			int sensor_ret = capture->stop_sensor();

			if (!ret)
				ret = sensor_ret;
		}
	} else {
		ret = byt_probe_window(pm, &byt_mmu_trial_ops, &trial);
	}
	if (trial.retain_pages) {
		kfree(pages);
		return ret;
	}
	if (capture && !capture->should_stop && copy_burst) {
		if (!ret && trial.burst_completed == BYT_FW_COPY_BURST_FRAMES)
			byt_fw_copy_scene(capture->pixels,
					  trial.burst_frames[(trial.burst_completed - 1) % 2], layout);
		else if (!ret)
			ret = -ENODATA;
	} else if (!capture && copy_scene && trial.burst_completed == BYT_FW_COPY_BURST_FRAMES) {
		int export = byt_fw_export_scene(pm, trial.burst_frames[(trial.burst_completed - 1) % 2],
						 layout);

		if (!ret)
			ret = export;
	}
	if (trial.output_queue && !copy_burst) {
		bool intact = true;

		for (unsigned int index = descriptor_page + 1; index < frame_end; index++) {
			void *frame = page_address(data[index]);

			clflush_cache_range(frame, PAGE_SIZE);
			intact &= !memchr_inv(frame, BYT_FW_OUTPUT_MARKER, PAGE_SIZE);
		}
		if (trial.frame_returned || (trial.copy_frame && !intact)) {
			int frame_result = byt_fw_report_frame(pm, &data[descriptor_page + 1],
							      trial.frame_returned, layout, 1,
							      capture && capture->exposure_lines, false);

			if (!ret)
				ret = frame_result;
		} else if (!intact) {
			pci_err(pm->graphics, "AtomISP idle trial modified the output frame\n");
			if (!ret)
				ret = -EIO;
		} else {
			pci_info(pm->graphics, "AtomISP output frame marker intact after firmware stop\n");
		}
	}
	if (copy_pair && !copy_burst) {
		int frame_result;

		for (unsigned int index = second_descriptor_page + 1; index < data_pages; index++)
			clflush_cache_range(page_address(data[index]), PAGE_SIZE);
		frame_result = byt_fw_report_frame(pm, &data[second_descriptor_page + 1],
						  trial.second_frame_returned, layout, 2, false, false);
		if (!ret)
			ret = frame_result;
	}

	if (!ret && capture && capture->height > ATOMISP_VGA_HEIGHT && !capture->should_stop) {
		if (!trial.frame_returned || trial.burst_completed != 1)
			ret = -ENODATA;
		else
			byt_fw_copy_scene(capture->pixels, trial.burst_frames[0], layout);
	}

free_pages:
	while (allocated)
		__free_page(pages[--allocated]);
	kfree(pages);
	return ret;
}

int atomisp_byt_pm_trial_mmu_bases(struct atomisp_byt_pm *pm)
{
	return byt_trial_mmu_bases(pm, 0, NULL, NULL, ATOMISP_FW_STAGE, NULL);
}

int atomisp_byt_pm_trial_scratch_mapping(struct atomisp_byt_pm *pm)
{
	return byt_trial_mmu_bases(pm, 1, NULL, NULL, ATOMISP_FW_STAGE, NULL);
}

static int byt_trial_firmware(struct atomisp_byt_pm *pm, struct device *device,
			      enum atomisp_fw_trial operation,
			      const struct atomisp_vga_capture *capture)
{
	const struct firmware *firmware;
	const u32 startup[] = {
		SZ_4K + BYT_FW_DATA_OFFSET, 0, BYT_FW_DATA_SIZE,
		BYT_FW_DATA_SIZE, BYT_FW_BSS_SIZE, 0,
	};
	const u8 *data;
	unsigned int data_pages = BYT_FW_PAGES;
	const struct byt_fw_copy_layout layout = byt_copy_layout(true, capture ? capture->height : 0,
							     capture && capture->should_stop);
	int ret;

	if (operation != ATOMISP_FW_STAGE)
		data_pages++;
	if (operation == ATOMISP_FW_BUFFER_HANDOFF)
		data_pages += BYT_FW_MIPI_BUFFER_PAGES;
	if (operation == ATOMISP_FW_OUTPUT_QUEUE)
		data_pages += BYT_FW_OUTPUT_PAGES;
	if (operation == ATOMISP_FW_COPY_IDLE || operation == ATOMISP_FW_COPY_FRAME)
		data_pages += BYT_FW_OUTPUT_PAGES + BYT_FW_COPY_INPUT_PAGES;
	if (operation == ATOMISP_FW_COPY_VGA || operation == ATOMISP_FW_COPY_VGA_PAIR ||
	    operation == ATOMISP_FW_COPY_VGA_BURST || operation == ATOMISP_FW_COPY_VGA_SCENE)
		data_pages += 1 + layout.frame_pages +
			      BYT_FW_COPY_INPUT_COUNT * layout.input_pages;
	if (operation == ATOMISP_FW_COPY_VGA_PAIR || operation == ATOMISP_FW_COPY_VGA_BURST ||
	    operation == ATOMISP_FW_COPY_VGA_SCENE)
		data_pages += 1 + layout.frame_pages;
	if (capture && capture->height > ATOMISP_VGA_HEIGHT && capture->should_stop)
		data_pages = layout.input / SZ_4K + BYT_FW_COPY_INPUT_COUNT * layout.input_pages - 1;

	ret = request_firmware_direct(&firmware, BYT_FW_NAME, device);
	if (ret)
		return ret;
	data = firmware->data;
	/* Fixed ABI for this release. The offline check covers the descriptor table. */
	if (firmware->size != BYT_FW_SIZE || memcmp(data, BYT_FW_RELEASE, sizeof(BYT_FW_RELEASE)) ||
	    get_unaligned_le32(data + 64) != 47 || get_unaligned_le32(data + 68) != 72 ||
	    get_unaligned_le32(data + 72 + 8) != 0 ||
	    get_unaligned_le32(data + 72 + 16) != 0x62b0 ||
	    get_unaligned_le32(data + 72 + 20) != BYT_FW_PER_FRAME ||
	    get_unaligned_le32(data + 72 + 24) != BYT_FW_GROUP_DMEM ||
	    get_unaligned_le32(data + 72 + 32) != BYT_FW_HOST_QUEUE ||
	    get_unaligned_le32(data + 72 + 36) != BYT_FW_HOST_COMM ||
	    get_unaligned_le32(data + 72 + 40) != BYT_FW_ISP_STARTED ||
	    get_unaligned_le32(data + 72 + 44) != BYT_FW_STATE ||
	    get_unaligned_le32(data + 72 + 48) != BYT_FW_QUEUES_READY ||
	    get_unaligned_le32(data + 72 + 52) != BYT_FW_SLEEP_MODE ||
	    get_unaligned_le32(data + 72 + 56) != BYT_FW_INVALIDATE_TLB ||
	    get_unaligned_le32(data + 72 + 60) != BYT_FW_STOP_COPY_PREVIEW ||
	    get_unaligned_le32(data + 72 + 96) != BYT_FW_ENTRY ||
	    get_unaligned_le32(data + 72 + 776) != BYT_FW_PAYLOAD_OFFSET ||
	    get_unaligned_le32(data + 72 + 796) != BYT_FW_PAYLOAD_SIZE ||
	    get_unaligned_le32(data + 72 + 828) != BYT_FW_DATA_OFFSET ||
	    get_unaligned_le32(data + 72 + 832) != 0 ||
	    get_unaligned_le32(data + 72 + 836) != BYT_FW_DATA_SIZE ||
	    get_unaligned_le32(data + 72 + 844) != BYT_FW_DATA_SIZE ||
	    get_unaligned_le32(data + 72 + 848) != BYT_FW_BSS_SIZE) {
		ret = -EINVAL;
	} else {
		ret = byt_trial_mmu_bases(pm, data_pages, data + BYT_FW_PAYLOAD_OFFSET,
					 startup, operation, capture);
	}
	release_firmware(firmware);
	return ret;
}

int atomisp_byt_pm_trial_firmware(struct atomisp_byt_pm *pm, struct device *device,
				 enum atomisp_fw_trial operation)
{
	return byt_trial_firmware(pm, device, operation, NULL);
}

int atomisp_byt_pm_capture_vga(const struct atomisp_vga_capture *capture)
{
	struct atomisp_byt_pm *pm;
	int ret = -ENODEV;

	if (!capture || !capture->start_sensor || !capture->stop_sensor)
		return -EINVAL;
	if (capture->height != ATOMISP_VGA_HEIGHT && capture->height != ATOMISP_HD_HEIGHT &&
	    capture->height != ATOMISP_4_3_HEIGHT)
		return -EINVAL;
	if (capture->should_stop) {
		if (!capture->get_frame || !capture->frame_ready ||
		    !capture->stream_seconds || capture->stream_seconds > ATOMISP_VGA_MAX_STREAM_SECONDS)
			return -EINVAL;
	} else if (!capture->pixels) {
		return -EINVAL;
	}
	mutex_lock(&owner_lock);
	pm = owner;
	if (!pm || !pm->child)
		goto unlock;
	switch (pm->model.state) {
	case ATOMISP_COLD:
		ret = transition_locked(pm, BYT_ISP_POWER_OFF, atomisp_start);
		break;
	case ATOMISP_SUSPENDED:
		ret = transition_locked(pm, BYT_ISP_POWER_OFF, atomisp_resume);
		break;
	default:
		ret = -EBUSY;
		break;
	}
	if (ret)
		goto unlock;
	ret = byt_trial_firmware(pm, &pm->graphics->dev,
				 capture->height > ATOMISP_VGA_HEIGHT && !capture->should_stop ? ATOMISP_FW_COPY_VGA :
							      ATOMISP_FW_COPY_VGA_SCENE, capture);
	if (pm->model.state == ATOMISP_ACTIVE) {
		int suspend_ret = transition_locked(pm, BYT_ISP_POWER_ON, atomisp_suspend);

		if (!ret)
			ret = suspend_ret;
	}
unlock:
	mutex_unlock(&owner_lock);
	return ret;
}

int atomisp_byt_pm_handoff(struct atomisp_byt_pm *pm)
{
	struct atomisp_power_handoff saved;
	struct pci_dev *graphics = NULL;
	bool release_backend = false;
	int result = -ENODEV;

	mutex_lock(&owner_lock);
	if (owner != pm)
		goto unlock;
	result = atomisp_handoff_out(&pm->model, &saved);
	if (result)
		goto unlock;
	graphics = pm->graphics;
	if (saved.state == ATOMISP_COLD) {
		release_mem_region(pm->window->start, resource_size(pm->window));
		release_backend = true;
	} else {
		saved_owner.window = pm->window;
		saved_owner.state = saved;
		saved_owner.domain = pci_domain_nr(graphics->bus);
		saved_owner.bus = graphics->bus->number;
		saved_owner.devfn = graphics->devfn;
		if (saved.state == ATOMISP_FAULT)
			pci_warn(graphics, "AtomISP fault retained across graphics removal\n");
	}
	pm->window = NULL;
	pm->graphics = NULL;
	owner = NULL;
unlock:
	mutex_unlock(&owner_lock);
	pci_dev_put(graphics);
	if (release_backend)
		module_put(THIS_MODULE);
	return result;
}

int atomisp_byt_pm_confirm_fault_off(struct atomisp_byt_pm *pm)
{
	u32 state;
	int result = -EBUSY;

	mutex_lock(&owner_lock);
	if (owner == pm && pm->model.state == ATOMISP_FAULT) {
		iosf_mbi_punit_acquire();
		result = read_power(&state);
		iosf_mbi_punit_release();
		if (!result && !power_matches(state, BYT_ISP_POWER_OFF))
			result = -EAGAIN;
	}
	mutex_unlock(&owner_lock);
	return result;
}

#ifdef ATOMISP_PM_I915_INTEGRATION
EXPORT_SYMBOL_GPL(atomisp_byt_pm_claim);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_attach);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_detach);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_start);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_suspend);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_resume);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_read_status);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_read_fw_state);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_read_mmu_bases);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_observe_csi);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_trial_mmu_bases);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_trial_scratch_mapping);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_trial_firmware);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_capture_vga);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_inspect_config);
EXPORT_SYMBOL_GPL(atomisp_byt_pm_handoff);
#else
/* The standalone build check has no runtime owner. */
static int __init atomisp_pm_buildcheck_init(void)
{
	return -EOPNOTSUPP;
}
module_init(atomisp_pm_buildcheck_init);
#endif
MODULE_DESCRIPTION("Bay Trail AtomISP power ownership backend");
MODULE_LICENSE("GPL");

static void __exit atomisp_pm_release_scene(void)
{
	debugfs_remove(scene_file);
	kvfree(scene_frame.data);
}
module_exit(atomisp_pm_release_scene);
