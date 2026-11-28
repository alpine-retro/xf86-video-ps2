# xf86-video-ps2

An Xorg 21.1 DDX driver for the PlayStation 2 Graphics Synthesizer (GS),
using the `gs-drm` KMS driver in the Linux/MIPS tree as the kernel
interface.  The driver is modelled on the structure of
[`xf86-video-sis671`](https://github.com/rasdark/xf86-video-sis671): a
minimal DDX around EXA, with the hardware-specific acceleration kept in
one file.

## What is accelerated

EXA runs in driver mode (`EXA_OFFSCREEN_PIXMAPS | EXA_HANDLES_PIXMAPS`),
so every pixmap is owned by this driver:

| EXA hook | GS operation |
| --- | --- |
| `PrepareSolid` / `Solid` | `DRM_GS_OP_SOLID` through the `DRM_GS_ACCEL` ioctl |
| `PrepareCopy` / `Copy` | `DRM_GS_OP_COPY`, a local-to-local BLT with overlap-safe `TRXPOS.DIR` |
| `UploadToScreen` | `DRM_GS_OP_UPLOAD` over the GIF |
| `DownloadFromScreen` | `DRM_GS_OP_DOWNLOAD` over VIF1 |

Each 32-bpp pixmap has two copies: a GEM dumb buffer that the CPU maps
(the *shadow*) and a block of GS local memory.  GS local memory is
authoritative: `cpu_dirty` and `vram_dirty` record which copy is newer,
`PrepareAccess` downloads the block before the CPU touches it, and every
GS operation uploads the shadow first if the CPU has drawn into it.
`BlockHandler` uploads the screen pixmap so that what X drew becomes
visible.

## Requirements and scope

* Xorg server 21.1.x (`abi_videodrv` 25.x), EXA 2.6.
* Depth 24 / 32 bpp TrueColor only.  Other depths, and pixmaps that
  cannot be bound to GS local memory, stay in system memory and are
  rendered by the fb layer.
* A fixed mode taken from the connector's mode list (the gs-drm
  connector offers 576x460 PAL and 640x480 among others).  The screen
  framebuffer is a scanout BO, set with `drmModeSetCrtc`; there is no
  page flipping, so updates appear at the next block handler run.  The
  screen BO is bound as `DRM_GS_RESOURCE_SCANOUT`, so the kernel treats
  it as GPU-resident and never re-uploads it behind the driver's back;
  the driver seeds it once at start-up and every later flush goes
  through `DRM_GS_OP_UPLOAD`.
* 640x480x32 needs about 1.2 MB of the 4 MB GS local memory; larger
  modes may not fit together with offscreen pixmaps.
* `DRM_GS_OP_SPRITE` and `DRM_GS_OP_DRAW` are reserved in the UAPI but
  not implemented; sprite and triangle rendering fall back to fb.

## R5900 short-loop erratum

The Emotion Engine's R5900 can execute a very short loop only once or
twice.  Both halves of this driver wait on hardware in tight polling
loops, so every object must be assembled with the GNU as workaround
`-mfix-r5900`:

* the kernel module gets it from `drivers/gpu/drm/gs/Makefile`
  (`ccflags-y += -mfix-r5900`);
* the DDX gets it from `configure`, which probes whether the compiler
  accepts the flag and, if so, adds it to `AM_CFLAGS`.  Cross builds
  must therefore pass `--host=mipsel-linux-gnu` so that the probe runs
  against the MIPS compiler; `--disable-r5900-fix` turns it off.

## Kernel side

The driver speaks the merged `gs-drm` interface in `/shared/linux-mips`
(commit `78973b0e5`, branch `ps2-7.4-port`):

* `DRM_GS_RESOURCE_CREATE` (0x03) binds a GEM buffer to GS local memory
  and returns `vram_offset`/`vram_size`; `DRM_GS_RESOURCE_SCANOUT` marks
  the screen buffer GPU-resident.
* `DRM_GS_ACCEL` (0x05) carries the two-dimensional operations
  (`UPLOAD`, `DOWNLOAD`, `COPY`, `SOLID`) with the 12-field layout this
  driver was written against.  The operation is synchronous: GS local
  memory holds the result when the ioctl returns.
