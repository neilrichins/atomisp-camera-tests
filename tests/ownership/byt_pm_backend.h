/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ATOMISP_BYT_PM_BACKEND_H
#define ATOMISP_BYT_PM_BACKEND_H

#include "power_model.h"

struct platform_device;
struct pci_dev;
struct resource;
struct device;

struct atomisp_byt_pm {
	struct resource *window;
	struct pci_dev *graphics;
	struct platform_device *child;
	struct atomisp_power_model model;
};

/*
 * The graphics driver owns the context across child lifetimes. The backend
 * holds the reservation and any saved state across graphics owner lifetimes.
 * The caller must quiesce the child before detaching it and hand off before
 * freeing its context. Other direct sideband diagnostics must stay unloaded.
 */
int atomisp_byt_pm_claim(struct atomisp_byt_pm *pm, struct pci_dev *graphics);
int atomisp_byt_pm_attach(struct atomisp_byt_pm *pm, struct platform_device *child);
/* Detaches even on shutdown error. The parent keeps its context in that case. */
int atomisp_byt_pm_detach(struct atomisp_byt_pm *pm, struct platform_device *child);
int atomisp_byt_pm_start(struct atomisp_byt_pm *pm);
int atomisp_byt_pm_suspend(struct atomisp_byt_pm *pm);
int atomisp_byt_pm_resume(struct atomisp_byt_pm *pm);
int atomisp_byt_pm_read_status(struct atomisp_byt_pm *pm);
int atomisp_byt_pm_read_fw_state(struct atomisp_byt_pm *pm);
int atomisp_byt_pm_read_mmu_bases(struct atomisp_byt_pm *pm);
int atomisp_byt_pm_observe_csi(struct atomisp_byt_pm *pm, unsigned int port,
			       bool single_lane);
int atomisp_byt_pm_trial_mmu_bases(struct atomisp_byt_pm *pm);
int atomisp_byt_pm_trial_scratch_mapping(struct atomisp_byt_pm *pm);
enum atomisp_fw_trial {
	ATOMISP_FW_STAGE,
	ATOMISP_FW_START,
	ATOMISP_FW_BUFFER_HANDOFF,
	ATOMISP_FW_OUTPUT_QUEUE,
	ATOMISP_FW_COPY_IDLE,
	ATOMISP_FW_COPY_FRAME,
	ATOMISP_FW_COPY_VGA,
	ATOMISP_FW_COPY_VGA_PAIR,
	ATOMISP_FW_COPY_VGA_BURST,
	ATOMISP_FW_COPY_VGA_SCENE,
};

int atomisp_byt_pm_trial_firmware(struct atomisp_byt_pm *pm, struct device *device,
				 enum atomisp_fw_trial operation);
int atomisp_byt_pm_inspect_config(struct atomisp_byt_pm *pm);
/* Call after child detach. Started state moves into the independent backend. */
int atomisp_byt_pm_handoff(struct atomisp_byt_pm *pm);
int atomisp_byt_pm_confirm_fault_off(struct atomisp_byt_pm *pm);

#define ATOMISP_VGA_WIDTH 640
#define ATOMISP_VGA_HEIGHT 480
#define ATOMISP_VGA_STRIDE (ATOMISP_VGA_WIDTH * 2)
#define ATOMISP_VGA_BYTES (ATOMISP_VGA_STRIDE * ATOMISP_VGA_HEIGHT)
#define ATOMISP_HD_WIDTH 1280
#define ATOMISP_HD_HEIGHT 720
#define ATOMISP_4_3_HEIGHT 960
#define ATOMISP_HD_STRIDE (ATOMISP_HD_WIDTH * 2)
#define ATOMISP_HD_BYTES (ATOMISP_HD_STRIDE * ATOMISP_HD_HEIGHT)
#define ATOMISP_VGA_DEFAULT_STREAM_SECONDS 20
#define ATOMISP_VGA_MAX_STREAM_SECONDS 90

struct atomisp_vga_destination {
	void *pixels;
	void *cookie;
};

/* Sensor start runs with the receiver ready. Stop runs after ISP quiescence. */
struct atomisp_vga_capture {
	void *pixels;
	u16 height;
	u16 exposure_lines;
	int (*start_sensor)(u16 height, u16 exposure_lines);
	int (*stop_sensor)(void);
	/* Supply all three callbacks for streaming, or pixels for a snapshot. */
	void *context;
	unsigned int stream_seconds;
	bool (*should_stop)(void *context);
	void (*get_frame)(void *context, struct atomisp_vga_destination *frame);
	void (*frame_ready)(void *context, void *cookie, unsigned int sequence, u64 timestamp);
};

int atomisp_byt_pm_capture_vga(const struct atomisp_vga_capture *capture);

#endif
