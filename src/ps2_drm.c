/*
 * PlayStation 2 Graphics Synthesizer DRM helpers
 */

#include "ps2.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <drm/drm_fourcc.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

int ps2_drm_open(const char *device)
{
	int fd = open(device, O_RDWR | O_CLOEXEC);

	return fd;
}

int ps2_drm_get_param(int fd, uint32_t param, uint32_t *value)
{
	struct drm_gs_get_param args = { .param = param, .value = 0 };
	int err;

	err = ioctl(fd, DRM_IOCTL_GS_GET_PARAM, &args);
	if (err)
		return -errno;

	*value = args.value;
	return 0;
}

int ps2_drm_bind(int fd, struct ps2_pixmap *pix, uint32_t flags)
{
	struct drm_gs_bind args;
	int err;

	memset(&args, 0, sizeof(args));
	args.handle = pix->handle;
	args.flags = flags;
	args.psm = pix->psm;
	args.width = pix->width;
	args.height = pix->height;
	args.pitch = pix->pitch;

	err = ioctl(fd, DRM_IOCTL_GS_BIND, &args);
	if (err)
		return -errno;

	pix->vram_offset = args.vram_offset;
	pix->vram_size = args.vram_size;
	pix->fbw = (pix->pitch + 255) / 256;
	pix->bound = TRUE;

	return 0;
}

int ps2_drm_submit(int fd, struct drm_gs_submit *submit)
{
	int err = ioctl(fd, DRM_IOCTL_GS_SUBMIT, submit);

	return err ? -errno : 0;
}

int ps2_drm_fb_create(int fd, uint32_t handle, uint32_t width,
		      uint32_t height, uint32_t pitch, uint32_t *fb_id)
{
	uint32_t handles[4] = { handle, 0, 0, 0 };
	uint32_t pitches[4] = { pitch, 0, 0, 0 };
	uint32_t offsets[4] = { 0, 0, 0, 0 };

	return drmModeAddFB2(fd, width, height, DRM_FORMAT_RGBA8888,
			     handles, pitches, offsets, fb_id, 0);
}
