AM_CFLAGS = $(XORG_CFLAGS) $(DRM_CFLAGS) $(WARN_CFLAGS) $(R5900_CFLAGS)

ps2_drv_la_LTLIBRARIES = ps2_drv.la
ps2_drv_la_LDFLAGS = -module -avoid-version
ps2_drv_ladir = @libdir@/xorg/modules/drivers

ps2_drv_la_SOURCES = \
	ps2.h \
	ps2_drm.h \
	ps2_drm.c \
	ps2_exa.c \
	ps2_driver.c

ps2_drv_la_LIBADD = $(DRM_LIBS)
