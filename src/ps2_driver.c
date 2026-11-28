/*
 * xf86-video-ps2 - PlayStation 2 Graphics Synthesizer X driver
 *
 * The driver presents a fixed-mode KMS framebuffer and accelerates the
 * solid fills, copies and host transfers that EXA asks for through the
 * gs-drm submission interface.
 */

#include "ps2.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>

#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "fb.h"
#include "micmap.h"
#include "mipointer.h"
#include "xf86cmap.h"

#define PS2_VERSION		1000
#define PS2_NAME		"PS2"
#define PS2_DRIVER_NAME		"ps2"
#define PS2_CHIPSET_NAME	"PS2 GS"

#define PS2_MAX_CARDS		8
#define PS2_DEFAULT_DEVICE	"/dev/dri/card0"

typedef enum {
	OPTION_DEVICE,
	OPTION_DEBUG,
} ps2_option;

static const OptionInfoRec ps2_options[] = {
	{ OPTION_DEVICE, "Device",	OPTV_STRING, {0}, FALSE },
	{ OPTION_DEBUG,  "Debug",	OPTV_BOOLEAN, {0}, FALSE },
	{ -1,		 NULL,		OPTV_NONE,   {0}, FALSE },
};

static SymTabRec ps2_chipsets[] = {
	{ 0, PS2_CHIPSET_NAME },
	{ -1, NULL },
};

/* -------------------------------------------------------------------- */

static void ps2_identify(int flags);
static Bool ps2_probe(DriverPtr drv, int flags);
static const OptionInfoRec *ps2_available_options(int chipid, int bustype);
static Bool ps2_pre_init(ScrnInfoPtr pScrn, int flags);
static Bool ps2_screen_init(ScreenPtr pScreen, int argc, char **argv);
static Bool ps2_close_screen(ScreenPtr pScreen);
static void ps2_block_handler(ScreenPtr pScreen, void *timeout);
static Bool ps2_enter_vt(ScrnInfoPtr pScrn);
static void ps2_leave_vt(ScrnInfoPtr pScrn);
static void ps2_dpms_set(ScrnInfoPtr pScrn, int mode, int level);
static void ps2_fill_screen_procs(ScrnInfoPtr pScrn);

_X_EXPORT DriverRec PS2 = {
	PS2_VERSION,
	PS2_DRIVER_NAME,
	ps2_identify,
	ps2_probe,
	ps2_available_options,
	NULL,
	0,
	NULL,
	NULL,
	NULL,
	NULL,
};

/* -------------------------------------------------------------------- */

static const OptionInfoRec *ps2_available_options(int chipid, int bustype)
{
	return ps2_options;
}

static void ps2_identify(int flags)
{
	xf86PrintChipsets(PS2_NAME, "driver for the PlayStation 2 GS", ps2_chipsets);
}

static void ps2_fill_screen_procs(ScrnInfoPtr pScrn)
{
	pScrn->driverVersion = PS2_VERSION;
	pScrn->driverName = PS2_DRIVER_NAME;
	pScrn->name = PS2_NAME;
	pScrn->Probe = ps2_probe;
	pScrn->PreInit = ps2_pre_init;
	pScrn->ScreenInit = ps2_screen_init;
	pScrn->EnterVT = ps2_enter_vt;
	pScrn->LeaveVT = ps2_leave_vt;
}

static Bool ps2_probe(DriverPtr drv, int flags)
{
	GDevPtr *devSections = NULL;
	ScrnInfoPtr pScrn;
	int numDevSections, i;
	Bool found = FALSE;

	if (flags & PROBE_DETECT)
		return FALSE;

	numDevSections = xf86MatchDevice(PS2_DRIVER_NAME, &devSections);

	if (numDevSections <= 0) {
		/*
		 * No Device section names this driver, but the module was
		 * loaded, so allocate a screen with the default settings.
		 */
		pScrn = xf86AllocateScreen(drv, 0);
		if (pScrn) {
			ps2_fill_screen_procs(pScrn);
			found = TRUE;
		}
	} else {
		for (i = 0; i < numDevSections; i++) {
			pScrn = xf86AllocateScreen(drv, 0);
			if (!pScrn)
				continue;
			ps2_fill_screen_procs(pScrn);
			found = TRUE;
		}
	}

	free(devSections);

	return found;
}

/* -------------------------------------------------------------------- */

static int ps2_try_open(const char *device)
{
	int fd;

	if (device)
		return open(device, O_RDWR | O_CLOEXEC);

	for (int i = 0; i < PS2_MAX_CARDS; i++) {
		char path[64];
		drmVersionPtr version;

		snprintf(path, sizeof(path), "/dev/dri/card%d", i);
		fd = open(path, O_RDWR | O_CLOEXEC);
		if (fd < 0)
			continue;

		version = drmGetVersion(fd);
		if (version && strstr(version->name, "gs")) {
			drmFreeVersion(version);
			return fd;
		}
		drmFreeVersion(version);
		close(fd);
	}

	return -1;
}

