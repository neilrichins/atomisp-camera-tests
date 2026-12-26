// SPDX-License-Identifier: GPL-2.0-only
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VGA_WIDTH 640
#define VGA_HEIGHT 480
#define HD_WIDTH 1280
#define HD_HEIGHT 720
#define FULL_HEIGHT 960

int main(int argc, char **argv)
{
	static uint8_t frame[HD_WIDTH * FULL_HEIGHT * 2];
	unsigned long step = 1, skip = 0;
	double gains[4] = { 1, 1, 1, 1 };
	unsigned int width = VGA_WIDTH, height = VGA_HEIGHT;
	bool apply_gains;
	int arg = 1;
	size_t bytes, frame_bytes;

	if (argc > arg && strcmp(argv[arg], "--size") == 0) {
		if (++arg >= argc)
			goto usage;
		if (strcmp(argv[arg], "1280x720") == 0) {
			width = HD_WIDTH;
			height = HD_HEIGHT;
		} else if (strcmp(argv[arg], "1280x960") == 0) {
			width = HD_WIDTH;
			height = FULL_HEIGHT;
		} else if (strcmp(argv[arg], "640x480") != 0) {
			goto usage;
		}
		arg++;
	}
	frame_bytes = width * height * 2;
	apply_gains = argc > arg && strcmp(argv[arg], "--gains") == 0;
	if (apply_gains) {
		double rgb[3];

		if (argc < arg + 4)
			goto usage;
		arg++;
		for (int channel = 0; channel < 3; channel++) {
			const char *value = argv[arg++];
			char *end;

			errno = 0;
			rgb[channel] = strtod(value, &end);
			if (errno || end == value || *end ||
			    !isfinite(rgb[channel]) || rgb[channel] <= 0)
				goto usage;
		}
		/* The native mosaic starts with green/red, then blue/green. */
		gains[0] = gains[3] = rgb[1];
		gains[1] = rgb[0];
		gains[2] = rgb[2];
	}

	if (argc == arg + 1) {
		char *end;

		errno = 0;
		step = strtoul(argv[arg], &end, 10);
		if (errno || *end || !step || argv[arg][0] < '0' || argv[arg][0] > '9')
			goto usage;
	} else if (argc != arg) {
		goto usage;
	}

	while ((bytes = fread(frame, 1, frame_bytes, stdin)) == frame_bytes) {
		if (skip) {
			skip--;
			continue;
		}
		for (size_t i = 0; i < frame_bytes; i += 2) {
			unsigned int sample = frame[i] | ((unsigned int)frame[i + 1] << 8);
			unsigned int expanded;

			if (sample > 1023) {
				fputs("Sample exceeds the 10-bit Bayer range\n", stderr);
				return EXIT_FAILURE;
			}
			/* BA10 stores samples in the low bits. Scale to the full 16-bit range. */
			expanded = (sample << 6) | (sample >> 4);
			if (apply_gains) {
				size_t pixel = i / 2;
				size_t channel = (pixel / width % 2) * 2 + pixel % 2;
				double corrected = expanded * gains[channel];

				expanded = corrected >= 65535.0 ? 65535 : (unsigned int)(corrected + 0.5);
			}
			frame[i] = expanded & 0xff;
			frame[i + 1] = expanded >> 8;
		}
		if (fwrite(frame, 1, frame_bytes, stdout) != frame_bytes) {
			perror("Writing Bayer frame");
			return EXIT_FAILURE;
		}
		skip = step - 1;
	}
	if (ferror(stdin)) {
		perror("Reading Bayer frame");
		return EXIT_FAILURE;
	}
	if (bytes) {
		fputs("Incomplete BA10 frame\n", stderr);
		return EXIT_FAILURE;
	}
	if (fflush(stdout) == EOF) {
		perror("Flushing Bayer output");
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;

usage:
	fprintf(stderr, "Usage: %s [--size 640x480|1280x720|1280x960] [--gains RED GREEN BLUE] [FRAME_STEP]\n",
		argv[0]);
	return EXIT_FAILURE;
}
