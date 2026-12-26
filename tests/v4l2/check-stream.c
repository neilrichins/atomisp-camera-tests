// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <linux/videodev2.h>

#define BUFFER_COUNT 4
#define MAX_TEST_SECONDS 60
#define US_PER_SECOND 1000000ULL

struct mapping {
	void *data;
	size_t length;
};

static int camera_ioctl(int fd, unsigned long op, void *arg, const char *name)
{
	int ret;

	do {
		ret = ioctl(fd, op, arg);
	} while (ret < 0 && errno == EINTR);
	if (ret < 0)
		perror(name);
	return ret;
}

#define CAMERA_IOCTL(fd, op, arg) camera_ioctl(fd, op, arg, #op)

static int queue_buffers(int fd, struct mapping maps[BUFFER_COUNT])
{
	struct v4l2_requestbuffers request = {
		.count = BUFFER_COUNT,
		.type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
		.memory = V4L2_MEMORY_MMAP,
	};

	if (CAMERA_IOCTL(fd, VIDIOC_REQBUFS, &request) < 0 || !request.count)
		return -1;
	for (unsigned int i = 0; i < request.count && i < BUFFER_COUNT; i++) {
		struct v4l2_buffer buffer = {
			.type = request.type,
			.memory = request.memory,
			.index = i,
		};

		if (CAMERA_IOCTL(fd, VIDIOC_QUERYBUF, &buffer) < 0)
			return -1;
		void *data = mmap(NULL, buffer.length, PROT_READ | PROT_WRITE,
				  MAP_SHARED, fd, buffer.m.offset);
		if (data == MAP_FAILED) {
			perror("mmap");
			return -1;
		}
		maps[i] = (struct mapping){ data, buffer.length };
		if (CAMERA_IOCTL(fd, VIDIOC_QBUF, &buffer) < 0)
			return -1;
	}
	return 0;
}

static int read_stream(int fd, const struct mapping maps[BUFFER_COUNT], unsigned long seconds,
		       unsigned char *previous, size_t frame_bytes)
{
	struct pollfd poller = { .fd = fd, .events = POLLIN };
	uint64_t first = 0, last = 0, longest_gap = 0;
	unsigned int frames = 0, changed = 0, sequence = 0, gaps = 0;

	do {
		struct v4l2_buffer frame = {
			.type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
			.memory = V4L2_MEMORY_MMAP,
		};
		int ready = poll(&poller, 1, 2000);

		if (ready < 0 && errno == EINTR)
			continue;
		if (ready <= 0 || !(poller.revents & POLLIN) ||
		    (poller.revents & (POLLERR | POLLHUP | POLLNVAL))) {
			fprintf(stderr, "Capture timed out or the video queue failed\n");
			return -1;
		}
		if (CAMERA_IOCTL(fd, VIDIOC_DQBUF, &frame) < 0)
			return -1;
		if (frame.index >= BUFFER_COUNT || frame.bytesused != frame_bytes ||
		    maps[frame.index].length < frame_bytes || (frame.flags & V4L2_BUF_FLAG_ERROR) ||
		    (frame.flags & V4L2_BUF_FLAG_TIMESTAMP_MASK) != V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC) {
			fprintf(stderr, "Invalid frame or timestamp flags\n");
			return -1;
		}

		uint64_t timestamp = (uint64_t)frame.timestamp.tv_sec * US_PER_SECOND +
				     (uint64_t)frame.timestamp.tv_usec;
		if (!frames) {
			first = timestamp;
		} else {
			if (timestamp <= last || frame.sequence <= sequence) {
				fprintf(stderr, "Capture timestamps or sequence went backward\n");
				return -1;
			}
			if (timestamp - last > longest_gap)
				longest_gap = timestamp - last;
			gaps += frame.sequence - sequence - 1;
			changed += memcmp(previous, maps[frame.index].data, frame_bytes) != 0;
		}
		memcpy(previous, maps[frame.index].data, frame_bytes);
		sequence = frame.sequence;
		last = timestamp;
		frames++;
		if (CAMERA_IOCTL(fd, VIDIOC_QBUF, &frame) < 0)
			return -1;
	} while (last - first < seconds * US_PER_SECOND);

	printf("%u frames over %.3f s, %u changed frames, %u skipped sequence numbers, longest gap %.1f ms\n",
	       frames, (last - first) / 1000000.0, changed, gaps, longest_gap / 1000.0);
	if (!changed || longest_gap >= US_PER_SECOND) {
		fprintf(stderr, "Expected changing frames with less than one second between frames\n");
		return -1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct mapping maps[BUFFER_COUNT] = {0};
	struct v4l2_format format = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
	enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	char *end;
	unsigned long seconds;
	int fd, result = EXIT_FAILURE;
	unsigned char *previous = NULL;
	size_t frame_bytes;

	if (argc != 3)
		goto usage;
	seconds = strtoul(argv[2], &end, 10);
	if (*end || seconds < 1 || seconds > MAX_TEST_SECONDS)
		goto usage;
	fd = open(argv[1], O_RDWR | O_NONBLOCK);
	if (fd < 0) {
		perror(argv[1]);
		return EXIT_FAILURE;
	}
	if (CAMERA_IOCTL(fd, VIDIOC_G_FMT, &format) < 0)
		goto out;
	const struct v4l2_pix_format *pix = &format.fmt.pix;

	frame_bytes = (size_t)pix->width * pix->height * 2;
	if (!((pix->width == 640 && pix->height == 480) ||
	      (pix->width == 1280 && (pix->height == 720 || pix->height == 960))) ||
	    pix->pixelformat != V4L2_PIX_FMT_SGRBG10 ||
	    pix->bytesperline != pix->width * 2 || pix->sizeimage != frame_bytes) {
		fprintf(stderr, "Expected 16-bit BA10 buffers at 640x480, 1280x720 or 1280x960\n");
		goto out;
	}
	previous = malloc(frame_bytes);
	if (!previous) {
		perror("malloc");
		goto out;
	}
	if (queue_buffers(fd, maps) || CAMERA_IOCTL(fd, VIDIOC_STREAMON, &type) < 0)
		goto out;
	if (!read_stream(fd, maps, seconds, previous, frame_bytes))
		result = EXIT_SUCCESS;
	if (CAMERA_IOCTL(fd, VIDIOC_STREAMOFF, &type) < 0)
		result = EXIT_FAILURE;
	else
		puts("STREAMOFF succeeded");
out:
	for (unsigned int i = 0; i < BUFFER_COUNT; i++)
		if (maps[i].length)
			munmap(maps[i].data, maps[i].length);
	close(fd);
	free(previous);
	return result;
usage:
	fprintf(stderr, "Usage: %s DEVICE SECONDS (1-%d)\n", argv[0], MAX_TEST_SECONDS);
	return EXIT_FAILURE;
}
