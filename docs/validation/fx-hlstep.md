# fx-hlstep: Half-Life leaves Training on the first step (Savage command buffer refused, -EINVAL)

Directive: `docs/directives/fx-hlstep.md` (2026-12-05). Base: `wt/beta-img53L` 467ff09a3 (package upd13k).
Evidence: trial machine, upd13k, boot 131, hl.exe = pid 27. The netlog and the disk log are private
(`legacy/local/`); only numbers of CiukiOS's own records are given here. Nothing in this lane ran on the
trial machine or in QEMU: the cause below is derived from the sources and reproduced on the host with the
real Mesa driver and the pinned Linux verifier.

## 1. Sources

| Source | Read for |
| --- | --- |
| Mesa 7.11.2, `MesaLib-7.11.2.tar.bz2` (https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2, SHA-256 in `third_party/mesa-7.11.2/UPSTREAM.json`), vendored in `third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/` | `savagestate.c` `savageUpdateRegister_s4`/`_s3d`, `savageEmitChangedRegs`, `savageEmitContiguousRegs`, `savageEmitOldRegs`, `savageEmitOldState`; `savageioctl.c` `savageFlushCmdBufLocked` (the fatal `cmdbuf ioctl returned`, `exit(1)`), `savageFlushVertices`; `savageioctl.h` `savageAllocCmdBuf`, `savageAllocVtxBuf`, `savageAllocElts`; `savage_xmesa.c` `savageGetLock` (`lostContext`); `savagetex.c` `savageUpdateTextureState_s4`, `savageUpdateTex0State_s4`, `savageSetTexImages`, `savageUploadTexImages`; `savagetris.c` `savageRenderStart`; `savagerender.c` |
| Linux v6.1.100 `drivers/gpu/drm/savage/` (https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage?h=v6.1.100), vendored in `third_party/linux-savage-drm/` (`UPSTREAM.json`, `SHA256SUMS`, `PATCHES.md`) | `savage_state.c`: every `-EINVAL` of `savage_bci_cmdbuf`, `savage_dispatch_state`, `savage_verify_state_s3d`/`_s4`, `savage_verify_texaddr`, `savage_dispatch_vb_prim`/`_vb_idx`/`_dma_prim`/`_dma_idx`, `savage_dispatch_clear`, `savage_dispatch_swap`, `savage_dispatch_draw`; `savage_bci.c` `savage_dma_alloc`, `savage_fake_dma_flush`; `savage_drv.h` `BEGIN_DMA`, `DMA_FLUSH` |
| This repository | `src/kernel/drivers/video/s3savage/mesa_drm.c` (the port's own checks, staging, the faked-DMA flush), `savage3d_owner.c` (`mesa_control_run`, host hooks), `owner.c` (`drm_validate`, `savage2d_drm_queue`), `savage3d.c` (`mesa_queue`), `sdk/mesa/drivers/savage/savage.c` (`savage_command`), `savage_wire.c` |

## 2. What the records of boot 131 allow

The refused control is a `DRM_SAVAGE_BCI_CMDBUF` by reference (28-byte record, no skipped vertex prefix),
error -22, the first refused control of the client; the program then ends with exit code 1.

- The verifier's refusal counter is 1, so the control reached `mesa_drm_ioctl` (the wire layer's own
  argument checks do not count there).
- The refused buffers whose prefix reached the engine: 0. Every command buffer of this client begins
  with a STATE command that emits words (section 3), so a check that refuses a *later* command would
  have flushed that prefix and counted 1. The refusal therefore came before upstream's walk, or on the
  buffer's first command.
- The faked-DMA flushes handed to the owner (1599) equal the owner's submit calls (1599): no call of the
  transport failed, in this control or before. The refusal is not a transport fault.
- Before the walk the port refuses only a buffer above its bounds, a clip rectangle outside the drawable
  or a stride above 10 dwords. Mesa cannot produce any of them here: one full-screen clip rectangle
  (`savage.c`, or its intersection with the scissor, `savageIntersectClipRects`), 1024 command units
  (`SAVAGE_CMDBUF_SIZE`), a 64 KiB vertex buffer, at most 10 dwords a vertex (`savageRenderStart`).

What is left is the buffer's first command, a STATE, refused by upstream's own check.

## 3. Cause

Three facts combine.

1. **Mesa keeps a copy of the engine's registers for a lost context.** After every flush,
   `savageFlushCmdBufLocked` writes `savageEmitOldState` at the base of the empty command buffer: one
   STATE command holding `imesa->oldRegs` (Savage4 set 0x1e..0x39; Savage3D set 0x18..0x1c and
   0x20..0x38). The next flush sends the buffer from that base only when the context was lost in between
   (`lostContext`, set by `savageGetLock` when `sarea->ctxOwner` is not this context), otherwise from
   behind it.