* `DRM_GS_GET_PARAM` for VRAM size and scanout geometry.  `SUBMIT`
  (0x02, three-dimensional display lists), `WAIT_SEQ` (0x06) and
  `BO_MARK` (0x07) are mirrored in `src/ps2_drm.h` for the planned GLX
  work but unused here.

The older op-based UAPI (`DRM_GS_BIND`, an `op` field in
`DRM_GS_SUBMIT`) only exists in `/shared/linux-mips-2d`; this driver no
longer speaks it.  `kernel/0001-drm-gs-2d-accel.patch` is kept as the
historical patch that UAPI came from.

### Building on this machine

The X headers come from an unpacked `xserver-xorg-dev` package under
`/tmp/xorgdev`, which does not pull in pixman, so the include path has to
be given explicitly:

```sh
make CPPFLAGS="-I/usr/include/pixman-1"
```

Build the module (the PS2 toolchain needs the `elf32lr5900` emulation):

```sh
make O=/shared/ps2-build-2d ARCH=mips \
     CROSS_COMPILE=/usr/local/ps2dev/ee/bin/mips64r5900el-ps2-elf- \
     32bit-emul=elf32lr5900 M=drivers/gpu/drm/gs modules
```

For a full kernel build, add `KCFLAGS=-mfix-r5900` to the `make`
command line: the GS module already carries the workaround in its own
Makefile, but other polling code that ends up in `vmlinux`, such as
`drivers/ps2/gif.c`, needs it just as much.

`modpost` warns about `drm_client_setup` and
`drm_fbdev_shmem_driver_fbdev_probe` when the external `Module.symvers`
is older than the tree; those symbols come from the DRM core, not from
this patch.

## Building the X driver

Dependencies: `xorg-server` development headers (21.1.x), `libdrm`,
`pixman`, and the usual autotools.

```sh
cd /shared/xf86-video-ps2
./autogen.sh          # or: autoreconf -fvi
./configure --prefix=/usr
make
sudo make install
```

`make install` puts `ps2_drv.so` into
`/usr/lib/xorg/modules/drivers/`.  For a quick test without installing:

```sh
sudo install -m 755 src/.libs/ps2_drv.so /usr/lib/xorg/modules/drivers/
```

A native build on the PS2 uses the system `gcc`, which targets the
R5900, so the `-mfix-r5900` probe succeeds and the workaround is
always on.  A cross build with Debian's `mipsel-linux-gnu-gcc` is
useful as a 32-bit ABI check, but that compiler emits MIPS32r2 code
with the double-precision FP ABI, which the EE does not implement; the
resulting `.so` is not runnable there (and it also needs a MIPS build
of libdrm).  Deploy by building on the PS2 itself.  A host (x86_64)
build is likewise only a syntax/link check.

## Configuration

`xorg.conf.example` is a minimal configuration.  The `Device` option
selects the DRM node; without it the driver probes
`/dev/dri/card0` ... `card7` for a DRM driver whose name contains `gs`.

```sh
startx -- -logverbose 6
```

Useful checks:

* `dmesg | tail` for `gs-drm` probe and mode messages,
* `grep -i 'PS2\|EXA\|screen buffer' /var/log/Xorg.0.log`,
* `xdpyinfo | grep dimensions` for the active mode.

## Layout

```
configure.ac, Makefile.am      autotools build
src/ps2.h                      driver and pixmap state
src/ps2_drm.h, ps2_drm.c       UAPI mirror and ioctl helpers
src/ps2_exa.c                  EXA hooks, shadow/VRAM coherency
src/ps2_driver.c               Probe, PreInit, ScreenInit, VT, DPMS
kernel/0001-drm-gs-2d-accel.patch
xorg.conf.example
```

## Known limitations

* Full-pixmap transfers: a software fallback that touches the screen
  downloads and later uploads the whole framebuffer (about 1.2 MB at
  640x480).  Dirty-rectangle tracking would remove most of that cost.
* No vertical sync and no page flipping; tearing is possible while the
  GS scans out the buffer being uploaded.
* The X visual masks are R in the least significant byte
  (`r=0x000000ff, g=0x0000ff00, b=0x00ff0000`), matching the GS CT32
  byte order; `DRM_FORMAT_RGBA8888` is used for the scanout framebuffer.
* 16-bpp pixmaps (PSMCT16) are not accelerated by the DDX yet, although
  the kernel bind interface accepts them.
