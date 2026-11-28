/*
 * xf86-video-ps2 - PlayStation 2 Graphics Synthesizer X driver
 */

#ifndef PS2_H
#define PS2_H

#include <xorg-server.h>

#include "xf86.h"
#include "xf86_OSproc.h"
#include "exa.h"
#include "scrnintstr.h"
#include "xf86Opt.h"

#include <xf86drmMode.h>

#include "ps2_drm.h"

typedef struct ps2_driver ps2_driver;
typedef struct ps2_pixmap ps2_pixmap;

/**
 * struct ps2_pixmap - driver private for one pixmap
 * @fd: DRM file descriptor
 * @handle: dumb GEM buffer handle
 * @fb_id: framebuffer object, for the scanout pixmap only
 * @pitch: row stride in bytes of the GEM buffer
 * @width, @height: visible dimensions
 * @psm: GS pixel storage mode
 * @fbw: GS frame buffer width in 64-pixel units
 * @vram_offset, @vram_size: GS local-memory allocation
 * @ptr: CPU mapping of the GEM buffer, the shadow copy
 * @host_only: pixmap lives only in system memory
 * @bound: pixmap has GS local memory
 * @is_screen: pixmap is the screen pixmap
 * @cpu_dirty: the shadow is newer than GS local memory
 * @vram_dirty: GS local memory is newer than the shadow
 */
struct ps2_pixmap {
	int fd;
	uint32_t handle;
	uint32_t fb_id;
	uint32_t pitch;
	uint32_t width, height;
	uint32_t psm;
	uint32_t fbw;
	uint32_t vram_offset, vram_size;
	uint8_t *ptr;
	Bool host_only;
	Bool bound;
	Bool is_screen;
	Bool cpu_dirty;
	Bool vram_dirty;
};

struct ps2_driver {
	ScrnInfoPtr pScrn;
	ScreenPtr pScreen;

	int fd;
	char device[128];

	uint32_t crtc_id;
	uint32_t connector_id;
	drmModeModeInfo mode;
	DisplayModeRec display_mode;
	OptionInfoPtr options;
	drmModeCrtcPtr saved_crtc;

	uint32_t fb_id;
	ps2_pixmap *screen;
	ps2_pixmap *black;	/* unused, reserved */

	CloseScreenProcPtr CloseScreen;
	ScreenBlockHandlerProcPtr BlockHandler;
	Bool vt_active;

	/* State between Prepare and Done for the solid and copy hooks. */
	ps2_pixmap *solid_dst;
	uint32_t solid_color;
	ps2_pixmap *copy_src;
	ps2_pixmap *copy_dst;
	int copy_dx, copy_dy;
};

#define PS2PTR(p) ((ps2_driver *) xf86ScreenToScrn(p)->driverPrivate)

ps2_pixmap *ps2_pixmap_of(PixmapPtr pPixmap);
int ps2_dumb_create(ps2_driver *ps2, uint32_t width, uint32_t height,
		    ps2_pixmap *pix);
void ps2_sync_to_cpu(ps2_driver *ps2, ps2_pixmap *pix);
void ps2_sync_to_gpu(ps2_driver *ps2, ps2_pixmap *pix);
void ps2_flush_screen(ps2_driver *ps2);

Bool ps2_exa_init(ScreenPtr pScreen);

#endif /* PS2_H */
