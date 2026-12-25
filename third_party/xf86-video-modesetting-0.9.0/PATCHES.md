# xf86-video-modesetting 0.9.0 adaptation ledger

No upstream file is modified. Every path in `SHA256SUMS` is byte-identical to
the release archive (`UPSTREAM.json`: SHA-256, SHA-1 and MD5 equal to the
signed xorg-announce message). The generated autotools outputs of the archive
are listed, with their hashes, under `excluded_generated` in `UPSTREAM.json`.

The recipe is `src/kernel/drivers/video/unichrome/msddx/build.py`: the two C
units of `src/Makefile.am` (`driver.c`, `drmmode_display.c`) through the
wrappers below, libdrm 2.4.110's KMS wrappers, the native glue and the
kernel's one X server (xddx).

## fx-chromeh6 part 3 (2026-12-21)

1. `ciuki/config.h`: what the release's `configure.ac` defines on CiukiOS,
   from `config.h.in`: `AH_TOP` includes the server configuration (the
   native server's `xddx_dix.h`, xorg-server 1.7.7 ABI); the package names
   and version; `HAVE_XEXTPROTO_71` (the server headers carry
   `X11/extensions/dpmsconst.h`); `HAVE_DRMPRIMEFDTOHANDLE` (libdrm 2.4.110
   has it; it selects nothing because `MODESETTING_OUTPUT_SLAVE_SUPPORT` also
   needs `XF86_CRTC_VERSION >= 5` and 1.7.7's is 3); the release assertion
   profile (`NDEBUG`) and the server allocation domain for `malloc`,
   `calloc`, `realloc`, `free` and `strdup`, as the nouveau import's
   `ciuki/config.h`.
2. `ciuki/native_driver.c` includes `src/driver.c` unchanged. Platform names
   only, macros local to that unit: `open`/`close` of the DRM device node
   (`open_hw`, `probe_hw`, `probe_hw_pci`, `FreeRec`) are the glue's
   `msddx_open_node`/`msddx_close_node` (`msddx/libc.c`):
   `/dev/dri/card0` opened `O_RDWR`, the path `open_hw` uses when
   `KMSDEVICE` is unset, is the native DRM personality's file
   (`drmOpen(NULL, NULL)`, xddx/drm.c); any other path fails with `ENOENT`.
   `asprintf` (`ms_DRICreatePCIBusID`) is `msddx_asprintf`, in the
   server heap that `free` releases.
3. `ciuki/native_drmmode.c` includes `src/drmmode_display.c` unchanged.
4. `HAVE_UDEV` stays undefined: `PKG_CHECK_MODULES(UDEV, [libudev])` finds no
   libudev on CiukiOS (no udev daemon or netlink uevent socket), which is
   configure's own answer on such a system; `drmmode_uevent_init/fini` then
   compile to nothing. Hotplug is therefore seen when the server probes its
   outputs again (EnterVT, a new layout), not from a uevent. Reported as a
   remaining item in the lane report (no CiukiOS uevent source exists).
5. `ciuki/libdrm_mode.c` includes libdrm 2.4.110 `xf86drmMode.c` unchanged,
   as the nouveau import does: `drmCheckModesettingSupported`,
   `drmHandleEvent` and `drmModeRmFB` are renamed out of the way because the
   server's xddx/drm.c defines them (the provider's GETRESOURCES check, the
   libdrm 2.4.110 event reader and the RMFB wrapper), to `msddx_libdrm_unused_*`
   names outside the module's export pattern (local after the combine); `read`
   is the personality's `xddx_drm_read`.
6. `ciuki/native_libc.h` is the nouveau import's native libc mapping
   (errno, getenv, fprintf, strtol, qsort, mmap/munmap to the server's DRM
   personality), under its own include guard. fx-chromeh6 part 4: the
   `fprintf` of that mapping (`msddx/libc.c` `xddx_drm_fprintf`) formats its
   line with the server's formatter (xddx `xserver.c` `vsnprintf`) and hands
   the log service `"%s"`, as the server's own messages arrive
   (`xserver.c` `emit`), because the owner's service (`chrome9_owner.c`
   `ddx_log`) writes klog through the kernel's `kvsnprintf` subset. No unit
   of this composition calls libdrm's `drmMsg` (checked by
   `tests/host/test_chrome9_ddx.py`).

Server additions this release needs (src/kernel/drivers/video/xddx, each
from the pinned source it names): `drmGetBusid`/`drmFreeBusid` (libdrm
2.4.110 xf86drm.c 1417-1451) in drm.c; `xf86FindOptionValue` (xorg-server
1.7.7 common/xf86Option.c 395-399; since fx-h6land one definition serving
both a parsed option list and the native device section), `xf86ClaimFbSlot`
(common/xf86fbBus.c 51-75: no frame-buffer slot once the PCI slot is
claimed) and
`xf86ConfigFbEntity` (common/xf86Helper.c 2422-2440) in xserver.c; `O_RDWR`
in the native libc's fcntl.h; and the probe order of
common/xf86Init.c 509-530 `xf86CallDriverProbe` in server.c `driver_probe`
(PciProbe first, the legacy Probe only when there is no PciProbe or it found
no screen; modesetting is the only native-profile driver with both).
