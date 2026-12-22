# Nouveau DDX adaptation ledger

No upstream file is modified. Every path in `SHA256SUMS` stays byte-identical
to xf86-video-nouveau 1.0.1. Round 2 has one checked generated source view,
described below; the donor file remains pristine. G2, G3 and G4 add the later
checked EXA source views recorded below.

The source candidate builds every one of the 25 units selected by
`src/Makefile.am`; the inventory is `src/kernel/drivers/video/nv2d/ddx/build.py`.
The runtime recipe also names the native port, DRM provider and private
libdrm wrappers. Runtime admission still requires the complete host-model
and production family integration evidence.

## Round 1 declarations (superseded where extended below)

CiukiOS additions in the prerequisite stage:

1. `ciuki/config.h`: release/configure feature macros, the native serialized
   server vocabulary, the established xddx allocation domain, `strdup` bound
   to that domain, compiler `ffs`, and the explicit release assertion
   profile (`NDEBUG`, no panic/abort service). DRI2 stays enabled while
   compiling its real source; it is not compiled away to obtain a pass.
2. Shared `xddx/include/xddx_dix.h`: DRI server callback types, wrapped-FB
   callback declarations, fixed-point/subpixel/Render format constants.
   `xddx_dri.h` uses those common callback types instead of defining them
   again. `include/dri2.h`, `xddx_events.h`, `os.h` and native libc
   `sys/stat.h` / `sys/select.h` supply consumed *declarations*. The DRI2
   record is a private consumed scheduling view; it is not a claim to a
   binary-compatible external X server module ABI or a DRI2 implementation.
3. Shared `xddx/exa.c` and its internal screen record: resident
   `EXA_HANDLES_PIXMAPS` CreatePixmap2/DestroyPixmap glue, separate tracked
   DIX headers, driver-private bindings, pitch validation, refcounts,
   teardown and fault retention. The existing framebuffer-backed EXA path
   keeps its validation and callbacks. CPU fallback/migration, Render
   dispatch, master/event transport and DRI2 registration remain open.
4. Shared XvMC vocabulary adds the upstream 4:2:2 chroma constant. This
   does not advertise an XvMC service.

The exact libdrm 2.4.110 tree supplies nouveau.h, DRM/KMS declarations and
the pristine xf86drmMode.c/.h import. At the end of round 1 the source
candidate did not link libdrm or a native DRM transport. Round 2 adds both. See
`docs/design/nouveau-ddx-port.md` and the lane report before admission.

## Round 2 adaptations

The recipe exposes `EXPORTS = 'nouveau_ddx_*'` for K2's family builder and
names the nine LinuxDRM/nv61 imports separately from the shared server.
The host link gate checks the driver against the one server before
localization as well as checking the complete standalone namespace.
Persistent-map cleanup uses checked LinuxDRM unmap and nv61 unpin variants;
failed releases retain the view/pin/file and do not retry a partially run
callback. An acquisition whose cleanup fails stays on the provider's
retained-mapping list. Legacy void callers remain supported.

5. `ciuki/native_libc.h`, `pthread.h`, `libdrm_*.c`: the native kernel
   libdrm personality described in libdrm's PATCHES.md. The DDX config also
   selects its private errno slot; hosted libc is never globally interposed.
6. `ciuki/native_driver.c` includes the complete original `nv_driver.c`.
   Its device-destruction binding releases omitted libdrm clients/version
   utility records even on PreInit failure. The added generation cleanup
   handles initialization before CloseScreen was wrapped, after an owner
   stop proof. The original driver's entry points and channel decisions
   are unchanged.
7. `ciuki/native_drmmode.c` includes the complete original
   `drmmode_display.c`. Added disposal releases CRTC cursor/rotation BOs,
   encoder/CRTC/resource utility records through their own APIs and calls
   the common output/CRTC destruction paths.
8. `nv2d/ddx/build.py` `checked_dri2` (G1): an exact-context generated
   copy under `build/external/xf86-video-nouveau-1.0.1` inserts
   `if (!ppix) { free(nvbuf); return NULL; }` before the first
   `exaMoveInPixmap(ppix)` in `nouveau_dri2_create_buffer`. Upstream
   otherwise dereferences a failed CreatePixmap result. No other line is
   changed by the generator.
9. Shared server additions: native DRM leases/events/DRI2 resource tracking,
   scratch-GC CopyArea, EXA CPU access/mixed storage/migration/Render,
   identity CRTC rotation and checked homogeneous transforms, retained XVideo
   adaptor dispatch and planar conversion. The nouveau port's sync hook
   kicks its actual push buffer and waits on the relevant BO; a fatal
   channel failure retains the binding. The Linux layer's trusted-display
   open and live pid identities support the lead-approved GEM flink contract.
