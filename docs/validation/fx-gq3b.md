# fx-gq3b: Quake III freeze, memory, AGP/GART and DMA lifetime

Directive: [fx-gq3b](../directives/fx-gq3b.md). Record written 2026-11-21
(date taken with `date`). Follows [fx-gq3](fx-gq3.md). The private trial logs
are read in place; only record fields are quoted here.

Hang: boot 40, identity `dc333585`, commit `1dd6a41d7`; comparison boot 36,
identity `a71d0ddb`, commit `cc274f922`. The machine stopped between about
1224.8 s and 1225.7 s of uptime, inside the first match frame's texture
burst (fx-gq3).

## Sources

- Linux v6.1.100 agpgart, pinned in `third_party/linux-agpgart`
  (`drivers/char/agp/generic.c`: `agp_generic_create_gatt_table`
  `SetPageReserved` 931, `agp_generic_insert_memory` `cache_flush` 1089,
  `agp_generic_alloc_page` `get_page` 1227, `agp_generic_destroy_page` 1259,
  `agp_generic_free_gatt_table` 968; `intel-agp.c`: 82830_HB "830M" ->
  `intel_830mp_driver` 708; `drivers/gpu/drm/drm_agpsupport.c`
  `drm_legacy_agp_free` / `drm_legacy_agp_clear` 427: unbind then free).
- Linux savage DRM (`build/downloads/linux-savage-drm/savage_bci.c`):
  `savage_freelist_get` 248 hands back a DMA buffer only after its age event
  passed; `savage_dma_wait` 355-370 waits for a page's age before reuse.
- Mesa 7.11.2 (`build/downloads/mesa/MesaLib-7.11.2.tar.bz2`,
  `src/mesa/drivers/dri/savage/savagetex.c`): `savageUploadTexImages` 999
  waits for the heap timestamp (`savageWaitEvent`, DRM >= 2.3) or for idle
  (`WAIT_IDLE_EMPTY_LOCKED`, 1036-1048) before an upload overwrites texture
  memory; `savageTimestampTextures` 1731 ages heaps.
- xf86-video-savage 2.3.9 (pinned in `third_party/xf86-video-savage-2.3.9`,
  CiukiOS `ddx.c` `savage_ddx_flip`): the display start is programmed after
  `SavageAccelSync`/EXA `WaitMarker`, by the X server holding the hardware.
- Windows 98 Resource Kit (`build/rskt`): no AGP/GART page-lifetime rule
  beyond the contained-failure model already cited by fx-agpport.

## Candidates

