// SPDX-License-Identifier: GPL-2.0-only
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define FRAME_BYTES (640 * 480 * 2)

int main(int argc, char **argv)
{
	static uint8_t frame[FRAME_BYTES];
	unsigned long step = 1, skip = 0;
	size_t bytes;

	if (argc == 2) {
		char *end;

		errno = 0;
		step = strtoul(argv[1], &end, 10);
		if (errno || *end || !step || argv[1][0] < '0' || argv[1][0] > '9')
			goto usage;
	} else if (argc != 1) {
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
	fprintf(stderr, "Usage: %s [FRAME_STEP] < ba10.raw > grbg16le.raw\n", argv[0]);
	return EXIT_FAILURE;
}
