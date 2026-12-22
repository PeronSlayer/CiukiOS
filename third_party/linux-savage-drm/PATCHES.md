# Changes to the Linux v6.1.100 Savage DRM files

`SHA256SUMS` and `UPSTREAM.json` name the unmodified originals (the same bytes are kept in
`build/downloads/linux-savage-drm/`). The vendored copies carry only the changes below; each is
inside `#ifdef CIUKI_DRM_PORT` / `#ifndef CIUKI_DRM_PORT`, so the files still compile as upstream
without the macro. `savage_drv.c` is unchanged. Written for fx-savagefam (2026-11-25), which added
item 6; items 1-5 list the earlier lanes' changes, verified against the originals with
`diff -u build/downloads/linux-savage-drm/<file> third_party/linux-savage-drm/<file>`.

1. **Linux includes and lifecycle excluded** (fx-mesasavage). `savage_bci.c`, `savage_state.c`,
   `savage_drm.h`, `savage_drv.h`: the `<linux/...>`/`<drm/...>` includes are guarded out;
   `savage_drv.h` includes `src/kernel/drivers/video/s3savage/mesa_drm_port.h` instead.
   `savage_bci.c`: `savage_do_cleanup_bci`'s prototype, the freelist (`savage_freelist_init/get/put`),
   `savage_dma_init`, `savage_dma_flush` (command DMA), `savage_driver_load/firstopen/lastclose/unload`,
   `savage_do_init_bci`, `savage_do_cleanup_bci`, `savage_bci_init`, `savage_bci_get_buffers`,
   `savage_bci_buffers`, `savage_reclaim_buffers` and the ioctl table are excluded (the event
   emit/wait ioctls, `savage_dma_reset/wait/alloc` and `savage_fake_dma_flush` stay): the CiukiOS owner
   (`mesa_drm.c mesa_drm_create`, `owner.c`) sets the private state and runs the faked-DMA flush
   through its bounded PIO transport.
2. **Register and BCI access** (fx-mesasavage). `savage_drv.h`: `SAVAGE_READ` reads
   `mesa_drm_read` (the logical event only); `BCI_LOCALS`/`BEGIN_BCI`/`BCI_WRITE` go to
   `mesa_drm_bci_write` (only the event words; anything else is refused by the port). One member,
   `struct mesa_drm *port`, is added to `drm_savage_private_t`.
3. **CiukiOS checks at upstream's dispatch points** (fx-q3cpu round 4). `savage_state.c`:
   `ciuki_savage_state` after `savage_verify_state_s4` in `savage_dispatch_state`;
   `ciuki_savage_draw` in `savage_dispatch_vb_prim` and `savage_dispatch_vb_idx` after upstream's
   own checks.
4. **Lazily zeroed planes** (fx-anim3d round 3). `savage_state.c`: `ciuki_savage_clear` in
   `savage_dispatch_clear`, `ciuki_savage_swap` in `savage_dispatch_swap`.
5. **Swap to the private front plane** (fx-q3swap). `savage_state.c savage_dispatch_swap`: the
   X.Org EXA copy (E2/E3 destination PBD = `front_offset`/`front_bd`, E4/E5 source SBD =
   `back_offset`/`back_bd`, `RECT | DEST_PBD | SRC_SBD_COLOR`, ROP copy) replaces the GBD
   destination, because CiukiOS renders into a private front plane, not the X screen.
   fx-q3scanout (2026-12-04, no code change): `front_offset`/`front_bd` are data the port supplies in the
   DDX's place (`mesa_drm.c mesa_drm_front_target`). For the client of an exclusive full-screen lease they
   name the scanout (offset 0, the linear descriptor), so this same copy writes the screen once a frame as
   upstream's GBD blit does; for every other client they name the private front plane as before.
6. **Savage3D state checks** (fx-savagefam). `savage_state.c savage_dispatch_state`:
   `ciuki_savage_state` after `savage_verify_state_s3d` too, so the Savage3D/MX/IX register set
   gets the same CiukiOS target/texture/palette checks as the Savage4 set
   (`docs/design/savage-family-3d.md` section 4).
7. **The command being dispatched, for the refusal record** (fx-hlstep, 2026-12-05, diagnostic only).
   `savage_state.c`: three calls of `ciuki_savage_command` (`mesa_drm.c`, stores one pointer): in
   `savage_dispatch_draw` for each draw of a group, and in `savage_bci_cmdbuf` where the walk reads a
   command header and again before it dispatches a STATE, CLEAR or SWAP. No check and no emitted word
   changes. `DRM_ERROR` (defined by the port header `mesa_drm_port.h`, not by these files) now records
   upstream's text, function and line in the port's refusal record (`mesa_drm.h mesa_drm_refusal`),
   which the owner writes to the log as `[3d] mesa refusal` where Linux writes the kernel log.
8. **No change for GPU-ordered texture uploads** (fx-hllight, 2026-12-22). These files are
   unchanged. Linux's savage DRM has no texture upload ioctl (a DRI1 client writes the mapped
   framebuffer itself), so the staged copy has no upstream counterpart here: the CiukiOS owner
   (`texture_stage.h`, `savage3d.c savage3d_mesa_stage_upload`) emits the X.Org EXA copy words
   as its own fenced batch, checked by the owner (source in the client's staging ring,
   destination in its card texture heap) and by `owner.c savage2d_drm_validate_chip`, and ends
   it with the same wait-2D-and-3D and event tag as every batch (`savage_bci_emit_event` 179-215
   waits for the engines before the event in the same way).
