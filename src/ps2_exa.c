/*
 * PlayStation 2 Graphics Synthesizer EXA acceleration
 *
 * GS local memory is the authoritative copy of every pixmap that is bound
 * to it.  Each pixmap also has a GEM dumb buffer that the CPU can map; that
 * mapping is the shadow copy used for software fallbacks.  The two flags
 * @cpu_dirty and @vram_dirty record which copy is newer, and the hooks
 * synchronise the copies before an operation needs one of them.
 */

#include "ps2.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <xf86drm.h>

ps2_pixmap *ps2_pixmap_of(PixmapPtr pPixmap)
{
	return exaGetPixmapDriverPrivate(pPixmap);
}

/* Make the shadow copy match GS local memory. */
void ps2_sync_to_cpu(ps2_driver *ps2, ps2_pixmap *pix)
{
	struct drm_gs_submit submit;

	if (!pix || !pix->bound || !pix->vram_dirty)
		return;

	memset(&submit, 0, sizeof(submit));
	submit.op = DRM_GS_OP_DOWNLOAD;
	submit.bo_handle = pix->handle;
	submit.src_x = 0;
	submit.src_y = 0;
	submit.width = pix->width;
	submit.height = pix->height;

	if (ps2_drm_submit(ps2->fd, &submit) == 0)
		pix->vram_dirty = FALSE;
}

/* Make GS local memory match the shadow copy. */
void ps2_sync_to_gpu(ps2_driver *ps2, ps2_pixmap *pix)
{
	struct drm_gs_submit submit;

	if (!pix || !pix->bound || !pix->cpu_dirty)
		return;

	memset(&submit, 0, sizeof(submit));
	submit.op = DRM_GS_OP_UPLOAD;
	submit.bo_handle = pix->handle;
	submit.width = pix->width;
	submit.height = pix->height;

	if (ps2_drm_submit(ps2->fd, &submit) == 0) {
		pix->cpu_dirty = FALSE;
		pix->vram_dirty = TRUE;
	}
}

/* Push pending CPU drawing of the screen pixmap to the display. */
void ps2_flush_screen(ps2_driver *ps2)
{
	if (ps2->screen)
		ps2_sync_to_gpu(ps2, ps2->screen);
}

static void ps2_fill_rect(ps2_pixmap *pix, int x1, int y1, int x2, int y2,
			  uint32_t color)
{
	int y;

	for (y = y1; y < y2; y++) {
		uint32_t *p = (uint32_t *) (pix->ptr + y * pix->pitch) + x1;
		int n = x2 - x1;

		while (n--)
			*p++ = color;
	}
}

static void ps2_copy_rect(ps2_pixmap *dst, int dx, int dy,
			  ps2_pixmap *src, int sx, int sy,
			  int width, int height)
{
	const Bool forward = dst->ptr < src->ptr;
	int i, j;

	for (i = 0; i < height; i++) {
		const int row = forward ? i : height - 1 - i;
		uint32_t *d = (uint32_t *) (dst->ptr +
				(dy + row) * dst->pitch) + dx;
		uint32_t *s = (uint32_t *) (src->ptr +
				(sy + row) * src->pitch) + sx;

		if (forward)
			for (j = 0; j < width; j++)
				d[j] = s[j];
		else
			for (j = width - 1; j >= 0; j--)
				d[j] = s[j];
	}
}

/* Copy a rectangle in the shadow copies, after making them current. */
static void ps2_copy_software(ps2_driver *ps2, ps2_pixmap *dst,
			      int dstX, int dstY, ps2_pixmap *src,
			      int srcX, int srcY, int width, int height)
{
	ps2_sync_to_cpu(ps2, src);
	ps2_sync_to_cpu(ps2, dst);

	ps2_copy_rect(dst, dstX, dstY, src, srcX, srcY, width, height);

	dst->cpu_dirty = TRUE;
	dst->vram_dirty = FALSE;
}

static Bool ps2_prepare_access(PixmapPtr pPixmap, int index)
{
	ps2_driver *ps2 = PS2PTR(pPixmap->drawable.pScreen);
	ps2_pixmap *pix = ps2_pixmap_of(pPixmap);

	if (!pix)
		return FALSE;

	if (pix->host_only)
		return TRUE;

	ps2_sync_to_cpu(ps2, pix);

	if (index == EXA_PREPARE_DEST && pix->bound)
		pix->cpu_dirty = TRUE;

	pPixmap->devPrivate.ptr = pix->ptr;

	return TRUE;
}