2. **`oldRegs` is not always a register state.** `savageUpdateRegister_s4` (and `_s3d`) set
   `oldRegs.texAddr[n] = 0xffffffff` when the texture state is dirty and the address did not change, so
   that `savageEmitChangedRegs` emits the address again ("to flush texture caches"). The marker stays
   until `savageEmitContiguousRegs` reaches that register. `savageEmitContiguousRegs` first calls
   `savageAllocCmdBuf`, which flushes a full command buffer (`savageFlushCmdBuf`) and so runs
   `savageEmitOldState` while the marker is in `oldRegs`: the saved lost-context state then holds
   `texAddr = 0xffffffff` with the texture unit enabled.
3. **On CiukiOS the context is lost at every ioctl.** `sdk/mesa/drivers/savage/savage.c savage_command`
   (fx-q3mesa2) clears `ctxOwner` and the lock word after each ioctl, because the kernel returns the
   engine to the 2D owner between submissions; every command buffer is therefore sent from its base and
   begins with the saved state.

So the buffer that follows a command buffer which filled during a register update begins with
`STATE 0x1e..0x39` carrying `texAddr0` (or `texAddr1`) `= 0xffffffff`. Linux `savage_verify_texaddr`
(`third_party/linux-savage-drm/savage_state.c:95`) refuses it: `bad texAddr0 ffffffff (reserved bits)`,
`-EINVAL`, as the first command, with no word emitted. `savageFlushCmdBufLocked` prints
`cmdbuf ioctl returned -22` and calls `exit(1)`.

This is a defect of upstream Mesa that Linux shares; there it needs another DRI client or the X server to
take the lock exactly between those two flushes, which is rare. The port's glue makes that condition
permanent, so the defect only needs a command buffer that fills in `savageEmitChangedRegs` while a marker
is pending. A marker is pending whenever the texture state was revalidated and a unit kept its texture
(another texture environment, the other unit's texture changed, an image uploaded in place), and a frame
of many small surfaces with a state change each fills the 1024 command units before the 64 KiB vertex
buffer. The records cannot show which draw of the frame it was (no text named the check; section 5 adds
it); they show the result this sequence has and no other path was found that has it (section 2). None of
the port's own checks is involved, and neither are the lanes named in the directive (fx-q3cpu2 prefix
skip and bounds, fx-q3submit queue, fx-q3scanout front plane): the buffer is refused on its first
command, before any of them runs.

Host reproduction with the unmodified `savagestate.c` (hash as `UPSTREAM.json`), the real Mesa driver,
`savage.c` and the pinned verifier (`tests/host/mesa_savage_test.c lost_context_state`): the new refusal
record reads `site=savage_verify_texaddr line=95 at=0 ... words=0 text="bad texAddr0 ffffffff (reserved
bits)"`, Mesa prints `cmdbuf ioctl returned -22` and the process exits with code 1: the trial machine's
error, counters and exit code.

## 4. Fix

`third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savagestate.c savageEmitOldRegs`: where the saved
copy would hold the marker for a texture address register (Savage4 0x22 and 0x23, Savage3D 0x1a) it holds
`regs.texAddr` instead. The marker is set only while `oldRegs.texAddr == regs.texAddr` and `regs` does not
change inside `savageUpdateRegister`, so that value is the one the engine has. `oldRegs` itself keeps the
marker, so the register update still emits the address after the flush, as upstream intends.

Decisions:

- The refusal stays (driver rules 2 and 3): Linux refuses `0xffffffff`, and so does the port. Mesa's
  exit on a refused command buffer stays as well.
- The fix is in Mesa's file, not in the glue: the saved state is wrong at its source, for every reader.
  It is one hunk, listed in `docs/validation/fx-mesasavage.md` ("Upstream Mesa modifications").
- Class: the saved lost-context state is the only place where Mesa's savage driver stores a non-register
  value in a register copy (`0xffffffff` appears only in `savageUpdateRegister_s4`/`_s3d`); all three
  registers are covered. Of the other families' glue, r128, mach64 and unichrome also lose the context at
  every ioctl, but their drivers re-emit from the current state and keep no saved copy
  (`lostContext`/`oldRegs` exist only in the savage driver).

## 5. Diagnostic records (diagnostic only, driver rule 1)

Linux names the refusing check in the kernel log (`DRM_ERROR`); the port dropped that text. Now:

- `mesa_drm_port.h`: `DRM_ERROR` records upstream's text with its function and line in the port's refusal
  record (`mesa_drm.h struct mesa_drm_refusal`).
