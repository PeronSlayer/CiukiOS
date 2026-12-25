# VIA recovery and retained-client handback

## Part 11 research contract and verification (review r8)

Clock read before this entry: `2026-12-22T18:33:28+01:00`.
Review r8 (`build/codex/evidence/chromerec-review-r8.md`) accepted the five
Part 10 decisions and the Italian screen, and found one Medium regression,
one Medium that is not a Part 10 defect, and three Lows. Directive Part 11
(lead, 2026-12-22 18:10): apply the review's exact fixes; no code change for
the `test_vesa_ddx` failure in this lane.

Primary sources checked:

- X.Org 1.7.7, the release tarball pinned in
  `third_party/xorg-server-headers/xorg-server-1.7.7.tar.bz2`.
  `hw/xfree86/common/xf86Events.c:546-549` `xf86VTSwitch` sets
  `vtSema = TRUE` before it calls `EnterVT`. `hw/xfree86/common/xf86Init.c:1238-1251`
  `AbortDDX` runs `LeaveVT` for every screen whose `vtSema` is set. A screen
  whose EnterVT has run is therefore treated as entered, and its way out is
  the full LeaveVT, not a register-only restore.
- OpenChrome 0.6.0, the pristine copy in
  `third_party/xf86-video-openchrome-0.6.0/upstream/src/via_driver.c`.
  `VIAEnterVT_internal` (`:302-343`) saves every CRTC and output, then
  programs the mode. `VIALeaveVT` (`:352-397`) starts with its DRI block
  (`:362-377`: `DRILock`, `ctxOwner = ~0`, `viaAccelSync`, ring cleanup,
  offscreen save, VQ disable), which waits on the engine. Only its tail
  (`:379-395`: video save, output and CRTC restore) is register-only. That
  tail is what `chrome_port_vt_unwind` runs (Part 9), and it is correct only
  for a server whose EnterVT was refused (still AWAY).
- CiukiOS: `xddx_enter` (`server.c`) sets `vtSema` and `XDDX_ACTIVE` after
  EnterVT returns TRUE, loads the colormap, then runs DRI1 `ENTER_VERIFY`
  for a deferred DOS return. That step fails with -5 on a lost device, a
  dead ring, pinned pages or staging buffers (`via_drm/ddx.c`). The server
  stays ACTIVE with `dri1_vt_commit_failed`. A failed in-attempt recovery
  restores that ACTIVE state (`xddx_recover`, `previous_state`).
  `fbdev_firmware_ready` has no VIA state guard, and `biosvm.c`
  `claim_video` quarantines the BIOS video family on a BIOS poll timeout
  (fx-q3vbe).
- `test_vesa_ddx.py:50-68` (`test_pristine_upstream_and_generated_views`):
  every `xddx/gen` view's second line must carry `Patches applied:`, and
  documented ids match `[A-Z]\d+` only. `git ls-tree` shows that
  `xddx/gen/dri_native.c.inc` and `xddx/gen/drm_legacy.c.inc` are absent at
  the branch base `1c6761f7e` and present from `b5757d24c` (the merge of
  wt/chromeops) on.

Implementation (by finding):

1. Medium 1 (all four items).
   - `ddx_session.inc` `session_return`, after the in-attempt recovery: a
     server that EnterVT left `XDDX_ACTIVE` (`chrome_port_info`) is entered
     (`retained.entered`) even when a later `xddx_enter` step failed.
     `display_session` then reports -EALREADY. The legacy leases stay, no
     `session_contract` record is written, and the latch draws the frame
     notice on the mode EnterVT programmed. No register-only unwind and no
     BIOS call happen beside native registers and an unproven engine.
   - `chrome_port.c` `chrome_port_vt_unwind`, as a backstop: it returns
     "nothing owed" only when no snapshot is owed (`!native_vt_saved`). A
     server that is not AWAY gets Part 9's -16 again.
   - The Low 7 sentence is corrected in `display_session.h` and in item 7
     of the Part 10 entry below.
   - New row `held_entered_verify` in `CHROME_HELD_P10`
     (`openchrome_wgl_kernel_test.c`). A one-shot `ENTER_VERIFY` obstruction
     in the DRI fixture's `checked_vt` adds a pinned page
     (`uc_replay_park_obstruction(1)`). The hang model
     (`uc_replay_recovery_hang(true)`, the recovery's copy test skipped) and
     `e->cpu_safe=false` complete the setup. The row asserts:
     - `chrome_display_end` returns -EALREADY, the in-attempt recovery ran,
       and the server is ACTIVE with `native_vt_saved` and its fault;
     - the leases are held (`!chrome_bios_vga_free()`), the session is not
       parked, and no contract record was written;
     - the backstop refuses the ACTIVE server
       (`chrome_port_vt_unwind(...)==-16`);
     - at the latch: BLOCKED, one frame notice, no BIOS call, no text call
       and no refusal;
     - once the pin and the engine are healed, F5 gives NORMAL on the same
       lease with no BIOS call.
2. Medium 2 (`test_vesa_ddx`). No code change in this lane (lead
   decision). The failure is not pre-existing at the branch base: it is
   introduced on this lineage by `b5757d24c` and resolved by the fx-vialand
   landing, which retires both views and updates `test_vesa_ddx.py`. The
   wording in this document (Parts 9 and 10) and in the report is
   corrected. The xddx generators and `test_vesa_ddx.py` are untouched.
3. Low 3. The `display_test.c` firmware stub keeps counting refusals
   (Low 8). A constructor registers an `atexit` check that fails the binary
   when any text call was refused (`display_test: N firmware text call(s)
   refused while firmware was not admitted`). This covers the last row of
   every includer and the VIA composition, which never calls `fixture()`.
   The VIA test asserts `!chrome_display_text_refusals()` at the end of every
   `held_*` row and of `main`, and `held_text_window`'s latch assertion now
   includes `chrome_display_frame_notices()==notices+1`.
4. Low 4. The `display.c` held-text guard logs
   `fullscreen_restore step=held-text legacy=held` only when its result
   changes. The last logged result is `held_legacy_logged`, and 0 means the
   guard did not stop the return. VIA logs `teardown_legacy_release` only
   when a refused release's result changes (`teardown_release_logged`, kept
   with the retained session). Both klog format strings are unchanged, so
   the log schema does not change.
5. Low 5. `docs/design/localization.md` gets one item under "Kernel, boot,
   serial and log messages are not marked". It says the recovery screens
   are translated in `src/kernel/core/recovery_text.h`, and why (no kernel
   catalog or domain, no disk access during a recovery). It gives the
   Latin-1/CP437 rules, the language selection, the test that locks the
   cells and the glossary/catalog term.

### Part 11 host verification (2026-12-22T19:20:31+01:00)

- Source state B: the SHA-256 of `git diff --binary -- src tests sdk
  scripts third_party apps config` is
  `c18be5d5f17fe82018e711314b0417765adfe530a65374b308135315b766ca39`.
  Every row and every control ran on B.
- Scope (directive speed rule): the rows that compile or run what Part 11
  touched. These are:
  - the OpenChrome module, `test_accellost`;
  - every row that compiles `display_test.c` or `display.c`: the presenter
    rows, `display-modes`, eight `test_modeseam` rows, `kmod`, `nv2d`,
    `edid`, `vesa-ddx`, `display-fallback`, `sis-ddx`, `render-common`,
    `render-recovery`;
  - the kernel-flag compiles;
  - the schema, view and l10n checks;
  - the record audit and `git diff --check`.

  28 of 29 rows exit 0. The other row is `vesa-ddx` (7 of 8 pass), the
  lineage failure of review r8 finding 2, left to the fx-vialand landing.
- The new row `held_entered_verify` passes in the OpenChrome module, and the
  two Low 4 rows pass in the OpenChrome and session suites.
- Controls, 8 of 8 as expected, no compiler error, fingerprint B after
  each:
  - `f1-entered`, the review's control (Part 10 unwind key plus no ACTIVE
    classification), fails in the new row. Its diagnostic shows the hazard:
    the leases are released while `native_vt_saved` is set, and the latch
    makes 2 BIOS calls and 1 text call (TEXT).
  - `f1-classify` fails at -EALREADY. With the backstop alone the leases are
    held and the latch gives BLOCKED with the frame notice, but it writes a
    false `session_contract` record.
  - `f1-backstop` fails at the direct backstop assertion.
  - The Low 3 regression probe fails at `held_text_window`'s new assertion.
  - The exit probe fails the binary at exit. Without the exit check, the
    same probe passes: that was the gap.
  - Both Low 4 controls fail at their record counts.
- Native-layout gate: 93 unclassified lines and 2 stale entries, none on a
  line Part 11 added. The one Part 11 comment that tripped it was reworded.
- The host models do not prove a real engine hang, physical pixels or the
  VIA BIOS's behaviour.

## Part 10 research contract and verification (review r7)

Clock read before this entry: `2026-12-22T13:15:21+01:00`.
Review r7 (`build/codex/evidence/chromerec-review-r7.md`): 3 Medium, 5 Low.
Lead decisions 2026-12-22 12:07 (directive Part 10): the review's exact
fixes; Decision 1 adopted; one lost-stop contract (retain the 3D service);
Decisions 2-5 accepted as the review states; owner decision of the same day:
an Italian recovery screen chosen by the system language. Owner rule: no
frozen screen in any failure case.

Primary sources checked:

- X.Org 1.7.7 (release tarball, `hw/xfree86/common`). `xf86cmap.c:457-469`
  `CMapEnterVT`: after the driver's EnterVT succeeds it reinstalls the
  installed colormap (`CMapReinstallMap`). `xf86Events.c:548-558`
  `xf86VTSwitch`: after every screen's EnterVT it runs
  `dixSaveScreens(serverClient, SCREEN_SAVER_FORCER, ScreenSaverReset)`.
  `xddx_enter` (`server.c`) runs both after EnterVT unless the screen is
  kept.
- OpenChrome 0.6.0, the pristine copy in
  `third_party/xf86-video-openchrome-0.6.0/upstream/src`.
  `via_driver.c:302-343` `VIAEnterVT_internal` saves every CRTC and output,
  then calls `xf86SetDesiredModes`, so a refusal can stop while saving or
  inside the mode set. `via_display.c:3858-3914` `iga1_crtc_gamma_set` (the
  palette load) sets the 8-bit LUT (`:3875`,
  `viaIGA1SetPaletteLUTResolution`, `:213-231`: `ViaSeqMask(hwp, 0x15,
  paletteLUT << 7, 0x80)`), so the colormap step changes SR15 bit 7 as well
  as the DAC.
- Linux v6.1 `drivers/pci/vgaarb.c` (Part 9 entry): `vga_put` has no
  device-idle condition, so giving back legacy leases after a failed
  teardown needs no engine certificate.