static void ps2_finish_access(PixmapPtr pPixmap, int index)
{
}

static Bool ps2_pixmap_is_offscreen(PixmapPtr pPixmap)
{
	ps2_pixmap *pix = ps2_pixmap_of(pPixmap);

	return pix && !pix->host_only;
}

static Bool ps2_prepare_solid(PixmapPtr pPixmap, int alu, Pixel planemask,
			      Pixel fg)
{
	ps2_driver *ps2 = PS2PTR(pPixmap->drawable.pScreen);
	ps2_pixmap *pix = ps2_pixmap_of(pPixmap);

	if (alu != GXcopy)
		return FALSE;
	if ((planemask & 0x00ffffff) != 0x00ffffff)
		return FALSE;
	if (!pix || pix->host_only || !pix->bound ||
	    pix->psm != DRM_GS_PSM_CT32)
		return FALSE;

	ps2_sync_to_gpu(ps2, pix);

	ps2->solid_dst = pix;
	ps2->solid_color = fg;

	return TRUE;
}

static void ps2_solid(PixmapPtr pPixmap, int x1, int y1, int x2, int y2)
{
	ps2_driver *ps2 = PS2PTR(pPixmap->drawable.pScreen);
	ps2_pixmap *pix = ps2->solid_dst;
	struct drm_gs_submit submit;
	int err;

	if (!pix)
		return;

	if (x1 < 0)
		x1 = 0;
	if (y1 < 0)
		y1 = 0;
	if (x2 > (int) pix->width)
		x2 = pix->width;
	if (y2 > (int) pix->height)
		y2 = pix->height;
	if (x1 >= x2 || y1 >= y2)
		return;

	memset(&submit, 0, sizeof(submit));
	submit.op = DRM_GS_OP_SOLID;
	submit.bo_handle = pix->handle;
	submit.x = x1;
	submit.y = y1;
	submit.width = x2 - x1;
	submit.height = y2 - y1;
	submit.color = ps2->solid_color;

	err = ps2_drm_submit(ps2->fd, &submit);
	if (err) {
		ps2_fill_rect(pix, x1, y1, x2, y2, ps2->solid_color);
		pix->cpu_dirty = TRUE;
		pix->vram_dirty = FALSE;
	} else {
		pix->cpu_dirty = FALSE;
		pix->vram_dirty = TRUE;
	}
}

static Bool ps2_prepare_copy(PixmapPtr pSrc, PixmapPtr pDst, int xdir,
			     int ydir, int alu, Pixel planemask)
{
	ps2_driver *ps2 = PS2PTR(pDst->drawable.pScreen);
	ps2_pixmap *src = ps2_pixmap_of(pSrc);
	ps2_pixmap *dst = ps2_pixmap_of(pDst);

	if (alu != GXcopy)
		return FALSE;
	if ((planemask & 0x00ffffff) != 0x00ffffff)
		return FALSE;
	if (!src || !dst || src->host_only || dst->host_only)
		return FALSE;
	if (!src->bound || !dst->bound)
		return FALSE;
	if (src->psm != dst->psm || src->psm != DRM_GS_PSM_CT32)
		return FALSE;

	ps2_sync_to_gpu(ps2, src);
	ps2_sync_to_gpu(ps2, dst);

	ps2->copy_src = src;
	ps2->copy_dst = dst;

	return TRUE;
}

static void ps2_copy(PixmapPtr pDst, int srcX, int srcY, int dstX, int dstY,
		     int width, int height)
{
	ps2_driver *ps2 = PS2PTR(pDst->drawable.pScreen);
	ps2_pixmap *dst = ps2->copy_dst;
	ps2_pixmap *src = ps2->copy_src;
	struct drm_gs_submit submit;
	int err;

	if (!src || !dst)
		return;

	if (srcX < 0 || srcY < 0 || dstX < 0 || dstY < 0)
		return;
	if (srcX + width > (int) src->width ||
	    srcY + height > (int) src->height)
		return;
	if (dstX + width > (int) dst->width ||
	    dstY + height > (int) dst->height)
		return;
	if (width <= 0 || height <= 0)
		return;

	/* The GS cannot copy an odd number of CT32 pixels. */
	if (width & 1) {
		ps2_copy_software(ps2, dst, dstX, dstY, src, srcX, srcY,
				  width, height);
		return;
	}

	memset(&submit, 0, sizeof(submit));
	submit.op = DRM_GS_OP_COPY;
	submit.bo_handle = dst->handle;
	submit.src_handle = src->handle;
	submit.x = dstX;
	submit.y = dstY;
	submit.src_x = srcX;
	submit.src_y = srcY;
	submit.width = width;
	submit.height = height;

	err = ps2_drm_submit(ps2->fd, &submit);
	if (err) {
		ps2_copy_software(ps2, dst, dstX, dstY, src, srcX, srcY,
				  width, height);
	} else {
		dst->cpu_dirty = FALSE;
		dst->vram_dirty = TRUE;
	}
}

