// SPDX-License-Identifier: GPL-2.0-only
#include <linux/capability.h>
#include <linux/dmi.h>
#include <linux/module.h>
#include <linux/workqueue.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fh.h>
#include <media/v4l2-ioctl.h>
#include <media/videobuf2-v4l2.h>
#include <media/videobuf2-vmalloc.h>

#include "byt_pm_backend.h"
#include "mt9m114_managed.h"

struct atomisp_vga_buffer {
	struct vb2_v4l2_buffer video;
	struct list_head pending;
};

struct atomisp_vga_video {
	struct v4l2_device v4l2;
	struct video_device device;
	struct vb2_queue queue;
	struct mutex mutex;
	spinlock_t buffers_lock;
	struct list_head pending;
	struct work_struct capture_work;
	bool hd;
	bool stopping;
};

static struct atomisp_vga_video vga;
static bool continuous;
module_param(continuous, bool, 0444);
MODULE_PARM_DESC(continuous, "Enable supervised streaming");
static unsigned int stream_seconds = ATOMISP_VGA_DEFAULT_STREAM_SECONDS;
module_param(stream_seconds, uint, 0444);
MODULE_PARM_DESC(stream_seconds, "Continuous stream limit in seconds (default 20, maximum 90)");

static int vga_open(struct file *file)
{
	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	return v4l2_fh_open(file);
}

static const struct v4l2_file_operations vga_fops = {
	.owner = THIS_MODULE,
	.open = vga_open,
	.release = vb2_fop_release,
	.poll = vb2_fop_poll,
	.mmap = vb2_fop_mmap,
	.unlocked_ioctl = video_ioctl2,
};

static int vga_querycap(struct file *file, void *priv, struct v4l2_capability *cap)
{
	strscpy(cap->driver, "atomisp-vga", sizeof(cap->driver));
	strscpy(cap->card, "AtomISP VGA diagnostic", sizeof(cap->card));
	strscpy(cap->bus_info, "platform:atomisp-vga", sizeof(cap->bus_info));
	return 0;
}

static int vga_enum_fmt(struct file *file, void *priv, struct v4l2_fmtdesc *format)
{
	if (format->index)
		return -EINVAL;
	format->pixelformat = V4L2_PIX_FMT_SGRBG10;
	return 0;
}

static int vga_format(struct v4l2_format *format, bool hd)
{
	format->fmt.pix = (struct v4l2_pix_format) {
		.width = hd ? ATOMISP_HD_WIDTH : ATOMISP_VGA_WIDTH,
		.height = hd ? ATOMISP_HD_HEIGHT : ATOMISP_VGA_HEIGHT,
		.pixelformat = V4L2_PIX_FMT_SGRBG10,
		.field = V4L2_FIELD_NONE,
		.bytesperline = hd ? ATOMISP_HD_STRIDE : ATOMISP_VGA_STRIDE,
		.sizeimage = hd ? ATOMISP_HD_BYTES : ATOMISP_VGA_BYTES,
		.colorspace = V4L2_COLORSPACE_RAW,
		.quantization = V4L2_QUANTIZATION_FULL_RANGE,
		.xfer_func = V4L2_XFER_FUNC_NONE,
	};
	return 0;
}

static int vga_get_fmt(struct file *file, void *priv, struct v4l2_format *format)
{
	return vga_format(format, vga.hd);
}

static int vga_try_fmt(struct file *file, void *priv, struct v4l2_format *format)
{
	bool hd = !continuous && format->fmt.pix.width == ATOMISP_HD_WIDTH &&
		  format->fmt.pix.height == ATOMISP_HD_HEIGHT;

	return vga_format(format, hd);
}

static int vga_set_fmt(struct file *file, void *priv, struct v4l2_format *format)
{
	if (vb2_is_busy(&vga.queue))
		return -EBUSY;
	vga_try_fmt(file, priv, format);
	vga.hd = format->fmt.pix.width == ATOMISP_HD_WIDTH;
	return 0;
}

static int vga_enum_framesizes(struct file *file, void *priv, struct v4l2_frmsizeenum *size)
{
	if (size->index > 1 || (size->index && continuous) ||
	    size->pixel_format != V4L2_PIX_FMT_SGRBG10)
		return -EINVAL;
	size->type = V4L2_FRMSIZE_TYPE_DISCRETE;
	size->discrete.width = size->index ? ATOMISP_HD_WIDTH : ATOMISP_VGA_WIDTH;
	size->discrete.height = size->index ? ATOMISP_HD_HEIGHT : ATOMISP_VGA_HEIGHT;
	return 0;
}

