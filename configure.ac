# Process this file with autoconf to produce a configure script.

AC_PREREQ([2.69])
AC_INIT([xf86-video-ps2], [0.1.0], [], [xf86-video-ps2])
AC_CONFIG_SRCDIR([src/ps2_driver.c])
AC_CONFIG_HEADERS([config.h])

AM_INIT_AUTOMAKE([foreign dist-xz])
AM_MAINTAINER_MODE([enable])

AC_PROG_CC
LT_INIT

XORG_DEFAULT_OPTIONS
XORG_DRIVER_CHECK_EXT(DPMSExtension, [xextproto])

PKG_CHECK_MODULES(XORG, [xorg-server >= 1.20])
PKG_CHECK_MODULES(DRM, [libdrm >= 2.4.0])

dnl The PS2's R5900 (Emotion Engine) has the short-loop erratum: a tight loop
dnl of a few instructions can be executed only once or twice.  The DDX runs on
dnl the EE and does its own XAA/EXA bookkeeping loops, so every object must be
dnl assembled with the GNU as workaround when we are building for it.
AC_ARG_ENABLE([r5900-fix],
              AS_HELP_STRING([--disable-r5900-fix],
                             [do not work around the R5900 short-loop erratum]),
              [enable_r5900_fix=$enableval],
              [enable_r5900_fix=auto])

R5900_CFLAGS=
if test "x$enable_r5900_fix" != "xno"; then
        AC_CACHE_CHECK([whether $CC accepts -mfix-r5900],
                       [ps2_cv_fix_r5900],
                       [ps2_save_CFLAGS=$CFLAGS
                        CFLAGS="$CFLAGS -mfix-r5900"
                        AC_COMPILE_IFELSE([AC_LANG_PROGRAM([], [])],
                                          [ps2_cv_fix_r5900=yes],
                                          [ps2_cv_fix_r5900=no])
                        CFLAGS=$ps2_save_CFLAGS])
        if test "x$ps2_cv_fix_r5900" = "xyes"; then
                R5900_CFLAGS="-mfix-r5900"
        fi
fi

AC_SUBST(R5900_CFLAGS)
AC_SUBST(XORG_CFLAGS)
AC_SUBST(XORG_LIBS)
AC_SUBST(DRM_CFLAGS)
AC_SUBST(DRM_LIBS)

AC_CONFIG_FILES([Makefile src/Makefile])
AC_OUTPUT