static void ps2_done_solid(PixmapPtr pPixmap)
{
	PS2PTR(pPixmap->drawable.pScreen)->solid_dst = NULL;
}

static void ps2_done_copy(PixmapPtr pDst)
{
	ps2_driver *ps2 = PS2PTR(pDst->drawable.pScreen);

	ps2->copy_src = NULL;
	ps2->copy_dst = NULL;
}

static Bool ps2_upload_to_screen(PixmapPtr pDst, int x, int y, int width,
				 int height, char *src, int src_pitch)
{
	ps2_driver *ps2 = PS2PTR(pDst->drawable.pScreen);
	ps2_pixmap *pix = ps2_pixmap_of(pDst);
	struct drm_gs_submit submit;
	int i;

	if (!pix || !pix->bound || width <= 0 || height <= 0)
		return FALSE;
	if (x < 0 || y < 0 || x + width > (int) pix->width ||
	    y + height > (int) pix->height)
		return FALSE;

	if (pix->cpu_dirty)
		ps2_sync_to_gpu(ps2, pix);

	for (i = 0; i < height; i++)
		memcpy(pix->ptr + (y + i) * pix->pitch + x * 4,
		       src + i * src_pitch, width * 4);

	memset(&submit, 0, sizeof(submit));
	submit.op = DRM_GS_OP_UPLOAD;
	submit.bo_handle = pix->handle;
	submit.x = x;
	submit.y = y;
	submit.src_x = x;
	submit.src_y = y;
	submit.width = width;
	submit.height = height;

	if (ps2_drm_submit(ps2->fd, &submit)) {
		pix->cpu_dirty = TRUE;
		return FALSE;
	}

	return TRUE;
}

static Bool ps2_download_from_screen(PixmapPtr pSrc, int x, int y, int width,
				     int height, char *dst, int dst_pitch)
{
	ps2_driver *ps2 = PS2PTR(pSrc->drawable.pScreen);
	ps2_pixmap *pix = ps2_pixmap_of(pSrc);
	struct drm_gs_submit submit;
	int i;

	if (!pix || !pix->bound || width <= 0 || height <= 0)
		return FALSE;
	if (x < 0 || y < 0 || x + width > (int) pix->width ||
	    y + height > (int) pix->height)
		return FALSE;

	if (pix->cpu_dirty)
		ps2_sync_to_gpu(ps2, pix);

	memset(&submit, 0, sizeof(submit));
	submit.op = DRM_GS_OP_DOWNLOAD;
	submit.bo_handle = pix->handle;
	submit.x = x;
	submit.y = y;
	submit.src_x = x;
	submit.src_y = y;
	submit.width = width;
	submit.height = height;

	if (ps2_drm_submit(ps2->fd, &submit))
		return FALSE;

	for (i = 0; i < height; i++)
		memcpy(dst + i * dst_pitch,
		       pix->ptr + (y + i) * pix->pitch + x * 4, width * 4);

	return TRUE;
}

static void ps2_wait_marker(ScreenPtr pScreen, int marker)
{
}

int ps2_dumb_create(ps2_driver *ps2, uint32_t width, uint32_t height,
			    ps2_pixmap *pix)
{
	struct drm_mode_create_dumb create;
	struct drm_mode_map_dumb map;
	size_t size;

	memset(&create, 0, sizeof(create));
	create.width = width;
	create.height = height;
	create.bpp = 32;

	if (ioctl(ps2->fd, DRM_IOCTL_MODE_CREATE_DUMB, &create))
		return -errno;

	memset(&map, 0, sizeof(map));
	map.handle = create.handle;

	if (ioctl(ps2->fd, DRM_IOCTL_MODE_MAP_DUMB, &map)) {
		drmCloseBufferHandle(ps2->fd, create.handle);
		return -errno;
	}

	size = (size_t) create.pitch * create.height;
	pix->ptr = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED,
			ps2->fd, map.offset);
	if (pix->ptr == MAP_FAILED) {
		pix->ptr = NULL;
		drmCloseBufferHandle(ps2->fd, create.handle);
		return -errno;
	}

	pix->fd = ps2->fd;
	pix->handle = create.handle;
	pix->pitch = create.pitch;
	memset(pix->ptr, 0, size);

	return 0;
}