10. `nv2d/ddx/drm_linux.c`, `nouveau_port.c`: borrow one bound KMS PROVIDER
    device, invoke the upstream DDX lifecycle, track BO CPU pins and keep
    libdrm globals private for NVIDIA.CKM. Source, native-service and whole
    model test fixtures distinguish compilation/link evidence from actual
    accelerated execution. No source gate enables NOUVEAU61_LINK.
11. `nv2d/ddx/build.py` `checked_nv04_exa` (G2): an exact-context generated
    `nv04_exa.c` replaces `planemask |= ~0 << ppix->drawable.bitsPerPixel;`
    with `if (ppix->drawable.bitsPerPixel < 32)` followed by
    `planemask |= ~0u << ppix->drawable.bitsPerPixel;`. This removes both
    a negative signed shift and a shift by the type width. The masked-copy
    model golden otherwise loses the planemask under optimization. Upstream's
    32-bpp ROP refusal and 16-bpp ROP/pattern paths are preserved. No other
    line changes, and the donor checksum remains unchanged.
12. `ciuki/native_drmmode.c` (fx-gpumerge round 3, merge of fx-r300): the
    server has one event loop for every KMS DDX (`xddx/events.c`
    `xddx_dispatch`, X server 1.7.7 `os/WaitFor.c` order), which passes the
    wakeup handlers its native descriptor-token set (`xddx_events.h`
    `struct xddx_fd_set`; a provider's DRM file token is not a select bit
    position). Before including the original unit the wrapper defines
    `fd_set` as that record and `FD_ISSET` as `xddx_fd_isset`, so the
    unchanged `drmmode_wakeup_handler` (`fd_set *read_mask = p;
    FD_ISSET(drmmode->fd, read_mask)`) tests the token set; both macros are
    undefined after the include. The port's DRM file is a general socket
    (`AddGeneralSocket`, unchanged) of the server's libdrm personality
    (`xddx/drm.c`), reported readable each pass (its reads are
    nonblocking; EAGAIN means no event), as the earlier native dispatch did.
    The ATI port's generated `drmmode_display.c` makes the same two
    substitutions in its source view (xf86-video-ati `ciuki/generate.py`).
13. fx-nvops native cursor integration changes platform glue only. The
    port's `nouveau_ddx_start` no longer overrides `HWCursor`; original
    `nv_driver.c:777-791,1186-1215` and
    `drmmode_display.c:380-439,1242-1251` register and run the complete KMS
    cursor path. Private port wrappers invoke the common X server's
    image/colour/move/show functions. `nv2d/ddx_cursor.h` converts native
    32x32 bitmap order and framebuffer colours for both retained DRM
    personalities; it contains no GPU programming. The shared
    `xddx/cursors.c` validates the CRTC graph at registration independently
    of `vtSema`, matching original cursor initialization during ScreenInit;
    runtime callbacks/reload keep their active-VT requirement. The native
    module import allowlist names the four new wrappers explicitly.
    Both typed DRM transports retain non-retry MODE_CURSOR errors discarded
    by the original void callbacks. Image/move/show wrappers reject a
    fault/expired engine before entry and propagate any fault raised by the
    request. Raw EINTR/EAGAIN keep the shared libdrm core's bounded retries.
    No original release byte or generated-source patch is changed.
    NVIDIA.CKM includes this common port with or without the optional NV61
    backend. Only its NV61-specific native transport `ddx/drm_linux.c` is
    omitted for the v3.3-only profile; the full original DDX/private libdrm
    and `ddx_vieux.c` remain. Common credits/notices follow that composition.

14. fx-nvops rotation connects the port's driver_render hook to the common
    server's existing Render service. Original drmmode_display.c:295-360,
    443-522 and the complete server xf86Rotate.c view own all rotated
    BO/FB/shadow/modeset/redisplay/destruction operations. NV30's original
    transformed-picture upload (nv30_exa.c:295-317) requires the full
    TEX_MATRIX stripe (hwdefs/nv30-40_3d.xml.h:213-215,542-544). The existing
    verifier generator expands its 8x16 coefficients for Rankine only;
    draw-time BO/texture/target/notifier checks are unchanged.
15. G3, nv2d/ddx/build.py checked_nv30_exa: an exact-context generated view
    changes card_repeat = 3 (repeatNone) to 4, CLAMP_TO_BORDER. The pinned
    class header names 3 CLAMP_TO_EDGE and 4 CLAMP_TO_BORDER
    (nv30-40_3d.xml.h:1737-1738,1753-1754). The original already supplies a
    zero border colour. With the original constant, an actual NV34 90-degree
    rotated root incorrectly extends its last row into the outside region.
    Interior/outside pixel checks detect this independently; the NV40 path
    already selects the border mode. No other original drawing logic changes.
    Every pristine SHA256SUMS entry remains unchanged.