- `mesa_drm.c`: every refusing check of the port names itself and its offending values (`refuse`): the
  wire layer (`wire_ref`, `wire_record`, ...), staging (`stage_bounds`, `stage_null`, `stage_read`,
  `stage_memory`), the per-buffer checks (`buffer_stride`, `buffer_vertex_bytes`, `buffer_clip_rect`),
  STATE (`state_range`, `state_palette`), draws (`draw_skip`, `draw_targets`, `draw_index`, `draw_vertex`,
  `texture_location`, `texture_heap_absent`, `texture_footprint`, `texture_host_use`, `texture_size`,
  `texture_format`, `texture_levels` and their `_s3d` forms, `draw_plane`, `front_draw_flush`,
  `front_draw_leave`, `front_draw_hook`), CLEAR and SWAP (`clear_front_hook`, `clear_plane`,
  `swap_front_hook`, `swap_plane`), the transport (`fake_flush_page`, `fake_flush_bound`, `host_submit`,
  `host_submit_more`, `bci_write`, `bci_words`, `client_failed`). The first check that refuses a control
  wins; `unnamed` would mean a path without a name.
- `third_party/linux-savage-drm/savage_state.c`: three calls of `ciuki_savage_command` note the command
  header being dispatched (`PATCHES.md` item 7); no check and no emitted word changes.
- `savage3d_owner.c mesa_control_run`: after the existing `[3d] mesa control_error` record, for the first
  four refused controls of a client and every 256th:

  ```
  [3d] mesa refusal count= command= error= site= line= words= text="..."
  [3d] mesa refusal-buffer count= at= header=xxxxxxxx:xxxxxxxx cmd= prim= skip= count= start= size= vb_size= vb_stride= nbox= prefix=
  ```

  `site`/`line`: the refusing function (upstream's with its line in `savage_state.c`, the port's with line
  0); `text`: upstream's `DRM_ERROR` text or the port's values; `words`: what the control had handed to
  the engine; `at`: the refused command's index in 64-bit units (-1 before the walk); `header`: its two
  words, decoded as a draw (a STATE reads global, count and start in the prim, skip and count places);
  `size`, `vb_size`, `vb_stride`, `nbox`, `prefix`: the buffer.

Nothing is formatted on an accepted control; the only cost there is one pointer store per command.

## 6. Tests

`tests/host/mesa_savage_test.c` (run by `tests/host/test_mesa_savage.py`, ASan/UBSan):

- `lost_context_state`: real GL through the complete Mesa driver, `savage.c` and the pinned verifier. The
  command buffer is filled to one free unit, the texture environment changes with the same textures bound
  and a triangle is drawn: the buffer flushes inside `savageEmitChangedRegs`. The test reads the next
  buffer's saved state (it must hold the addresses the engine has), and requires no refusal and both
  triangles drawn. It runs for all seven chip classes in both pixel formats (`mesa_savage_family.inc`:
  Savage3D set on chipsets 1-2, Savage4 set on 3-7, one unit) and for the SuperSavage with two units.
  With the unmodified `savagestate.c` the binary ends with `cmdbuf ioctl returned -22`, exit code 1.
- `refusal_records`: the refused buffer shape itself (first command the whole Savage4 state, unit enabled,
  `texAddr0 = 0xffffffff`): refused with -22, no word emitted, the record names
  `savage_verify_texaddr` and upstream's text; then a clip rectangle outside the drawable, a non-finite
  vertex behind an accepted STATE, an upstream draw check and a texture footprint outside the heap, each
  with its site, command index and header; accepted buffers leave the record alone.

`tests/host/savage3d_owner_test.c` (run by `tests/host/test_render3d.py RenderTests.test_owner`): the
production owner and DRM transport. Variant 92 sends the refused buffer shape as the lease's client:
`-EINVAL`, no word on the engine, the two `[3d] mesa refusal` records with the upstream text, the command
index and header and the buffer's sizes (each within the 254 characters of a log line), and the client's
next frame is accepted. Variant 74: an unknown command is named `site=wire_command`; the AGP gate's own
refusal, which never reaches the verifier, adds no record.

Results are in the lane report (`build/codex/hlstep-report.md`).

## 7. To confirm on the trial machine

- Half-Life: Training, walking through the course, no `[3d] mesa control_error` record; the close record
  with `rejected=0 control_errors=0`.
- If a control is ever refused again, the two `[3d] mesa refusal` records name the check; a
  `site=savage_verify_texaddr` with `ffffffff` would mean this defect is not closed.
- Quake III and the desktop's animation client use the same driver and path: their close records keep
  `rejected=0`.