static void *ps2_create_pixmap2(ScreenPtr pScreen, int width, int height,
				int depth, int usage_hint, int bpp,
				int *new_fb_pitch)
{
	ps2_driver *ps2 = PS2PTR(pScreen);
	ps2_pixmap *pix;

	if (width == 0 && height == 0) {
		*new_fb_pitch = ps2->screen->pitch;
		return ps2->screen;
	}

	pix = calloc(1, sizeof(*pix));
	if (!pix)
		return NULL;

	pix->fd = ps2->fd;
	pix->width = width;
	pix->height = height;
	pix->psm = DRM_GS_PSM_CT32;
	pix->cpu_dirty = TRUE;

	if (depth == 24 && bpp == 32 &&
	    ps2_dumb_create(ps2, width, height, pix) == 0) {
		pix->host_only = FALSE;
		pix->bound = ps2_drm_bind(ps2->fd, pix, 0) == 0;
	} else {
		pix->pitch = PixmapBytePad(width, depth);
		pix->ptr = calloc(height, pix->pitch ? pix->pitch : 1);
		if (!pix->ptr) {
			free(pix);
			return NULL;
		}
		pix->cpu_dirty = TRUE;
		pix->host_only = TRUE;
	}

	*new_fb_pitch = pix->pitch;

	return pix;
}

static void ps2_destroy_pixmap(ScreenPtr pScreen, void *driver_priv)
{
	ps2_pixmap *pix = driver_priv;

	if (!pix || pix->is_screen)
		return;

	if (pix->handle) {
		munmap(pix->ptr, (size_t) pix->pitch * pix->height);
		drmCloseBufferHandle(pix->fd, pix->handle);
	} else {
		free(pix->ptr);
	}

	free(pix);
}

static Bool ps2_modify_pixmap_header(PixmapPtr pPixmap, int width, int height,
				     int depth, int bpp, int devKind,
				     void *pPixData)
{
	ps2_pixmap *pix = ps2_pixmap_of(pPixmap);

	if (!pix)
		return FALSE;

	if (!miModifyPixmapHeader(pPixmap, width, height, depth, bpp, devKind,
				  pPixData))
		return FALSE;

	/* The driver owns all pixmap memory; never accept a foreign pointer. */
	if (pPixData && pPixData != pix->ptr)
		return FALSE;

	if (pix->is_screen || pix->host_only)
		pPixmap->devPrivate.ptr = pix->ptr;

	return TRUE;
}

Bool ps2_exa_init(ScreenPtr pScreen)
{
	ps2_driver *ps2 = PS2PTR(pScreen);
	ExaDriverPtr exa = exaDriverAlloc();

	if (!exa)
		return FALSE;

	exa->memoryBase = 0;
	exa->memorySize = 0;
	exa->offScreenBase = 0;
	exa->pixmapOffsetAlign = 0;
	exa->pixmapPitchAlign = 0;
	exa->flags = EXA_OFFSCREEN_PIXMAPS | EXA_HANDLES_PIXMAPS;
	exa->maxX = 2047;
	exa->maxY = 2047;
	exa->maxPitchBytes = 2047 * 4;

	exa->WaitMarker = ps2_wait_marker;

	exa->PrepareSolid = ps2_prepare_solid;
	exa->Solid = ps2_solid;
	exa->DoneSolid = ps2_done_solid;

	exa->PrepareCopy = ps2_prepare_copy;
	exa->Copy = ps2_copy;
	exa->DoneCopy = ps2_done_copy;

	exa->CreatePixmap2 = ps2_create_pixmap2;
	exa->DestroyPixmap = ps2_destroy_pixmap;
	exa->ModifyPixmapHeader = ps2_modify_pixmap_header;
	exa->PrepareAccess = ps2_prepare_access;
	exa->FinishAccess = ps2_finish_access;
	exa->PixmapIsOffscreen = ps2_pixmap_is_offscreen;

	exa->UploadToScreen = ps2_upload_to_screen;
	exa->DownloadFromScreen = ps2_download_from_screen;

	if (!exaDriverInit(pScreen, exa)) {
		free(exa);
		return FALSE;
	}

	(void) ps2;

	return TRUE;
}