static void ps2_mode_from_drm(const drmModeModeInfo *dm, DisplayModeRec *mode)
{
	memset(mode, 0, sizeof(*mode));

	mode->status = MODE_OK;
	mode->type = M_T_DRIVER;
	mode->Clock = dm->clock;
	mode->HDisplay = dm->hdisplay;
	mode->HSyncStart = dm->hsync_start;
	mode->HSyncEnd = dm->hsync_end;
	mode->HTotal = dm->htotal;
	mode->VDisplay = dm->vdisplay;
	mode->VSyncStart = dm->vsync_start;
	mode->VSyncEnd = dm->vsync_end;
	mode->VTotal = dm->vtotal;
	mode->Flags = 0;
	mode->name = (char *) dm->name;
}

static Bool ps2_find_output(ps2_driver *ps2)
{
	drmModeResPtr res;
	drmModeConnectorPtr connector = NULL;
	uint32_t encoder_id = 0;
	int i;

	res = drmModeGetResources(ps2->fd);
	if (!res) {
		xf86DrvMsg(ps2->pScrn->scrnIndex, X_ERROR,
			   "failed to get DRM resources\n");
		return FALSE;
	}

	for (i = 0; i < res->count_connectors; i++) {
		drmModeConnectorPtr c = drmModeGetConnector(ps2->fd,
							   res->connectors[i]);

		if (!c)
			continue;

		if (c->connection == DRM_MODE_CONNECTED && c->count_modes > 0) {
			connector = c;
			break;
		}
		drmModeFreeConnector(c);
	}

	if (!connector) {
		xf86DrvMsg(ps2->pScrn->scrnIndex, X_ERROR,
			   "no connected DRM connector with modes\n");
		drmModeFreeResources(res);
		return FALSE;
	}

	ps2->connector_id = connector->connector_id;
	encoder_id = connector->encoder_id;

	/* Prefer a progressive mode; the preferred mode comes first. */
	for (i = 0; i < connector->count_modes; i++) {
		if (!(connector->modes[i].flags & DRM_MODE_FLAG_INTERLACE)) {
			ps2->mode = connector->modes[i];
			break;
		}
	}
	if (i == connector->count_modes)
		ps2->mode = connector->modes[0];

	drmModeFreeConnector(connector);

	/* Find the CRTC driving this connector, else take the first one. */
	ps2->crtc_id = 0;
	if (res->count_crtcs > 0) {
		if (encoder_id) {
			drmModeEncoderPtr encoder =
				drmModeGetEncoder(ps2->fd, encoder_id);

			if (encoder) {
				ps2->crtc_id = encoder->crtc_id;
				drmModeFreeEncoder(encoder);
			}
		}
		if (!ps2->crtc_id)
			ps2->crtc_id = res->crtcs[0];
	}

	drmModeFreeResources(res);

	if (!ps2->crtc_id) {
		xf86DrvMsg(ps2->pScrn->scrnIndex, X_ERROR,
			   "no usable DRM CRTC\n");
		return FALSE;
	}

	ps2->saved_crtc = drmModeGetCrtc(ps2->fd, ps2->crtc_id);

	xf86DrvMsg(ps2->pScrn->scrnIndex, X_INFO,
		   "using mode %s\n", ps2->mode.name);

	return TRUE;
}

static Bool ps2_pre_init(ScrnInfoPtr pScrn, int flags)
{
	ps2_driver *ps2;
	uint32_t vram = 0;
	char *device = NULL;

	if (flags & PROBE_DETECT)
		return TRUE;

	ps2 = calloc(1, sizeof(*ps2));
	if (!ps2)
		return FALSE;

	pScrn->driverPrivate = ps2;
	ps2->pScrn = pScrn;

	pScrn->monitor = pScrn->confScreen->monitor;

	if (!xf86SetDepthBpp(pScrn, 24, 0, 32, Support32bppFb))
		return FALSE;

	switch (pScrn->depth) {
	case 24:
		break;
	default:
		xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
			   "unsupported depth %d\n", pScrn->depth);
		return FALSE;
	}

	xf86PrintDepthBpp(pScrn);

	pScrn->rgbBits = 8;
	if (!xf86SetDefaultVisual(pScrn, TrueColor))
		return FALSE;
	{
		rgb zeros = { 0, 0, 0 };
		Gamma gamma = { 0.0, 0.0, 0.0 };

		if (!xf86SetWeight(pScrn, zeros, zeros))
			return FALSE;
		if (!xf86SetGamma(pScrn, gamma))
			return FALSE;
	}

	ps2->options = malloc(sizeof(ps2_options));
	if (!ps2->options)
		return FALSE;
	memcpy(ps2->options, ps2_options, sizeof(ps2_options));
	xf86ProcessOptions(pScrn->scrnIndex, pScrn->options, ps2->options);
	device = (char *) xf86GetOptValString(ps2->options, OPTION_DEVICE);

	ps2->fd = ps2_try_open(device);
	if (ps2->fd < 0) {
		xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
			   "failed to open a GS DRM device\n");
		return FALSE;
	}

	if (!ps2_find_output(ps2))
		return FALSE;

	if (ps2_drm_get_param(ps2->fd, DRM_GS_PARAM_VRAM_SIZE, &vram) == 0)
		pScrn->videoRam = vram / 1024;

	pScrn->virtualX = ps2->mode.hdisplay;
	pScrn->virtualY = ps2->mode.vdisplay;

	ps2_mode_from_drm(&ps2->mode, &ps2->display_mode);
	pScrn->modes = &ps2->display_mode;
	pScrn->currentMode = &ps2->display_mode;
	pScrn->displayWidth = ps2->mode.hdisplay;

	xf86SetDpi(pScrn, 0, 0);

	return TRUE;
}

