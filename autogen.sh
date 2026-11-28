#!/bin/sh
# Regenerate the build system.
#
# Requires autoconf, automake, libtool, the xorg-macros package and the
# xorg-server autoconf macros (usually installed with xorg-server-dev).

srcdir=`dirname "$0"`
test -z "$srcdir" && srcdir=.

autoreconf -fvi "$srcdir" "$@"
