// SPDX-License-Identifier: GPL-2.0-only
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAME_WIDTH 640
#define FRAME_BYTES (FRAME_WIDTH * 480 * 2)

int main(int argc, char **argv)
{
	static uint8_t frame[FRAME_BYTES];
	unsigned long step = 1, skip = 0;
	double gains[4] = { 1, 1, 1, 1 };
	bool apply_gains = argc > 1 && strcmp(argv[1], "--gains") == 0;
	int arg = 1;
	size_t bytes;

	if (apply_gains) {
		double rgb[3];

		if (argc < 5)
			goto usage;
		for (int channel = 0; channel < 3; channel++) {
			char *end;

			errno = 0;
			rgb[channel] = strtod(argv[2 + channel], &end);
			if (errno || end == argv[2 + channel] || *end ||
			    !isfinite(rgb[channel]) || rgb[channel] <= 0)
				goto usage;
		}
		/* The native mosaic starts with green/red, then blue/green. */
		gains[0] = gains[3] = rgb[1];
		gains[1] = rgb[0];
		gains[2] = rgb[2];
		arg = 5;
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

	while ((bytes = fread(frame, 1, sizeof(frame), stdin)) == sizeof(frame)) {
		if (skip) {
			skip--;
			continue;
		}
		for (size_t i = 0; i < sizeof(frame); i += 2) {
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
				size_t channel = (pixel / FRAME_WIDTH % 2) * 2 + pixel % 2;
				double corrected = expanded * gains[channel];

				expanded = corrected >= 65535.0 ? 65535 : (unsigned int)(corrected + 0.5);
			}
			frame[i] = expanded & 0xff;
			frame[i + 1] = expanded >> 8;
		}
		if (fwrite(frame, 1, sizeof(frame), stdout) != sizeof(frame)) {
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
	fprintf(stderr, "Usage: %s [--gains RED GREEN BLUE] [FRAME_STEP] < ba10.raw > grbg16le.raw\n",
		argv[0]);
	return EXIT_FAILURE;
}