static const struct v4l2_ioctl_ops vga_ioctl_ops = {
	.vidioc_querycap = vga_querycap,
	.vidioc_enum_fmt_vid_cap = vga_enum_fmt,
	.vidioc_g_fmt_vid_cap = vga_get_fmt,
	.vidioc_try_fmt_vid_cap = vga_try_fmt,
	.vidioc_s_fmt_vid_cap = vga_set_fmt,
	.vidioc_enum_framesizes = vga_enum_framesizes,
	.vidioc_reqbufs = vb2_ioctl_reqbufs,
	.vidioc_querybuf = vb2_ioctl_querybuf,
	.vidioc_qbuf = vb2_ioctl_qbuf,
	.vidioc_dqbuf = vb2_ioctl_dqbuf,
	.vidioc_streamon = vb2_ioctl_streamon,
	.vidioc_streamoff = vb2_ioctl_streamoff,
};

static int vga_queue_setup(struct vb2_queue *queue, unsigned int *buffers,
			   unsigned int *planes, unsigned int sizes[], struct device *alloc_devs[])
{
	struct atomisp_vga_video *video = vb2_get_drv_priv(queue);
	unsigned int bytes = video->hd ? ATOMISP_HD_BYTES : ATOMISP_VGA_BYTES;

	if (*planes)
		return *planes == 1 && sizes[0] >= bytes ? 0 : -EINVAL;
	*planes = 1;
	sizes[0] = bytes;
	return 0;
}

static int vga_buffer_prepare(struct vb2_buffer *buffer)
{
	struct atomisp_vga_video *video = vb2_get_drv_priv(buffer->vb2_queue);
	unsigned int bytes = video->hd ? ATOMISP_HD_BYTES : ATOMISP_VGA_BYTES;

	if (vb2_plane_size(buffer, 0) < bytes)
		return -EINVAL;
	vb2_set_plane_payload(buffer, 0, 0);
	return 0;
}

static void vga_buffer_queue(struct vb2_buffer *buffer)
{
	struct atomisp_vga_video *video = vb2_get_drv_priv(buffer->vb2_queue);
	struct atomisp_vga_buffer *vga_buffer = container_of(to_vb2_v4l2_buffer(buffer),
							    struct atomisp_vga_buffer, video);

	spin_lock(&video->buffers_lock);
	list_add_tail(&vga_buffer->pending, &video->pending);
	spin_unlock(&video->buffers_lock);
}

static bool vga_should_stop(void *context)
{
	struct atomisp_vga_video *video = context;

	return READ_ONCE(video->stopping);
}

static void vga_get_frame(void *context, struct atomisp_vga_destination *frame)
{
	struct atomisp_vga_video *video = context;
	struct atomisp_vga_buffer *buffer;

	spin_lock(&video->buffers_lock);
	buffer = list_first_entry_or_null(&video->pending, struct atomisp_vga_buffer, pending);
	if (buffer)
		list_del(&buffer->pending);
	spin_unlock(&video->buffers_lock);
	if (buffer) {
		frame->pixels = vb2_plane_vaddr(&buffer->video.vb2_buf, 0);
		frame->cookie = buffer;
	}
}

static void vga_frame_ready(void *context, void *cookie, unsigned int sequence, u64 timestamp)
{
	struct atomisp_vga_video *video = context;
	struct atomisp_vga_buffer *buffer = cookie;

	buffer->video.field = V4L2_FIELD_NONE;
	buffer->video.sequence = sequence;
	buffer->video.vb2_buf.timestamp = timestamp;
	vb2_set_plane_payload(&buffer->video.vb2_buf, 0,
			      video->hd ? ATOMISP_HD_BYTES : ATOMISP_VGA_BYTES);
	vb2_buffer_done(&buffer->video.vb2_buf, VB2_BUF_STATE_DONE);
}