| # | Candidate | Verdict | Evidence |
| --- | --- | --- | --- |
| 1 | Reclaim worker / image cache released under pressure during the burst (fx-dllcache trim, f0-42 reclaim slice) | Ruled out (log) | Snapshots 37-40 (the last at 1200.755 s): `episodes=0 scanned=0 reclaimed=0`, `pressure=0`, zone 2 `free=66343` against `low=3963`; the burst is about 3000 pages. `w32_image_cache_trim` runs only under `ledger_pressure()` (`reclaim.c` `reclaim_pressure_round`). No `[mem] reclaim episodes=`, `[mem] pressure active=`, `spare-trim` or `image-cache trim` record in the whole log. `faults`/`stalls` are demand-fault counters (`reclaim_fault`), not reclaim. |
| 2 | Image cache page lifetime: COW of cached images, shared image pages, EXE from the cache, `VFS_VERSION_PINS` | Ruled out as a GPU input; residual stale-free class now guarded | Image pages are `MM_USER_SHARED` section pages freed only by `section_drop_pages` (no view mapped) and `w32_section_destroy` (refs zero). The GPU never reads them: its only system-RAM input is the AGP heap (row 4). A stale free of a recycled frame that later backs the GART is the remaining path; it now panics with a record (row 5). |
| 3 | Queue-status page (fx-q3msg, new in the range, mapped into Quake III) written after free | Ruled out (code) | `w32_status_map`/`w32_status_unmap` (`sections.c`): writers (`message.c` `status_page`) read `status_frame` with interrupts off; unmap clears it with interrupts off before releasing its reference; the frame is freed only when the section and the mapping extent both drop theirs. |
| 4 | CPU writes AGP or card texture memory while the engine still reads it | Ruled out (code + existing test) | `mesa_transfer` runs `savage3d_mesa_sync` (drain of the retained ring, `savage2d_drm_finish`) before `ciuki_agp_write`, and `savage3d_mesa_transfer` before its VRAM write: stricter than Mesa's heap timestamp and Linux's `savage_dma_wait`. Each AGP write is followed by `wbinvd` (pages are write-back, the device does not snoop). Host: `savage3d_owner_test` variant 74 `agp_sync_violations74 == 0`. The PIO command arena may be reused after posting (the GPU reads VRAM only; the COB is in VRAM, `cob_offset < vram_bytes`). |
| 5 | GART page freed, unbound or recycled while the GATT names it | Not the observed path (no unbind/free before the hang); class closed | Boot 40: `[agp] alloc`, one `[agp] bind ... binds=1 unbinds=0`, no unbind or free afterwards; boot 36 identical up to Quake III's exit. The port's GATT, scratch and bound pages were ordinary `MM_DMA` pages that any stray `pmm_free` could recycle (the PMM detects a plain double free but not a free of a page now owned by another subsystem: `ledger_move` checks zone counts, not the page's recorded owner). Fixed: every device-read page is pinned (see Change 1). |
| 6 | GATT/cache coherency (write-back map, no `set_memory_uc`) | Ruled out (unchanged in range, host model) | `publish()` writes the caches back before every bridge configuration write that hands the GATT to the device; `agp_test` keeps separate CPU and device RAM views and fails a stale GATT or stale texture (all scenarios PASS). Same code in boot 36. |
| 7 | fbdev flip paths borrowing another request's engine claim (fx-gq3 finding) | Not Quake III's path; defect proven and fixed | Quake III never flips (Mesa DRM claim; `flip_engine_ready` already refuses while `render3d_parked` or a 3D pin exists). The defect: `fbdev_flip_show`, `fbdev_flip_settle`, `flip_retrace_period_us` and `fbdev_flip_home` ran `service_begin/end` while a sliced request was between slices (`accel_pause`: presenter free, `accel_inflight` and the pause hook its own) or a batch was open; `service_end` then cleared both, and `savage_ddx_flip` synced the engine under the other request's claim. Boot 36 and boot 40 both had a Half-Life engine flip lease (`flip=start method=engine`, `flip=stop reason=revoke`) before Quake III: not a discriminator. |

Root cause of the freeze: still not proven. No memory or GART mechanism in
the 61 commits explains it, and the log has no record of one.

## Change 1: device-read pages pinned (AGP seam and platform)

`include/ciuki/agp.h`: optional platform hooks `pin_pages`/`unpin_pages`;
`ciuki_agp_stats.pinned_pages`. `drivers/agp/linux_port.c`: the GATT
(`gatt_entries * 4` bytes) and the scratch page pinned after a successful
bring-up and unpinned in `ciuki_agp_shutdown` before `drm_legacy_agp_clear`
and `modules_exit`; a client's pages pinned after `drm_legacy_agp_bind`,
unpinned after a successful unbind (scratch entries written, TLB flushed) or
before `drm_legacy_agp_free` of a bound entry (re-pinned if the free
fails). `drivers/agpgart.c`: the hooks take the page descriptor pin of
allocated PMM pages; `pmm_free` already panics on a pinned page ("pmm_free:
pinned page"), and the panic flushes netlog. Records: `[agp] bind|unbind|free
... pinned=`.

## Change 2: flip paths never borrow an engine claim

`drivers/fbdev.c`: `engine_claimed()` (`accel_inflight`, `accel_initializing`,
`batch_owner`) and `flip_claim_wait()` (up to 100 one-tick sleeps with the
presenter released, then `-EBUSY`; the caller re-validates).
`fbdev_flip_show` waits then re-checks `flip_live` (`-EBUSY` after the bound,
which display_present records as `flip=refused`); `fbdev_flip_settle` and
`flip_retrace_period_us` skip the engine retrace wait under a claim (the
timed wait / the next period source); `fbdev_flip_home` waits when an
engine flip is otherwise possible. When the engine flip cannot run (the
claim outlived the bound, or a 3D claim is pinned or parked) it programs the
display start alone through `accel_ops.panic_home` (register stores, no
engine access, presenter held), or leaves it to `scanout_home_locked`, and
records `[display] flip home under a claim`. The pinned-3D case was a
second latent defect: a lease that flipped and then opened a Mesa client
(the DRM path has no `flip_stop("3d")`, unlike `display_present_render3d`)
kept its flipped page on screen at lease end while 3D presented to row 0.
`service_begin` records `[display] engine claim borrowed caller=` once if it
is ever entered with `accel_inflight` already set.

## Host evidence

- `agp_test gpu-pins`: fails on the previous seam (`CHECK(page_pinned(
  st.gatt_phys + i * 4096u)) failed`), passes now; `m_free_pages` refuses a
  pinned page in all 18 scenarios.
- `savage2d_test` fx-gq3b block (real fbdev + Savage owner): fails on the
  previous `fbdev.c` (lines 1075-1079, 1082, 1092, 1094: the flip returned
  0, cleared `accel_inflight` and the pause hook, flipped under the claim,
  settle used the engine wait; line 1108: the lease end under a pinned 3D
  claim left the flipped page on screen), passes now.

## T23 records to check on the next image

- `[agp] bind handle=1 pg_start=0 pages=4096 bus=d0000000 ... pinned=4161`
  at the Quake III open; `[agp] free handle=1 ... pinned=65` at its exit.
- Never `[display] engine claim borrowed`; `[display] flip home under a
  claim` only if a lease ends during another engine request.
- A freeze that now ends with the fatal screen `pmm_free: pinned page <phys>`
  names a stray free of a GART page (compare `<phys>` with the `gatt=` of
  `[agp] bridge`).
- Otherwise, the fx-gq3 records decide (`[accel] savage event-late`,
  `3d-hang ... reset=next`); the next isolating run is the same game with
  `display3d.cfg agp=0`.