- CiukiOS: `biosvm.c` `claim_video` quarantines the BIOS video family on any
  legacy lease conflict, so `restore()`'s firmware mode switch beside a held
  lease costs every later text step and mode set of the boot.
  `fbdev.c` `change_admit` (fx-accellost, `:2752-2758`): a writer the driver
  could not prove idle refuses the change ("no CPU or firmware pixels
  beside it"). `fbdev_panic_scanout_home` (`:5187`) and the fatal screen
  draw with the CPU beside any engine state.
- Localization: `docs/design/localization.md` (Kernel, boot, serial and log
  messages are not marked: no kernel catalog exists; section 9: CP437 has
  no capital accented vowels), the Windows 98 SE Italian glossary
  `docs/design/localization-win98it-glossary.md` (Display = Schermo,
  Restore = Ripristina, Retry = Riprova; instructions in the infinitive,
  impersonal errors). `console.c:142` `text_character` maps Latin-1 to CP437
  (è E8h -> 8Ah).

Implementation (by finding):

1. Medium (probe P1b). `fbdev_session_resume` completes a partial park
   through `session(ctx,NULL)` under `mode_stop` before the return (the
   review's code). Only a successful park clears `session_partial`; a park
   still partial returns its error with firmware shut and is retried by the
   next return. `display_session.h`: the common layer calls
   `session(ctx,next)` only after a complete park. VIA's re-entered park
   sets `session_reopening` itself (`ddx_session.inc` `session_park`).
2. Medium (Decision 1, ADOPTED by the lead). `console_frame_neutral`
   (`console.c`) clears the frame black and draws the notice with the
   console font (grey 0xAAAAAA, `font_cfn_latin1` for bytes >= A0h) at the
   frame's depth (8/15/16/24/32 bpp), then reads every glyph row back
   (-EIO on a mismatch; -EINVAL for a frame or notice that does not fit).
   `fbdev_session_notice` calls it under the presenter with the drawing
   claim, only inside the open change with the frame committed, mapped and
   no accelerated operation in flight: static CPU writes, no firmware, no
   register, no engine wait. `display.c` `held_session_text` decides before
   the withdraw: a committed frame whose owner is not completely parked
   (`fbdev_firmware_admissible`) or holds a legacy lease gets the notice
   (`[display] recovery step=frame-notice result=%d`), the record is
   BLOCKED so F5 reaches `held_session_retry`, and the frame stays
   committed, so no firmware switch runs. A refused F5 draws it again; a
   successful return redraws the desktop and records NORMAL.
   Entered failures: VIA's `display_session` returns -EALREADY for a return
   that failed after EnterVT completed (the original error stays in
   `return_error` and in `[display] driver=unichrome session_return
   entered=1 error=%d`); fbdev logs `session_entered step=return-failed
   parked=0` and no `session_contract` record for it.
   **Decision and reason.** This deliberately relaxes fx-accellost's
   rejecting guard (no CPU pixels beside an unproven writer) for this one
   static notice. Reason: the owner rule, no frozen screen in any failure
   case; the panic screen is the precedent. Rejected: a frozen BLOCKED
   picture (violates the owner rule); unwinding and running BIOS text beside
   a hung engine (the fx-q3vbe BIOS-poll risk: a timeout quarantines the
   BIOS video family for the boot).
3. Medium (Decision 6). One lost-stop contract for every family, written in
   `render3d.h` beside `render3d_device_lost`: a lost stop retains the 3D
   service (no `render3d_close`, no `hardware_retired`, no drop) and takes
   its heap lease back only. UniChrome's Part 4 close, retirement and drop
   are reverted (`unichrome3d_owner.c`); the clients' own files still close
   through their process exits. `accellost_owner_test.c` is back to its
   fx-q3exit assertion (`render3d_close` aborts for every family) plus
   `!retained.hardware_retired`.
4. Low (Decision 5's missing control). VIA: a failed teardown of an away
   lifetime gives the legacy leases back (`session_teardown_release`, the
   legacy half of the unwind) in `stopped_lifetime` and the XvMC close, and
   the next teardown takes them again first. `display.c`: with a held text
   step and a legacy lease held, `display_fullscreen_end` never falls back
   to `restore()` (`fullscreen_restore step=held-text legacy=held`); the
   abandon-only retry retries the contained lifetime's stop
   (`fbdev_contained_stop`, as `change_admit` does at the next change).
5. Low. `chrome_port_vt_unwind` is keyed on the durable state
   (`state==XDDX_AWAY && native_vt_saved`: EnterVT's snapshot is still
   owed) and runs on every pre-entered failure; `xddx.enter_vt_called` is
   removed.
6. Low (Decision 2 gaps). (a) After an in-attempt recovery whose EnterVT did
   not complete, the return runs `chrome_port_vt_reenter`. (b)
   `chrome_port_vt_reenter` ends with `xddx_vt_colormap`, the colormap and
   screen-saver step `xddx_enter` runs after EnterVT (CMapEnterVT,
   xf86VTSwitch); it is a no-op for a kept screen.
7. Low (record, no code). After a failed return the firmware gate requires
   the legacy half only; the unwind restores the display registers of a
   server that is still AWAY (its EnterVT refused or never ran); a server
   that EnterVT left ACTIVE is entered and never unwound (corrected by Part
   11, review r8 finding 1: Part 10's key unwound it as "nothing owed");
   the engine may still be unproven (Part 8 decision 2). This departs from
   the letter of the fx-q3vbe rule (`biosvm.c`); it is written in
   `display_session.h`.
8. Low. The `display_test.c` firmware stubs no longer pre-empt a row: the
   text stub counts a call refused by `fbdev_firmware_ready`
   (`text_refusals`, -EBUSY as the broker answers) and every fixture
   asserts none; the switch stub keeps the first 64 modes and counts every
   switch; both caps are 1024 calls (runaway bound only; every poll loop is
   at most 200 polls). The rows assert their own text and switch counts, so
   the two Part 9 controls fail at their rows: `f3-no-reparked` (rerun as
   `f8-no-reparked`) at `bounded_abandon`'s `state==TEXT && text_calls==1`,
   `f4-forward-retry` (`f8-forward-retry`) at `transient_abandon`'s
   `switches==firmware_switches && session_returns==returns &&
   text_calls==1`. The review said to lower the cap; with the counts the
   cap no longer pre-empts a row, so it was raised instead.

Recovery language (owner decision 2026-12-22):

- No desktop-to-kernel settings path carries the UI language (review r7:
  `tz_default_settings` reads the country, only while no time zone is
  stored, and the recovery must not read the disk). New syscall-74
  operation `CIUKI_DISPLAY_LANGUAGE 11u` (main's highest display operation
  is `CIUKI_DISPLAY_REGISTRY_QUERY 10u`), values
  `CIUKI_DISPLAY_LANGUAGE_ENGLISH 0u` and `CIUKI_DISPLAY_LANGUAGE_ITALIAN 1u`,
  SDK `ciuki_display_language()`. Only the desktop process may call it
  (-EPERM; -EINVAL for another value). The desktop sends
  `ciuki_intl_language()` at start and whenever it changes
  (`desk_display_recovery_poll`).
- Without a report a held DOS session's own language is the fallback
  (`CIUKI_DOSVM_BOOT_ITALIAN`, country 39 in `dosvm_fullscreen.c`);
  otherwise English. The orphan notice stays bilingual.
- Strings: `src/kernel/core/recovery_text.h` holds the English and Italian
  recovery texts and the bilingual orphan notice. The kernel has no message
  catalog (`localization.md`: kernel messages are not marked), so the
  kernel's localized strings live together in that header;
  `scripts/l10n.py check` stays complete. Latin-1 bytes (`\xe8`), converted
  to CP437 by `console.c`; no capital accented letter. Italian text:
  "CiukiOS - Ripristino dello schermo" / "Impossibile ripristinare la
  grafica. La sessione è ancora in esecuzione." / "Premere F5 per
  riprovare. La tastiera e le connessioni SSH restano attive."

### Part 10 host verification (2026-12-22T17:34:40+01:00)

- Source states, each the SHA-256 of `git diff --binary -- src tests sdk
  scripts third_party apps config` (tracked files; the new untracked
  `src/kernel/core/recovery_text.h`, SHA-256
  `9204e6f0e012cc826011fa2cf164ee20a9266c82852be66c428ba195c8d8d59f`, is
  the same in both):
  - A `5867bae9181f6b4935f7726e4fc52a07b5f1a0ec9fab61f7714d087057544e0b`:
    the 78-row matrix.
  - B `19b41ffc95d6b9ba9a2bc07c2ac616d451b772e506fba133e537c3939ac16d68`
    (final): A plus two test-only changes (below); the 24 rows that compile
    the changed files and the 19 reverted-fix controls ran on B.
- Matrix on A: 73 of 78 rows exit 0. The other five:
  - `modeseam-round3-chain`, `-round3-rejects-round2`,
    `-round2-rejects-round1`: the comparison builds put earlier
    `display.c`/`fbdev.c` revisions under the current `display_test.c`, where
    the new frame-notice model's `session_committed` is undeclared. The
    model now names only what every revision has; the three rows pass on B.
  - `bootmap2`: `bootmap2_logs_test.c` builds `console_latency_test.c` with
    stub fonts, so the frame-notice row's ink count failed. The count is now
    checked only with the real fonts (the pixel comparison runs in both);
    it passes on B.
  - `vesa-ddx`: 7 of 8 pass; `test_pristine_upstream_and_generated_views`
    fails. Corrected by Part 11 (review r8 finding 2): this is not a
    pre-existing failure at the branch base `1c6761f7e`, where the test
    passes. It is introduced on this lineage by `b5757d24c` (the merge of
    wt/chromeops), which adds `xddx/gen/dri_native.c.inc` and
    `xddx/gen/drm_legacy.c.inc` without a namespace header line and the
    DN1/MC1-MC4 ids the test does not match; it is resolved by the
    fx-vialand landing. Part 10 leaves those files unchanged.
- Found by the matrix and fixed before A (development runs): the second SDK
  copy `src/sdk/include/ciuki/display.h` must equal the sysroot one
  (`test_sdk_header_locations_agree`), and `display_test.c` built alone
  needs the frame-notice counters marked unused (`-Werror`).
- The Part 9 `latency` row ran nothing: `test_kernel_latency.py` has no
  `__main__`, so the script form defines the tests and exits 0. The new
  `latency-unittest` row (`python3 -B -m unittest
  tests.host.test_kernel_latency`) runs its 18 tests and passes on A and B.
- New rows: `l10n` (`scripts/l10n.py check`), the desktop units that link
  `desktop.c`/`client.c` (`desktop-v3`, `desktop-shell-launcher`,
  `desktop-app-replay`, `desktop-gate`, `desktop-footprint`), and
  `display-fallback`/`sis-ddx` (they compile `display_test.c` and were
  missing from the Part 9 matrix). All pass.
- `test_copy_frames` (`presenter-core`) failed once in a development run on
  a wall-clock retrace bound under host load (`flip timing case 1: retrace
  17519 us`); it passed alone and in `presenter-core` on A and B.
- Reverted-fix controls on B: 19 of 19 fail with their fix withheld, each on
  its own row's assertion (no compiler error); the fingerprint matched B
  after every control.
- The host models prove control flow, lease lifetime, the register files
  the unwind and the re-entry leave, the exact VGA cells and frame pixels
  of the notices, and the broker interaction. They do not prove physical
  pixels or a real engine hang.

Host evidence and the tables: `build/codex/chromerec-report.md`, Part 10.

## Part 9 research contract and verification (review r6)

Clock read before this entry: `2026-12-22T09:25:58+01:00`.
Review r6 (`build/codex/evidence/chromerec-review-r6.md`): 1 High, 3 Medium,
1 Low. Lead decisions 2026-12-22 08:37 (directive Part 9): the review's
exact fixes; the session lifecycle stays in the common layer and families
implement only the driver interface; owner rule: no frozen screen in any
failure case.

Primary sources checked:

- X.Org 1.7.7, `hw/xfree86/common` (release tarball; the same files at
  [freedesktop-unofficial-mirror/xorg__xserver@xorg-server-1.7.7](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/tree/xorg-server-1.7.7/hw/xfree86/common)).
  `xf86Events.c:546-549`: `xf86VTSwitch` sets `vtSema=TRUE` before
  `EnterVT`, so the `FatalError` of a refused EnterVT reaches `AbortDDX`.
  `xf86Init.c:1227-1261` (`AbortDDX`): for every screen with `vtSema` it
  runs `LeaveVT` under `xf86VGAarbiterLock`/`Unlock` (:1248-1250), then
  `xf86AccessLeave()` (:1254) and `ddxGiveUp` (:1260). `xf86Bus.c:417-432`:
  `xf86AccessLeave` calls every entity's leave function, and
  `xf86AccessLeaveState`, called from `ddxGiveUp`, is the step that gets
  "called to restore the access to the VGA IO resources when switching VT
  or on server exit". A refused EnterVT is therefore unwound by LeaveVT and
  the legacy access is given back.
- OpenChrome 0.6.0, the pristine copy in
  `third_party/xf86-video-openchrome-0.6.0/upstream/src/via_driver.c`
  (identical to
  [X11Libre/xf86-video-openchrome@5e158c76](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_driver.c#L302-L397)).
  `VIAEnterVT_internal` (:302-343) saves every CRTC (:311-316) and output
  (:318-322), calls `xf86SetDesiredModes` (:324-325), restores video unless
  `IsSecondary` (:328-330) and runs its DRI block (:332-339). `VIALeaveVT`
  (:352-397) runs its DRI block (DRILock, `viaAccelSync`, ring cleanup,
  offscreen save, VQ off; :362-377), then a register-only tail:
  `viaSaveVideo` unless `IsSecondary` (:379-381), every
  `output->funcs->restore` (:383-388), every `crtc->funcs->restore`
  (:390-395).
- Linux v6.1 `drivers/pci/vgaarb.c` and `include/linux/vgaarb.h`
  ([torvalds/linux@v6.1](https://github.com/torvalds/linux/blob/v6.1/drivers/pci/vgaarb.c)).
  The legacy resources are I/O 3B0h-3BBh/3C0h-3DFh and memory
  A0000h-BFFFFh (`vga_is_boot_device`: "legacy resources ([mem
  0xa0000-0xbffff], [io 0x3b0-0x3bb], etc)"; `VGA_RSRC_LEGACY_IO` 0x01,
  `VGA_RSRC_LEGACY_MEM` 0x02). `vga_arb_release` returns every lock its
  user still holds (`while (uc->io_cnt--) vga_put(..., VGA_RSRC_LEGACY_IO);
  while (uc->mem_cnt--) vga_put(..., VGA_RSRC_LEGACY_MEM);`). `vga_put` and
  `__vga_put` only drop counts and wake waiters: no device-idle condition.
  Checked function by function (fetched 2026-12-22); no line numbers cited.
- CiukiOS: `biosvm.c` `claim_video` claims MONO, COLOUR, A0000h-BFFFFh and,
  when `dispi_present()` (PCI 1234:1111 class 3 under QEMU SMBIOS), Bochs
  DISPI 1CEh-1D1h, and quarantines the BIOS video family on any conflict.
  `console.c` `repaint`/`console_service` draw nothing while
  `display_owned` (set by the desktop's grant, `grants.c`); `draw_cell`
  writes B8000h directly in CON_TEXT, so `console_init_text`'s
  `clear_screen` was the only picture of a held text step.

Implementation (by finding):

1. High. `registry_probe.c` renames `registry_quiesce_cancel` (Part 4's
   export) with the other registry entry points and undefines it after the
   include, as it does for every name. `kernel_sync_test`/
   `test_resource_join` failed at `a3b2588ea` because of this (a Part 4
   regression, not a pre-existing failure); it passes again. The new
   `registry_range_free` (finding 5) is renamed the same way.
2. Medium. `display.c` `recovery_text_notice` keeps the history copy
   (`console_write`) and draws the notice with `console_text_neutral`,
   which writes every cell and reads it back independent of
   `display_owned`; the result is logged (`recovery step=neutral-proof`).
   Both the held session's text step and the ladder's non-orphan text step
   use it.
3. Medium. The driver-interface contract is written above
   `fbdev_session_resume` (`video/display_session.h`) and summarised at
   `accel_ops.session` (`ciuki/accel.h`): a failed `session(ctx,next)`
   leaves the device as `session(ctx,NULL)` left it (legacy VGA released
   with no CPU alias; EnterVT's registers back at its entry state; storage,
   heap, BOs and client authority retained). The common layer verifies the
   legacy half after every failed return (`fbdev.c`: `session_parked` is
   set from `biosvm_video_vga_free`; a violation logs
   `[display] session_contract step=return-unwind legacy=held` and stays
   BLOCKED); `fbdev_firmware_ready` no longer admits firmware for a
   withdrawn frame that was not re-parked. VIA implements it:
   `ddx.c` `legacy_idle` releases the VGA, MONO and COLOUR leases on the
   owner transition with the window alias revoked, not on the engine
   certificate (vgaarb's `vga_put` has no idle condition);
   `ddx_session.inc` `session_return_unwind` runs after a return refused
   before EnterVT completed: `chrome_port_vt_unwind` (VIALeaveVT's
   register-only tail through the upstream callbacks, only when this
   attempt called EnterVT: `xddx` `enter_vt_called`), then revokes the
   window alias and releases COLOUR, MONO and the window in reverse order.
   A recovery-certified retry of an unwound return programs the mode again
   with EnterVT's register head (`chrome_port_vt_reenter`), because
   `xddx_recover` publishes the screen without EnterVT.
4. Medium. A stalled transient abandon (three transient refusals in a row)
   shows the text step. While the text is on screen the watchdog only
   retries the abandon (`held_session_abandon_retry`): no firmware switch
   and no return attempt, so the screen never alternates. The screen goes
   back to graphics only after a successful return: an explicit F5 (the
   retained return) or a successful stop (a contained desktop with one
   firmware switch and a newly committed frame). NORMAL is recorded for a
   return that follows a text step.
5. Low. `biosvm_video_vga_free` checks every range `claim_video` claims:
   the ports, A0000h-BFFFFh and, under QEMU, DISPI 1CEh-1D1h
   (`registry_range_free`, the port query generalised to a resource type).

Deviations from the review's text, with reasons:

- `chrome_port_vt_unwind` sets an earlier fault aside (as
  `chrome_port_cpu_idle` does) instead of holding it in `fault_hold` as
  `xddx_leave` does. OpenChrome's `driver_halt_on_fault` hook makes the
  server suppress every register access while `fault` or `fault_hold` is
  set (`xserver.c` port and MMIO accessors), and a refused EnterVT always
  has a fault, so under `fault_hold` the tail would write nothing. The
  first fault stays the reported one; a fault of the tail fails the unwind
  and keeps the leases (BLOCKED with a contract record).
- `chrome_port_vt_reenter` is an addition. Without it the unwind would turn
  the existing recovery-only retry (`retry_recovery` in `session_owned`)
  into a return whose CRTC still holds the firmware state while the driver
  believes its mode is programmed.
- `fbdev.h` in the review is `ciuki/accel.h` here (`accel_ops` is declared
  there); the change is a comment.

VRAM note (review r6, "Note, not a finding"): "the CPU never writes the
frame" holds for fbdev's mapping. BIOS mode 3 and the text cells do write
the first 256 KB of VRAM through the legacy window (the planar text and
font area). That area is the front frame at offset 0; `bo_claim` lets only
the front borrow offsets below `fb->size` (`ddx.c`), every desktop
`fb->size` is at least 600 KB, so no retained span is touched and the
desktop repaints the front after a return. The firmware desktop switch
keeps display memory (`biosvm_video_switch_timing`, D15). The fixtures'
"every byte unchanged" checks cover the CPU mapping only.

### Part 9 host verification (2026-12-22T11:22:21+01:00)

- Source states, each the SHA-256 of `git diff --binary -- src tests sdk
  scripts third_party apps config`:
  - A `bf7258ac51aa98692009cc29ed1f4c953271ae6dfb7bbb9ab46d39544bedc30c`:
    the 63-row matrix and 21 reverted-fix controls.
  - B `d7b31eaa1c8874cb3f15b3f4ad334185af6df6033ee53ec66898e839600c5083`
    (final): A plus the `accellost_owner_test.c` alignment below, with the
    rows and controls it affects run again.
- Matrix on A: 60 of 63 rows exit 0. The other three:
  - `modeseam` failed in the runner only: it ran the module as a script, so
    `tests` could not be imported. Its nine tests pass on B, one row each.
    The whole module no longer fits the 900 s cap now that
    `test_resource_join` compiles and runs.
  - `accellost` found a second Part 4 regression (below). It passes on B.
  - `vesa-ddx`: 7 of 8 pass. The failing
    `test_pristine_upstream_and_generated_views` is not pre-existing at the
    branch base `1c6761f7e` (corrected by Part 11, review r8 finding 2): it
    is introduced on this lineage by `b5757d24c` (the wt/chromeops merge and
    its `xddx/gen` views) and resolved by the fx-vialand landing; Part 9
    leaves those files unchanged.
- Finding 1: `test_resource_join` passes. The 105 kernel objects of
  `src/kernel/core` and `src/kernel/probes` link together with `ld.lld -r`,
  with both `registry_*` and `fixture_registry_*` present.
- Second Part 4 regression: `accellost_owner_test.c` (fx-q3exit round 2)
  aborted on `render3d_close`, which Part 4 (review r1 finding 6) added to
  the UniChrome lost stop. The fixture's UNICHROME variant now asserts the
  Part 4 order: a close only after the 2D idle proof, and `hardware_retired`
  only after the heap lease came back. `render3d.c` frees a quarantined
  service's hardware resources only with that flag. The other families keep
  the fx-q3exit contract. Which contract applies is left to the lead (report,
  Part 9 decision 6).
- Reverted-fix controls: 24 of 24 fail with their fix withheld. After each
  control the fingerprint matched its state again.
- The host models prove control flow, lease lifetime and broker interaction.
  They do not prove physical pixels.

Host evidence and the control table: `build/codex/chromerec-report.md`,
Part 9.

## Part 8 research contract and verification (review r5)

Review r5 (`build/codex/evidence/chromerec-review-r5.md`): DO NOT SHIP, 1
High, 1 Medium, 1 Low. Lead decisions 2026-12-22 05:39 (directive Part 8):
the review's exact fixes; the text step lives in the common layer
(display.c/fbdev.c); owner rule: no frozen screen in any failure case.

Primary sources checked:

- [X.Org 1.7.7 xf86Events.c](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__xserver/xorg-server-1.7.7/hw/xfree86/common/xf86Events.c),
  `xf86VTSwitch` (fetched 2026-12-22; line numbers counted from the raw
  file). When a screen's EnterVT returns FALSE, both the re-entry branch
  (about line 547) and the branch that re-enters after a failed switch away
  (about line 490) call `FatalError("EnterVT failed for screen %d\n", i)`.
  Upstream has no in-place recovery for a refused EnterVT: the server exits
  and the VT's text console is what remains. The held session's text step
  is CiukiOS policy, not an OpenChrome adaptation.
- [Linux VGA arbiter](https://docs.kernel.org/gpu/vgaarbiter.html) (Linux
  7.4.0 documentation, fetched 2026-12-22). Legacy VGA devices keep their
  hard-decoded ISA addresses, so clients must arbitrate them. `vga_get`
  "will block if some conflicting card is already locking one of the
  required resources", and the user-space trylock "returns EBUSY if
  unsuccessful". CiukiOS's registry is the arbiter here. biosvm.c
  `claim_video` (:1858-1881) claims the VGA port ranges and the A0000 window
  for firmware-video. On a conflict it does not wait: it quarantines the
  BIOS video family for the boot (`quarantine_family(BIOS_VIDEO,
  "video_lease_claim")`).
- CiukiOS broker: `biosvm_video_fullscreen_end` (:3546) clears
  `fullscreen_video` after the first return (:3559, :3584), so a second call
  is refused. `biosvm_video_text` (:2808-2843) refuses while
  `fullscreen_video` is set and needs a VGA-compatible VBE controller
  record. `biosvm_video_switch_timing` (:2767) sets the desktop mode through
  the VESA DDX with display memory kept (0x77FF).
- CiukiOS VIA owner: `ddx_session.inc` `session_owned` re-acquires its
  native access (:413) and its VGA/register leases (`session_access(true)`,
  :414) before the heap re-adoption (:432) and EnterVT (:439). A return
  refused at or after those steps leaves `unichrome-ddx` holding VGA ports
  3B0h-3BBh. The park (`session_access(false)`) quiesces them only with the
  owner's idle proof (`cpu_safe`).
- Windows 98 Resource Kit (read-only `build/rskt`), wrkc24_3.htm:202-212 and
  wrkc26_5.htm:12-30, as in Part 7: the user stays able to reach the system
  through the generic VGA path when a display driver fails.

Implementation:

1. High 1. In `stopped_lifetime`, a non-transient `session_teardown_storage`
   error clears recovering/retiring and returns -EIO with `cpu_safe` kept,
   as the dri1_retire branch does. `fbdev_session_abandon` takes its
   containment branch, and the desktop returns on the CPU. Records:
   `third_party/xf86-video-openchrome-0.6.0/PATCHES.md` and `UPSTREAM.json`
   (`fx_chromerec_part8_2026_12_22`), superseding the Part 7 paragraph.
2. Medium 2, in the common layer only.
   - fbdev.c `fbdev_session_withdraw()`, under the presenter, quiesces the
     committed frame with `change_idle`, as `fbdev_change_withdraw` does,
     and clears `session_committed`. The lease keeps its record and
     generation.
   - `fbdev_firmware_ready()` admits firmware on the withdrawn frame
     (`session_withdrawn`).
   - display.c `held_session_text()` withdraws, runs `biosvm_video_text()`,
     `console_init_text()` and `console_write()` with the ladder's
     unchanged message, and records TEXT with the abandon error. It runs at
     the terminal abandon latch, on every later failed attempt after a text
     step, and on every F5 refused while BLOCKED or TEXT that left another
     picture (`held_session_retry`, used by display_syscall
     RECOVERY_RETRY and recover_mode).
   - `fullscreen_display`, the retained owner, its BOs, heap and authority,
     the change and the grant suspension stay untouched. The CPU never
     writes the frame (the fixture fills it and checks every byte).
3. Low 3. `display_fullscreen_end` records NORMAL from the restore's own
   result after `fullscreen_display=false` and before the trailing lease
   revoke. That covers a completed retained return, or one that clears
   BLOCKED; an unverified mode-in-force return records nothing.
   `retained_return_recorded` is removed.

Deviations from the review's literal text, each forced by the code above:

- (a) Return after the text step. The review expected the next return to
  call `biosvm_video_fullscreen_end` again, but the broker refuses a second
  call. The return sets the desktop mode with `biosvm_video_switch`, as the
  ladder's `apply()` does after its text step, and verifies it with
  `fbdev_mode_decode`.
- (b) Firmware gate. The review expected `session_parked` to stay set, but
  `fbdev_session_resume` clears it before the refused EnterVT, so
  `fbdev_firmware_ready` alone would refuse the text step.
  `session_withdrawn` admits firmware on the withdrawn frame, partial parks
  included. Risk carried from fx-q3vbe: the BIOS may then run after a
  partial native EnterVT.
- (c) Same lease. VIA latches its rebind to the generation of the first
  return, so a new `frame_commit` would strand it. The withdraw keeps the
  lease (quiesce), and the return restores it through
  `fbdev_session_resume`'s first branch (`registry_quiesce_cancel`), with no
  new commit.
- (d) VGA guard, an addition. When another owner holds a VGA port range
  (`biosvm_video_vga_free()`, the broker's own `undo_owner_clear`), the text
  step and the switch do not run. A BIOS call there would quarantine BIOS
  video for the boot (verified with the production broker: "firmware-video
  wants 0:3b0-3bc held by unichrome-ddx", then
  `family_quarantine family=video reason=video_lease_claim`). After that,
  no DOS full-screen session, ladder or later return could use the BIOS.
  The record is then BLOCKED with the frame kept, as before Part 8. A TEXT
  record that a later attempt took off the screen becomes BLOCKED.

Host evidence and the control table: `build/codex/chromerec-report.md`,
Part 8.

## Part 7 research contract and verification (review r4)

Primary sources rechecked before the change (Linux file fetched at the tag,
the others from the vendored copies):

- [Linux v6.1.100 drm_lock.c](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_lock.c):
  drm_lock_take ORs `_DRM_LOCK_CONT` into a held word for every waiter
  (line 69); drm_legacy_lock parks the caller on `master->lock.lock_queue`
  and schedules (lines 164-220); drm_legacy_lock_free retries its cmpxchg to
  the bare context and wakes the queue (lines 123-150); drm_legacy_unlock
  refuses only the kernel context and frees the lock whatever the device is
  doing (lines 257-277).
- Linux v6.1.100 `drivers/gpu/drm/drm_ioctl.c:611`
  (`third_party/linux-drm-6.1.100`):
  `DRM_LEGACY_IOCTL_DEF(DRM_IOCTL_UNLOCK, drm_legacy_unlock, DRM_AUTH)`.
  No lease, pause or generation state refuses the holder's release.
- libdrm 2.4.110 `xf86drm.h:545-549` DRM_UNLOCK: fast CAS `HELD|ctx -> ctx`,
  else `drmUnlock`, whose result is discarded. Mesa 7.11.2
  `drivers/dri/unichrome/via_context.h:354-367` LOCK_HARDWARE/UNLOCK_HARDWARE
  use it unchanged. With CONT set, the holder's release depends on the
  kernel UNLOCK.
- OpenChrome 0.6.0 [VIAAdjustFrame](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_driver.c#L287-L300)
  sets the origin of every CRTC; [viaIGA1SetFBStartingAddress](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_display.c#L1339)
  (Base>>1 into CR0D, CR0C, CR48 bits 4:0 except CLE266 AX, CR34 last) and
  [viaIGA2SetFBStartingAddress](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_display.c#L2731)
  (Base>>3 into CR62 keeping bit 0, CR63, CR64, CRA3 bits 2:0);
  via_ums.c:997 and :1014 create IGA1 and IGA2.
- CiukiOS `src/kernel/drivers/fbdev.c:5047-5062` (panic path: interrupts
  off, no lock, no firmware, no engine wait, register writes only) and
  `src/kernel/core/sync.c:615-617` thread_context (a sleep with interrupts
  off or without a running task panics).
- [X.Org 1.7.7 DRILock/DRIUnlock](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/dri/dri.c#L2192-L2240)
  reference counts, and CiukiOS `xddx/server.c:733`, which keeps a retained
  LeaveVT exclusion when recovery preparation fails.
- Windows 98 Resource Kit (read-only `build/rskt`), wrkc24_3.htm:202-212 and
  wrkc26_5.htm:12-30, rechecked: Windows 98 keeps the user able to reach the
  system through the generic VGA/DIB path when a display driver fails.
  Corrected in Part 8 (review r5): a BLOCKED record of a held session was
  not on a CPU-presented desktop. The frame stayed committed but
  unpresented, the console stayed gated and the desktop did not draw, so the
  DOS program's last picture stayed on screen. Part 8 shows the recovery
  text step there instead, and a permanent teardown error is contained with
  a CPU-drawn desktop (see "Part 8 research contract and verification").

Decisions (lead, Part 7): items 1, 2, 4 and 5 of finding 1; CONT is still
published by every waiter. CiukiOS has no kernel wait queue (non-master
waiters yield 1 ms in user space; the master sleeps within
UC_VIA_RING_BUDGET_US), and with the holder's UNLOCK always admitted the
cost of CONT is one kernel unlock per contended release. Recorded in
`third_party/linux-dri1-drm/via/PATCHES.md`, Part 7.

Implementation:

1. The holder's own UNLOCK is admitted by identity only. Common `drm.c`
   `drm_holder_unlock` (new optional `drm_driver.unlock_command`/`unlock`,
   appended) finds the client by pid, token, handle and original or current
   generation and calls the family, ahead of `service_current`, the kept
   route, the present lease (transfer, composing, blacked, frame_running),
   the drawable, `drm_paused`/recovery and the admission and qualification
   gates. `w32_render3d_call` exempts that request from the lease entry
   check. The VIA family (`mesa_owner.c`) binds CORE_UNLOCK to
   `uc_via_native_unlock`, which still requires the holder's context. The
   master side admits its own DRM_IOCTL_UNLOCK in `via_drm/ddx.c` ahead of
   the transport generation and lost gates; the generated DRIUnlock and
   `xddx_dri1_pause` check the screen's holder identity instead of the
   display authorization. SDK `drmUnlock` retries -EAGAIN/-EBUSY with the
   drmGetLock 1 ms yield.
2. The VIA panic home writes the VIAAdjustFrame registers for both IGAs with
   base 0 and nothing else. `uc_via_native_lock` refuses (-EAGAIN) without
   sleeping when the platform's new `may_sleep` says the caller cannot
   schedule.
3. The desktop's F5 (display_syscall RECOVERY_RETRY) first handles a held
   DOS session whose VM no longer owns the display; a successful retained
   return (F5, watchdog or recover_mode) records NORMAL.
4. `stopped_lifetime` relabels only -EBUSY, -EAGAIN and -EINTR as transient;
   any other teardown error clears the lifetime flags, sets `cpu_safe` false
   and returns -EIO, which the abandon policy counts toward BLOCKED.
5. `recover_owned` records the server lock depth before the recovery lock
   and, when common render recovery refuses, rolls back only the reference
   it added.

Consequence recorded for the owner (Part 7), superseded by Part 8: with
`cpu_safe` false, a permanent teardown storage error ended in BLOCKED on the
DOS program's last picture, and every explicit F5 was refused until a
restart. Part 8 (lead decision 1, review r5 finding 1) keeps the idle
certificate for that error: the first abandon contains the lifetime and the
desktop returns on the CPU, unaccelerated, with nothing destroyed and no heap
adopted. A later stop of the contained ops finishes the teardown once the
registry error clears. The WGL test now asserts the CPU-drawn desktop.

Host evidence (serial, `nice -n 19`, `timeout 900`, LeakSanitizer on, native
i386 and H1 executed): every review row has a test, and each of the ten
reverted-fix controls (`build/codex/evidence/chromerec-p7-reverted.py`)
fails at its own assertion and restores the source bytes. The 36-command
Part 6 matrix, with the new `chromerec-holder-unlock` kmod group, ran on
source state A (`f9e25b1f44f26927ab297738edc8850432b6dd9f6d4233d1857173d1e7668e5e`):
35 passed. The `window` fixture failed to link because `mesa_owner.c` now
references `uc_via_native_unlock`. Its PIO harness got an aborting stub
(the module is never reached there), and `window`, the record audit and
`git diff --check` passed on the final state B
(`d51b1d9e6e1ebdba7a844c3ea9925720c434271b6c869c52b9ee3b6a9ca617f0`). That
stub is the only difference between A and B, and no other row compiles that
file. Commands, logs and the control table are in
`build/codex/chromerec-report.md`, Part 7. No QEMU, image build, systemd
scope, Git write or diary change.

## Part 6 research contract (review r3)

Rechecked the primary sources online before changing code:
[Linux v6.1.100 drm_lock.c, drm_lock_take / drm_legacy_lock](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_lock.c)
sets CONT without stealing HELD and schedules the waiter until unlock. The
native master will use the provider sleep within UC_VIA_RING_BUDGET_US,
without retaining the engine exclusion while sleeping. Budget exhaustion is
ordinary contention, not a hardware fault.
[OpenChrome 0.6.0 via_driver.c](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_driver.c#L303-L380)
holds the server lock from LeaveVT through EnterVT. Native DOS return must
extend that exclusion through its own postconditions before admitting clients.
[X.Org 1.7.7 DRI lock/unlock](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/dri/dri.c#L2192-L2240)
uses reference counts: retain an extra server reference across original
EnterVT and defer the provider commit until the native transaction finishes.
While away, clients can overwrite SAREA aliases: ENTER_PREPARE must restore
the retained kernel lock before the deferred return inspects that word.
ENTER_VERIFY preserves the existing ring/lost/pin/staging checks after
EnterVT; only client admission COMMIT waits for native postconditions.
Transient refusals retain this transaction and keep retrying; definitive
abandon uses original via_dma_cleanup and the existing lost-client close.

The read-only Resource Kit wrkc24_3.htm:202–212 and wrkc26_5.htm:12–30
was rechecked for CPU DIB/VGA presentation. Non-transient unsafe abandon
remains bounded and recorded, with explicit recovery retry; transient
refusals never latch the automatic-retry cap. CLOSE after ABORT is CPU
teardown, not renewed render admission. Its original/current file tuple
remains authentic after a DOS generation carry even when render admission
and the backend epoch certificate are withdrawn. No new device reset is introduced.

The common render service must also represent temporary DRM suspension
independently of admission. Closing admission before an entered stop refuses
must keep existing file identity available and return EAGAIN through copied
controls, present, vblank/ages and clip entry, until native postconditions
resume it. Linux's retained DRI lock blocks existing clients without revoking
their files. Definitive loss and failed recovery retain terminal errors;
temporary pause cannot be translated to EACCES before reaching the provider.
The vblank early error must also release its caller reservation exactly
once; an EAGAIN/EIO response cannot leave the common service lock held.

## Part 6 continuation and final verification (Claude, 2026-12-22)

Clock read with date before this entry: `2026-12-22T01:52:05+01:00`. The Codex Part 6 run was
stopped with its implementation uncommitted; it was audited against review
r3 and finished without redoing it. Two native-glue defects were fixed:

- `uc_ddx_stop` aborted the deferred server-lock return on every stop of an
  entered owner. A display that cannot commit its frame retries the abandon
  without another return; the second abort found no transaction and returned
  `-EINVAL`, counted as definitive. The provider ABORT now runs once per
  deferred return (re-armed when a later return re-opens it).
- `stop_adapter` gated an away engine with an unproven idle state on
  `sync()`, which answers `-EAGAIN` for every away engine after LeaveVT. One
  failed idle proof after ABORT therefore looped on a transient refusal with
  the DOS frame on screen. An away engine now goes straight to the
  retained-lifetime stop, which proves idle itself and refuses `-EIO`
  without it.

The canonical Mesa/DDX/module fixture defeats the first idle proof with a
pinned page and requires the next frame-less abandon to finish the
lost-session stop; each fix has a reverted-fix control. The shared
`xddx_leave` wakeup-lock reference was confirmed VIA-only (no other family
supplies `dri1_authorize`/`dri1_vt` or a DRI screen private) and recorded.
Linux v6.1.100 `drivers/gpu/drm/drm_lock.c` was rechecked: `drm_lock_take`
ORs CONT into a held word, `drm_legacy_lock` schedules until it can take the
lock, `drm_legacy_lock_free` retries its cmpxchg writing only the context;
the native master wait is bounded by `UC_VIA_RING_BUDGET_US` per the lead
decision.

Host evidence, serial, `nice -n 19`, `timeout 900`, LeakSanitizer on, native
i386 and H1 executed: 36 of 36 matrix commands pass (whole OpenChrome suite,
28 tests; VIA DRM with the i686 family link; Mesa/WGL; xddx, Render, linuxdrm,
render3d, DRM framework and render node; presenter core and unichrome
lifecycle; DOS VM/VGA and fullscreen; Mach64; kmod groups with H1; kernel-flag
compiles; ABI, API reference, log schema, views, hwledger, hwreport, import
audit, SDK client compile, diff check). The schema generator added the two new
fault-reason literals to `apps/hwreport/log_schema.inc`. All 22 reverted-fix
controls fail at their expected assertion and restore the source bytes.
Source fingerprints (SHA-256 of `git diff --binary -- src tests sdk scripts
third_party apps config` plus the new `tests/host/openchrome_stop_adapter.c`):
before the schema regeneration `c63f1aaa2be4f36ddb7db7dfbebd4c1f5fc22a04078d1f659411ff5a82515e46`, final `8e084b9dc196e0da2436b63ee59c392a5c6b9c99edbd9490e53d6e826bd648a3`. Exact commands, logs
and the control table: `build/codex/chromerec-report.md`, Part 6. No QEMU,
image build, systemd scope, Git write or diary change.

## Part 5 research contract (review r2)

Checked the pinned primary sources online before implementation:
[Linux 6.1.100 drm_lock.c](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_lock.c)
uses compare/exchange, preserves a contended holder and releases a dying file's
lock. The SDK slow path must use that kernel ownership boundary and the
file's assigned context, rather than a process-local slot number.
[Mesa 7.11.2 fire_buffer](https://github.com/notaz/mesa/blob/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_ioctl.c#L675-L720)
retries EAGAIN indefinitely but unlocks and terminates on EIO;
[viaGetLock](https://github.com/notaz/mesa/blob/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c#L895-L922)
expects a blocking lock service. Pending/active recovery remains retryable;
an uncertified finished attempt is terminal for clients.
[X.Org 1.7.7 DRIUnlock](https://github.com/freedesktop-unofficial-mirror/xorg__xserver/blob/xorg-server-1.7.7/hw/xfree86/dri/dri.c#L2192-L2240)
decrements server references before unlocking. Per the Part 5 lead decision,
ABORT releases the server lock with admission closed; COMMIT is preceded by
validation of its unlock preconditions. The complete original callbacks stay.
[OpenChrome 0.6.0 VT callbacks](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_driver.c#L303-L400)
hold the lock through restore. A completed EnterVT followed by a failed native
postcondition uses ordinary stop, since ENTER_COMMIT has resumed clients.

The read-only Resource Kit wrkc24_3.htm:202–212 and wrkc26_5.htm:12–30
describe generic VGA and CPU DIB fallback. Unknown device writers do not
authorize CPU access or firmware. Automatic retained-return attempts will be
bounded and durably recorded; if stop cannot prove safety, preserve the
quarantine and authority fence with a terminal BLOCKED record, requiring an
explicit retry or restart. Never issue unsafe firmware I/O just to clear a fence.
The watchdog also requires a failed return or partial rollback, and the DOS
owner predicate includes its entry/leave transaction.

The SDK's existing transient-error cache is also corrected: EAGAIN/EBUSY
must reach the kernel again, or a later EIO can never reach fire_buffer.
The original two-word ADD_CTX/LOCK/UNLOCK records cross both production
wire encodings; these are existing upstream DRM UAPI records, not new Ciuki
public records. The new SDK lock-personality flag is private.

Rechecked [Linux VIA STOP/idle](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c#L3464-L3468),
[the VIA/Chrome9 candidate retirement](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/linux/drivers/gpu/drm/chrome9/chrome9_engine.c#L14540-L14595),
and [the older OpenChrome KMS command path](https://github.com/freedesktop-unofficial-mirror/openchrome__drm-openchrome/blob/d4911867a1f9374d49619d0910b21c28969d0d96/drivers/gpu/drm/via/via_h1_cmdbuf.c).
The [VIA Chrome9 patch submitted for upstream review in May 2008](https://lkml.iu.edu/0805.3/2636.html) was also rechecked: it supplies a separate Chrome9 PCI table and engine initialization, not a change to this Part 5 ownership/error boundary. No candidate code is imported here.
The first and third ignore idle failure in reset; the candidate explicitly
retains unsafe backing for restart. Part 5 therefore changes ownership,
errors and teardown glue without inventing a device reset or freeing unknown
writers. No pristine upstream body or generated device sequence changes.

## Part 4 research contract (review r1)

Clock read before this entry: `2026-12-21T17:40:55+01:00`.
Part 4 supersedes the Part 3 assertions about failure presentation and
whole-SAREA restoration. The review's failure cases require explicit retry,
rollback, containment and destruction, as well as successful recovery.

Rechecked online against the pinned source:
[OpenChrome 0.6.0 LeaveVT/EnterVT](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_driver.c#L303-L400)
holds the original server DRI lock, invalidates ctxOwner before stopping,
and unlocks after restoration. Recovery must keep that lock throughout its
transaction; it must never memcpy the userspace lock or drawable records.
[Mesa 7.11.2 viaGetLock](https://github.com/notaz/mesa/blob/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c#L895-L922)
only re-emits state when its slow lock path observes changed ctxOwner.
[Linux 6.1.100 DRM lock ownership](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/drm_lock.c)
also requires releasing a dying file's own lock at close.

The engine initialization comes from
[`umsAccelInit` (ScreenInit)](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_ums.c#L634-L661),
without reallocating its retained BOs, plus `viaInit3DState` from EXA
initialization. It is not an EnterVT engine reset. EnterVT contributes
video/offscreen restoration and DRIUnlock; its `kickVblank` is omitted in
live recovery because that transaction never uninstalls the IRQ. This
corrects the Part 3 directive's provenance discrepancy.

The read-only Resource Kit `wrkc24_3.htm:202–212` and
`wrkc26_5.htm:12–30` confirms CPU DIB presentation after acceleration
failure. Idle must be proved before permitting CPU drawing. A failed
certificate keeps device quarantine and must restore the common fallback.
The common DOS transaction must preflight framebuffer quiescence before
parking, cancel that reservation on a pre-LeaveVT refusal, and retain an
explicit partial park after LeaveVT. Its production watchdog retries only
after a failed return or partial rollback, with both DOS ownership and its
entry/leave transaction absent, then uses ordinary owner stop and fallback
when return cannot finish. No new device register sequence is introduced.

Failed-lifetime CloseScreen also traverses LeaveVT's offscreen save. The
pinned [original `viaDRIOffscreenSave`](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_dri.c#L908-L949)
already has a complete CPU memcpy fallback after DMA refusal. Normal native
operation retains its snapshot on DMA failure because completion may be
unknown. After permanent failure, all clients closed and independent idle
proofs, teardown may use that original CPU fallback, with ordinary CPU
snapshot backing, while the lost transport refuses DMA before submission.
It does not re-admit hardware or clear fault/quarantine flags. This avoids
requiring a failed DMA certificate merely to destroy an idle screen.

Ordinary lock acquisition uses the original DRM software/hardware lock
without an implicit engine-idle wait. Only the original
`_DRM_LOCK_QUIESCENT` flag requests that wait; otherwise a hung ring would
prevent acquiring the very lock required to recover it. The module test
checks both policies against a hung ring.

Permanent parked-lifetime destruction also reacquires its exclusive native
aliases and storage for the original destructors, without EnterVT or client
admission. A private retirement scope validates the register lease after
the old front has been withdrawn; it requires quarantine and independent
CPU-idle proof. It never grants general rendering or CPU ownership of an
unknown writer. Released register mappings cannot make ordinary stop skip
the retained owner. Once a client destructor releases a BO, subsequent
owner-stop retries do not try to reacquire that destroyed BO.
Heap authority is adopted before ordinary 3D-owner retirement, without a
new heap mapping or qualification. VGA/register authority remains parked
while live clients prevent destruction. CPU metadata admission is distinct
from checked register I/O, which still requires its concrete owner lease.
The original [Linux VIA FREEMEM](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c#L2714-L2737)
only removes CPU allocator/owner-list records. A permanently lost, stopped
parked master's destructor can call it while clients remain paused;
allocations and command submission still refuse. The canonical parked
media test exposed the earlier unconditional parked refusal as a libdrm
retry timeout. The module test now checks the exact narrow admission and
the continued allocation/client-command refusals.
Failed media close holds the existing DRM exclusion but bypasses ordinary
drawing admission. A native non-blocking transition gate therefore
serializes its original resource destructors with owner stop, recovery and
VT transitions. It never waits in the reverse presenter/DRM order. The
canonical test attempts owner stop from inside original application
retirement and requires EBUSY before any lifetime can change.
Completed owner stop is idempotent. A retry after transport unbind never
calls its freed provider context; partial final access retirement also
skips the detached transport. The canonical failed-lifetime test stops the
owner again after complete unbind.

## Part 3 research contract

Clock read before this entry: `2026-12-21T14:20:37+01:00`.
The lead's Part 3 supersedes the earlier requirement for a new in-place
reset algorithm: compose the existing upstream lifecycle sequences and
require functional hardware evidence before releasing containment.

The pinned Linux v6.1.100 release combines `via_dma.c` into
[`via_dri1.c`](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c#L2930-L3065).
Use the complete quiescent, STOP/cleanup and ring initialization functions;
retain AGP backing and all client/allocator identities. The cleanup's
ignored idle result cannot certify completion. Drain PCI DMA using the
original timeout/abort/handler/workqueue functions before releasing pins.

OpenChrome 0.6.0 has no `via_accel.c`: the complete
[`viaInitialize2DEngine`, VQ/AGP/PCIe and `viaInitialize3DEngine` functions
are in `via_ums.c`](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_ums.c#L405-L635).
Reuse their bodies without another allocation or a mode change. Preserve
scanout, BOs, cursor, application IDs and the private SAREA snapshot.
Invalidate SAREA `ctxOwner` as
[`viaGetLock` in Mesa 7.11.2](https://github.com/notaz/mesa/blob/mesa-7.11.2/src/mesa/drivers/dri/unichrome/via_context.c#L895-L918)
requires, so existing clients re-emit their complete hardware state.

The inspected newer
[`chrome9_engine_fini` at f27a5925](https://github.com/rxrbln/via-chrome9/blob/f27a5925a27d3420b7ffac73e6ec3d6c28ba1543/linux/drivers/gpu/drm/chrome9/chrome9_engine.c#L14540-L14595)
retains wedged mappings for reboot, so supplies no preferable legacy
recovery sequence. Research of the VIA-released source and openchrome KMS
tree is recorded with the implementation evidence below. The read-only
Resource Kit `wrkc24_3.htm:202–212` and `wrkc26_5.htm:12–30` was checked
again: its DIB/display fallback contract supplies no VIA reset sequence.

Recovery must hold the common display/DRI exclusion while allowing only
its own checked device calls. A 2D copy/read-back, original command-DMA
marker round trip and original MPEG/HQV idle predicates form the positive
certificate. Failure retains client admission, quarantine and backing;
neither a generic fault clear nor a later idle answer releases them.

### Part 3 source comparison and implementation

Clock read before this addition: `2026-12-21T15:04:11+01:00`.
Baseline for this part: `cd5056034`, branch `wt/chromerec`.
The earlier sections below retain their historical Part 1/2 conclusions;
Part 3 supersedes their open code obligation 3.

The [VIA-released Chrome9 patch submitted for upstream review in May 2008](https://lkml.iu.edu/0805.3/2636.html)
contains VIA/S3-copyrighted DMA, initialization and hardware sources. Its
command stop/start and reader waits do not restore retained legacy clients
or decoder/display state; several waits are unbounded. Its listed H6 IDs
are not a replacement for the existing H2 pipeline. The newer Chrome9
engine finalization cited above also retains a wedged device for reboot.
Neither supplies a preferable complete recovery transaction for this lane.

The older [openchrome-drm KMS H1 command-buffer implementation at d4911867](https://github.com/freedesktop-unofficial-mirror/openchrome__drm-openchrome/blob/d4911867a1f9374d49619d0910b21c28969d0d96/drivers/gpu/drm/via/via_h1_cmdbuf.c)
uses STOP plus an ignored idle result before TTM unpin/unref; the adjacent
H1 DMA abort helper is disabled. It adds no complete retained recovery.
The newer [KMS module list at ac5e7e1c](https://github.com/rtd1250/drm-openchrome/blob/ac5e7e1ca4d4e000d8ab468816a26fc2f7480ae0/drivers/gpu/drm/via/Makefile)
and [GEM ioctls](https://github.com/rtd1250/drm-openchrome/blob/ac5e7e1ca4d4e000d8ab468816a26fc2f7480ae0/drivers/gpu/drm/via/via_ioctl.c)
provide allocation/mapping and display support, without a command-DMA hang
recovery module. These trees were inspected as primary source code through
mirrors; no new source or device register algorithm was imported.

The transaction composes existing upstream functions in this order:

1. Common presenter and render/DRI lifetime exclusion closes admission,
   refuses active waiters, callbacks or locks and snapshots the whole SAREA.
   Failed queued fences remain failed across every successful retry; their
   references and BO storage remain retained until a certificate.
2. The existing Linux VIA master calls whole quiescent and STOP/cleanup
   functions. It retains AGP backing and original ring parameters. The DDX
   calls whole OpenChrome 2D/VQ/3D initializers and `viaInit3DState`, then the
   Linux master runs whole `via_initialize`. None changes the mode.
3. Original EXA PCI copy performs an actual overlapping blit followed by CPU
   read-back. Original EXA MarkSync/WaitMarker then requires an exact new
   command-DMA sync-BO word; both the cached word and memory are poisoned
   first. Probe pixels survive failed attempts and are restored on success.
4. On decoder-enabled chips, whole original normal/Pro MPEG reset encoders
   and original MPEG/HQV waits verify decoder idle. Original offscreen,
   video and cursor callbacks restore retained display state. Original
   per-engine PCI DMA synchronization/abort/deferred cleanup must retire
   every pinned/staged page and pass full quiescence.
5. Only then may the native owner take over a quarantined heap claim with
   fresh registry authority, retain/remap the same BOs and restore common
   client admission. Whole X.Org DRILock/DRIUnlock normalize the retained
   server lock, and SAREA ctxOwner is invalidated. This is necessary because
   Mesa's fast lock CAS otherwise skips `viaGetLock` and state re-emission.

Every refusal keeps containment and client/BO identities, logs its reason
and leaves CPU console presentation available. The same transaction handles
a hang during either side of DOS handback after the common broker verifies
the returned mode/lease; recovery itself does not call BIOS or advance the
display generation. No generic fault-clear path releases this quarantine.
The common renderer's failed-fence history grows only for actual failure
intervals, uses its existing memory accounting and is freed with its context.

No ABI or public SDK header changes, no panic path, no new PCI identity,
no admission-tier change and no pristine upstream source changes. Native
adaptations and immutable file hashes are recorded in the separate dated
Part 3 PATCHES/UPSTREAM sections. Final host verification and exact outside
sandbox commands are recorded in `build/codex/chromerec-report.md`, Part 3.

Clock read before writing: `2026-12-21T09:02:55+01:00`.
Directive: `docs/directives/fx-chromerec.md`, including the inherited
fx-chromefin amendments. Baseline: `0de80b746`.

## Research and implementation contract

The immutable [Linux v6.1.100 VIA module](https://github.com/gregkh/linux/blob/v6.1.100/drivers/gpu/drm/via/via_dri1.c#L3464-L3468)
was fetched online through the GitHub connector. `via_cmdbuf_reset` sends
STOP and calls `via_wait_idle`. It supplies neither a reset of a permanently
wedged decoder nor restoration of retained application/display state. Do
not use clearing `lost`, a later idle answer or initialization alone as a
certificate for releasing quarantine. The full recovery obligation stays
open until that complete device transaction is implemented and qualified.

The complete [OpenChrome 0.6.0 VT callbacks](https://github.com/X11Libre/xf86-video-openchrome/blob/5e158c76eb3a0fb0db207229697139f8da2faaae/src/via_driver.c#L303-L400)
were fetched online and compared with the retained original. LeaveVT locks
DRI, invalidates ctxOwner, drains acceleration, stops the ring, saves
offscreen/video state and restores outputs/CRTCs. EnterVT restores modes,
video, ring and offscreen storage before unlocking. Preserve those whole
callbacks and their device sequences. The [X.Org lifecycle](https://xorg.freedesktop.org/archive/X11R7.6/doc/xorg-server/DESIGN.txt)
distinguishes VT transitions from screen destruction; the pinned 1.7.7
server controls signatures.

Implement native admission and retained-state transactions at the shared
DRI1 server boundary. Preparation excludes new client calls and checks all
active waiters before the original callbacks run. A committed away state
must have no live ring, DMA pins/staging, IRQ callback or deferred hardware
activity. Keep actual files, BOs, handles and SAREA allocation alive.
Capture SAREA in private storage and restore it before the original return
callback. Reopen client admission only after that callback and all shared
postconditions succeed. Failure retains state; teardown and generic fault
clearing cannot substitute for return or recovery.

This transaction is a prerequisite for firmware-exclusive VGA handback.
Ordinary retained VT success must not be reported as a live-context DOS
transaction: the latter also requires the actual display/fbdev/BIOS broker,
VGA lease return/reacquisition and authority across framebuffer generations.

[DirectDraw Restore](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore)
describes loss and reallocation of surface storage, without promising its
old pixel contents. [WGL context lifetime](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglmakecurrent)
retains a rendering context's association with a compatible device/pixel
format; suspending device access must not silently delete it. These runtime
contracts are distinct from a device stop proof. The read-only Resource Kit
`wrkc24_3.htm:202–212` and `wrkc26_5.htm:12–30` were checked; their common
drawing/fallback guidance supplies no missing VIA reset sequence. No private
text or media is copied into tracked files.

## Evidence

Clock read before this final record: `2026-12-21T10:32:39+01:00`.
Source/test/generated-metadata diff SHA-256: `562bdac82c4c3c77b3fb0c7c82d8f31750058dd1d3e4b016d331f96e00afd602`.

T0 host evidence only; no QEMU, scope, image or physical result.
All commands run sequentially under `nice -n 19 timeout 900`, with
the requested `ASAN_OPTIONS=detect_leaks=0`, `CIUKI_SKIP_H1=1`,
`CIUKI_SKIP_I386=1` and `CIUKI_DISPLAY_ASAN=1`. Full exact commands,
durations, logs and outside-sandbox reruns are in
`build/codex/chromerec-report.md`.

| Check | Result |
| --- | --- |
| `via-drm` | PASS; exit 0; 22.732 s |
| `xddx` | PASS; exit 0; 181.516 s |
| `openchrome` | PASS; exit 0; 397.581 s |
| `mesa` | PASS; exit 0; 11.589 s |
| `wgl` | PASS; exit 0; 29.416 s |
| `unichrome` | PASS; exit 0; 16.805 s |
| `unichrome3d` | PASS; exit 0; 18.207 s |
| `linuxdrm-kernel` | PASS; exit 0; 2.582 s |
| `linuxdrm` | PASS; exit 0; 80.311 s |
| `drm-render` | PASS; exit 0; 1.176 s |
| `i2c` | PASS; exit 0; 8.096 s |
| `ddc` | PASS; exit 0; 13.367 s |
| `xddx-render` | PASS; exit 0; 10.353 s |
| `window` | PASS; exit 0; 3.327 s |
| `render3d` | PASS; exit 0; 21.963 s |
| `kmod` | BLOCKED: read-only Nouveau cache; 16/17 groups pass; exit 1; 202.061 s |
| `abi` | PASS; exit 0; 2.967 s |
| `api-generate` | PASS; exit 0; 0.041 s |
| `api-check` | PASS; exit 0; 0.038 s |
| `views` | PASS; exit 0; 0.134 s |
| `schema-generate` | PASS; exit 0; 8.264 s |
| `schema-check` | PASS; exit 0; 12.778 s |
| `ledger` | PASS; exit 0; 0.087 s |
| `ledger-current` | PASS; exit 0; 0.059 s |
| `hwledger` | PASS; exit 0; 3.318 s |
| `hwreport` | PASS; exit 0; 2.419 s |
| `presenter-manifest` | PASS; exit 0; 0.081 s |
| `presenter-core` | PASS; exit 0; 409.476 s |
| `presenter-fslife-1` | PASS; exit 0; 357.876 s |
| `presenter-fslife-2` | PASS; exit 0; 431.486 s |
| `presenter-fslife-3` | PASS; exit 0; 340.382 s |
| `presenter-fslife-4` | PASS; exit 0; 329.560 s |
| `diff` | PASS; exit 0; 0.125 s |

Native i386/H1 execution and LeakSanitizer remain outside-sandbox
gates. ABI target/native fixed-width checks pass (6074); its native
i386 runtime probe is unavailable (status -31). The outside-sandbox
kmod cache rerun was rejected by the approval system with
`approval request failed`; no alternate cache was used.
Lead cross-review/integration and both full code obligations remain
open. No hardware descriptor/admission tier is promoted.

## Implemented transaction and limits

The shared native server now has optional DRI1 prepare/abort/commit events
around the complete original VT callbacks. In-flight XvMC resource visits,
CPU commits and protocol/resource retirement refuse a transition; idle live
children remain valid. A separate VT-ready hook runs original decoder/HQV
waits only for VT transfers. It does not move hardware reads ahead of the
ordinary resource API's identity/type/bounds checks.

The actual VIA master reserves a private full-SAREA snapshot before closing
admission. The module excludes complete copied calls (including yielding
PIO payload copies), OPEN allocation before context publication, close and
active vblank waiters. OPEN allocation reentry and OOM fixtures verify that
no transition can overlook an unpublished file and that refusal balances
the entry guard. Ring cleanup and
the offscreen snapshot still run through whole original OpenChrome and Linux
functions. Only completed DMA/pin cleanup and a positively detached IRQ may
commit parking. The kernel platform returns the detached IRQ registry claim
so original installation can acquire it again on return. A refused detach
retains all state for retry. Parked IRQ/poll/deferred work touches no device.

The retained copy replaces any changes through a user SAREA mapping before
IRQ restart and original EnterVT. Ring and pinned-DMA postconditions precede
client admission. Shared retained state prevents screen/layout destruction;
partial hardware failure remains latched across generic fault clearing.
Ordinary WGL/media controls, transfers, presentation and close refuse before
engine/presenter entry while suspended, preserving a retryable client. A
suspended native request must not retry the DRI lock until it times out.
Admission is rechecked after a potentially sleeping presenter acquisition.
The native owner recognizes a parked VT before sync/quiesce can charge an
idle failure; common fbdev preserves that `EAGAIN` while unwinding its pin.
The real fbdev composition and an injected suspend during WGL owner entry
exercise this boundary. No successful draw/present or CPU-safety proof is
inferred from a refused entry.

No ABI or public SDK header changes, new panic path, raw client mapping,
second master, GPU identity change or hardware admission is introduced.
The existing no-live-client retirement check stays authoritative for actual
DOS entry. This work does not yet release/reacquire the display's VGA maps
or carry the VIA port, owner platform, DMA backing, DIX/application authority
and WGL backend across a new framebuffer generation through the real DOS
broker. Those remain code obligations, alongside full no-mode-change hung
device recovery and safe quarantine release. No successful VT test closes
either full obligation.
In particular, the production `uc_ddx_stop` still retires a screen and
refuses live clients; it does not yet select this retained VT transaction
for the DOS broker. The existing backend has no retained VIA lease epoch.

The remaining production lifetime crosses `driver.c:stop_adapter`,
`unichrome3d_owner.c:uc3d_owner_stop` and `ddx.c:uc_ddx_stop`, the independent
DDX/platform/master generation checks, actual VGA broker leases and the
shared `drm_carry` contract. The retained VT flag supplies none of those
authority transfers. Closed-client DOS tests and same-generation live VT
tests must remain separately identified until that integration exists.

The generated hardware-report log schema includes the two new retained-VT
restore/commit fault literals (17,675 lexicon entries, previously 17,673).
Its tag, template, key and enum counts do not change; the large wrapped-row
diff is the sorted generated lexicon after those insertions.

## Part 2: common retained display session

Clock read with `date --iso-8601=seconds`: `2026-12-21T11:00:35+01:00`.
Baseline `0c2dd4404`. Rechecked the exact pinned Linux v6.1.100
`via_cmdbuf_reset` and OpenChrome 0.6.0 `VIAEnterVT_internal`/`VIALeaveVT`
online through the GitHub connector. Versions and immutable URLs are above.
The former still discards its idle result; it cannot certify a reset.
The latter provide the complete device VT sequences, including desired-mode,
video, ring and offscreen restoration. The Resource Kit ranges above were
read again. [DirectDraw Restore](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore)
was checked online: surface objects and their storage have different lifetimes.

Implementation decision: add an optional retained-session operation at the
common accelerator/display boundary. Only the DOS transaction selects it;
ordinary mode changes and lease retirement keep their existing stop path.
Preparation reserves private backing before device changes. Capture owned
VRAM after shared DRI/client exclusion and original decoder/engine waits,
before LeaveVT can restore firmware. Keep the existing master, files, DIX
IDs and independently owned BO leases; return the VGA leases exclusively.
Return requires a verified matching framebuffer, its new active registry
lease, the original virtual aliases and explicit platform/transport/client
generation rebinding before original EnterVT. No failed return may fall
through to an unverified framebuffer commit or restart a second owner.
The shared DRM carry contract uses a retained backend lifetime token;
surface/context identity alone grants no current screen authority.

These are platform lifetime/storage operations. They introduce no device
reset algorithm, no successful missing service and no quarantine-release
certificate. Full hang recovery remains subject to a whole qualified
upstream device sequence, independently of successful session restoration.

Clock rechecked: `2026-12-21T11:28:33+01:00`. The production fullscreen
presentation lease is revoked before DOS admission; therefore native WGL
fixtures alone cannot close the runtime obligation. Extend that common
lease lifecycle with a retained suspension: exclude lease transfers/frames,
keep its holder/token and original generation, preserve an already suspended
desktop grant, and block presentation/watchdog retirement while DOS owns VGA.
Only the verified returned framebuffer and completed accelerator restoration
can move its tuple. Device-file requests keep their existing backend epoch
authentication; presentation authority resumes with the new lease tuple.
Native resident surface IDs are invalidated for ordinary DirectDraw Restore,
while retained WGL/Mesa client BOs keep their storage. A holder that exits
while away receives no restored authority and follows ordinary revoke after
return. All device sequences remain the complete upstream callbacks above.

Clock rechecked: `2026-12-21T11:49:45+01:00`. A larger DOS VBE LFB overlaps
the retained offscreen BO/3D allocations. Keeping those physical leases
active would either reject the DOS mode or lend storage without exclusive
authority. Following the same DRM master exclusion and Windows storage/object
lifetime distinction, snapshot the complete owned extents, revoke native
aliases, return their physical leases, and acquire one exclusive CPU tail
lease. The common DOS mapper can borrow only an extent validated by that
retained provider. After the broker withdraws the guest mapping and verifies
the desktop, return the CPU lease and reacquire each original private extent
with fresh registry authority. Rebind the native BO/resident/3D lease records;
retain logical DRM handles, files and context identities. Refuse unknown
overlapping owners before changing hardware. This is a healthy suspension,
not a release of hung-device quarantine.

## Part 2 — focused positive evidence

Clock read: `2026-12-21T12:04:22+01:00`. Focused native composition passed:

```bash
env ASAN_OPTIONS=detect_leaks=0 CIUKI_SKIP_H1=1 CIUKI_SKIP_I386=1 CIUKI_DISPLAY_ASAN=1 nice -n 19 timeout 900 python3 -B -m unittest tests.host.test_openchrome_ddx.OpenChromeDdxTests.test_canonical_wgl_binding
```

Exit 0, 92.350 s (`build/codex/chromerec-p2-live-dos-10.log`): actual
display/fbdev, BIOS broker, VESA DDX, one actual registry, whole native
OpenChrome/master/Linux module/Mesa/WGL paths, at 16/32 desktop bpp. Live
decoder parent/surface/subpicture records and WGL clients survive VRAM and
SAREA overwrite, mode 13h and larger 1024x768x32 VBE, repeated generations,
preflight allocation cuts and a return-alias failure/retry without another
BIOS call. CPU/BIOS/scheduler/device responses remain modeled; this is host
evidence, not a physical GPU recovery or hardware qualification.

Development failures found and corrected: missing retained-master link root,
admission returning EBUSY rather than EAGAIN for a parked existing client,
test transport calls bypassing production generation normalization, use of
the ordinary `live()` predicate while the common framebuffer change is
reserved, GNU99 allocator-model alignment, and registry owner-name pointers
surviving slot reuse. The final matrix additionally tests foreign aperture
ownership refusal and exact CPU-tail bounds. Results of that matrix and
default-LSan/i386/H1 lead reruns are recorded separately below/in the report.

Clock read: `2026-12-21T12:23:35+01:00`. Publication review found that writing
the renderer's new generation just before clearing the away flag could
transiently revoke the old client's qualification or qualify the pending
generation. Keep a separate stable suspended generation until release/acquire
publication of the completed outer transaction. The canonical WGL fixture
models that intermediate write and verifies old-generation qualification
and refusal of the pending generation while away. This changes native
metadata publication only; original hardware callbacks are unchanged.


Clock read: `2026-12-21T12:30:05+01:00`. The retained provider now answers
with the actually authorized positive byte count, bounded by its measured
CPU lease. The common linear/banked DOS path uses that bound before checking
RAM overlap or mapping, so an inflated firmware VRAM estimate does not deny
a supported smaller mode or authorize memory past measured storage. The
canonical VBE fixture advertises 16 MiB while the native owner measures 8
MiB and requires an exactly 8 MiB mapping. It also checks prefix refusal,
end truncation and refusal beyond the physical lease. No memory ceiling or
device mode programming sequence changes.


Final resource-class audit: `registry_valid` also accepts quiescing records,
so native return explicitly requires `RS_ACTIVE` in both the common gate and
the DDX's exact-prefix proof. The canonical fixture tries the genuine old,
quiescing framebuffer while DOS still owns VGA and requires refusal before
any mapping or ownership change. All DDX access leases, including the sparse
BLT register aperture, are returned after complete healthy parking; their
reserved virtual windows survive for exact-alias reacquisition. The fixture
requires that the CPU/DOS tail is the only active native MMIO claim while
away. No quarantined claim is reactivated by this path.


Schema regeneration adds only three native code literals (`ddx_session.inc`,
`unichrome-dos-session`, `video/display_session.h`): 17,675 to 17,678. Its
sorted hash rows rewrap; tags, record patterns, parts, keys and enums are
unchanged. API regeneration changes no public reference.


## Part 2 — final host results and current obligations

Clock read before this record: `2026-12-21T13:15:38+01:00`. HEAD
`0c2dd4404`, branch `wt/chromerec`; no Git mutation, diary edit, QEMU,
systemd scope or image build. All 37 recorded checks end with exit 0 under
the owner's `ASAN_OPTIONS=detect_leaks=0`, `CIUKI_SKIP_H1=1`,
`CIUKI_SKIP_I386=1` exclusions, sequentially at nice 19 with 900 s limits.
Exact commands, timings and logs are in `build/codex/chromerec-report.md`
(Part 2) and `build/codex/chromerec-part2-results.json`.

The broad matrix passes the complete family/shared suites, all 17 selected
kmod groups, the ABI/API/schema/ledger checks, presenter-core and all four
fullscreen-lifecycle groups, plus selected DirectDraw/Direct3D/USER tests.
Final revalidation after the last native publication/aperture/access changes
passes the actual retained DOS composition, rebuilt full VIA module and
both nm collision audits, Mesa/WGL/owner suites, three kmod family/lease
groups, common retained-session/mode tests and ABI/API/schema/ledger checks.
Native composition covers the active-prefix proof, all MMIO returned, the
16 MiB firmware estimate bounded to measured 8 MiB, repeated 16/32-bpp
contexts, VRAM/SAREA overwrite and failure/retry containment. No physical
GPU reset or 3D raster qualification is inferred.

| Obligation | Current result |
| --- | --- |
| 3: complete no-mode-change GPU-hang reset/restoration and quarantine release | OPEN; no complete qualified whole-device sequence or release certificate was implemented. STOP/idle or later-idle observations do not suffice. |
| 5: common retained application/WGL DOS handback | IMPLEMENTED; host-composed positive evidence through production common display/Win32 presentation/DRM and original native callbacks. Physical qualification is pending. |
| Lead gates | Default LeakSanitizer and native i386/H1 remain unverified; exact outside-sandbox commands are in the report. Integration and image/hardware qualification remain with the lead. |

The ABI oracle passes 6,074 target/native fixed-width checks; its -m32
runtime probe is unavailable (status -31). No public ABI/SDK header changed.
No new panic call, diary/root edit or source-pin mismatch was found. All
17 kmod groups pass in this part; the historical read-only cache failure
from Part 1 did not recur, and no cache/sandbox workaround was used.

Source manifest (changed code/tests/provenance/schema, no image):
`build/codex/chromerec-part2-source-sha256.txt`, 47 files; manifest SHA-256
`eb4fceb0c3fbbf893f6cb40ef517217116cea64fd25dce9f533bfda9d475ea49`.
No owner decision is pending. The recovery obligation remains mandatory;
the lane remains incomplete and the support/admission descriptor is unchanged.

### Part 3 final verification

Clock read before this entry: `2026-12-21T16:45:06+01:00`.
All 40 final sequential host commands pass with the explicitly
requested sandbox LSan/i386/H1 exclusions. Focused shared renderer recovery/worker/owner/restoration checks
and all five bounded presenter groups pass. Family, DRM/Mesa/WGL, shared
DDX, module/relocatable-link/nm/frame, ABI, API, generated views/schema
and hardware-ledger checks pass. The stale server-lock retry failure
and changed timeout-receipt result found during verification are fixed.
Repeated decoder recovery with real clients in both pixel formats and
exact timeout results before/after recovery are covered.

Exact commands, results, logs, primary-source comparison and lead reruns
are in `build/codex/chromerec-report.md`, Part 3. No physical or image
qualification is claimed; hardware/admission tiers are unchanged.
Source/test/import diff SHA-256: `5a2f0c76177c2a44776a62f0fb96082dacc013e902107ffcb40dbb7d1d82f055`.


## Part 4 verification results

Clock read with `date --iso-8601=seconds` before this entry: `2026-12-21T20:25:36+01:00`.
All eight round-1 findings are implemented. The final host matrix has 43 distinct
successful commands, with the six intentional reverted-fix assertion
failures recorded separately. The complete VIA/OpenChrome family and
shared DRM/xddx/render3d suites, all five presenter groups, the selected
DirectDraw runtime cases, common retained DOS/lease/mode transactions,
kmod integration, ABI layout, generated API/views/schema and hardware-ledger
checks pass. Final canonical coverage includes live failed recovery and
permanent parked WGL/media teardown in both pixel formats, owner-stop
exclusion during media retirement, and repeated stop after complete unbind.

The full verification table, source/test/import diff hash, per-finding
negative controls, primary sources, resolved development failures and exact
outside-sandbox lead commands are in
`build/codex/chromerec-report.md`, Part 4. Every host command ran sequentially
under `nice -n 19 timeout 900`. The sandbox used the owner's explicit
`ASAN_OPTIONS=detect_leaks=0`, `CIUKI_SKIP_H1=1` and
`CIUKI_SKIP_I386=1`; default LeakSanitizer and native i386/H1 execution remain
lead environment gates. A read-only shared Nouveau generated-source cache
was replaced temporarily by a worktree-local cache for module checks; the
original symlink was restored and no shared cache was written.

No public ABI/SDK header changed, no new panic call was added, and pristine
upstream checks and cross-library `nm` duplicate-definition audits pass.
No code obligation or owner decision remains in this lane. Lead cross-review,
integration with the frontend/rotation/H6 lanes, image acceptance and
physical functional qualification remain. Host register/packet models do
not establish physical decoded pixels or hardware hang recovery; no hardware
admission/evidence was promoted. No image, QEMU, systemd scope, Git mutation
or development-diary edit was performed.

## Part 5 final verification

Clock read with date before this entry: `2026-12-21T22:30:22+01:00`. Base HEAD: `8709e610268247c11b6814eb1e6c8963dba1fb88`.

All 37 selected host/compiler/generator/audit commands pass with ASan/UBSan
where supported; sandbox runs use the owner's external `ASAN_OPTIONS=detect_leaks=0`,
`CIUKI_SKIP_H1=1`, `CIUKI_SKIP_I386=1` and `CIUKI_DISPLAY_ASAN=1`.
Commands are serial under `nice -n 19 timeout 900`. The full OpenChrome and
shared xddx suites, Mesa/WGL, VIA module/replay and nm collision audits,
UniChrome 2D/3D, shared DRM/render3d, selected kmod groups, common presenter,
real DOS ownership paths, ABI, schema/API generation, and hardware-report
checks pass. Three changed SDK client units also compile with canonical
i686 PE flags. No public SDK/UAPI record changed. The generated schema adds
two patterns (4842 to 4844) and one key (11644 to 11645); packed-array
index shifts explain its large generated diff. Schema --check and hwreport pass.

Withholding the watchdog predicate, terminal error, SDK slow lock or kernel
context assignment causes the expected assertion failures. All four source
mutations restore their original bytes. The SDK oracle explicitly enables
assertions with production layout defines and invokes actual LOCK_HARDWARE;
it waits through PREPARE/START, verifies state re-emission after unlock, and
tests close while the SDK lock is held plus server reacquisition.

Canonical failure injection adds excess references through original DRILock;
COMMIT is refused, ABORT invokes original DRIUnlock and releases the actual
shared server lock. A native resident-row refusal after ENTER_COMMIT exercises
ordinary stop. The common watchdog test caps abandon refusals at three,
queues one hardware-log policy record and requests durable commit, then
performs no automatic work over another 200 polls; explicit retry succeeds.

Exact commands, results, log paths and lead reruns are in
`build/codex/chromerec-report.md`, Part 5. Default LSan and native i386/H1
execution, lead review/integration and physical functional qualification
remain outside this sandbox. No image, QEMU, systemd scope, git add/commit/merge or
dev_diary change was performed. No admission tier was promoted.

Source/test/import diff SHA-256 (excluding this validation document): `24261df22610c2e4981c5bfe2e4a437c0d49be0879aee968ae4e27071235ed52`.

## Landing on the integration tree (fx-recland, 2026-12-23)

`wt/chromerec` was merged onto the integration of fx-chromefin Parts 8-17
and fx-vialand (`402156bc6`). The host suites found two interactions that
neither branch has alone. Both are fixed in the landing:

1. **A failed certificate froze the CPU presenter.** Parts 12-14 release a
   resident screen at an ordinary stop (`unichrome/ddx.c` `stop_home`)
   through the server's sync and AdjustFrame. After a failed live
   certificate the server is faulted (`chrome_port_fault`), so the release
   failed (-EIO). `result()` then cleared `cpu_safe`, and the contained CPU
   presenter could not draw. Now `sync` skips a faulted server once the
   stop task runs. A failed lifetime's home (`stop_failed_home`) writes the
   VIAAdjustFrame origin registers for both IGAs (`home_registers`, shared
   with the panic home). It then waits one retrace through
   `uc_engine_retrace` (`engine.c`, the loop `wait_vblank` already used).
   Host model: `openchrome_recovery_test.h` entry 3, a failed certificate,
   then the ordinary stop, then a CPU fill. The fixture reads Input
   Status 1 through the VIA MMIO VGA mirror (0x83DA; OpenChrome
   `via_ums.c` `vgaHWSetMmioFuncs(hwp, MapBase, 0x8000)`). Withholding
   either change fails it (stop error -5, `fbdev_fill` refused).
2. **The Part 7 kernel lock met the lost-device loader.** With Parts 14-17
   the UniChrome device follows its lease. It answers 0 for a request it
   sets aside or discards (`sdk/mesa/device.c` `exchange`: paused, lost,
   or a contended LOCK's EAGAIN). `drmGetLock` took that 0 as the grant,
   and Mesa aborted in `viaFlushDmaLocked`. After a reopen, the context's
   LOCK named the retired client's context, which the new client refuses
   (-EINVAL), and drmGetLock aborts on that. Now `drmGetLock` and
   `drmUnlock` read the grant from the word in the context's view
   (`lock_word_take`, `lock_word_free`). Without it they apply
   `drm_lock_take`'s rule through that view: an unheld word only, waiting
   for another holder. `unichrome_reopened` moves the context to the local
   word (`kernel_lock` 0, `view_retired`). `mesa_unichrome_wgl_test.c`
   `shared_map_case`:
   - A locks through the view after the reopen;
   - D: the master holds the lock, three EAGAINs, then the kernel grants it;
   - E: a covered lease, the unheld word taken through the live view.

   Each of the three changes fails its case when withheld.

Commands, logs and the decisions left to the lead are in
`build/codex/recland-report.md`.