/* -------------------------------------------------------------------- */

static void ps2_screen_destroy(ps2_driver *ps2, ps2_pixmap *pix)
{
	if (!pix)
		return;

	if (pix->fb_id)
		drmModeRmFB(ps2->fd, pix->fb_id);
	if (pix->handle) {
		munmap(pix->ptr, (size_t) pix->pitch * pix->height);
		drmCloseBufferHandle(ps2->fd, pix->handle);
	}
	free(pix);
}

static ps2_pixmap *ps2_screen_create(ps2_driver *ps2)
{
	ps2_pixmap *pix;
	ScrnInfoPtr pScrn = ps2->pScrn;

	pix = calloc(1, sizeof(*pix));
	if (!pix)
		return NULL;

	pix->fd = ps2->fd;
	pix->width = pScrn->virtualX;
	pix->height = pScrn->virtualY;
	pix->psm = DRM_GS_PSM_CT32;
	pix->is_screen = TRUE;
	pix->cpu_dirty = TRUE;

	if (ps2_dumb_create(ps2, pix->width, pix->height, pix)) {
		xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
			   "failed to allocate the screen buffer\n");
		free(pix);
		return NULL;
	}

	if (ps2_drm_bind(ps2->fd, pix, DRM_GS_RESOURCE_SCANOUT)) {
		xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
			   "failed to bind the screen buffer\n");
		ps2_screen_destroy(ps2, pix);
		return NULL;
	}

	/*
	 * A resident scanout buffer is never uploaded by the kernel again, so
	 * seed GS local memory here before the mode is set; the shadow copy is
	 * the zeroed buffer we just allocated.
	 */
	pix->cpu_dirty = TRUE;
	ps2_sync_to_gpu(ps2, pix);

	if (ps2_drm_fb_create(ps2->fd, pix->handle, pix->width, pix->height,
			      pix->pitch, &pix->fb_id)) {
		xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
			   "failed to create the screen framebuffer\n");
		ps2_screen_destroy(ps2, pix);
		return NULL;
	}

	xf86DrvMsg(pScrn->scrnIndex, X_INFO,
		   "screen buffer: %ux%u, pitch %u, fbw %u\n",
		   pix->width, pix->height, pix->pitch, pix->fbw);

	return pix;
}

static Bool ps2_set_mode(ps2_driver *ps2)
{
	if (ps2->vt_active)
		return TRUE;

	if (drmModeSetCrtc(ps2->fd, ps2->crtc_id, ps2->screen->fb_id, 0, 0,
			   &ps2->connector_id, 1, &ps2->mode)) {
		xf86DrvMsg(ps2->pScrn->scrnIndex, X_ERROR,
			   "drmModeSetCrtc failed: %s\n", strerror(errno));
		return FALSE;
	}

	ps2->vt_active = TRUE;

	return TRUE;
}

