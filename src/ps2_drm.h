/*
 * PlayStation 2 Graphics Synthesizer DRM interface
 *
 * This is a user-space copy of the kernel UAPI in
 * include/uapi/drm/gs_drm.h, plus the small ioctl helpers the driver uses.
 */

#ifndef PS2_DRM_H
#define PS2_DRM_H

#include <stdint.h>
#include <drm/drm.h>

#define DRM_GS_GET_PARAM	0x00
#define DRM_GS_WAIT_BO		0x01
#define DRM_GS_SUBMIT	0x02
#define DRM_GS_BIND		0x03

enum drm_gs_param {
	DRM_GS_PARAM_VRAM_SIZE		= 0,
	DRM_GS_PARAM_VRAM_FREE		= 1,
	DRM_GS_PARAM_NUM_PORTS		= 2,
	DRM_GS_PARAM_SCANOUT_WIDTH	= 3,
	DRM_GS_PARAM_SCANOUT_HEIGHT	= 4,
	DRM_GS_PARAM_SCANOUT_FOURCC	= 5,
};

enum drm_gs_opcode {
	DRM_GS_OP_UPLOAD	= 0,
	DRM_GS_OP_DOWNLOAD	= 1,
	DRM_GS_OP_COPY		= 2,
	DRM_GS_OP_SOLID		= 3,
	DRM_GS_OP_SPRITE	= 4,
	DRM_GS_OP_DRAW		= 5,
};

enum drm_gs_copy_dir {
	DRM_GS_COPY_UL_LR	= 0,
	DRM_GS_COPY_LL_UR	= 1,
	DRM_GS_COPY_UR_LL	= 2,
	DRM_GS_COPY_LR_UL	= 3,
};

struct drm_gs_get_param {
	uint32_t param;
	uint32_t value;
};

struct drm_gs_bind {
	uint32_t handle;
	uint32_t flags;
	uint32_t psm;
	uint32_t width;
	uint32_t height;
	uint32_t pitch;
	uint32_t vram_offset;
	uint32_t vram_size;
};

#define DRM_GS_BIND_SCANOUT	(1 << 0)

struct drm_gs_submit {
	uint32_t op;
	uint32_t flags;
	uint32_t bo_handle;
	uint32_t src_handle;
	int32_t x;
	int32_t y;
	int32_t src_x;
	int32_t src_y;
	uint32_t width;
	uint32_t height;
	uint32_t color;
	uint32_t dir;
};

#define DRM_GS_PSM_CT32		0x00
#define DRM_GS_PSM_CT16		0x02

#define DRM_IOCTL_GS_GET_PARAM	DRM_IOWR(DRM_COMMAND_BASE + DRM_GS_GET_PARAM, \
					 struct drm_gs_get_param)
#define DRM_IOCTL_GS_SUBMIT	DRM_IOWR(DRM_COMMAND_BASE + DRM_GS_SUBMIT, \
					 struct drm_gs_submit)
#define DRM_IOCTL_GS_BIND	DRM_IOWR(DRM_COMMAND_BASE + DRM_GS_BIND, \
					 struct drm_gs_bind)

struct ps2_pixmap;

int ps2_drm_open(const char *device);
int ps2_drm_get_param(int fd, uint32_t param, uint32_t *value);
int ps2_drm_bind(int fd, struct ps2_pixmap *pix, uint32_t flags);
int ps2_drm_submit(int fd, struct drm_gs_submit *submit);
int ps2_drm_fb_create(int fd, uint32_t handle, uint32_t width,
		      uint32_t height, uint32_t pitch, uint32_t *fb_id);

#endif /* PS2_DRM_H */
