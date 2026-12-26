/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (c) 2010 Intel Corporation. All Rights Reserved. */
#ifndef ATOMISP_MT9M114_TEST_MODE_H
#define ATOMISP_MT9M114_TEST_MODE_H

/* 640 x 480 RAW10 serial mode from Linux v6.1 AtomISP mt9m114_common. */
static const struct mt9m114_test_register mt9m114_vga_raw10[] = {
	{ 0x301a, 0x0234, 2 },
	{ 0x098e, 0x1000, 2 },
	{ 0xc97e, 0x01, 1 },
	{ 0xc980, 0x0128, 2 },
	{ 0xc982, 0x0700, 2 },
	{ 0xc800, 0x0000, 2 },
	{ 0xc802, 0x0000, 2 },
	{ 0xc804, 0x03cd, 2 },
	{ 0xc806, 0x050d, 2 },
	{ 0xc808, 0x02dc, 2 },
	{ 0xc80a, 0x6c00, 2 },
	{ 0xc80c, 0x0001, 2 },
	{ 0xc80e, 0x01c3, 2 },
	{ 0xc810, 0x03f7, 2 },
	{ MT9M114_CONFIG_FRAME_LINES, MT9M114_VGA_FRAME_LINES, 2 },
	{ 0xc814, 0x04e2, 2 },
	{ 0xc816, 0x00e0, 2 },
	{ 0xc818, 0x01e3, 2 },
	{ 0xc826, 0x0020, 2 },
	{ 0xc834, 0x0330, 2 },
	{ 0xc854, 0x0000, 2 },
	{ 0xc856, 0x0000, 2 },
	{ 0xc858, 0x0280, 2 },
	{ 0xc85a, 0x01e0, 2 },
	{ 0xc85c, 0x03, 1 },
	{ 0xc868, 0x0280, 2 },
	{ 0xc86a, 0x01e0, 2 },
	{ 0x316a, 0x8270, 2 },
	{ 0x316c, 0x8270, 2 },
	{ 0x3ed0, 0x2305, 2 },
	{ 0x3ed2, 0x77cf, 2 },
	{ 0x316e, 0x8202, 2 },
	{ 0x3180, 0x87ff, 2 },
	{ 0x30d4, 0x6080, 2 },
	{ 0xa802, 0x0008, 2 },
	{ 0x3e14, 0xff39, 2 },
	{ 0x31e0, 0x0003, 2 },
	{ 0x098e, 0x0000, 2 },
	{ 0x001e, 0x0777, 2 },
	{ 0x098e, 0x0000, 2 },
	{ 0xc984, 0x8001, 2 },
	{ 0xc988, 0x0f00, 2 },
	{ 0xc98a, 0x0b07, 2 },
	{ 0xc98c, 0x0d01, 2 },
	{ 0xc98e, 0x071d, 2 },
	{ 0xc990, 0x0006, 2 },
	{ 0xc992, 0x0a0c, 2 },
	{ 0x3c5a, 0x0009, 2 },
	{ 0xc86c, 0x0210, 2 },
	{ 0xa804, 0x0000, 2 },
	{ 0x3012, 0x0110, 2 },
};

/*
 * Linux v6.1 mt9m114_736P_init timing with a centered 1280 x 720 crop.
 * Center the 728-row readout at 124..851. The 736-row window produced a
 * separate eight-line RAW10 frame after the full image in repeated tests.
 */
static const struct mt9m114_test_register mt9m114_hd_raw10[] = {
	{ 0xc980, 0x011f, 2 },
	{ 0xc800, 124, 2 },
	{ 0xc804, 851, 2 },
	{ 0xc806, 0x050f, 2 },
	{ 0xc808, 0x0237, 2 },
	{ 0xc80a, 0xa07f, 2 },
	{ 0xc80e, 0x00db, 2 },
	{ 0xc810, 0x05bd, 2 },
	{ MT9M114_CONFIG_FRAME_LINES, MT9M114_HD_FRAME_LINES, 2 },
	{ 0xc814, 0x0640, 2 },
	{ 0xc816, 0x0060, 2 },
	{ 0xc818, 723, 2 }, /* Last color-pipeline row: active height - 5. */
	{ 0xc834, 0x0000, 2 },
	{ 0xc854, 4, 2 }, { 0xc856, 4, 2 },
	{ 0xc858, MT9M114_HD_WIDTH, 2 },
	{ 0xc85a, MT9M114_HD_HEIGHT, 2 },
	{ MT9M114_OUTPUT_WIDTH, MT9M114_HD_WIDTH, 2 },
	{ MT9M114_OUTPUT_HEIGHT, MT9M114_HD_HEIGHT, 2 },
	{ 0xc88e, 30 << 8, 2 }, /* Minimum and maximum rate in units of 1/256 fps. */
	{ 0xc88c, 30 << 8, 2 },
};

/*
 * Linux v6.1 MT9M114 full-size timing with a centered 1280 x 960 crop.
 * Use 968 active rows for 960 output rows, following the tested 720p layout.
 */
static const struct mt9m114_test_register mt9m114_4_3_raw10[] = {
	{ 0xc800, 4, 2 }, { 0xc804, 971, 2 },
	{ 0xc806, 0x050f, 2 },
	{ 0xc80e, 0x00db, 2 }, { 0xc810, 0x05b3, 2 },
	{ MT9M114_CONFIG_FRAME_LINES, MT9M114_4_3_FRAME_LINES, 2 },
	{ 0xc814, 0x0644, 2 }, { 0xc816, 0x0060, 2 },
	{ 0xc818, 963, 2 },
	{ 0xc834, 0x0000, 2 },
	{ 0xc854, 4, 2 }, { 0xc856, 4, 2 },
	{ 0xc858, MT9M114_HD_WIDTH, 2 },
	{ 0xc85a, MT9M114_4_3_HEIGHT, 2 },
	{ MT9M114_OUTPUT_WIDTH, MT9M114_HD_WIDTH, 2 },
	{ MT9M114_OUTPUT_HEIGHT, MT9M114_4_3_HEIGHT, 2 },
	{ 0xc88e, 30 << 8, 2 }, { 0xc88c, 30 << 8, 2 },
};

#endif