static Bool ps2_screen_init(ScreenPtr pScreen, int argc, char **argv)
{
	ScrnInfoPtr pScrn = xf86ScreenToScrn(pScreen);
	ps2_driver *ps2 = PS2PTR(pScreen);

	pScrn->pScreen = pScreen;

	ps2->screen = ps2_screen_create(ps2);
	if (!ps2->screen)
		return FALSE;

	pScrn->displayWidth = ps2->screen->pitch / 4;

	/*
	 * The GS stores pixels as 0xAABBGGRR in little-endian words, so the
	 * X visual masks run from the least significant byte upwards.
	 */
	miSetVisualTypesAndMasks(pScrn->depth, TrueColorMask, 8, TrueColor,
				 0x000000ff, 0x0000ff00, 0x00ff0000);

	if (!fbScreenInit(pScreen, ps2->screen->ptr, pScrn->virtualX, pScrn->virtualY,
			  pScrn->xDpi, pScrn->yDpi, pScrn->displayWidth, 32))
		return FALSE;

	pScrn->bitsPerPixel = 32;

	/* Fix up the RGB ordering of the visuals that fbInitVisuals made. */
	{
		VisualPtr visual = pScreen->visuals + pScreen->numVisuals;

		while (--visual >= pScreen->visuals) {
			if ((visual->class | DynamicClass) == DirectColor) {
				visual->offsetRed = 0;
				visual->offsetGreen = 8;
				visual->offsetBlue = 16;
				visual->redMask = 0x000000ff;
				visual->greenMask = 0x0000ff00;
				visual->blueMask = 0x00ff0000;
			}
		}
	}

	fbPictureInit(pScreen, NULL, 0);

	xf86SetBlackWhitePixels(pScreen);
	xf86SetBackingStore(pScreen);

	if (!ps2_exa_init(pScreen))
		return FALSE;

	miDCInitialize(pScreen, xf86GetPointerScreenFuncs());

	if (!miCreateDefColormap(pScreen))
		return FALSE;

	if (!xf86HandleColormaps(pScreen, 256, 8, NULL, NULL,
				 CMAP_PALETTED_TRUECOLOR))
		return FALSE;

	if (!ps2_set_mode(ps2))
		return FALSE;

	ps2->CloseScreen = pScreen->CloseScreen;
	pScreen->CloseScreen = ps2_close_screen;

	ps2->BlockHandler = pScreen->BlockHandler;
	pScreen->BlockHandler = ps2_block_handler;

	xf86DPMSInit(pScreen, ps2_dpms_set, 0);

	xf86DrvMsg(pScrn->scrnIndex, X_INFO, "PS2 GS EXA acceleration enabled\n");

	return TRUE;
}

static void ps2_restore_mode(ps2_driver *ps2)
{
	if (!ps2->vt_active)
		return;

	if (ps2->saved_crtc && ps2->saved_crtc->mode_valid)
		drmModeSetCrtc(ps2->fd, ps2->saved_crtc->crtc_id,
			       ps2->saved_crtc->buffer_id,
			       ps2->saved_crtc->x, ps2->saved_crtc->y,
			       &ps2->connector_id, 1, &ps2->saved_crtc->mode);
	else
		drmModeSetCrtc(ps2->fd, ps2->crtc_id, 0, 0, 0, NULL, 0, NULL);

	ps2->vt_active = FALSE;
}

static Bool ps2_close_screen(ScreenPtr pScreen)
{
	ps2_driver *ps2 = PS2PTR(pScreen);

	ps2_flush_screen(ps2);
	ps2_restore_mode(ps2);

	pScreen->BlockHandler = ps2->BlockHandler;
	pScreen->CloseScreen = ps2->CloseScreen;

	ps2_screen_destroy(ps2, ps2->screen);
	ps2->screen = NULL;

	if (ps2->saved_crtc) {
		drmModeFreeCrtc(ps2->saved_crtc);
		ps2->saved_crtc = NULL;
	}

	if (ps2->fd >= 0) {
		close(ps2->fd);
		ps2->fd = -1;
	}

	return (*pScreen->CloseScreen)(pScreen);
}

static void ps2_block_handler(ScreenPtr pScreen, void *timeout)
{
	ps2_driver *ps2 = PS2PTR(pScreen);

	ps2_flush_screen(ps2);

	if (ps2->BlockHandler)
		(*ps2->BlockHandler)(pScreen, timeout);
}

static Bool ps2_enter_vt(ScrnInfoPtr pScrn)
{
	ps2_driver *ps2 = PS2PTR(pScrn->pScreen);

	/*
	 * Another DRM master may have reused GS local memory in the
	 * meantime; take the shadow copy down again only if it is stale.
	 */
	ps2_sync_to_cpu(ps2, ps2->screen);
	if (ps2->screen)
		ps2->screen->cpu_dirty = TRUE;

	return ps2_set_mode(ps2);
}

static void ps2_leave_vt(ScrnInfoPtr pScrn)
{
	ps2_driver *ps2 = PS2PTR(pScrn->pScreen);

	ps2_flush_screen(ps2);
	ps2_restore_mode(ps2);
}

static void ps2_dpms_set(ScrnInfoPtr pScrn, int mode, int level)
{
	ps2_driver *ps2 = PS2PTR(pScrn->pScreen);

	if (!ps2 || !ps2->screen)
		return;

	/* The GS keeps scanning out its framebuffer while DPMS is off. */
	ps2_flush_screen(ps2);
}
