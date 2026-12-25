# i810 DRM module, complete (fx-intelops round 3 item 3)

Status: implemented and host-tested on 2026-12-19 in
`src/kernel/drivers/video/i810/i810_drm`; not linked into INTEL.CKM yet
(section 6). Directive: `docs/directives/fx-intelops.md` round 3 item 3.

## 1. Scope and sources

The i810, i810-DC100, i810E and i815 (PCI 8086:7121, 7123, 7125, 1132; the
module's `i810_PCI_IDS`) render 3D through a DRI1 stack: the X server's DDX
(xf86-video-intel 2.21.15 `src/legacy/i810/i810_dri.c`) sets up maps, AGP
memory, DMA buffers and the LP ring, and the kernel DRM module (Linux
`drivers/gpu/drm/i810`) hands buffers to Mesa 7.11.2's i810 driver and
dispatches them on the ring the DDX shares. This document covers the kernel
module.

Primary sources, all read for this work:

- Linux stable v6.1.100 `drivers/gpu/drm/i810/i810_dma.c`, `i810_drv.c`,
  `i810_drv.h`, `include/uapi/drm/i810_drm.h` (pinned in
  `third_party/linux-dri1-drm/i810`, original SHA-256 in `SHA256SUMS`).
  The module last shipped in v6.2.16 with identical bytes and was removed in
  v6.3 by commit cab18866feade5ffa0cadc5e632528b2050e8e28.
- Linux v6.1.100 legacy DRM core, restated in `services.c`:
  `drm_bufs.c` (drm_map_handle 90-140, drm_addmap_core 147-378,
  drm_legacy_findmap 393-402, drm_legacy_addbufs_agp 718-878),
  `drm_dma.c` (setup, takedown, reclaim 44-178), `drm_lock.c`
  (drm_lock_take 59-93, transfer 108-121, lock_free 123-150, drm_legacy_lock
  164-247, drm_legacy_unlock 257-274, idlelock 290-326, i_have_hw_lock
  329-337, lock_release 339-353), `drm_legacy_misc.c` (drm_legacy_setup
  57-73, drm_legacy_dev_reinit 77-99), `drm_agpsupport.c`
  (drm_legacy_agp_init 384-412, drm_legacy_agp_clear 427-449),
  `drm_memory.c` (ioremap/ioremapfree 110-138), `drm_pci.c`
  (drm_legacy_pci_agp_destroy 123-131), `drm_file.c` (drm_file_free
  245-290, drm_lastclose 451-461), `drm_ioctl.c` (drm_ioctl_permit
  531-553), `include/drm/drm_legacy.h` (LOCK_TEST_WITH_RETURN 194-203).
- xf86-video-intel 2.21.15 `src/legacy/i810/i810_dri.c` (I810InitDma 87-140,
  I810DRIScreenInit maps/AGP/buffers 375-845), `i810_common.h`
  (I810_DMA_BUF_NR 256, I810_DMA_BUF_SZ 4096), `i810_ring.h` (the DDX's
  QWord tail check).

## 2. Structure

`module.c` includes the in-tree `i810_dma.c` and `i810_drv.c` without
`CIUKI_DRM_PORT`, so every upstream function is compiled: freelist in the
hardware status page, buffer mapping, DMA init/cleanup, ring waits, state
verification as emitted, vertex/clear/swap/flip/XvMC dispatch, quiescence,
reclaim, overlay, load/lastclose/preclose, the 15-entry ioctl table and
`i810_init`. Every change to those files is listed in
`third_party/linux-dri1-drm/i810/PATCHES.md`.

`include/ciuki_i810_linux.h` declares the Linux 6.1 kernel and DRM-core
names the module uses; the module's angle includes resolve to one-line
headers in `include/` that include it. `services.c` implements them over the
owner platform of `ci810_drm.h` (MMIO mapping, aperture, page allocator,
ioremap, clock, delay, logging). `build.py` links both units into one
relocatable object whose only globals are `ci810_*`.

## 3. Lifecycle (Linux order)

- `ci810_create`: module init once (`i810_init` registers the driver and
  its PCI table through `drm_legacy_pci_init`), then `i810_driver_load`
  (AGP head from the owner's aperture, `pci_set_master`) when the device is
  in that table.
- First open runs `drm_legacy_setup` (DMA setup). One master file (the
  owner or in-kernel DDX: authenticated, master, the only CAP_SYS_ADMIN
  caller); client files are authenticated, not master. Each file gets a
  context handle above DRM_KERNEL_CONTEXT.
- Close runs `drm_file_free`'s order: `i810_driver_preclose` (page flip
  restore, idlelock, buffer reclaim), `drm_legacy_lock_release`,
  `drm_legacy_reclaim_buffers`, then the file's buffer views are unmapped.
  After the last file: `i810_driver_lastclose` (DMA cleanup),
  `drm_legacy_dev_reinit` (AGP clear, DMA takedown) and the maps.
- Deviation: maps are removed at lastclose, not when the master goes away
  (`drm_legacy_master_rmmaps`), so a client never sees a freed SAREA or
  register map that `dev_private` still points at.

## 4. D5 admission and the buffer mapping

Linux maps each granted DMA buffer into the client (`vm_mmap` with the
file's `f_op` switched to `i810_mmap_buffers`, `io_remap_pfn_range` of the
AGP pages), and the hardware executes that memory as a protected batch.
Under D5 a client mapping of memory the GPU executes is not admissible. The
module's code path is kept: `vm_mmap` runs `i810_mmap_buffers` on a vma
whose pages are a kernel staging view, and `io_remap_pfn_range` records the
device range the view stands for (inside the aperture only). GETBUF's
`virtual` is that view.

At `I810_VERTEX`, before the upstream ioctl runs, the glue admits the
buffer and copies the view into the DMA buffer:

- the buffer belongs to the calling file (Linux dispatches any index);
- content (`used` 1..4096) is dispatched only from a mapped buffer with a
  live view of exactly that buffer, a whole number of dwords, at least 8
  bytes and at most the buffer size (Linux re-dispatches stale content and
  writes a malformed header for 1..7 bytes);
- `used` outside 1..4096 dispatches nothing, as upstream.

The batch is then the kernel-written `GFX_OP_PRIMITIVE` header (word 0),
vertex data inside that packet, and the zero pad: no other opcode reaches
the hardware from a client. Ring state comes from the SAREA through the
upstream verifier (context and texture words must be single-dword 3D state;
the destination must be the front or back buffer) or is generated by the
module (clear, swap, flip, flush). `I810_MC` (XvMC batches) is master-only
(`DRM_MASTER|DRM_ROOT_ONLY`); its content is the master's.

Other admissions where Linux would dereference unset state or misbehave:
ioctls before `I810_INIT` or without a SAREA are refused (-EINVAL); a
second `I810_INIT_DMA_1_4` is -EBUSY (Linux leaks the first); the SAREA
private offset must fit the SAREA; the ring size must be a power of two of
at least a page (`tail_mask`); at most 1018 buffers (the freelist of 1019
ends past the status page); after a cleanup the stale buffer mappings are
forgotten so a failed init cannot unmap them twice; a buffer whose kernel
mapping failed is never dispatched. `ci810_unlock` frees the lock only for
the context that holds it, when no other file owns that context (Linux
frees it for any caller; section 11). The DRM lock is the upstream
algorithm; a contended `ci810_lock` waits within the caller's budget
(-EBUSY after it) where Linux sleeps until a signal.

Bounded waits: `i810_wait_ring` gives up after 3 s without head progress
(HZ 250 jiffies from the owner's clock) and logs "lockup"; the glue then
marks the device lost: every ring ioctl answers -EIO and `ci810_quiescent`
reports it, until lastclose. One upstream fix was needed in the source: the
flip emitted an odd dword count, leaving the ring tail off a QWord (section
"PATCHES" entry for `i810_dma.c:828`).

## 5. The master sequence

`ci810_add_map`, `ci810_add_sarea`, `ci810_agp_bind`, `ci810_add_bufs`,
`ci810_lock` and `ci810_ioctl(DRM_I810_INIT)` are the kernel half of
`I810DRIScreenInit` and `I810InitDma`: register map of the MMIO BAR
(`drmAddMap(MMIOAddr, I810_REG_SIZE, DRM_REGISTERS)`), the SAREA with the
lock, the AGP zones the DDX allocates and binds (`drmAgpAlloc/Bind`), the
back/depth/buffer/ring/texture AGP maps, `drmAddBufs(256, 4096,
DRM_AGP_BUFFER, BufferMem.Start)` and the `I810_INIT_DMA_1_4` record with
the DDX's ring, offsets, pitch and pitch bits. The map tokens are Linux's
(the offset's page on 32 bits). The host test runs this sequence exactly.

## 6. Composition still to do (round 4: 1, 3 and 4 done, sections 8-9; round 6: 2 done, section 11)

1. A libdrm provider for the shared server (`struct xddx_drm_ops` of
   `xddx/drm.c`) that routes the legacy core ioctls (ADD_MAP, ADD_BUFS,
   AGP_ACQUIRE/ENABLE/ALLOC/BIND/FREE, LOCK/UNLOCK, GET_UNIQUE, VERSION) and
   `DRM_COMMAND_BASE + DRM_I810_*` to `ci810_*`, and the legacy libdrm calls
   the DDX uses (`drmAddMap`, `drmAgp*`, `drmAddBufs`, `drmGetLock`).
2. The X server's DRI1 screen (xorg-server 1.7.7 `hw/xfree86/dri/dri.c`)
   and GLX DRI provider in `xddx/`, replacing the refusal in
   `xddx/dri.c:DRIScreenInit`; then `legacy/i810/i810_dri.c` in the legacy
   DDX recipe (`intelddx/build.py`).
3. INTEL.CKM: stage `i810_drm` as a prebuilt object (as `via_drm` for
   UNICHROM.CKM) and give the i810 owner a `ci810_platform` (MMIO, GTT
   aperture, status page, ioremap of the aperture).
4. Mesa 7.11.2 i810 over the module's GETBUF/VERTEX/CLEAR/SWAP/FLIP: a
   client transport that copies the client's SAREA image and the bytes of
   its granted buffer into the kernel view per call, in place of the
   current wire personality (`sdk/mesa/drivers/i810`, `mesa_drm.c`).
5. Hardware qualification on an i810/i815 board.

## 7. Tests

`tests/host/test_i810_drm.py` builds `tests/host/i810_drm_test.c` with
ASan+UBSan (or `--ubsan`) against an i810 model: MMIO register file,
aperture with ring and buffers, status page, and a ring executor that
decodes every dword (an unknown opcode aborts), performs STORE_DWORD_INDEX,
and checks each batch it runs (one primitive covering it, optional zero
pad); the ring tail must stay on a QWord. Cases: probe of the four PCI ids,
master sequence and second X generation, vertex dispatch with state
verification and admission refusals, XvMC batch, clear/swap/flip with
preclose restore and overlay, lock contention/QUIESCENT/close reclaim,
lockup quarantine, and fault injection at every allocation of the master
sequence plus status page and ioremap failures. Then the canonical i686
objects are compiled with `scripts/build_kernel.py` flags, combined by the
recipe (only `ci810_*` exported, undefined only memcpy/memset/stack
protector), frames at most 4 KiB, and audited with the kernel's FPU/SIMD
rule.

## 8. Round 4: legacy core, owner glue, provider (fx-intelops round 4 item 3)

Sources: Linux v6.1.100 `drivers/gpu/drm/drm_ioctl.c` (`drm_ioctls[]`
570-640, `drm_ioctl` 770-860), `drm_bufs.c`, `drm_context.c`, `drm_lock.c`
(`drm_legacy_idlelock_take/release` 290-326), `drm_agpsupport.c`,
`drm_auth.c`, `drm_irq.c` (`drm_legacy_irq_control` 170-175 without
`DRIVER_HAVE_IRQ`), `drm_pci.c` (`drm_pci_set_busid`); libdrm 2.4.110
`xf86drm.c` `drmMatchBusID`; Mesa 7.11.2 `i810context.c` `i810GetLock`
526-533.

- `i810_drm/core.c` (part of the module unit): the core ioctls below
  `DRM_COMMAND_BASE` with Linux's table flags (`ci810_core_ioctl`): version,
  unique (`pci:0000:BB:SS.F` set by SET_VERSION 1.1), magic/auth, maps
  (SHM/lock SAREA, FRAME_BUFFER and REGISTERS inside the device, AGP inside
  bound memory), buffers (AGP only; SG/PCI `-EOPNOTSUPP`, FB `-EINVAL`),
  contexts and SAREA contexts, the DRM lock by context, AGP over the
  owner's bridge (`ci810_agp_ops`), IRQ_BUSID `-EOPNOTSUPP` and CONTROL 0
  (no `DRIVER_HAVE_IRQ`), drawables as `drm_noop`, GEM/PRIME/KMS entries
  `-EOPNOTSUPP`. `ci810_map_address` hands out only `_DRM_SHM` maps (D5).
- `i810/drm_owner.c` (INTEL.CKM): the `ci810_platform` of the display
  transaction (its MMIO and whole-aperture mappings, pinned MM_DMA status
  page, size-headed allocations, TSC clock, `hw_delay_us`, `task_sleep_ms`,
  `klog("[i810-drm] %s")`), AGP forwarded to the transaction's agpgart
  services after its access check, one live owner, the screen record the
  X DRI1 master publishes after I810_INIT, and the i8103d exclusion.
- `i810/drm_provider.c` (INTEL.CKM): `struct xddx_drm_ops` over the owner.
  open matches driver `i810` and the bus id (`pci:` hexadecimal or legacy
  `PCI:` decimal); the first opener without a master is the master
  (`drm_master_open`). ioctl dispatches by `_IOC` number: 0x40-0x9f to
  `ci810_ioctl` with the module's record size, the rest to
  `ci810_core_ioctl`. map returns the SAREA only; read is `-EAGAIN`
  (no events). Every call is refused when the transaction lost authority.
- i8103d exclusion: `i8103d_owner.c` begin takes `i810_drm_exclusive_begin`
  (the module's DRM lock for `DRM_KERNEL_CONTEXT`, then `dma_quiescent`,
  within `VIDEO_WAIT_US`); an enabled LP ring is accepted only when it is
  the module's, drained under that lock; finish restores the LP ring
  registers and HWS_PGA and releases the lock. While borrowed,
  `ci810_ioctl` and `ci810_close` return `-EBUSY` (the provider's close
  retries, bounded); on release the SAREA `ctxOwner` becomes the kernel
  context so the next Mesa client re-emits its whole state. A finish that
  cannot prove the ring restored keeps the module excluded.

- Display transaction (`intelddx/owner.c`): `intel_ddx_owner_begin`
  creates the owner after the agpgart services are admitted and before
  `intel_ddx_open` (MMIO BAR1 mapping, the transaction's aperture alias,
  AGP forwarded to `o->agp`), and sets `services.drm`/`drm_ctx` to the
  provider. `intel_ddx_owner_end` destroys it after the DDX and before
  `ciuki_agp_i81x_handover_end`; an open DRM file or an i8103d borrow
  returns `-EBUSY` and keeps the aperture and its AGP memory lent (retry).
  A second live owner refuses `begin` (`-EBUSY`, rolled back).
- Stop proof (Linux: `i810_driver_lastclose`/`i810_dma_quiescent` run under
  the lock only when no client holds it): `stopped_engine` (the DDX's
  `gpu_quiesce`, reached from `intel_port.c` `release_ready` and
  `driver_timeout_proof`) also requires `ci810_engine_idle` == 0: no buffer
  `I810_BUF_HARDWARE` (dispatched, not retired) and the hardware lock
  free or held by the kernel context or the X master's context; a lost
  device is `-EIO`. A ring timeout of the legacy DDX is therefore cleared
  only when the module's client DMA on the same LP ring has retired and no
  client holds the DRM lock.
- Fault profile: the provider record sets `legacy = true`
  (`xddx_drm.h`, `server.c checked_drm`): the i810 DDX is a DRI1 master
  whose recovery is `LeaveVT` plus the stop proof above, as without a
  provider; the checked profile stays for KMS providers.
- `intel_port.c` registers `driver_abort_start` (`abort_start`): a failed
  start leaves the VT with the DDX's own `I810LeaveVT` only when the screen
  entered it, and refuses (`-EIO`, objects retained) on a latched access
  fault. Without it the weak `xddx_driver_abort_start` returned
  `-EOPNOTSUPP` and a failed `I810ScreenInit` allocation could not be
  cleaned up.

Deviations (CiukiOS, recorded): a record whose size is not the table's is
`-EINVAL` (Linux zero-extends a shorter record); UNLOCK is accepted only for
the holding context when no other file owns it (section 11); the client lock wait is bounded
(`CI810_CORE_LOCK_BUDGET_US`); `ctxOwner` reset after a kernel borrow;
ci810_ioctl/close `-EBUSY` during a borrow; RSTATUS/FSTATUS return their
value as a positive provider result (xddx `drmIoctl` reports it as a
failure; the X server does not issue them).

## 9. Mesa 7.11.2 i810 over the module (fx-intelops round 4 item 3)

`i810/mesa_module.c` (INTEL.CKM) is the client transport the Linux DRI1
model gives a Mesa i810 client: a DRM file of the live module
(`ci810_open`), opened only while the display transaction's module exists
and its X DRI1 master has published the screen record (decision: the
native desktop owner never creates the module). `i810/mesa_drm.c` tries it
first; without a live module (`-ENODEV`) the i8103d path stays as before.
Module clients refuse the native present calls (`-EOPNOTSUPP`): the X
server owns the front buffer and SWAP/FLIP are the module's.

Per call (`i810_mesa_module_control`, the SDK wire `struct cm_i810_wire`
unchanged): the client's DRM lock (`ci810_lock`, bounded), its SAREA image
copied into the shared SAREA keeping the kernel-owned fields (`last_*`,
`pf_enabled`, `pf_active`, `pf_current_page`), and `ctxOwner` handled as
`i810GetLock` (Mesa `i810context.c` 526-533: another context's ownership
marks CTX, BUFFERS and the bound textures dirty); VERTEX is GETBUF, a copy
of the vertex bytes into the granted buffer, then VERTEX with discard;
CLEAR, SWAP, FLIP, GETAGE and FLUSH go to `ci810_ioctl`; the SAREA image is
copied back and the lock released. Texture and plane uploads
(`i810_mesa_module_access`) are bounded to the published texture region
and the front/back/depth planes, under the lock with QUIESCENT, through
the transaction's aperture alias. `sdk/mesa/drivers/i810/i810.c` admits
`DRM_I810_FLIP` (no payload) and copies `pf_active`/`pf_current_page` back.

Deviation (recorded): the vertex bytes are copied into the granted buffer
(the staging copy accepted by the lead) instead of the client writing the
mapped buffer (`drmMap` of the AGP buffers, D5).

## 10. Round 5: the X server's DRI1 module (fx-intelops round 5, 2026-12-20)

Section 6 item 2, server half, done: xorg-server 1.7.7
`hw/xfree86/dri/dri.c` is compiled whole in the shared server
(`xddx/dri.c`, `gen/dri.c.inc`), with `xf86dri.c` and `drimodule.c`
(`xddx/dri_ext.c`). The refusing `DRIScreenInit` and its stubs are gone.
View patches: L3-L5 (`drmSIGIOHandler`'s descriptor read and NEW_CTX),
L6 (`drimodule.c`'s tentative `DRIDRMServerInfo` becomes `extern`) and L7
(the shared ScreenRec `SetCursorPosition` type, in a branch 1.7.7 never
enters); `third_party/xorg-server-headers/PATCHES.md`. The libdrm calls the
module adds (context tags over `xf86drmHash.c`/`xf86drmRandom.c`,
`drmSetServerInfo`, `drmAvailable`) are in the legacy view
(`third_party/libdrm-2.4.110/PATCHES.md`).

Loading follows 1.7.7: `xf86LoadSubModule(scrn, "dri")` and
`LoadSubModule(..., "dri", ...)` run `driModuleData.setup` (loadmod.c
doLoadModule 944-1007) when the server has a DRM provider; `driSetup`
calls `LoadExtension` (loadext.c 47-94, a static list in `xserver.c`),
and the server runs the listed `initFunc`s after the screens' ScreenInit
and before CreateScreenResources (dix/main.c 204-216,
`xddx_init_extensions`). `XFree86DRIExtensionInit` registers XFree86-DRI
only when `DRIExtensionInit` finds a DRI screen of this generation; the
registered built-in extension is then enabled for the bounded native
dispatch (`xddx_extension_dispatch`). `LocalClient` (os/access.c
1120-1150) is TRUE for a client the kernel frontend registered: the server
has no network transport.

`DRIOpenDRMMaster` is 1.7.7's (it creates the lock SAREA with
`drmAddMap(DRM_SHM, DRM_CONTAINS_LOCK)`, which the i810 module serves).
xf86-video-nouveau 1.0.1, a KMS DDX on a DRM layer without
`CONFIG_DRM_LEGACY`, keeps the server's KMS master open
(`xddx_kms_open_master`; its PATCHES.md item 14).

Not done: `legacy/i810/i810_dri.c` in the DDX recipe. With `HAVE_DRI1`
the whole i810 DDX compiles with the kernel flags, but PreInit then gives
`xf86ValidateModes` the DRI1 pitch list {512, 1024, 2048, 4096}
(`i810_driver.c` 516-520). 1.7.7 picks the smallest member at least the
virtual width (xf86Mode.c 1366-1372, `displayWidth` 1024 for 640 and 800
wide modes); the native `xf86ValidateModes` (`xddx/xserver.c`) accepts
only an exact member, so every 640/800 mode fails PreInit
(`test_intel_ddx` model: enter -ENODEV). Cirrus, MGA, S3 ViRGE and Trident
pass pitch lists through the same rule, so the change belongs to the
shared server and is a lead decision (report R5 decisions). The GLX DRI
provider and the end-to-end i810 OpenGL test (section 6 items 2 and 4
through a live X master) follow it.

## 11. Round 6: the live DRI1 master and its publication (fx-intelops round 6, 2026-12-20)

Section 6 item 2, DDX half, done. With xorg-server 1.7.7's line pitch rule
in the shared server (lead decision R5-3, `docs/design/xddx.md` "Round 6"),
`legacy/i810/i810_dri.c` is in the i810 DDX recipe (`intelddx/build.py`
UPSTREAM; that recipe and `intelddx/owner.c` are not staged in INTEL.CKM,
see the end of this section) and `ciuki/config.h` defines `HAVE_DRI1`, `HAVE_DRI_H`,
`HAVE_SAREA_H`, `HAVE_DRISTRUCT_H` (configure.ac 410-441) and `NDEBUG`
(492-499; the freestanding profile has no `assert.h`, as ATI's config.h).
PreInit gets the DRI1 pitch list {512, 1024, 2048, 4096}
(`i810_driver.c` 516-520): 640 and 800 wide modes run with `displayWidth`
1024, as on Xorg. The built-in `dri` module loads at server start (1.7.7
ModuleDefaults), so `I810DRIScreenInit` finds `drmAvailable` (179) and
DRI is on by default (`i810_driver.c` 347-349).

Live master. `I810DRIScreenInit` runs 1.7.7's `DRIScreenInit` over the
provider: the lock SAREA (`DRM_SHM`, `DRM_CONTAINS_LOCK`), the server's
context (`drmCreateContext`), `DRILock` (dri.c 503-526), the SIGIO handler
(`xddx/events.c`, section "Round 6" of xddx.md), then `I810_INIT` with the
front, back and depth in DRM system memory (`drmAgpAlloc`/`drmAgpBind`,
`sysmemHandle` bound at aperture offset 0, i810_dri.c 476-481, 567-575):
with DRI the DDX does not call `I810AllocateGARTMemory`, so its
`GttBound` stays 0. `intel_port.c` `front_descriptor` accepts that front
(`sysmemHandle` bound at 0, the front within `SavedSysMem`) and keeps the
`GttBound`/VramKey proof for the non-DRI layout.

Request boundary. Xorg holds the DRM lock only while it dispatches (wakeup
and block handlers, dri.c 1619-1691). Every `intel_port.c` entry is one
native request (`REQUEST`: `xddx_request_begin`/`xddx_request_end`), so
the X server's context takes the lock, swaps in (`I810DRISwapContext`,
`DRI_HIDE_X_CONTEXT`, i810_dri.c 985-1009: `LockHeld`, `I810RefreshRing`)
and releases it at the end; the first boundary releases the lock
`DRIScreenInit` took. While a client holds the lock past the module's
bounded wait, the entry returns `-EBUSY` (deviation: Xorg sleeps in
`drmGetLock`).

Stop proof and unlock (module changes, Linux 6.1.100 references):

- `ci810_engine_idle` counts as the X server's every context of the master
  file (its own and those `drmCreateContext` added, `ctx[].tag`), not only
  the file's first context. A held lock whose context no file owns is a
  client's only when a client file took it through `DRM_IOCTL_LOCK`
  (`lock.file_priv`; `DRM_LIGHT_LOCK` leaves it as it was).
- `ci810_unlock` (`c_unlock`) admits the holding context when no other file
  owns it. 1.7.7 `DRICloseScreen` destroys the server's context
  (`DRIDestroyContextPriv`, `drmDestroyContext`) before its `drmUnlock`;
  refusing that unlock left the lock held by a dead context. Linux
  `drm_legacy_unlock` (drm_lock.c 257-274) frees it for any caller; the
  remaining deviation refuses only an unlock of a context another file
  owns.

Publication (the GLX DRI provider's screen record). 1.7.7's GLX DRI
provider (`glx/glxdri.c` `__glXDRIscreenProbe`) learns the screen from
`DRIQueryDirectRenderingCapable`, `DRIOpenConnection` (the SAREA handle)
and `DRIGetDeviceInfo` (the DDX's `I810DRIRec`). CiukiOS has no GLX
extension module: Mesa runs in the Win32 client through
`i810/mesa_module.c`, so `intel_port.c` `intel_ddx_dri_screen` makes the
same three calls (the record must be `sizeof(I810DRIRec)`, its offsets and
sizes inside the aperture) and `intelddx/owner.c` publishes the result
with `i810_drm_owner_publish` after `intel_ddx_enter`: width, height, cpp,
pitch (`fbStride`) and pitch bits (`auxPitchBits`), front/back/depth/
texture offsets, `logTextureGranularity`, the SAREA token and
`sarea_priv_offset`. Without DRI (`-ENODEV`) nothing is published; a
malformed record (`-EIO`) fails `begin`. Context and drawable records: a
Mesa client's context is its DRM file's own (`ci810_open`), and the
cliprects travel in the client's SAREA image through the transport
(section 9), so the server keeps no per-client X drawable record.

Item 3 of section 6 (INTEL.CKM staging) was done in round 4:
`scripts/build_kernel.py` lists `i810_drm` among INTEL.CKM's prebuilts
(`combined("drivers/video/i810/i810_drm/build.py", "i810_drm_", ...)`),
and `i810/drm_owner.c` is its `ci810_platform`. INTEL.CKM links in
`scripts/build_kernel.py`'s module stage (private host build, round 6). In
the module nothing creates that owner yet: only `intelddx/owner.c` calls
`i810_drm_owner_create`/`_publish`, and neither it nor the i810 DDX recipe
(`intelddx/build.py`) is an INTEL.CKM input. INTEL.CKM's i810/i815 display
owner is still the native `i810/driver.c`, with OpenGL through the i8103d
path, so the DRI1 composition below is host-composed only. Staging the DDX
recipe and `intelddx/owner.c` in INTEL.CKM and making the owner the
registered i810/i815 display driver (firmware DDC/monitor wiring, the
DOS/firmware handback through the owner) is open (report R6).

End-to-end host test (`tests/host/intel_ddx_owner_test.c`,
`test_intel_ddx.py` `test_gtt_provider`, both apertures, i810/i810-DC100/
i810E/i815): the DDX enters with DRI (`DRIScreenInit`, provider, ci810,
`I810_INIT`), the published screen is checked (640x480, cpp 2, pitch 2048,
front 0, back past the front, SAREA token); `i810_mesa_module_open` maps
the same layout; 8x4 pixels are written into the back buffer through
`i810_mesa_module_access`, a `DRM_I810_SWAP` with one cliprect blits them
and the ring model runs it; the front holds the pixels; the DDX fills again
afterwards. The lock segment checks that a client holding the lock makes
`intel_ddx_sync` return `-EBUSY`, that `end` keeps the DDX while the lock
is held and succeeds after unlock and close. The host model runs the ring
from `i810_drm_host_delay` as well, since the module writes the ring tail
through its own mapping. Then Mesa 7.11.2 i810 itself
(`sdk/mesa/drivers/i810`, the host library `test_mesa_i810.py` builds) runs
as a client of the module on the published screen
(`tests/host/intel_ddx_owner_mesa.c`): its `cm_display` callbacks are the
client side of the CiukiOS transport (opengl32's `CIUKI_R3D_DRM`, which
`i810/mesa_drm.c` hands to `mesa_module.c` while the module is live), here
direct calls of `i810_mesa_module_control`/`_access` with
`module_transfer`'s plane geometry. A double-buffered RGB565/Z16 context
clears colour and depth (the module's I810_CLEAR into the back and depth
buffers) and swaps (I810_SWAP into the X front); the front holds the clear
colour and the X server draws again afterwards. The Mesa objects enter the
owner binary through a partial link that keeps only
`intel_owner_mesa_frame` global, so Mesa's libdrm personality never meets
the server's. Hardware qualification on an i810/i815 board (section 6
item 5) stays open.

## Round 7: yielding entries and retirement before cleanup (2026-12-20)

Services save the caller's current-device pointer on the entry stack and
restore it on exit. DMA/quiescent/close entries hold `busy` across yielding
delays. A busy entry excludes a second device's yielding entry too; a
second synchronous entry cannot clear the outer pointer. Idle borrowing
reserves exclusion before waiting for a client lock. Unlock clears
`lock.file_priv`; client close therefore cannot release a later server
light lock. Master close resolves its light-lock context before removing
the context records. Published SAREA private storage must be aligned,
after the lock and wholly within its live map; master close/DMA cleanup
withdraws the screen record.

Linux 6.1.100 i810_dma.c 205-240 does **not** restore HWS_PGA or drain
before freeing its status page. Native cleanup and close now require a
bounded original `dma_quiescent` first. A timeout/lost or revoked owner
retains the file, status page, maps and backing and emits no new work on
later close. After the DDX's LeaveVT disabled the LP ring, cleanup uses
the existing independent INSTDONE/GTT and retired-buffer proof instead
of submitting a flush to that disabled ring. The partial-init branch
without ring/status storage needs no GPU retirement. No timeout grants
permission to free DMA-visible memory.

Sources: [Linux 6.1.100 i810_dma.c](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/i810/i810_dma.c?h=v6.1.100),
[DRM master/file ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication).
The upstream translation units remain unchanged; these checks are in
the native entry/lifetime glue.

### Sleeping file references

Both native lock entry points retain their file while a contended wait
can yield. Close returns EBUSY for that waiting file until the call
returns; another file can still unlock. This supplies the platform
lifetime that Linux gets from the ioctl's VFS file reference, rather
than changing the upstream lock algorithm. The regression releases the
holder inside the sleeper, attempts to close the waiting file, then
requires both direct and core lock calls to complete and unlock.
[Linux 6.1 VFS](https://docs.kernel.org/6.1/filesystems/vfs.html#the-file-object)
defines release at the last open-file reference.

## Round 8: isolated native planes and Mesa presentation

Linux v6.1.100 i810_dma.c 595-714 selects device-wide clear/swap targets.
Native module clients now allocate disjoint front/back/depth extents through
that same master's original AGP allocator. Scoped target exchange under the
DRM lock leaves the upstream verification/dispatch unchanged and restores
the master's words/SAREA before releasing the lock. A native allocation tag
refuses master close, DMA reinitialization and AGP removal until its client
has drained and freed it. Errors retain bound storage rather than freeing
an unretired writer. Round 8 staged a per-client RAM image of the whole
texture heap; round 9 removes it (below).

Module WGL PRESENT, PRESENT_PLANE and PRESENT_WINDOW publish the selected
private plane only after QUIESCENT retirement. All rectangles are validated
before any write; RGB565/XRGB8888 publication is CPU platform glue. A client
SWAP never writes the desktop front. The full upstream module's display flip
remains with its master; native offscreen drawables use managed publication.
The host oracle now executes original clear/swap blits against distinct
physical page aliases and checks two clients, the desktop, clipping, selected
planes, conversion, failed shape/bounds and teardown. Real Mesa/GLX startup,
rollback, swap, disconnect and reconnect run through the live DDX master.
Read-only QUERY reads the published metadata without a DRM file, private
storage allocation, GTT mutation or engine work. The actual Mesa capability
context skips native GLX, because a probe has no authenticated client file.

Plane storage follows original I810DRIScreenInit's 16-scanline rounding;
the allocator aligns its start to a whole tile row at the largest original
pitch. Intel's 810 PRM 11.2.7/11.2.9 specifies linear target addresses,
translated through the memory fence table, with 4-KiB and four-times-pitch
alignment. This is the i810 addressing model, independent of later Intel
generations' explicit tiled-surface state. The master's page index is also
saved/restored around private clear/swap commands. AGP callbacks that yield
retain the original ioctl current-device stack and native entry exclusion.

Primary references: [Linux v6.1.100 i810 source](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/i810/i810_dma.c?h=v6.1.100),
[DRM master ownership](https://docs.kernel.org/6.1/gpu/drm-uapi.html#primary-nodes-drm-master-and-authentication),
and retained xorg-server 1.7.7 dri.c and Mesa 7.11.2 i810 sources. The browser
could read DRM documentation but refused the versioned source/archive endpoint;
exact behavior was compared against the repository's pinned bytes.
The original [Intel 810 PRM, order 298026-001](https://downloads.bl4ckb0x.de/download.intel.com/design/chipsets/manuals/29802601.pdf)
is retained online by a mirror of Intel's download tree; sections 11.2.7
and 11.2.9 were available through indexed excerpts.

## Round 9: native client admission and lost cleanup

See the Intel DDX contract's Round 9 for shared state checks, checked target
ownership and unconditional rollback, retained open rollback and independent
lost-device retirement.

Texture heap (round 9 item 14): module clients share the X master's original
AGP texture heap (I810DRIScreenInit's TexMem) as DRI1 clients share it; the
kernel keeps no texel copy and allocates nothing per client for textures.
`mesa_module.c` records the heap's owner. The owner writes and reads it in
place under the DRM lock. A texture access, or a VERTEX with an enabled texel
unit, from another client claims the heap under the QUIESCENT lock (the
previous owner's batches have retired), empties it, so no process samples
another's texels, and answers -ESTALE with nothing else done.
`sdk/mesa/device.c` then writes every 64-KiB granule the process ever
uploaded again from its RAM image (its existing `replay`) and retries the
request, at most four times. This stands in for Mesa's driAgeTextures
kick-out through the shared SAREA texture LRU, which the copied SAREA cannot
share between processes. Cost: one heap clear and one replay per owner
switch; with one GL process there is no switch. Host evidence:
`tests/host/i810_drm_test.c` (claim, in-place owner access, textured VERTEX
refused then run after the replay, no allocation) and
`tests/host/mesa_device_claim_test.c` (device.c replay, nested claim, bound). All changes are native glue;
original Linux translation units remain whole. Production DRI/DIX tests use
real resource registration, server window lookup, private storage and GLX
request paths, including failure, destroy, EXIT and wrong-screen EXIT.

## Round 10: guard scanline and written-granule scrub

Mesa i810's DR3 is width/height, one past the last pixel, while the hardware
maximum is inclusive (G45 PRM Vol. 2 7.3.5.1, the later generation of the
same command; the pinned UXA emitters program width - 1, height - 1). Each
native module client's storage therefore ends with one guard scanline after
its depth plane (mesa_module.c i810_mesa_module_open). The copied
personality's planes keep their 8-KiB gaps. A texture heap claim clears only
the 64-KiB granules written through the module since the previous claim
(kernel bitmap), and the whole heap on the first claim with no client open;
the scrub is a CiukiOS isolation addition (DRI1 clients share the heap
unscrubbed). The Round 9 cost note becomes: one owner switch costs the
previous owner's written granules and the new owner's replay. Details:
third_party/linux-dri1-drm/i810/PATCHES.md, Round 10.

## Round 11: single-entry orphan reap and parked discards

i810_drm_owner_reap (drm_owner.c) closes the orphaned files of failed opens
and refused closes. It is single-entry: a reap entered while another runs
(an orphan's close yields, and the worker preflight or another task's stop
reaps meanwhile) answers -EBUSY, so no orphan is closed or freed twice. It
takes the list whole and parks again each orphan whose close fails, so an
orphan parked during a yield is kept. Linux serializes a legacy driver's
opens and releases under drm_global_mutex (Linux 6.1.100 drm_file.c 52-61,
405-445, 479-496; i810_drv.c 60 declares DRIVER_LEGACY): one release path at
a time is the same rule. i810_mesa_module_discard (mesa_module.c) closes a
module client that an open refuses after creating it and parks it on the
owner's orphan list when that close is refused (an i8103d borrow, a busy
engine); mesa_drm.c's module_open uses it for a refused format and a failed
client allocation. Details: third_party/linux-dri1-drm/i810/PATCHES.md,
Round 11.