16. G4, nv2d/ddx/build.py checked_nv10_exa: an exact-context generated view
    selects the NV10 class header's CLAMP_TO_BORDER for nonrepeating
    pictures, preserving edge clamping for the original 1x1 repeating case.
    Original nv10_exa.c:389-390 always selected CLAMP_TO_EDGE; its own
    hwdefs/nv10_3d.xml.h:904-913 defines both modes. The original matrix,
    texture, combiner and quad emitters remain whole. The full-driver
    pixel oracle checks rotated interior/outside pixels through a dedicated
    bounded Celsius quad model, as well as NV04's complete pixman fallback.
    Production server composition and all pristine donor hashes are unchanged.

17. `ciuki/native_drmmode.c` (fx-intelops round 4, EDID ownership audit):
    `drmmode_output_get_modes` hands `xf86InterpretEDID` the data of the
    libdrm EDID property blob it keeps, and frees that blob itself
    (`drmModeFreePropertyBlob` before each re-probe and in
    `drmmode_output_destroy`). The shared `xf86OutputSetEDID`
    (`xddx/crtc.c`, "balanced raw EDID cleanup") frees the `rawData` of the
    record it replaces or drops, so both freed one block: on the second
    probe of a connector with an EDID and in `xf86OutputDestroy` after the
    destroy hook. The wrapper defines `xf86InterpretEDID` as
    `xddx_interpret_edid_blob` (`xddx/edid.c`) around the include: the
    pristine parser receives an owned copy of the whole blob (libdrm
    allocates blob data as one X heap block of the property length), the
    driver's blob stays the driver's. The macro is undefined after the
    include; no line of the original unit changes. The ATI port's generated
    `drmmode_display.c` and the Intel UXA `config.h` make the same
    substitution.
18. `ciuki/native_driver.c` (fx-intelops round 5, N-DRIMASTER):
    `NVPreInitDRM` (nv_driver.c 558-589) calls `DRIOpenDRMMaster` and
    `DRIMasterFD`. The
    shared server now compiles xorg-server 1.7.7 `hw/xfree86/dri/dri.c`
    whole, whose `DRIOpenDRMMaster` also creates the DRI1 lock SAREA
    (`drmAddMap(..., DRM_SHM, DRM_CONTAINS_LOCK, ...)`, dri.c 247-260).
    Linux 6.1 serves `DRM_IOCTL_ADD_MAP` only with `CONFIG_DRM_LEGACY` and a
    `DRIVER_LEGACY` or `DRIVER_KMS_LEGACY_CONTEXT` driver (drm_ioctl.c
    `DRM_LEGACY_IOCTL_DEF`; nouveau_drm.c sets the latter only under
    `CONFIG_NOUVEAU_LEGACY_CTX_SUPPORT`); the linuxdrm layer builds neither
    (`linuxdrm/device.c`). The wrapper defines the two names as the
    server's KMS master open (`xddx_kms_open_master`, `xddx_kms_master_fd`,
    `xddx/drm.c`: drmOpen by name and bus id, then `drmSetMaster`, the
    master this DDX had before round 5) around the include; the macros are
    undefined after it and no line of the original unit changes.
    Consequence (fx-nvfslife, 2026-12-22): a nouveau screen never runs the
    1.7.7 `DRIOpenDRMMaster`, so its DRI1 entity private (`DRI_ENT_PRIV`,
    created at dri.c 279-289) does not exist, and dri.c's `DRIMasterFD`,
    `DRIMasterSareaPointer` and `DRIMasterSareaHandle` (dri.c 130-146, no
    check, as upstream) must not be called for it. Code outside the DDX that
    needs the screen's master calls `xddx_kms_master_fd`, as the DDX does.
    The fx-intelops merge left two host-fixture calls to the DRI1
    `DRIMasterFD` (`tests/host/nouveau_ddx_rotation.h`,
    `nouveau_ddx_vieux_client.c`); they now call `xddx_kms_master_fd`, and
    `nv2d/ddx/build.py` `dri1_master_references` makes the host builds (the
    production runtime link in `test_nouveau_ddx.py`, which compiles the
    same sources as NVIDIA.CKM, and both host model builders) refuse an
    object other than dri.c's that references one of the four DRI1 master
    names; the kernel module build itself does not run the check. No
    upstream line changes.

The shared native libdrm core now owns `drmModeRmFB` as well. Rename only
the original included unit's unused definition to
`nouveau_ddx_unused_rmfb`; DDX callers bind the shared upstream wrapper.
The included pristine libdrm 2.4.110 source and all device behavior stay
unchanged. Pre-collection nm checks must detect any other shared definition.