static void vga_capture_work(struct work_struct *work)
{
	struct atomisp_vga_video *video = container_of(work, struct atomisp_vga_video, capture_work);
	struct atomisp_vga_destination frame = {};
	struct atomisp_vga_capture capture = {
		.context = video,
		.hd = video->hd,
		.start_sensor = mt9m114_managed_start,
		.stop_sensor = mt9m114_managed_stop,
	};
	int ret;

	if (continuous) {
		capture.stream_seconds = stream_seconds;
		capture.should_stop = vga_should_stop;
		capture.get_frame = vga_get_frame;
		capture.frame_ready = vga_frame_ready;
	} else {
		vga_get_frame(video, &frame);
		capture.pixels = frame.pixels;
	}
	ret = mt9m114_managed_prepare(capture.hd, &capture.exposure_lines);
	if (!ret)
		ret = atomisp_byt_pm_capture_vga(&capture);
	if (ret) {
		struct atomisp_vga_buffer *buffer = frame.cookie;

		pr_err("atomisp-vga: capture failed (%d)\n", ret);
		if (buffer)
			vb2_buffer_done(&buffer->video.vb2_buf, VB2_BUF_STATE_ERROR);
		vb2_queue_error(&video->queue);
	} else if (frame.cookie) {
		vga_frame_ready(video, frame.cookie, 0, ktime_get_ns());
	}
}

static int vga_start_streaming(struct vb2_queue *queue, unsigned int count)
{
	struct atomisp_vga_video *video = vb2_get_drv_priv(queue);

	WRITE_ONCE(video->stopping, false);
	schedule_work(&video->capture_work);
	return 0;
}

static void vga_stop_streaming(struct vb2_queue *queue)
{
	struct atomisp_vga_video *video = vb2_get_drv_priv(queue);
	struct atomisp_vga_buffer *buffer, *next;
	LIST_HEAD(pending);

	WRITE_ONCE(video->stopping, true);
	cancel_work_sync(&video->capture_work);
	spin_lock(&video->buffers_lock);
	list_splice_init(&video->pending, &pending);
	spin_unlock(&video->buffers_lock);
	list_for_each_entry_safe(buffer, next, &pending, pending) {
		list_del(&buffer->pending);
		vb2_buffer_done(&buffer->video.vb2_buf, VB2_BUF_STATE_ERROR);
	}
}

static const struct vb2_ops vga_queue_ops = {
	.queue_setup = vga_queue_setup,
	.buf_prepare = vga_buffer_prepare,
	.buf_queue = vga_buffer_queue,
	.start_streaming = vga_start_streaming,
	.stop_streaming = vga_stop_streaming,
	.wait_prepare = vb2_ops_wait_prepare,
	.wait_finish = vb2_ops_wait_finish,
};

static int __init vga_init(void)
{
	int ret;

	if (!dmi_match(DMI_BOARD_NAME, "815D"))
		return -ENODEV;
	if (!stream_seconds || stream_seconds > ATOMISP_VGA_MAX_STREAM_SECONDS) {
		pr_err("atomisp-vga: stream_seconds must be between 1 and %u\n",
		       ATOMISP_VGA_MAX_STREAM_SECONDS);
		return -EINVAL;
	}

	mutex_init(&vga.mutex);
	spin_lock_init(&vga.buffers_lock);
	INIT_LIST_HEAD(&vga.pending);
	INIT_WORK(&vga.capture_work, vga_capture_work);
	strscpy(vga.v4l2.name, "atomisp-vga", sizeof(vga.v4l2.name));
	ret = v4l2_device_register(NULL, &vga.v4l2);
	if (ret)
		return ret;

	vga.queue.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	vga.queue.io_modes = VB2_MMAP;
	vga.queue.ops = &vga_queue_ops;
	vga.queue.mem_ops = &vb2_vmalloc_memops;
	vga.queue.lock = &vga.mutex;
	vga.queue.drv_priv = &vga;
	vga.queue.buf_struct_size = sizeof(struct atomisp_vga_buffer);
	vga.queue.min_buffers_needed = 1;
	vga.queue.timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	ret = vb2_queue_init(&vga.queue);
	if (ret)
		goto unregister_v4l2;

	strscpy(vga.device.name, "AtomISP VGA diagnostic", sizeof(vga.device.name));
	vga.device.v4l2_dev = &vga.v4l2;
	vga.device.fops = &vga_fops;
	vga.device.ioctl_ops = &vga_ioctl_ops;
	vga.device.queue = &vga.queue;
	vga.device.lock = &vga.mutex;
	vga.device.release = video_device_release_empty;
	vga.device.device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
	ret = video_register_device(&vga.device, VFL_TYPE_VIDEO, -1);
	if (!ret)
		return 0;
unregister_v4l2:
	v4l2_device_unregister(&vga.v4l2);
	return ret;
}
module_init(vga_init);

static void __exit vga_exit(void)
{
	video_unregister_device(&vga.device);
	v4l2_device_unregister(&vga.v4l2);
}
module_exit(vga_exit);

MODULE_DESCRIPTION("Supervised V4L2 endpoint for Bay Trail AtomISP");
MODULE_LICENSE("GPL");
