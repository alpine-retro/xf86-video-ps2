/*
 * PlayStation 2 Graphics Synthesizer DRM interface
 *
 * This is a user-space copy of the kernel UAPI in
 * include/uapi/drm/gs_drm.h (commit 78973b0e5, the merged interface),
 * plus the small ioctl helpers the driver uses.
 */

#ifndef PS2_DRM_H
#define PS2_DRM_H

#include <stdint.h>
#include <drm/drm.h>

#define DRM_GS_GET_PARAM	0x00
#define DRM_GS_WAIT_BO		0x01
#define DRM_GS_SUBMIT		0x02
#define DRM_GS_RESOURCE_CREATE	0x03
#define DRM_GS_RESOURCE_DESTROY	0x04
#define DRM_GS_ACCEL		0x05
#define DRM_GS_WAIT_SEQ		0x06
#define DRM_GS_BO_MARK		0x07

enum drm_gs_param {
	DRM_GS_PARAM_VRAM_SIZE		= 0,
	DRM_GS_PARAM_VRAM_FREE		= 1,
	DRM_GS_PARAM_NUM_PORTS		= 2,
	DRM_GS_PARAM_SCANOUT_WIDTH	= 3,
	DRM_GS_PARAM_SCANOUT_HEIGHT	= 4,
	DRM_GS_PARAM_SCANOUT_FOURCC	= 5,
	DRM_GS_PARAM_VU1		= 6,
	DRM_GS_PARAM_SEQUENCE		= 7,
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

struct drm_gs_wait_bo {
	uint32_t handle;
	uint32_t pad;
	uint64_t timeout_ns;
};

/**
 * struct drm_gs_resource_create - bind a GEM buffer to GS local memory
 *
 * The driver allocates a page-aligned GS local-memory block wide enough
 * for @pitch and tall enough for @height.  Binding a buffer a second time
 * with the same geometry only queries the allocation.
 */
struct drm_gs_resource_create {
	uint32_t bo_handle;
	uint32_t flags;
	uint32_t width;
	uint32_t height;
	uint32_t psm;
	uint32_t tbw;
	uint32_t pitch;
	uint32_t clut_psm;
	uint32_t clut_entries;
	uint32_t vram_offset;
	uint32_t vram_size;
};

/* The buffer is GPU-resident: do not upload it on plane updates. */
#define DRM_GS_RESOURCE_SCANOUT		(1 << 0)

/**
 * struct drm_gs_submit - validated GIF display-list submission
 *
 * Used for three-dimensional rendering; the driver patches the TEX0 and
 * BITBLTBUF markers with the resource addresses and binds FRAME and ZBUF
 * from @target_handle and @zbuf_handle.
 */
struct drm_gs_submit {
	uint32_t cmd_handle;
	uint32_t cmd_offset;
	uint32_t cmd_qwords;
	uint32_t res_count;
	uint64_t res_handles;
	uint32_t flags;
	uint32_t sequence;
	uint32_t target_handle;
	uint32_t zbuf_handle;
};

#define DRM_GS_SUBMIT_SYNC		(1 << 0)

/**
 * struct drm_gs_accel - validated two-dimensional drawing operation
 *
 * A synchronous operation: when the ioctl returns, GS local memory holds
 * the result.
 */
struct drm_gs_accel {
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

struct drm_gs_wait_seq {
	uint32_t sequence;
	uint32_t pad;
	uint64_t timeout_ns;
};

struct drm_gs_bo_mark {
	uint32_t handle;
	uint32_t flags;
};

#define DRM_GS_BO_GPU_RESIDENT		(1 << 0)
#define DRM_GS_BO_CPU_DIRTY		(1 << 1)

/* GS pixel storage modes, matching enum gs_psm in uapi/asm/gs.h. */
#define DRM_GS_PSM_CT32		0x00
#define DRM_GS_PSM_CT16		0x02
#define DRM_GS_PSM_Z32		0x30
#define DRM_GS_PSM_Z24		0x31

#define DRM_IOCTL_GS_GET_PARAM	DRM_IOWR(DRM_COMMAND_BASE + DRM_GS_GET_PARAM, \
					 struct drm_gs_get_param)
#define DRM_IOCTL_GS_SUBMIT	DRM_IOWR(DRM_COMMAND_BASE + DRM_GS_SUBMIT, \
					 struct drm_gs_submit)
#define DRM_IOCTL_GS_RESOURCE_CREATE \
				DRM_IOWR(DRM_COMMAND_BASE + \
					 DRM_GS_RESOURCE_CREATE, \
					 struct drm_gs_resource_create)
#define DRM_IOCTL_GS_ACCEL	DRM_IOWR(DRM_COMMAND_BASE + DRM_GS_ACCEL, \
					 struct drm_gs_accel)
#define DRM_IOCTL_GS_WAIT_SEQ	DRM_IOWR(DRM_COMMAND_BASE + DRM_GS_WAIT_SEQ, \
					 struct drm_gs_wait_seq)

struct ps2_pixmap;

int ps2_drm_open(const char *device);
int ps2_drm_get_param(int fd, uint32_t param, uint32_t *value);
int ps2_drm_bind(int fd, struct ps2_pixmap *pix, uint32_t flags);
int ps2_drm_accel(int fd, struct drm_gs_accel *accel);
int ps2_drm_fb_create(int fd, uint32_t handle, uint32_t width,
		      uint32_t height, uint32_t pitch, uint32_t *fb_id);

#endif /* PS2_DRM_H */
