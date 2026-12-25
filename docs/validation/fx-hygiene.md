# fx-hygiene report — tracked-tree cleanup and documentation reorganisation

Written 2026-12-10 12:05 by the implementer (Claude Opus) in
`/home/peronslayer/Desktop/CiukiDEV/CiukiOS-wt-hygiene` (branch `wt/hygiene`, base
`6af54a342`). Nothing is staged or committed: removals are plain working-tree
deletions (725), so the lead stages explicit paths (`git add -u -- docs patches scripts tests README.md`
plus the 6 new files listed below; never `git add -A`).

## Summary

| Area | Result |
| --- | --- |
| `docs/directives/` | 858 → 145 tracked directives (+ README). 713 directives of finished work removed; `README.md` rewritten as the list of what stays and why. |
| `docs/` outside directives | 3 orphan G18 notes merged into the indexed `g18-shell-integration.md`; new `docs/design/README.md` (design index: contracts first, then all 293 records by area) and `docs/validation/README.md`; `docs/README.md` rewritten as a folder index. No in-force design record removed (see "Docs kept"). |
| `scripts/` | 1 removal (`build_run_full_cd.sh`). Every other script is imported or run by build, test, release or physical-log code. |
| `tests/` | 2 removals (dead fixture, stale handoff report); 2 validation records moved out of `tests/` into `docs/validation/`. |
| `patches/` | 1 removal (patch for the archived SBEMU build). |
| Root | `Roadmap.md` → `docs/roadmap.md`, `DONATIONS.md` → `docs/donations.md`; a stray tracked symlink `"third_party/win_bg/Caff\303\250.bmp"` (literal quotes in the path) removed. The root now holds only AGENTS.md, README.md, CHANGELOG.md, LICENSE, VERSION, Makefile and dot-files. |
| Validation links | 161 validation records: links/paths to removed directives rewritten to `` `docs/directives/<name>.md` (in git history) ``; no other text changed. |

Untouched by rule: every path changed by the eight running lanes (biosfast, chromeops,
intelops, modeseam, nvops, radeonops, safedisc, tdfxops: their diff against the merge
base plus their uncommitted files, 470 paths), `src/`, `sdk/`, `apps/`, `third_party/`,
`assets/`, `legacy/`, `dev_diary/`, `CHANGELOG.md`, licences and notices,
`tests/host/win32/`, savage tests and `docs/validation/fx-{modeseam,safedisc,biosfast}.md`.

## Method

Primary sources: the directive's own rules, `AGENTS.md` (Repository hygiene, Legacy
archive, Development diary) and the repository itself; no external source applies to
a repository cleanup.

1. **Reference scan.** A scratch scanner tokenised every tracked text file (including
   `third_party/`, excluding binaries) and recorded, for each candidate, every file that
   names its basename. For directives a match counted when preceded by `directives/`,
   or bare where no same-named sibling exists in the referring file's directory
   (223 directive basenames collide with `docs/validation/` record names; a bare
   `fx-x.md` inside `docs/validation/` names the sibling record, not the directive).
   Glob citations in code (`fx-inst-*.md` in `scripts/test/installer_cases.py`,
   `fx-browser2-*.md` in `tests/host/netsurf/test_browser2.py`) were added by hand.
2. **Keep rule (directives).** Keep when cited by anything that stays and is not edited
   here: code, tests, scripts, config, `AGENTS.md`/README/CHANGELOG, a design record,
   the dev diary (not editable in this lane), or another kept directive (transitive
   closure); keep `f0-42*` (named by `AGENTS.md`); keep directives without a recorded
   outcome. Citations from `docs/validation/` are not blocking: those links were
   rewritten to "in git history" as the directive prescribes.
3. **Finished evidence.** Every removed directive has at least one of: index state
   "delivered/merged/…" in the old `docs/directives/README.md` (385), a validation record
   (93 + 25 found by identifier), its outcome in a design/validation record (68), a diary
   or CHANGELOG entry (45), or merge commits naming it. The 9 rounds without any match
   were checked by hand against merge subjects (e.g. `Merge wt/fx-28`, `Merge wt/g32b`,
   `Merge wt/integ2: integration repair … third parts`; `r1-stable-releases` delivered
   `scripts/release_stable.py`).
4. **Dangling sweep after the changes.** A second scanner resolved every markdown link
   and every literal repo path in all tracked and new files (except `third_party/` and
   `legacy/`) against the 725 removed/moved paths. Remaining hits: 3, all explained
   below (diary link, annotated table row). A link check on every file edited here
   found no broken target.

## Removal table (non-directive)

| Path | Reason | "No references" evidence |
| --- | --- | --- |
| `scripts/build_run_full_cd.sh` | One-off 0.8 wrapper (build_full_cd.sh + qemu_run_full_cd.sh), last changed 2026-05-05; not a Makefile target (Makefile runs `build_full_cd.sh` directly for `legacy-build-full-cd`). | `rg 'build_run_full_cd\|run_full_cd'`: only `qemu_run_full_cd.sh` (a different file) and its own body; no doc, test, config or Makefile reference. |
| `patches/sbemu-ich-32-slot-ring.patch` | Applied only by `scripts/build_sbemu_fallback.sh`, archived in `legacy/CiukiOS-scripts-legacy-2026-10-09.zip` (not to be restored, AGENTS.md); SBEMU replaced by the VSBHDA fallback (`build_vsbhda_fallback.sh`, its own patches). Also absent from branch `legacy-0.8`'s scripts. | `rg 'sbemu-ich-32\|sbemu-ich'` outside `patches/`: 0. `git log -S'sbemu-ich-32-slot-ring'`: only the add (c36be3654) and the archive commit (868cac9e8). |
| `"third_party/win_bg/Caff\303\250.bmp"` (tracked path with literal quotes) | Mode 120000 symlink to `/home/peronslayer/Desktop/CiukiOS/"third_party/win_bg/Caff\303\250.bmp"`, dangling; committed by accident in 3a7dafd99 (fx-t23q3). `third_party/win_bg/` is private and ignored (`.gitignore:51`). Not under the protected `third_party/`. | `rg 'win_bg'` hits only the ignored real directory `third_party/win_bg/`; nothing names the quoted path. |
| `tests/host/dos/hook_exec.asm` | Dead fixture: its only user (`files["/H50EXEC.COM"] = asm("tests/host/dos/hook_exec.asm", …)`) was removed in b72f282f9 (2026-10-23). | `rg 'hook_exec\.asm'`: 0; templated asm loaders in `tests/host/dos/{unified_file,unified_binding,batchpause}.py` enumerate other sources (h56/h57/batchpause). |
| `tests/host/fs/STORAGE-REPORT.md` | Stale f1-09 handoff report to the lead (2026-10-10, "ready for the lead's diff review"); its two links point to `STORAGE-VALIDATION.md`, removed in 0f4436bac. The outcome is in `docs/validation/` and the diary. | `rg 'STORAGE-REPORT'`: 0. |
| `docs/design/g18-launch.md`, `g18-shell-links.md`, `g18-shortcut-shell.md` | Merged (verbatim, under three `##` headings) into `docs/design/g18-shell-integration.md`, the G18 record that `os-feature-inventory.md` links. | `rg 'g18-launch\|g18-shell-links\|g18-shortcut-shell'`: 0 before the merge. |
| 713 directives | Finished work; see the appendix (one row per file with its finished evidence). | Appendix column 3; dangling sweep: 0 remaining links. |

## Moves

| From | To | References updated |
| --- | --- | --- |
| `Roadmap.md` | `docs/roadmap.md` | `README.md` (Roadmap link), `docs/README.md`, `docs/overview.md`; `docs/design/display-driver-model.md` table row annotated "(now `docs/roadmap.md`)"; internal links of the file rebased (`docs/x` → `x`, `dev_diary/` → `../dev_diary/`, design contracts → `design/README.md`). |
| `DONATIONS.md` | `docs/donations.md` | `README.md` ("Support the project"). |
| `tests/host/fs/F1-12-VALIDATION.md` | `docs/validation/2026-10-10-f1-12-integration-research.md` | none existed. |
| `tests/host/proc/FILES-REPORT.md` | `docs/validation/2026-10-10-f2-03-files-and-paths.md` | its own self-reference line (49). |

## Documentation reorganisation

- `docs/README.md`: folder index (design, validation, directives, licenses,
  screenshots), then build/run/test, using, developing, releases and procedures, and a
  short paragraph naming the seven foundation contracts. It now also links the 1.0
  alpha screenshots, the 1.0 alpha and rc release notes, credits and donations, which
  it did not before.
- `docs/design/README.md` (new): the step-contract lists that were in `docs/README.md`
  (links rebased), plus the unified CiukiDOS contract (binding per AGENTS.md, previously
  not indexed), plus every other design record grouped in nine areas (graphics 75,
  audio 17, network 26, storage 19, DOS 8, Win32/Win16 12, security 3, system 22,
  desktop/apps 44). Four records whose first lines say "Superseded" are marked.
  `README.md` now points "Design contracts" there; the F0 validation README's
  "listed in `docs/README.md`" now says `docs/design/README.md`.
- `docs/validation/README.md` (new): naming conventions, how to read a directive marked
  "in git history", entry-point records (including the two playbooks
  `scripts/test/dos_calibrate.py` reads).
- `docs/directives/README.md`: rewritten; the 474-row stale index (states from October)
  is replaced by the 144 kept directives with the citation that keeps each one, and the
  recovery commands for removed ones.
- No folder of `docs/` was renamed or moved: `docs/validation/` is written by every
  lane and read by scripts by path, and moving 1,040 records would collide with the
  running lanes' merges.

## Docs kept (checked, not removed)

- 24 design records had no inbound link at all (e.g. `amd-pata-adapter.md`,
  `fullscreen-lifecycle.md`, `wgl-swap-control.md`, `linux-netdev-compat.md`). Each is a
  current record of implemented behaviour (in force); they are now indexed in
  `docs/design/README.md` instead of removed.
- Superseded design records (`cirrus-2d.md`, `mach64-2d.md`, `tdfx-2d.md`,
  `riva128-2d.md`, the ViRGE half of `s3-trio64-virge.md`, `hardware-id-coverage.md`)
  all state they are kept for the decisions they document and are linked from in-force
  records; kept.
- `docs/release-notes-1.0-alpha.md` (linked by the diary), `release-notes-1.0-rc.md`
  (template named by `release-process.md`), `windows-portable-release.md` (0.8 bundle,
  AGENTS.md) kept.
- `tests/host/fs/REPORT.md` and `tests/host/fs/VALIDATION.md` (f1-01 records) stay:
  cited by `dev_diary/2026-10-10-04-…` and by the header comment of
  `src/kernel/fs/fat.c` (not edited in this lane). See proposals.
- `tests/host/netsurf/fixtures/g26-images.md` is the provenance/licence note of its
  fixture images; kept.

## Verification

All runs from the worktree root, one at a time, `nice -n 19`, `timeout 900`, output in
`build/codex/hygiene-logs/<name>.log`.

| Check | Command | Exit | Result |
| --- | --- | --- | --- |
| Tester logs | `python3 -B tests/host/test_testerlogs.py` | 0 | 16 tests OK |
| Acceptance | `python3 -B -m unittest discover -s tests/host -p test_acceptance.py` | 0 | 190 tests OK (1 skipped) |
| Other acceptance suites | `… -p test_batchpause_acceptance.py`, `test_cdaudio_acceptance.py`, `test_indexed_ddraw_acceptance.py` | 0, 0, 0 | 5, 1, 5 tests OK |
| Native-layout inventory | `python3 -B -m unittest discover -s tests/host -p test_native_layout_inventory.py` | 1 | 10/11 OK; 1 failure **not caused by this lane**: `--check-classes` reports unclassified=7, stale=1, all in `src/kernel/drivers/video/s3savage/platform.c` (lines 227–480), last changed by the base merge a4a883967 (fx-biosfast); this lane touched no `src/` file. Same result from `python3 -B scripts/native_layout_inventory.py --check-classes --summary` (exit 1, `nl-check.log`). |
| API reference | `python3 -B scripts/gen_api_reference.py --check` | 0 | up to date |
| Log schema | `python3 -B scripts/gen_log_schema.py --check` | 0 | up to date |
| Localisation | `python3 -B scripts/l10n.py check` | 0 | 10,971 marked strings, catalogs complete |
| ABI section | `bash scripts/test/host_kernel_tests.sh --abi` | 0 | PASS (132 desk opcodes distinct) |
| Release dry-run tests (read `docs/beta-testers.md`, release notes) | `python3 -B -m unittest discover -s tests/host -p test_release_stable.py` | 0 | 29 tests OK |
| DOS hook layout (next to the removed asm) | `python3 -B -m unittest discover -s tests/host/dos -p test_hook_layout.py` | 0 | 4 skipped (needs a built image); the removal proof is the git history above |
| Dangling references | scratch `dangling.py` over all tracked/new files | — | 3 hits, all expected (see Decisions 1) |
| Lane overlap | every worktree's diff against its merge base plus its uncommitted files, intersected with this lane's 900 changed paths (rechecked at the end, including `wt/uiperf4`, started during this lane) | — | 0 overlaps |
| Links in edited docs | shell loop resolving every relative link of the 11 new/edited index files | — | 0 broken |

No C, SDK or kernel file and no ABI header was touched, so no `ciuki-cc` or
`build_kernel.py` compile applies; no syscall or message number was used.

**Canonical build impact (lead's job).** Nothing removed is read by `make build-full`,
`build_image.py`, `build_kernel.py` or `build_cd.py` (checked with `rg` for each path).
`docs/licenses/` is untouched. The only Makefile-adjacent removal is
`scripts/build_run_full_cd.sh`, which no target calls. `Roadmap.md`/`DONATIONS.md` are not
copied into the image or the CD by any script.

## Decisions needed (lead)

1. **Diary link to the old roadmap path.** `dev_diary/2026-10-01-01-release-0-8-0-0-8-3.md:29`
   links `../Roadmap.md`, now `docs/roadmap.md`. The lane may not edit the diary;
   AGENTS.md allows only removing details there. Options: update the link path (a path
   correction, no decision changed) or leave it as a historical reference.
2. **Possible integration loss in `tests/host/test_radeon_ddx.py`.** Merge 22e5f6a2b
   (2026-11-26, "integration with the unified server resolved") dropped
   `test_shared_extended_services`, `test_shared_modes`, `test_initial_configuration` and
   `test_native_video_helpers`; their sources `tests/host/xddx_{extended,modes,initial,video}_test.c`
   are now compiled by nothing (no reference in this tree or in any running lane's
   worktree). `extended_test.c` also needs `xddx/extended.c`, which no longer exists.
   Not removed: decide whether the unified tests replace them (then remove the four
   files) or the merge lost coverage (then restore the tests). The radeonops lane owns
   the area.
3. **Native-layout classification of `s3savage/platform.c`** (7 unclassified, 1 stale
   after the fx-biosfast merge) needs a classification pass; it fails
   `test_native_layout_inventory` on the base as well.
4. **Manual test entry points not wired into any suite.** These compile/run only by
   hand; none is referenced by a runner, Makefile or doc. Wire each into its suite or
   remove it: `tests/host/desktop/{dosbox_fit_bench,music_benchmark,wallpaper_bench}.c`,
   `tests/host/dos/run_properties.sh`, `tests/host/dos/run_selector.py`,
   `tests/host/usb/hid_run.sh`, `tests/host/net/bridge_run.py`,
   `tests/host/vm/panel_compile.c`, `tests/host/lwip/import_test.py`,
   `tests/host/fs/{test_diskmgmt2.c,diskmgmt2_fixture.py}`,
   `tests/host/desktop/diskmgmt_target.py`, `tests/host/sis315_vendor/sisdec.py`,
   `tests/host/hlfps3_frame_model.py` (2026-12-08, has a usage line).
5. **`fx-browser2-wpe.md`** (WebKit WPE feasibility study) has no recorded outcome; kept.
6. **Code comments as the reason directives stay.** 30 of the 145 kept directives
   are kept only because a source/test comment cites them (e.g.
   `tests/host/dosvm_*_test.inc`, `sdk/netsurf/port/responsive.h`,
   `src/kernel/include/ciuki/abi.h` for `sec-lead-decisions.md`). If the lead prefers,
   those comments can cite the validation record instead in a later lane, after which
   the directives can go.
7. **History.** The accidental symlink and the removed directives stay in git history;
   no history rewrite is proposed.

## Proposals for code reorganisation (not applied)

- `tests/host/` holds 1,340 files directly at its top level (3,388 under it). Group them
  by area like the existing `desktop/`, `fs/`, `dos/`, `net/` folders: a `gpu/` folder for
  `xddx_*`, `mesa_*`, `*_ddx_test.c`, `gallium_*`, `nouveau_*`, `i915_*`, `radeon_*`;
  `dosvm/` for `dosvm_*`. This touches every GPU lane's test paths and
  `scripts/test/host_kernel_tests.sh`, so only after the GPU lanes merge, in one lane
  that updates all runners.
- `scripts/`: the 0.8 scripts used only by the `legacy-*` Makefile targets
  (`build_full.sh`, `build_full_cd.sh`, `qemu_run_full.sh`, `qemu_run_full_cd.sh` and
  their helpers `build_jemm_monitor.sh`, `build_hdpmi_host.sh`, `build_vsbhda_fallback.sh`,
  `build_vbesvga_driver.sh`, …) could move to `scripts/legacy/` with the Makefile updated,
  or be retired when the owner retires the `legacy-*` targets (AGENTS.md: until each
  component is migrated or retired).
- `tests/host/fs/REPORT.md` and `VALIDATION.md` → `docs/validation/2026-10-10-f1-01-*.md`,
  updating the comment in `src/kernel/fs/fat.c:1` (and the diary link, if allowed).
- `patches/` (15 files, for the DOS host tools and the GRUB4DOS loader built by 0.8-line scripts) could move to
  `third_party/<project>/patches/` beside each upstream, as the newer ports do
  (`sdk/netsurf/patches/`, `apps/sshd/patches/`).
- `misc/` holds the boot splash and the 0.8 wallpaper sources; AGENTS.md names
  `misc/CiukiOS_SplashScreen.png`, so a move to `assets/brand/` needs an AGENTS.md change.

## New files to stage

`docs/design/README.md`, `docs/validation/README.md`, `docs/roadmap.md`,
`docs/donations.md`, `docs/validation/2026-10-10-f1-12-integration-research.md`,
`docs/validation/2026-10-10-f2-03-files-and-paths.md`. (`docs/directives/fx-hygiene.md` is the
lead's directive, untracked before this lane.)

## Appendix: removed directives (713)

| Path | Finished evidence | Reference evidence |
| --- | --- | --- |
| `docs/directives/101-a-general-speed.md` | finished: validation record docs/validation/101-a-general-speed.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/101-b-dos-video-accel.md` | finished: outcome in docs/validation/101-dos-video-accel.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/101-b-report-round1.md` | finished: outcome in docs/validation/101-dos-video-accel.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/101-c-loader-menu-hlt.md` | finished: outcome in docs/validation/101-loader-menu-idle.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/101-d-dos-video-native.md` | finished: outcome in docs/validation/101-dos-video-native.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-21-bounded-kernel-latency.md` | finished: index state: delivered and merged 2026-10-14 (serial  | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f0-22-hardware-log-cost-and-timer-gaps.md` | finished: validation record docs/validation/f0-22-hardware-log-cost-and-timer-gaps.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-23-volume-integrity-log-rotation-latency.md` | finished: index state: delivered and merged 2026-10-15 (two FAT | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-24-serial-interleaving-and-timer-gaps-on-hardware.md` | finished: index state: delivered and merged 2026-10-15 (the 2.1; validation record docs/validation/f0-24-serial-hardware | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-25-volume-never-locks-black-box-log-rotation.md` | finished: index state: delivered and merged 2026-10-15 (writabl; validation record docs/validation/f0-25-volume-recovery | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-26-hardware-self-check-page-and-savage-sweep.md` | finished: index state: delivered and merged 2026-10-15 (H boot  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-27-serial-quota-drops-evidence-on-qemu.md` | finished: index state: delivered and merged 2026-10-15 (protect; validation record docs/validation/f0-27-serial-evidence | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-28-hardware-check-sweep-safety-and-serial-duplication.md` | finished: index state: delivered and merged 2026-10-15 (per-can; validation record docs/validation/f0-28-sweep-serial.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-29-interrupt-driven-serial-transmitter.md` | finished: index state: delivered and merged 2026-10-15 (THRE-in; validation record docs/validation/f0-29-serial-interrup | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-30-kernel-latency-audit-on-hardware.md` | finished: index state: delivered and merged 2026-10-16 (PIC mas; validation record docs/validation/f0-30-irqoff-audit.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-32-fat-write-in-place-no-full-file-replace.md` | finished: index state: delivered and merged 2026-10-16 (fat_wri; validation record docs/validation/f0-32-fat-write-in-pl | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-33-no-runtime-pic-mask-writes.md` | finished: index state: delivered and merged 2026-10-16 (8259 ma | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-34-boot-log-throughput-and-chatter.md` | finished: index state: delivered and merged 2026-10-16 (protect | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-35-periodic-2ms-smi-on-the-t23.md` | finished: index state: delivered and merged 2026-10-17 (TSC sta | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-36-boot-log-tail-trimmed-after-forced-power-off.md` | finished: index state: delivered and merged 2026-10-17 (BOOT*.L | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-37-normal-boot-firmware-input-ebda-size-zero-no-fallback.md` | finished: index state: delivered and merged 2026-10-17 (loader  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-38-loader-uart-detection-recorded-and-kernel-reprobe.md` | finished: index state: delivered and merged 2026-10-17 (boot-in; validation record docs/validation/f0-38-loader-uart.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-39-shared-irq-line-quarantined-by-one-member-smi-budget.md` | finished: index state: delivered and merged 2026-10-18 (revoked | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-40-reliability-audit-core-paths.md` | finished: index state: delivered and merged 2026-10-19 (`docs/v; validation record docs/validation/f0-40-reliability-aud | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-41-vm-creation-stall-preemption-points-audio-lead-growth.md` | finished: index state: delivered and merged 2026-10-19 (host mo | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-43-resource-ledger-pressure-pins.md` | finished: index state: delivered and merged 2026-10-19 (137-che | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-44-bounded-teardown-allocation-chain-audit.md` | finished: index state: delivered and merged 2026-10-19 (kernel, | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f0-45-effective-priorities-boosts-donation.md` | finished: index state: delivered and merged 2026-10-19 (host re | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-46-irq-deferred-budgets-deadline-timers-attribution.md` | finished: index state: delivered and merged 2026-10-19 (AVL tim | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-47-memory-objects-demand-zero-cow-fault-safe-copies.md` | finished: index state: delivered and merged 2026-10-19 (contrac | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-48-global-replacement-resident-set-trimming.md` | finished: index state: delivered and merged 2026-10-19 (contrac | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-49-backing-file-swap-idle-prewrite.md` | finished: index state: delivered and merged 2026-10-20 (contrac | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-49c-pagefile-extents-persist-across-boots.md` | finished: index state: delivered and merged 2026-10-20 (pagefil | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-50-host-test-regressions-2026-10-21.md` | finished: index state: delivered and merged 2026-10-21 (CIUKI_S; validation record docs/validation/f0-50-host-test-regre | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-51-directive-index-hygiene.md` | finished: index state: delivered and merged 2026-10-21 (28 rows | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-52-user-docs-refresh-network-browser-programs.md` | finished: index state: delivered and merged 2026-10-21 (build-a | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-53-gate-regressions-main-e80c8f6c.md` | finished: index state: delivered and merged 2026-10-21 (five ga | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f0-54-loader-byte-budget.md` | finished: index state: delivered and merged 2026-10-21 (compact; validation record docs/validation/f0-54-loader-budget.m | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-55-boot-splash-progress-bar.md` | finished: index state: merged 2026-10-22 02:25 (6f121d69, amend | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-55b-splash-bar-visible-motion.md` | finished: index state: merged 2026-10-22 07:03 (a056ae8c; first | 0 refs outside docs/validation and removed directives |
| `docs/directives/f0-56-bootlog-drops.md` | finished: index state: merged 2026-10-22 09:50 (97bf6173; class | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-00-kernel-services.md` | finished: index state: delivered 2026-10-10; reviewed; waits fo | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-01-fat-vfs.md` | finished: index state: delivered and merged 2026-10-10 (FAT12/1 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-02-runner-and-selector.md` | finished: index state: delivered and merged 2026-10-11 (runner  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-03-selector-dispatch-and-rebase.md` | finished: index state: delivered and merged 2026-10-11 (54 runn | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-04-i8042-input.md` | finished: index state: delivered and merged 2026-10-10 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-05-framebuffer-device.md` | finished: index state: delivered and merged 2026-10-10 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-06-ata-pio.md` | finished: index state: delivered and merged 2026-10-10 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-07-bios-vm-firmware-input.md` | finished: index state: partial delivery 2026-10-11 (65,900 host | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-07b-bios-vm-followup.md` | finished: index state: delivered and merged 2026-10-11 (71,160  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-08-runtime-integration.md` | finished: index state: delivered and merged 2026-10-11 (drivers | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-09-storage-bringup.md` | finished: index state: delivered and merged 2026-10-11 (39,944  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-10-suite-alignment-and-loader-safe.md` | finished: index state: delivered and merged 2026-10-11 (82 runn | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-100-ec-traffic-off-smi-blackouts.md` | finished: index state: merged 2026-10-22 14:28 (da6d8fb7, amend; validation record docs/validation/f1-100-ec-traffic.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f1-101-audio-producer-priority.md` | finished: validation record docs/validation/f1-101-audio-producer-priority.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f1-103-ps2-wheel-five-button-mouse.md` | finished: index state: merged 2026-10-23 00:06 (0e4c96d1; Intel | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-104-usb-hid-report-parser-consumer-joystick.md` | finished: index state: merged 2026-10-23 00:28 (a87b6c70; commo | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-104b-hid-64-byte-reports.md` | finished: index state: written 2026-10-23 00:31 (HID reports up | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-106-usb-controller-inventory-and-ehci.md` | finished: index state: merged 2026-10-23 00:28 (b12c97fa; USB c; validation record docs/validation/f1-106-ehci.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-106b-ehci-tt-and-interrupt-hid.md` | finished: index state: written 2026-10-23 00:20 (EHCI split tra; validation record docs/validation/f1-106b-ehci-tt.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-107-ac97-chipset-codec-qualification.md` | finished: index state: written 2026-10-23 00:08 (wave 2: AC97 r | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-108-ata-chipset-timing-native-mode.md` | finished: index state: written 2026-10-23 00:08 (wave 2: ATA ti | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-109-acpi-pnp-readonly-inventory-acpica.md` | finished: index state: merged 2026-10-23 00:28 (79524476; ACPIC; validation record docs/validation/f1-109-host-inventory | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-11-activation-records.md` | finished: index state: delivered and merged 2026-10-11; F0 56/5 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-110-acpi-events-power.md` | finished: index state: written 2026-10-23 00:31 (ACPI SCI/GPE,  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-111-uart-generations-native-com-abi.md` | finished: index state: merged 2026-10-23 00:27 (271ea5a4; UART  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-112-serial-mice-pnp-dos-uart.md` | finished: index state: written 2026-10-23 00:31 (serial PnP and; validation record docs/validation/f1-112-serial-periphe | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-113-game-port-joysticks.md` | finished: index state: written 2026-10-23 00:31 (analog game po | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-113b-joystick-persistence.md` | finished: index state: written 2026-10-23 01:11 (joystick selec | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-114-parallel-port-lpt.md` | finished: index state: written 2026-10-23 00:31 (LPT SPP/PS2/EP | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-115-floppy-controller.md` | finished: validation record docs/validation/f1-115-floppy-controller.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-115b-native-fat12-mount.md` | finished: index state: written 2026-10-23 00:09 (FAT12 read/wri; validation record docs/validation/f1-115b-native-fat12. | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-116-ess-maestro-audio.md` | finished: index state: written 2026-10-23 00:08 (wave 2: ESS Ma | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-117-emu10k1-sb-live-audigy.md` | finished: index state: written 2026-10-23 00:08 (wave 2: EMU10K | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-118-cmi8338-8738.md` | finished: index state: written 2026-10-23 00:08 (wave 2: CMI833 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-12-integration-followups.md` | finished: index state: delivered and merged 2026-10-11 (probe o | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-121-apm-12.md` | finished: index state: written 2026-10-23 00:31 (APM 1.2 for pr | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-122-synaptics-alps-touchpads.md` | finished: index state: written 2026-10-23 00:08 (wave 2: Synapt | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-123-promise-highpoint-pata.md` | finished: index state: written 2026-10-23 01:24 (Promise and Hi | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-13-boot-time-records.md` | finished: index state: delivered and merged 2026-10-11 (runtime | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-14-input-fault-guest-fix.md` | finished: index state: delivered and merged 2026-10-11 (root ca | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-15-firmware-input-qemu.md` | finished: index state: delivered and merged 2026-10-11 (root ca | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-16-fixture-disks.md` | finished: index state: delivered and merged 2026-10-11 (43,674  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-17-fat-suite-alignment.md` | finished: index state: delivered and merged 2026-10-11 (93 runn | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-18-firmware-queue-starvation.md` | finished: index state: delivered and merged 2026-10-11 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-19-firmware-input-delivery.md` | finished: index state: delivered and merged 2026-10-11 (retaine | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-21-framebuffer-probe-fixtures.md` | finished: index state: delivered and merged 2026-10-11 (static  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-22-mount-crash-fixtures.md` | finished: index state: delivered and merged 2026-10-11 with its; validation record docs/validation/f1-22-crash-gate.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-23-display-modes.md` | finished: diary dev_diary/2026-10-11-06-chiusura-f1-f2-su-qemu.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-23-firmware-overrun-records.md` | finished: index state: delivered and merged 2026-10-11 (records | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-24-crash-reboot-outcome.md` | finished: index state: delivered and merged 2026-10-11 (declare | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-25-bootlog-read-only-fixture.md` | finished: index state: delivered and merged 2026-10-11 (`safe=1 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-25-desktop-redraw-performance.md` | finished: diary dev_diary/2026-10-11-06-chiusura-f1-f2-su-qemu.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-26-dirty-volume-recovery.md` | finished: diary dev_diary/2026-10-11-07-ripulitura-bit-dirty.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-26-savage-2d-acceleration.md` | finished: diary dev_diary/2026-10-11-07-ripulitura-bit-dirty.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-27-i8042-t23-init.md` | finished: index state: delivered and merged 2026-10-11 (per-ste | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-27-savage-init-t23-stall.md` | finished: diary dev_diary/2026-10-11-08-prove-hardware-t23-sweep.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-28-hardware-sweep.md` | finished: index state: delivered and merged 2026-10-11 with its | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-29-i8042-iface-test-reply.md` | finished: index state: delivered and merged 2026-10-11 (`0xAB`/ | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-30-fat-read-without-fixtures.md` | finished: index state: delivered and merged 2026-10-11 (`ERROR  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-31-sweep-operator-prompts.md` | finished: index state: delivered and merged 2026-10-11 (on-scre | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-32-sweep-cursor-writes.md` | finished: index state: delivered and merged 2026-10-11 (cursor  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-33-physical-import-real-capture.md` | finished: index state: delivered and merged 2026-10-11 (boot sp | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-34-operator-input-criteria.md` | finished: index state: delivered and merged 2026-10-11 (operato | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-35-physical-import-provenance-devices.md` | finished: index state: delivered and merged 2026-10-11 (damaged | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-36-sweep-safe-step.md` | finished: index state: delivered and merged 2026-10-11 (sweep ` | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-37-loader-safe-then-probe.md` | finished: index state: delivered and merged 2026-10-11 (S resta | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-38-savage-mmio-enable-io-ports.md` | finished: index state: delivered and merged 2026-10-13 (MMIO en | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-39-storage-throughput.md` | finished: validation record docs/validation/f1-39-storage-throughput.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-40-present-fast-path.md` | finished: index state: delivered and merged 2026-10-13 (rep mov | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-41-savage-lock-readback.md` | finished: index state: delivered and merged 2026-10-13 (CR40.0  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-42-usb-host-hid.md` | finished: index state: delivered and merged 2026-10-13 (usb-con | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-44-ata-busmaster-dma.md` | finished: index state: delivered and merged 2026-10-13 (SFF-803 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-45-uhci-root-port-enumeration.md` | finished: index state: delivered and merged 2026-10-13 (the usb; validation record docs/validation/f1-45-usb-root-enumer | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-46-usb-only-input-startup.md` | finished: index state: delivered and merged 2026-10-13 (input g; validation record docs/validation/f1-46-usb-only-input- | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-47-usb-storage-data-phase.md` | finished: index state: delivered and merged 2026-10-13 (bulk st | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-48-optical-drive-binding.md` | finished: index state: delivered and merged 2026-10-13 (unit at | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-49-savage-ports-only.md` | finished: index state: delivered and merged 2026-10-13 (ports-o | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-50-usb-keyboard-reports.md` | finished: index state: delivered and merged 2026-10-14 (periodi; validation record docs/validation/f1-50-usb-keyboard-re | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-51-usb-keyboard-report-to-key.md` | finished: index state: delivered and merged 2026-10-14 (keys we; validation record docs/validation/f1-51-usb-keyboard-re | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-52-usb-hid-poll-latency.md` | finished: validation record docs/validation/f1-52-usb-hid-poll-latency.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-53-usb-storage-quarantine-and-port-flood.md` | finished: index state: delivered and merged 2026-10-14 (port re | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-54-optical-iso-malformed.md` | finished: index state: delivered and merged 2026-10-14 (isofs-l | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-55-savage-engine-idle-quarantine.md` | finished: index state: delivered and merged 2026-10-14 (bounded | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-56-usb-regression-real-uhci.md` | finished: index state: delivered and merged 2026-10-14 (explici; validation record docs/validation/f1-56-real-uhci-sched | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-57-usb-t23-enumeration-robustness.md` | finished: index state: delivered and merged 2026-10-14 (Linux-l; validation record docs/validation/f1-57-usb-enumeration | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-58-iso9660-root-record-leniency.md` | finished: index state: delivered and merged 2026-10-14 (LE-only | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-59-usb-storage-bind-freeze-t23.md` | finished: index state: delivered and merged 2026-10-14 (5 s bin; validation record docs/validation/f1-59-usb-storage-bin | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-60-usb-bulk-read-eighth-packet.md` | finished: index state: delivered and merged 2026-10-14 (bulk al; validation record docs/validation/f1-60-usb-bulk-read.m | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-61-dos-vm-disk-probe-ignores-foreign-drive-errors.md` | finished: index state: delivered and merged 2026-10-14 (probe a; validation record docs/validation/f1-61-dosvm-disk-prob | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-62-usb-bind-budget-per-stage.md` | finished: validation record docs/validation/f1-62-usb-bind-budget-per-stage.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-63-volume-resolution-with-cd-and-usb.md` | finished: index state: delivered and merged 2026-10-14 (resolut; validation record docs/validation/f1-63-volume-resoluti | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-64-usb-storage-stage-log-failed.md` | finished: index state: delivered and merged 2026-10-15 (bind st | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-65-savage-bci-fill-depth.md` | finished: index state: delivered and merged 2026-10-15 (descrip | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-66-usb-stick-budget-and-mouse-wheel.md` | finished: validation record docs/validation/f1-66-usb-stick-budget-and-mouse-wheel.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-67-savage-fill-still-8bpp-on-hardware.md` | finished: index state: delivered and merged 2026-10-15 (descrip | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-68-usb-mouse-report-parsing-regression.md` | finished: index state: delivered and merged 2026-10-15 (decoder | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-69-savage-production-config-from-the-sweep.md` | finished: index state: delivered and merged 2026-10-16 (product | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-70-usb-stick-mount-enomem-and-mount-repair-time.md` | finished: index state: delivered and merged 2026-10-16 (ownersh; validation record docs/validation/f1-70-fat-mount-budge | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-72-usb-interrupts-without-heartbeat-and-chain-mask-writes.md` | finished: index state: delivered and merged 2026-10-16 (no per- | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-73-cache-probe-unsupported-flush-mount-eio.md` | finished: index state: delivered and merged 2026-10-16 (probe a; validation record docs/validation/f1-73-cache-probe-uns | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-74-usb-stick-mount-csw-and-scan-budget.md` | finished: index state: delivered and merged 2026-10-16 (UHCI st | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-75-mount-crash-probe-quiesces-log-drain.md` | finished: index state: delivered and merged 2026-10-16 (bounded | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-76-atapi-classification-with-two-units.md` | finished: index state: delivered and merged 2026-10-16 (two mat | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-77-atapi-master-misclassified-on-the-t23.md` | finished: index state: delivered and merged 2026-10-16 (LBA Mid | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-78-vfs-lock-held-across-usb-io-freezes-the-desktop.md` | finished: index state: delivered (part 1) and merged 2026-10-17 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-79-vfs-namespace-volume-lock-split.md` | finished: index state: delivered and merged 2026-10-17 (short n | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-80-vfs-read-spins-after-lock-split-fullscreen-return-stalls.md` | finished: index state: delivered and merged 2026-10-18 (root ca; validation record docs/validation/f1-80-host-replay.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-81-usb-bulk-transport-latency.md` | finished: index state: delivered and merged 2026-10-18 (UHCI 32 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-82-cache-writeback-reader-writer-concurrency.md` | finished: index state: delivered and merged 2026-10-19 (host re | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f1-83-async-request-pool-controller-queues-reader-fairness.md` | finished: index state: delivered and merged 2026-10-19 (contrac | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-84-staged-fat-publication-barriers-locks-mapping-identity.md` | finished: index state: delivered and merged 2026-10-19 (contrac | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-85-adaptive-cache-growth-shrink-stream-read-ahead.md` | finished: index state: delivered and merged 2026-10-19 (contrac | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-86-t23-contention-instrumentation.md` | finished: validation record docs/validation/f1-86-t23-contention-instrumentation.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-87-t23-volume-holds-audio-refill-windowed-vm-coupling.md` | finished: index state: merged 2026-10-21 20:58 (c19230eb, amend; validation record docs/validation/f1-87-amendment-2.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-88-savage-bci-quarantine-root-cause.md` | finished: validation record docs/validation/f1-88-savage-bci.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-89-bounded-logical-holds-fat-transactions.md` | finished: index state: merged 2026-10-21 22:48 (551bd15a, amend; validation record docs/validation/f1-89-reserved-public | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-90-device-budget-attribution-audio-refill.md` | finished: index state: merged 2026-10-21 20:59 (3c50bb79, amend; validation record docs/validation/f1-90-device-budget-a | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f1-92-ata-early-interrupt-dma-quarantine-pio-fault.md` | finished: index state: merged 2026-10-22 03:04 (125fefa2, amend; validation record docs/validation/f1-92-ata-early-inter | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-93-native-volume-holds-across-cold-reads.md` | finished: index state: merged 2026-10-22 02:35 (c394506a, amend; validation record docs/validation/f1-93-holds-cold-read | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f1-93b-readdir-holds-remaining.md` | finished: index state: merged 2026-10-22 10:02 (amendment 1: ho; validation record docs/validation/f1-93b-readdir-holds. | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f1-94-irqoff-blackout-2ms-smi.md` | finished: index state: merged 2026-10-22 11:01 (amendment 1: SM; validation record docs/validation/f1-94-irqoff-blackout | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f1-95-savage-bci-readback-4a4a4a4a.md` | finished: index state: merged 2026-10-22 09:31 (148f25f9, amend; validation record docs/validation/f1-95-savage-bci-32bp | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-96-usb-storage-throughput.md` | finished: index state: merged 2026-10-22 10:21 (amendment 1: ca | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-96b-uhci-td-stall-no-quarantine.md` | finished: index state: merged 2026-10-22 14:28 (612e5c58, amend | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-97-accel-yes-no-indicator.md` | finished: index state: merged 2026-10-22 09:55 (47151780; splas | 0 refs outside docs/validation and removed directives |
| `docs/directives/f1-98-reservation-holder-boost-desktop-share.md` | finished: index state: merged 2026-10-22 12:16 (amendment 1: 25; validation record docs/validation/f1-98-reservation-boo | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f2-00-posix-contract.md` | finished: index state: contract approved and merged 2026-10-10 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-01-abi-header.md` | finished: index state: delivered and merged 2026-10-11 (687 lay | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-02-processes-and-memory.md` | finished: index state: delivered and merged 2026-10-11 (94,456  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-03-files-and-paths.md` | finished: index state: delivered and merged 2026-10-11 with its | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-04-signals-and-faults.md` | finished: index state: delivered and merged 2026-10-11 (4,344 s | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-05-desktop-objects-and-supervisor.md` | finished: index state: delivered and merged 2026-10-11 with its | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-06-sdk-newlib.md` | finished: index state: delivered and merged 2026-10-11 (clean b | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-07-lua-port-and-payloads.md` | finished: index state: delivered and merged 2026-10-11 (50 payl | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-08-desktop-process.md` | finished: index state: delivered and merged 2026-10-11 (portrai | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-09-runner-f2-suites.md` | finished: index state: delivered and merged 2026-10-11 (74 runn | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-10-probe-completion.md` | finished: index state: delivered and merged 2026-10-11 (uname;  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-100-network-settings-complete.md` | finished: index state: merged 2026-10-23 00:06 (b2cbb473; netct | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-101-universal-display-driver-model.md` | finished: index state: written 2026-10-22 23:20 on the owner's  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-101b-savage-driver-relocation-keyed-markers.md` | finished: index state: written 2026-10-23 00:39 (part B: Savage | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-101c-display-command-semantics.md` | finished: index state: merged 2026-10-23 00:27 (3e37df1d; displ | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-101d-display-commands-part-c.md` | finished: index state: written 2026-10-23 00:39 (part C: MONO/I | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-103-radeon-r100.md` | finished: validation record docs/validation/f2-103-radeon-r100.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-104-nvidia-tnt-gf4.md` | finished: index state: written 2026-10-23 00:40 (family port: N | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-105-nvidia-fx-gf6.md` | finished: index state: written 2026-10-23 01:19 (family port: N | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-106-radeon-r200-r400.md` | finished: validation record docs/validation/f2-106-radeon-r200-r400.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-108-via-unichrome.md` | finished: index state: written 2026-10-23 01:03 (family port: V | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-109-sis-300-315-330.md` | finished: index state: written 2026-10-23 01:03 (family port: S; validation record docs/validation/f2-109-sis.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-11-storage-shutdown-namespace.md` | finished: index state: delivered and merged 2026-10-11 (open de | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-110-matrox-g200-g550.md` | finished: index state: written 2026-10-23 00:40 (family port: M | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-111-vmware-svga.md` | finished: index state: written 2026-10-23 00:40 (family port: V | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-112-savage-family-completion.md` | finished: index state: written 2026-10-23 01:03 (family port: S; validation record docs/validation/f2-112-savage-family. | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f2-113-trident-blade.md` | finished: index state: written 2026-10-23 01:19 (family port: T | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-114-mach64-rage-mobility.md` | finished: index state: written 2026-10-23 00:39 (second family  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-115-rage128.md` | finished: validation record docs/validation/f2-115-rage128.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-116-cirrus-gd54xx.md` | finished: index state: written 2026-10-23 00:40 (family port: C | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-117-3dfx-voodoo3-5.md` | finished: index state: written 2026-10-23 01:03 (family port: 3 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-118-s3-trio64-virge.md` | finished: index state: written 2026-10-23 01:03 (family port: S | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-119-intel-i810-i740.md` | finished: index state: written 2026-10-23 01:19 (family port: I | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-12-crash-isolation-desktop.md` | finished: index state: delivered and merged 2026-10-11 (native  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-120-riva128.md` | finished: index state: written 2026-10-23 01:19 (family port: N | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-121-neomagic.md` | finished: index state: written 2026-10-23 01:19 (family port: N | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-123-hardware-names-complete.md` | finished: index state: merged 2026-10-23 00:27 (7512b98f; compl; validation record docs/validation/f2-123-hardware-names | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-125-game-properties-ports-joystick.md` | finished: index state: written 2026-10-23 01:36 (per-game joyst | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-13-f2-suite-alignment.md` | finished: index state: delivered and merged 2026-10-11 (predica | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-14-signals-fault-regression.md` | finished: index state: delivered and merged 2026-10-11 in two S | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-15-app-gate-probe.md` | finished: index state: delivered and merged 2026-10-11 (probe r | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-16-crash-isolation-desktop-launch.md` | finished: diary dev_diary/2026-10-11-06-chiusura-f1-f2-su-qemu.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-17-app-gate-double-fault.md` | finished: index state: delivered and merged 2026-10-11 (frames  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-18-app-gate-upstream-run.md` | finished: index state: delivered and merged 2026-10-11 (`PATH=/ | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-19-app-gate-resource-ledger.md` | finished: index state: delivered and merged 2026-10-11 in two r | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-20-fd-table-double-fault-t23.md` | finished: index state: delivered and merged 2026-10-11 (host re | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-21-fd-table-single-volume.md` | finished: index state: delivered and merged 2026-10-11 (`exdev` | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-22-fault-repair-hardware.md` | finished: index state: delivered and merged 2026-10-11 (cause:  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-23-channel-eintr-hardware.md` | finished: index state: delivered and merged 2026-10-11 (cause:  | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f2-30-desktop-shell.md` | finished: index state: delivered and merged 2026-10-11 (taskbar | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-33-task-manager.md` | finished: index state: delivered 2026-10-11 by a Claude subagen | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-37-display-properties.md` | finished: diary dev_diary/2026-10-13-01-scope-win32-e-immagine-definitiva.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-38-shutdown-sequence.md` | finished: diary dev_diary/2026-10-13-01-scope-win32-e-immagine-definitiva.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-39-app-launch-latency.md` | finished: validation record docs/validation/f2-39-app-launch-latency.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f2-40-ciukpaint.md` | finished: diary dev_diary/2026-10-13-01-scope-win32-e-immagine-definitiva.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-41-device-manager.md` | finished: diary dev_diary/2026-10-13-01-scope-win32-e-immagine-definitiva.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-42-desktop-folder.md` | finished: diary dev_diary/2026-10-13-02-consegne-notturne-immagine-8845b848.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-43-hardware-id-database.md` | finished: diary dev_diary/2026-10-13-03-contratto-win32-decisioni.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-44-desktop-startup-wallpaper.md` | finished: index state: delivered and merged 2026-10-13 (pthread | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-45-compositor-performance.md` | finished: index state: delivered and merged 2026-10-13 (row pai; validation record docs/validation/f2-45-compositor-perf | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f2-46-terminal.md` | finished: index state: delivered and merged 2026-10-13 (grid, b | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-47-registry.md` | finished: index state: delivered and merged 2026-10-13 (libreg, | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-48-compositor-round-two.md` | finished: index state: partial, merged 2026-10-13 (64 KiB wallp | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-49-truetype-fonts.md` | finished: index state: delivered and merged 2026-10-13 (libfont | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-50-rendering-architecture.md` | finished: index state: delivered and merged 2026-10-13 (renderi | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-51-autoplay.md` | finished: index state: delivered and merged 2026-10-14 (AUTORUN | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-52-graphics-demo.md` | finished: index state: delivered and merged 2026-10-14 (Graphic | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-53-tray-polish.md` | finished: index state: delivered and merged 2026-10-14 (measure; validation record docs/validation/f2-53-tray-polish.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-54-performance-counters-after-f2-52.md` | finished: index state: delivered and merged 2026-10-14 (expecta; validation record docs/validation/f2-54-performance-cou | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f2-55-desktop-memory-footprint-probe.md` | finished: index state: delivered and merged 2026-10-14 (chrome  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-56-gate-desktop-fallback-top-bar.md` | finished: index state: delivered and merged 2026-10-14 (shell_s | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-57-gate-harness-after-shell-first.md` | finished: index state: delivered and merged 2026-10-14 (grants ; validation record docs/validation/f2-57-gate-harness-af | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-58-usb-shell-test-stages.md` | finished: index state: delivered and merged 2026-10-14 (cause:  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-59-graphics-demo-performance.md` | finished: index state: delivered and merged 2026-10-14 (span ra | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-60-desktop-extent-after-first-frame.md` | finished: index state: delivered and merged 2026-10-14 (icon fa; validation record docs/validation/f2-60-desktop-periodi | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-61-desktop-freeze-on-theme-and-wallpaper-change.md` | finished: index state: delivered and merged 2026-10-14 (reloads; validation record docs/validation/f2-61-theme-wallpaper | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-62-blue-theme-default-and-polish.md` | finished: index state: delivered and merged 2026-10-14 (Ciuki B; validation record docs/validation/f2-62-blue-theme.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-63-freetype-everywhere.md` | finished: index state: delivered and merged 2026-10-15 (FreeTyp | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-64-ui-refinement-messages-notifications-tooltips.md` | finished: index state: delivered and merged 2026-10-15 (message | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-67-window-resize-cursors-multiwindow.md` | finished: index state: delivered and merged 2026-10-15 (audit o | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-68-text-selection-and-paint-tool-cursors.md` | finished: index state: delivered and merged 2026-10-15 (selecti | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-69-desktop-shell-scenario-stall-after-f2-67.md` | finished: index state: delivered and merged 2026-10-15 (cascade; validation record docs/validation/f2-69-shell-cascade.m | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-70-theme-and-wallpaper-change-performance.md` | finished: index state: delivered and merged 2026-10-15 (all wal; validation record docs/validation/f2-70-theme-wallpaper | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-71-paint-stroke-continuity.md` | finished: index state: delivered and merged 2026-10-15 (spray a | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-72-cursor-theme-from-a-free-set.md` | finished: index state: delivered and merged 2026-10-15 (import  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-73-wallpaper-never-shown-on-hardware.md` | finished: index state: delivered and merged 2026-10-16 (publica; validation record docs/validation/f2-73-wallpaper-publi | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-74-removable-media-notification-and-safe-removal.md` | finished: index state: delivered and merged 2026-10-16 (notific; validation record docs/validation/f2-74-removable-media | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-75-control-panel-and-display-properties-order.md` | finished: index state: delivered and merged 2026-10-16 (one set | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-76-dos-window-receives-control-panel-command.md` | finished: index state: delivered and merged 2026-10-16 (cause:  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-77-crash-isolation-transient-handle.md` | finished: index state: delivered and merged 2026-10-16 (desktop; validation record docs/validation/f2-77-desktop-poll-ha | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-78-desktop-stalls-in-autoplay-service-with-media-at-boot.md` | finished: index state: delivered and merged 2026-10-16 (AutoPla; validation record docs/validation/f2-78-autoplay-servic | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-79-autoplay-probe-and-desktop-folder-poll-cost-on-a-slow-stick.md` | finished: index state: delivered and merged 2026-10-17 (ciuki_d | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-80-files-lists-on-a-worker-cheap-listing-on-removable-volumes.md` | finished: index state: delivered and merged 2026-10-17 (one per | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-81-desktop-shell-redesign-top-bar-bottom-window-list-ciuki-orb.md` | finished: index state: delivered and merged 2026-10-18 (32 px t | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-82-start-orb-larger-protruding-with-recess.md` | finished: index state: delivered and merged 2026-10-18 (owner t | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-83-bars-visual-quality-depth-antialiasing.md` | finished: index state: delivered and merged 2026-10-19 (two-sto | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-84-files-transfers-on-a-worker-with-progress-dialogs.md` | finished: index state: delivered and merged 2026-10-19 (host mo | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-85-desktop-folder-transfers-worker-dialog-files-idle-cpu.md` | finished: index state: delivered and merged 2026-10-19 (host: d | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-86-toolkit-timer-invalidation-desktop-idle-loop.md` | finished: index state: delivered and merged 2026-10-21 (timer e; validation record docs/validation/f2-86-idle-work.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-87-add-remove-programs.md` | finished: index state: delivered and merged 2026-10-21 (Add/Rem | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-88-display-properties-not-responding.md` | finished: index state: merged 2026-10-22 (root cause: wallpaper | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-88b-display-properties-still-not-responding.md` | finished: index state: merged 2026-10-22 09:16 (79906283; QEMU  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-88c-display-properties-hang-t23.md` | finished: index state: merged 2026-10-23 00:27 (5c4799d5; Displ; validation record docs/validation/f2-88c-display-proper | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-89-removable-media-window-transparent.md` | finished: index state: merged 2026-10-22 00:13 (bb8d652f; the t | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-90-wallpaper-preloaded-before-desktop.md` | finished: index state: merged 2026-10-22 00:12 (5d28b71d, amend | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-91-desktop-v3-pointer-merge-no-drop.md` | finished: index state: merged 2026-10-22 10:30 (4fd094ce; merge | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-92-desktop-uses-the-2d-engine.md` | finished: index state: merged 2026-10-22 15:15 (c0b85cb1, amend; validation record docs/validation/f2-92-desktop-2d-engi | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-93-memory-footprint-test-red.md` | finished: index state: closed 2026-10-22 14:40: not reproducibl | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-95-compositor-cpu-saturation.md` | finished: index state: merged 2026-10-22 19:46 (6e853f8f, amend | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-96-cursor-duplicate-ec-volume-keys.md` | finished: index state: merged 2026-10-22 19:24 (amendment 1: po; validation record docs/validation/f2-96-cursor-ec-volum | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f2-97-docs-credits-about.md` | finished: index state: merged 2026-10-22 (credits.md + test, Ab | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-98a-win9x-update-model-toolkit-apps.md` | finished: index state: merged 2026-10-23 00:06 (10e2dc14; clipp | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-98b-fix1-dos-present-cadence.md` | finished: validation record docs/validation/f2-98b-foreign-surfaces.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-98b-win9x-compositor-foreign-surfaces.md` | finished: index state: merged 2026-10-23 00:06 (468990d8; visib; validation record docs/validation/f2-98b-foreign-surfac | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-98c-event-driven-native-apps.md` | finished: index state: merged 2026-10-23 01:53 (3754e005; event; validation record docs/validation/f2-98c-native-event-w | 0 refs outside docs/validation and removed directives |
| `docs/directives/f2-99-cursor-set-macos-style.md` | finished: index state: merged 2026-10-22 23:43 (e4009f8b; origi; validation record docs/validation/f2-99-cursors.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-00-dos-vm-core.md` | finished: index state: delivered and merged 2026-10-11 (`dosvm. | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-01-vm-devices-pic-pit-input.md` | finished: index state: delivered by Codex up to its usage limit | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-02-vm-vga-desktop-window.md` | finished: index state: Codex stopped at its usage limit; comple | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-03-vm-memory-services.md` | finished: index state: delivered by Codex up to its usage limit | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-04-kernel-dpmi.md` | finished: index state: delivered 2026-10-11 by a Claude subagen | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-05-vm-sb16-opl-state.md` | finished: index state: delivered 2026-10-11 by a Claude subagen | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-06-dos-workloads.md` | finished: index state: delivered 2026-10-11 by a Claude subagen | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-07-vm-vga-chained-window.md` | finished: index state: delivered and merged 2026-10-12 (bb496d0 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-09-doom-t23-timer-hang.md` | finished: diary dev_diary/2026-10-13-01-scope-win32-e-immagine-definitiva.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f3-10-doom-t23-menu-freeze.md` | finished: diary dev_diary/2026-10-13-02-consegne-notturne-immagine-8845b848.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f3-11-doom-irq0-in-service-stall.md` | finished: validation record docs/validation/2026-10-13-f3-11-irq-stall.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f3-12-doom-irq0-handler-target.md` | finished: index state: delivered and merged 2026-10-13 (cause:  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-15-doom-freeze-pm-virtual-if.md` | finished: index state: delivered and merged 2026-10-14 (TF-trac | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-17-dos-idle-detection-win9x.md` | finished: index state: delivered and merged 2026-10-14 (INT 2F/ | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f3-18-quake-shareware-preinstalled.md` | finished: index state: delivered and merged 2026-10-14 (quake10 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-20-dos-fullscreen-on-hardware.md` | finished: index state: delivered and merged 2026-10-15 (dosvm_f | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-22-fullscreen-probe-timing-on-tcg.md` | finished: diary dev_diary/2026-10-15-02-correzioni-mattina-15-ottobre.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-23-doom-pic-stall-on-hardware.md` | finished: index state: delivered and merged 2026-10-15 (nested  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-24-quake-start-on-hardware.md` | finished: index state: delivered and merged 2026-10-15 (guest s | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-25-quake-qemu-regression-after-disk-cache.md` | finished: index state: delivered and merged 2026-10-15 (DOS EXE | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-26-doom-fullscreen-black-screen-and-lag-on-hardware.md` | finished: index state: containment merged 2026-10-15 (full scre | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-27-dos-vm-boot-regression.md` | finished: index state: delivered and merged 2026-10-15 (CR3 hoo | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-28-quake-exec-environment.md` | finished: index state: delivered and merged 2026-10-15 (R0A was | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-29-fullscreen-vga-readback-on-qemu.md` | finished: diary dev_diary/2026-10-15-05-seconda-analisi-t23-e-immagine-5e018550.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-30-quake-probe-timing-on-tcg.md` | finished: diary dev_diary/2026-10-15-05-seconda-analisi-t23-e-immagine-5e018550.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-31-dos-vm-performance-on-hardware.md` | finished: index state: delivered and merged 2026-10-16 (always- | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-32-native-supersavage-mode-switch-for-dos-fullscreen.md` | finished: index state: delivered and merged 2026-10-16 (native ; validation record docs/validation/f3-32-native-fullscre | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-33-dos-vm-port-and-int-exit-cost.md` | finished: index state: delivered and merged 2026-10-16 (direct  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-34-dpmi-return-tracker-without-single-steps.md` | finished: index state: delivered and merged 2026-10-16 (sparse  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-35-return-tracker-platform-selection.md` | finished: index state: delivered and merged 2026-10-16 (tracker | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-36-fullscreen-exit-restore-fails-on-supersavage.md` | finished: index state: delivered and merged 2026-10-16 (reg 0x1 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-37-more-fullscreen-modes-on-supersavage.md` | finished: index state: delivered and merged 2026-10-17 (native ; validation record docs/validation/f3-37-native-modes.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-38-windowed-vga-port-exits-and-planar-presenter.md` | finished: index state: delivered and merged 2026-10-17 (direct  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-39-fullscreen-entry-poisoned-after-one-failure.md` | finished: index state: delivered and merged 2026-10-17 (three b | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-40-sb16-dma-waits-for-a-late-irq-acknowledgement.md` | finished: index state: delivered and merged 2026-10-17 (auto-in; validation record docs/validation/f3-40-sb16-irq.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-41-bounded-kernel-stretches-presenter-compositor-present-cadence.md` | finished: index state: delivered and merged 2026-10-17 (kpreemp; validation record docs/validation/f3-41-bounded-present | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f3-42-guest-isr-latency-if-clear-40-percent-doom-shooting-lag.md` | finished: index state: delivered and merged 2026-10-18 (per-IRQ; validation record docs/validation/f3-42-guest-isr-laten | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-43-fullscreen-refused-savage-accel-port-lease-awaiting-frame.md` | finished: index state: delivered and merged 2026-10-18 (acceler | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-44-virtual-if-on-real-hardware-popf-iret-isr-depth.md` | finished: index state: delivered and merged 2026-10-19 (libx86e | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-45-doom-vm-killed-at-irqret-after-inferred-isr-retirement.md` | finished: index state: delivered and merged 2026-10-19 (host re | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-46-dos-vm-pageable-objects-protected-io.md` | finished: index state: delivered and merged 2026-10-20 (contrac | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f3-47-dos-vm-disk-cache-memory-indicator.md` | finished: index state: delivered and merged 2026-10-19 (amendme | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-48-dos-file-api-in-the-vmm-ifsmgr-conformance.md` | finished: index state: delivered and merged 2026-10-19 (lead re; validation record docs/validation/f3-48-dos-api-invento | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-51c-game-launch-hash-cache-fat-cursor.md` | finished: index state: delivered and merged 2026-10-20 (FAT clu | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-52-dos-window-wait-present-loading-panel.md` | finished: index state: delivered and merged 2026-10-21 (event-d; validation record docs/validation/f3-52-window-wait.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-53-dos-title-battery-twenty-games.md` | finished: index state: delivered and merged 2026-10-21 (schema, | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-54-unified-dos-contract-freedos-kernel-ciukidos.md` | finished: diary dev_diary/2026-10-21-03-decisione-unificazione-ciukidos-freedos.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-55-unified-dos-pinned-fork-and-build.md` | finished: index state: delivered and merged 2026-10-21 (pinned ; validation record docs/validation/f3-55-unmodified-kern | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-58-unified-dos-shell-launch-idle.md` | finished: diary dev_diary/2026-10-21-04-decisione-licenza-codice-ciukidos-portato-pubblicazione-sorgenti.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-59-unified-dos-library-and-retirement.md` | finished: diary dev_diary/2026-10-21-08-integrazione-1-0-0-alpha.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-61-unified-dos-game-fullscreen-watchdog.md` | finished: index state: merged 2026-10-22 10:00 (amendment 1: th; validation record docs/validation/f3-61-unified-dos-gam | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-63-unified-dos-only.md` | finished: index state: merged 2026-10-23 00:27 (d90eacda; unifi; validation record docs/validation/f3-63-unified-dos-onl | 0 refs outside docs/validation and removed directives |
| `docs/directives/f3-64-persistent-dos-saves.md` | finished: validation record docs/validation/f3-64-persistent-dos-saves.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-06-system-sounds.md` | finished: diary dev_diary/2026-10-13-01-scope-win32-e-immagine-definitiva.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-12-ui-sounds.md` | finished: index state: delivered and merged 2026-10-14 (event s | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-13-dos-vm-audio-on-hardware.md` | finished: index state: delivered and merged 2026-10-13 (native  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-14-serial-queue-integrity.md` | finished: index state: delivered and merged 2026-10-14 (atomic  | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f4-15-ac97-playback-failure-t23.md` | finished: index state: delivered and merged 2026-10-14 (ICH3 CI | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-16-serial-fifo-and-disk-log.md` | finished: index state: delivered and merged 2026-10-14 (verifie | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-17-dos-vm-audio-halted.md` | finished: index state: delivered and merged 2026-10-14 (auto-in | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-18-audio-levels-boot-volume-thinkpad-keys.md` | finished: index state: delivered and merged 2026-10-14 (SB16 mi | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-19-savage-descriptor-readback-supersavage-init.md` | finished: index state: delivered and merged 2026-10-14 (GBD rea | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-20-gfxdemo-frame-budget-t23.md` | finished: index state: delivered and merged 2026-10-14 (one-fra; validation record docs/validation/f4-20-gfxdemo-frame-b | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-21-thinkpad-ec-gate-smbios-records.md` | finished: index state: delivered and merged 2026-10-14 (SMBIOS  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-22-savage-bci-runs-at-8bpp.md` | finished: index state: delivered and merged 2026-10-14 (CR50 de | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-23-ac97-qemu-controller-reset.md` | finished: index state: delivered and merged 2026-10-14 (QEMU ig | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-24-audio-service-deadline-qemu.md` | finished: index state: delivered and merged 2026-10-14 (QEMU's  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-25-smbios-table-unmapped.md` | finished: index state: delivered and merged 2026-10-14 (reserve | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-26-savage-bci-colour-depth-and-idle-guard-cost.md` | finished: index state: delivered and merged 2026-10-14 (fills t | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-27-thinkpad-ec-timeout-tolerance.md` | finished: index state: delivered and merged 2026-10-14 (500 ms  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-28-vm-audio-source-cost.md` | finished: index state: delivered and merged 2026-10-14 (VM sour | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-29-thinkpad-volume-five-percent-steps.md` | finished: index state: delivered and merged 2026-10-15 (EC leve | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-30-music-player-mp3-from-removable-volume-and-places-in-the-file-picker.md` | finished: index state: delivered and merged 2026-10-18 (root ca | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-31-audio-pipeline-audit-transport-stop-refill-gap-latency.md` | finished: index state: delivered and merged 2026-10-19 (transpo; validation record docs/validation/f4-31-audio-audit.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-32-vm-lead-underrun-transient-cursor-publication.md` | finished: index state: delivered and merged 2026-10-19 (QEMU 1f | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-34-music-decoded-reservoir-reader-thread.md` | finished: index state: delivered and merged 2026-10-19 (host: 1 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-35-vm-source-late-frames-dropped-doom-sfx-cuts.md` | finished: index state: delivered and merged 2026-10-19 (evidenc | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-36-music-plays-at-half-speed-on-t23-pump-reader-repaint.md` | finished: index state: delivered and merged 2026-10-19 (content | 0 refs outside docs/validation and removed directives |
| `docs/directives/f4-37-music-decoder-cost-pentium3.md` | finished: index state: merged 2026-10-22 20:20 (amendment 1: de; validation record docs/validation/f4-37-music-decoder-c | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f5-03-kernel-personality-core.md` | finished: index state: delivered and merged 2026-10-15 (CIUKI_S | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-04-kernel-objects-sections-service-endpoints.md` | finished: index state: delivered and merged 2026-10-19 (60,664 ; validation record docs/validation/f5-04-objects-section | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-05-loader-ntdll-core-on-linux-adapter.md` | finished: index state: part A delivered and merged 2026-10-15 ( | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-05b-loader-ntdll-on-the-kernel-personality.md` | finished: index state: delivered and merged 2026-10-19 (PE load; validation record docs/validation/f5-05b-loader.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-06-kernel32.md` | finished: index state: delivered and merged 2026-10-19 in two s; validation record docs/validation/f5-06-kernel32.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-07a-w32srv-registry-advapi32.md` | finished: index state: delivered and merged 2026-10-19 (w32srv ; validation record docs/validation/f5-07a-registry.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-07b-progman-dde-end-session-virtual-restart.md` | finished: index state: delivered and merged 2026-10-20 (f5:w32-; validation record docs/validation/f5-07b-shell.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-07c-win32-service-idle-traffic.md` | finished: index state: delivered and merged 2026-10-20 with f5-; validation record docs/validation/f5-07c-win32-idle-tra | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-07d-restart-guest-observer.md` | finished: index state: delivered and merged 2026-10-20 (restart; validation record docs/validation/f5-07d-restart-observ | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-08-presenter-display-amendments.md` | finished: index state: delivered and merged 2026-10-19 (source  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-09-desktop-protocol-v3-integration.md` | finished: index state: delivered and merged 2026-10-19 (protoco | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-09b-desktop-adapter-seams.md` | finished: index state: delivered and merged 2026-10-19 in two s | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-10a-user32-window-message-core.md` | finished: index state: delivered and merged 2026-10-19 in two s; validation record docs/validation/f5-10a-user32.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-10b-gdi32-dib-engine.md` | finished: index state: delivered and merged 2026-10-19 (gdi32.d | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-10c-dialogs-controls-menus-fonts.md` | finished: index state: delivered and merged 2026-10-20 (dialog  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-10c2-font-bridge-glyph-baseline-dialog-probe.md` | finished: index state: delivered and merged 2026-10-20 (font br | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-10c3-dialogs-fixture-guest-run.md` | finished: index state: delivered and merged 2026-10-20 (dialogs | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-10c4-dialogs-fixture-createdialog-guest.md` | finished: index state: delivered and merged 2026-10-20 (LdrAcce | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-11-directdraw.md` | finished: index state: delivered and merged 2026-10-19 (ddraw.d | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-12a-audio-mixer-dsound-waveout-midi.md` | finished: index state: delivered (partial) and merged 2026-10-1; validation record docs/validation/f5-12a-audio.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-12b2-cd-audio-digital-primary-analog-fallback.md` | finished: index state: delivered and merged 2026-10-20 (digital; validation record docs/validation/f5-12b2-cd-audio.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-13-input-messages-directinput.md` | finished: index state: delivered and merged 2026-10-19 (shared ; validation record docs/validation/f5-13-input.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-14-wine-dependency-audit.md` | finished: index state: milestone A delivered and merged 2026-10 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-14c-codec-dlls-pe-builds.md` | finished: index state: delivered and merged 2026-10-19 (eight P | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-15a-installer-flows-shell-integration.md` | finished: index state: partial delivery merged 2026-10-20 (shel; validation record docs/validation/f5-15a-installer-shel | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-15a2-installers-nsis-cab-selfextract.md` | finished: index state: merged 2026-10-21 21:12 (amendments 2-12; validation record docs/validation/f5-15a2-installers.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-15b-original-installers-acceptance.md` | finished: index state: merged 2026-10-21 21:26 (01fa33ec; host ; validation record docs/validation/f5-15b-installers.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-15c-qemu-installers-tier-guest-ui-driver.md` | finished: index state: merged 2026-10-21 22:13 (90c9e903; ten t; validation record docs/validation/f5-15c-installers-tie | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f5-16-shims-error-reporting-diagnostics.md` | finished: index state: delivered and merged 2026-10-19 (shim en | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-17-acceptance-suite-design.md` | finished: index state: milestone A delivered and merged 2026-10 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-19b-win16-host-runtime.md` | finished: index state: written 2026-10-20 (wave 0 abi16.h; wave | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f5-20-core-exports-for-reused-dlls.md` | finished: index state: written 2026-10-19; A merged 2026-10-20  | 0 refs outside docs/validation and removed directives; 2 validation ref(s) rewritten to git history |
| `docs/directives/f5-20d-cached-upper-build-msvcrt-staging.md` | finished: index state: delivered and merged 2026-10-20 (cached  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-21-probe-registry.md` | finished: index state: delivered and merged 2026-10-20 (probe r | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-21b-guest-observers-core-cases.md` | finished: index state: delivered and merged 2026-10-20 (shared ; validation record docs/validation/f5-21b-guest-observer | 0 refs outside docs/validation and removed directives |
| `docs/directives/f5-22-integration-fixes-2026-10-20.md` | finished: index state: delivered and merged 2026-10-20 (selecto | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f6-00-network-contract.md` | finished: 4 commit subjects name `f6-00` | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-03-ndis-miniport-host-contract.md` | finished: index state: delivered and merged 2026-10-13 (census  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-04-ndis-kernel-pe-loader.md` | finished: index state: merged 2026-10-22 23:44 (b1a085ee; share | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-05-ndis-ntoskrnl-hal-shim-and-containment.md` | finished: index state: written 2026-10-22 23:45 (foreign ring-0 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-06-ndis-host-netif.md` | finished: index state: written 2026-10-23 01:47 (ndis.sys host  | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-07-device-manager-driver-install.md` | finished: index state: written 2026-10-23 01:47 (Install driver | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-08-nic-drivers-second-set.md` | finished: index state: delivered and merged 2026-10-13 (e1000, ; validation record docs/validation/f6-08-nic-drivers.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-09-e100-receive-fault-in-interrupt-mode.md` | finished: index state: delivered and merged 2026-10-16 (QEMU ee | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-11-dos-ne2000-ipx-bridge.md` | finished: validation record docs/validation/f6-11-dos-network.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-14-netsurf-m1-frontend-file.md` | finished: index state: delivered and merged 2026-10-21 (NetSurf | 0 refs outside docs/validation and removed directives; 2 validation ref(s) rewritten to git history |
| `docs/directives/f6-15-netsurf-fetcher-https-dns.md` | finished: index state: delivered and merged 2026-10-21 (HTTP/1. | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-16-kernel-entropy-getentropy-netctl-status.md` | finished: index state: delivered and merged 2026-10-21 (entropy; validation record docs/validation/f6-16-entropy.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-17-netsurf-entropy-wiring-https-acceptance.md` | finished: index state: delivered and merged 2026-10-21 (BearSSL; validation record docs/validation/f6-17-https.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-18-runner-browser-https-cases.md` | finished: index state: merged 2026-10-21 21:10 (311d33bc; loade; validation record docs/validation/f6-18-browser-https-c | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f6-19-netsurf-launch-from-menu-entropy-on-t23.md` | finished: index state: merged 2026-10-22 02:30 (d64787e0; chann; validation record docs/validation/f6-19-entropy-t23.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-20-netsurf-welcome-page-budget-exit.md` | finished: index state: merged 2026-10-22 10:07 (343b9dd5, amend | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-21-entropy-worker-must-not-starve.md` | finished: diary dev_diary/2026-10-22-04-immagine-1-0-0-alpha-quarta.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-22-netsurf-no-network-exit-reason-empty.md` | finished: index state: merged 2026-10-22 15:18 (0ea5c687, amend | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-23-netsurf-chrome-interaction.md` | finished: index state: merged 2026-10-22 23:43 (59f65c4d; addre; validation record docs/validation/f6-23-netsurf-chrome. | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/f6-24-netsurf-web-pages-fetch.md` | finished: index state: merged 2026-10-22 23:43 (f0a17c7f; per-s; validation record docs/validation/f6-24-fetch.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-25-win32-ipx-spx.md` | finished: diary dev_diary/2026-10-28-01-decisioni-proprietario-verso-beta.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f6-28-lan-live.md` | finished: validation record docs/validation/f6-28-lan-live.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-01-tinygl-software-opengl.md` | finished: index state: delivered and merged 2026-10-15 (sdk/lib | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-02-3d-driver-model.md` | finished: outcome in docs/design/f7-3d-acceleration-contract.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-03-savage-fixed-function.md` | finished: validation record docs/validation/f7-03-fixed-function.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-07-opengl32-software-renderer.md` | finished: index state: delivered and merged 2026-10-21 (opengl3 | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-08-opengl-quake3.md` | finished: outcome in docs/validation/f7-quake3-demo-2026-10-25.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-09-opengl-hardware-backend.md` | finished: diary dev_diary/2026-10-26-01-immagine-t23-5bb73dba-3d-savage.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-10-hardware-3d-integration.md` | finished: diary dev_diary/2026-10-26-01-immagine-t23-5bb73dba-3d-savage.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-12-default-formats.md` | finished: diary dev_diary/2026-10-26-03-prova-t23-5bb73dba.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-21-intel-i810.md` | finished: outcome in docs/design/f7-3d-acceleration-contract.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-23-ati-rage128.md` | finished: outcome in docs/design/f7-3d-acceleration-contract.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-26-nvidia-nv04-nv20.md` | finished: diary dev_diary/2026-10-28-01-decisioni-proprietario-verso-beta.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-28-3dfx-voodoo.md` | finished: outcome in docs/validation/fx-gap61-tdfxddx.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-bgqual.md` | finished: validation record docs/validation/f7-bgqual.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-merge6.md` | finished: outcome in docs/design/f7-family-ati-radeon.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f7-unify2.md` | finished: outcome in docs/design/f7-3d-acceleration-contract.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f9-03-setup-application.md` | finished: index state: resumed on the owner's decision of 2026-; validation record docs/validation/f9-03-setup-host.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f9-04-copy-and-configure.md` | finished: index state: resumed on the owner's decision of 2026-; validation record docs/validation/f9-04-libsetup.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f9-04b-setup-native-integration.md` | finished: index state: written 2026-10-23 01:05 (Setup native i; validation record docs/validation/f9-04b-native-setup.m | 0 refs outside docs/validation and removed directives |
| `docs/directives/f9-05-first-boot-and-rescue.md` | finished: index state: resumed on the owner's decision of 2026-; validation record docs/validation/f9-05-firstboot.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f9-06-qualification.md` | finished: diary dev_diary/2026-10-21-06-approvazione-piano-setup-cd.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/f9-07-hardware-report.md` | finished: index state: merged 2026-10-23 01:53 (561cf299; Hardw | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-28-screenshot-review.md` | finished: merged as `Merge wt/fx-28` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-aboutui.md` | finished: outcome in docs/validation/2026-11-19-aboutui-cpuid.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-acc-autoplay.md` | finished: validation record docs/validation/fx-acc-autoplay.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-acc-round1.md` | finished: outcome in docs/validation/fx-acc-dosfs.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-acc-round2.md` | finished: outcome in docs/validation/acc-selftest.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-acc-round4.md` | finished: diary dev_diary/2026-10-29-05-calibrazioni-parallele-durabilita-c-dos.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-acc-serialcap.md` | finished: validation record docs/validation/fx-acc-serialcap.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-acc1.md` | finished: outcome in docs/validation/fx-accdos.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-acc10.md` | finished: outcome in docs/validation/fx-acc10a.md | 0 refs outside docs/validation and removed directives; 2 validation ref(s) rewritten to git history |
| `docs/directives/fx-acc3fix.md` | finished: validation record docs/validation/fx-acc3fix.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-acccases.md` | finished: outcome in docs/validation/fx-calibrate-tool.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-accellost.md` | finished: validation record docs/validation/fx-accellost.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-accextend.md` | finished: outcome in docs/validation/fx-accresize.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-accfix5.md` | finished: validation record docs/validation/fx-accfix5.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-accguest.md` | finished: validation record docs/validation/fx-accguest.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-accresize.md` | finished: validation record docs/validation/fx-accresize.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-acctpics.md` | finished: validation record docs/validation/fx-acctpics.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-accuninst.md` | finished: validation record docs/validation/fx-accuninst.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-acpioff.md` | finished: diary dev_diary/2026-10-26-03-prova-t23-5bb73dba.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-apps-gaps2.md` | finished: outcome in docs/design/ciukpaint-native.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-area-accessories.md` | finished: validation record docs/validation/fx-area-accessories.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-area-shell.md` | finished: validation record docs/validation/fx-area-shell.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-audioevid.md` | finished: outcome in docs/validation/fx-dosaudioidle.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-autorun.md` | finished: outcome in docs/validation/fx-endtask.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-beta-prep.md` | finished: diary dev_diary/2026-10-29-01-integrazioni-8-9-scadenza-avvio-sessione.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-betacases.md` | finished: outcome in docs/design/os-feature-inventory.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-bigfolders.md` | finished: outcome in docs/validation/fx-fatrace.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-biomquit.md` | finished: validation record docs/validation/fx-biomquit.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-biosvm.md` | finished: validation record docs/validation/fx-biosvm.md | 0 refs outside docs/validation and removed directives; 2 validation ref(s) rewritten to git history |
| `docs/directives/fx-biosvm2.md` | finished: validation record docs/validation/fx-biosvm2.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-bootmap.md` | finished: validation record docs/validation/fx-bootmap.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-calibrate-tool.md` | finished: validation record docs/validation/fx-calibrate-tool.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-calstage.md` | finished: validation record docs/validation/fx-calstage.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-chaincache.md` | finished: validation record docs/validation/fx-chaincache-host.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-chainwalk.md` | finished: validation record docs/validation/fx-chainwalk.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-comdlg2.md` | finished: diary dev_diary/2026-10-29-04-acceptance-11b-build-integrazione-12.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-copyrace.md` | finished: validation record docs/validation/fx-copyrace.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-cp-setup-r2.md` | finished: outcome in docs/design/add-remove-programs.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-cp-setup-r3.md` | finished: outcome in docs/design/add-remove-programs.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-cp-setup.md` | finished: outcome in docs/validation/fx-bc-cp.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-cp437.md` | finished: outcome in docs/validation/fx-games20-calibration.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-cpwrap.md` | finished: validation record docs/validation/fx-cpwrap.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-credits.md` | finished: 3 commit subjects name `fx-credits` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-d2adv.md` | finished: validation record docs/validation/fx-d2adv.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-d2adv2.md` | finished: validation record docs/validation/fx-d2adv2.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-d3d-hl.md` | finished: 6 commit subjects name `fx-d3d` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-deice.md` | finished: validation record docs/validation/fx-deice.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-descent2.md` | finished: validation record docs/validation/fx-descent2.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-desk-arrange.md` | finished: diary dev_diary/2026-10-29-04-acceptance-11b-build-integrazione-12.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-deskdebt.md` | finished: 3 commit subjects name `fx-deskdebt` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-deskfull.md` | finished: outcome in docs/validation/fx-cpwrap.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-deskgreen.md` | finished: validation record docs/validation/fx-deskgreen.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-deskstall2.md` | finished: validation record docs/validation/fx-deskstall2.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-deskurgent.md` | finished: validation record docs/validation/fx-deskurgent.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dinputdirect.md` | finished: validation record docs/validation/fx-dinputdirect.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-diskresize.md` | finished: validation record docs/validation/fx-diskresize.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-dispmode.md` | finished: validation record docs/validation/fx-dispmode.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-doomfs2.md` | finished: validation record docs/validation/fx-doomfs2.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-dosc-commit.md` | finished: diary dev_diary/2026-10-29-05-calibrazioni-parallele-durabilita-c-dos.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-dosc.md` | finished: validation record docs/validation/fx-dosc.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-dosdrive.md` | finished: validation record docs/validation/fx-dosdrive.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dosfit.md` | finished: validation record docs/validation/fx-dosfit.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dosfull.md` | finished: 3 commit subjects name `fx-dosfull` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dosmode-merge.md` | finished: outcome in docs/design/dos-program-properties.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dosmouse.md` | finished: diary dev_diary/2026-10-26-03-prova-t23-5bb73dba.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dospic.md` | finished: validation record docs/validation/fx-dospic.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dosvesa.md` | finished: validation record docs/validation/fx-dosvesa.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-dosvesa2.md` | finished: validation record docs/validation/fx-dosvesa2.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-dosvm-beta1.md` | finished: validation record docs/validation/fx-dosvm-beta1.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-doswin3.md` | finished: validation record docs/validation/fx-doswin3.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-dpmi16.md` | finished: validation record docs/validation/fx-dpmi16.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dpmi21.md` | finished: validation record docs/validation/fx-dpmi21.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-dpmiconf.md` | finished: validation record docs/validation/fx-dpmiconf-host.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dpmilock.md` | finished: validation record docs/validation/fx-dpmilock-host.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dpmimem.md` | finished: validation record docs/validation/fx-dpmimem-host.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-dsound3d.md` | finished: outcome in docs/design/directx.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-duke2ready.md` | finished: validation record docs/validation/fx-duke2ready.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-edid.md` | finished: validation record docs/validation/fx-edid.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-egablank.md` | finished: validation record docs/validation/fx-egablank.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-emptydrive.md` | finished: outcome in docs/validation/fx-endsave.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-endtask.md` | finished: validation record docs/validation/fx-endtask.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-fatscan.md` | finished: validation record docs/validation/fx-fatscan.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-filedlg-p2.md` | finished: outcome in docs/design/common-dialogs.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-files-nav-merge.md` | finished: outcome in docs/design/file-operations.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-files-nav.md` | finished: outcome in docs/validation/integ11-glue.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-flaky-clip.md` | finished: validation record docs/validation/fx-flaky-clip.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-folderids.md` | finished: validation record docs/validation/fx-folderids.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-fonts-fallback.md` | finished: outcome in docs/design/fonts-contract.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-fontviews-merge.md` | finished: outcome in docs/design/fonts-contract.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-fsframe.md` | finished: validation record docs/validation/fx-fsframe.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-fsload.md` | finished: validation record docs/validation/fx-fsload.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-fsrunner.md` | finished: validation record docs/validation/fx-fsrunner.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-fstext.md` | finished: validation record docs/validation/fx-fstext.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-games-playbook.md` | finished: outcome in docs/validation/fx-games20-playbook-A.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-games20.md` | finished: validation record docs/validation/fx-games20.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-games20b.md` | finished: diary dev_diary/2026-10-29-01-integrazioni-8-9-scadenza-avvio-sessione.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-games20c.md` | finished: diary dev_diary/2026-10-29-01-integrazioni-8-9-scadenza-avvio-sessione.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-gamesquit.md` | finished: validation record docs/validation/fx-gamesquit.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-gap61.md` | finished: validation record docs/validation/fx-gap61-axr2.md | 0 refs outside docs/validation and removed directives; 17 validation ref(s) rewritten to git history |
| `docs/directives/fx-gldemo.md` | finished: validation record docs/validation/fx-gldemo.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-hangdiag2.md` | finished: outcome in docs/validation/fx-hangdiag.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-harness-101.md` | finished: validation record docs/validation/fx-harness-101.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-hicontrast-r2.md` | finished: outcome in docs/validation/fx-bc-acc1.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-hiddencreate.md` | finished: validation record docs/validation/fx-hiddencreate.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-hlis5-r2.md` | finished: 7 commit subjects name `fx-hlis5` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-hlplay.md` | finished: validation record docs/validation/fx-hlplay-gl.md | 0 refs outside docs/validation and removed directives; 3 validation ref(s) rewritten to git history |
| `docs/directives/fx-hlrun.md` | finished: diary dev_diary/2026-10-28-02-integrazione-7-primo-avvio-account.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-hlutils.md` | finished: diary dev_diary/2026-10-29-01-integrazioni-8-9-scadenza-avvio-sessione.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-hlvideo.md` | finished: validation record docs/validation/fx-hlvideo.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-hocusvga.md` | finished: validation record docs/validation/fx-hocusvga.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-hostgreen.md` | finished: validation record docs/validation/fx-hostgreen.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-iconaudit.md` | finished: validation record docs/validation/fx-iconaudit.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-icons.md` | finished: outcome in docs/validation/fx-iconaudit.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-idle43.md` | finished: validation record docs/validation/fx-idle43.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-inputlat.md` | finished: validation record docs/validation/fx-inputlat.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-installcompat.md` | finished: validation record docs/validation/fx-installcompat.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-instcensus.md` | finished: validation record docs/validation/fx-instcensus.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-instpaint.md` | finished: validation record docs/validation/fx-instpaint.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-inventory.md` | finished: validation record docs/validation/fx-inventory.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-irq0poll.md` | finished: validation record docs/validation/fx-irq0poll.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-irqstack.md` | finished: validation record docs/validation/fx-irqstack.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-is5boot.md` | finished: outcome in docs/validation/fx-classaudit.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-is5win16.md` | finished: validation record docs/validation/fx-is5win16.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-is5win16b.md` | finished: validation record docs/validation/fx-is5win16b.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-jazznp.md` | finished: validation record docs/validation/fx-jazznp.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-joliet83.md` | finished: validation record docs/validation/fx-joliet83.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-keys2.md` | finished: outcome in docs/validation/fx-inventory.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-launchfb.md` | finished: diary dev_diary/2026-10-26-03-prova-t23-5bb73dba.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-layouts-merge.md` | finished: outcome in docs/validation/fx-layouts.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-layouts.md` | finished: validation record docs/validation/fx-layouts.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-ldrresize.md` | finished: validation record docs/validation/fx-ldrresize.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-lfn.md` | finished: validation record docs/validation/fx-lfn.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-logonfs.md` | finished: 2 commit subjects name `fx-logonfs` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-logonui.md` | finished: validation record docs/validation/fx-logonui.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-lowdisk.md` | finished: outcome in docs/validation/fx-areafix2.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-mail.md` | finished: validation record docs/validation/fx-mail.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-menuhold.md` | finished: validation record docs/validation/fx-menuhold.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-modex.md` | finished: validation record docs/validation/fx-modex.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-mplayer.md` | finished: outcome in docs/design/media-player.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-msi.md` | finished: diary dev_diary/2026-10-29-04-acceptance-11b-build-integrazione-12.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-nativeicons.md` | finished: outcome in docs/design/file-icons.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-nestdlg.md` | finished: validation record docs/validation/fx-nestdlg.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-nlclass5.md` | finished: merged as `Merge branch 'wt/nlclass5'` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-nlclass6.md` | finished: outcome in docs/validation/fx-q3cpu.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-nlclass7.md` | finished: 2 commit subjects name `fx-nlclass7` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-nswiki.md` | finished: validation record docs/validation/fx-nswiki.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-ntfswrite.md` | finished: validation record docs/validation/fx-ntfswrite.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-phantomclick.md` | finished: validation record docs/validation/fx-phantomclick.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-port61.md` | finished: validation record docs/validation/fx-port61.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-q1track.md` | finished: validation record docs/validation/fx-q1track.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-q3cpu.md` | finished: validation record docs/validation/fx-q3cpu.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-q3front.md` | finished: validation record docs/validation/fx-q3front.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-q3gl43.md` | finished: validation record docs/validation/fx-q3gl43.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-q3hang.md` | finished: validation record docs/validation/fx-q3hang.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-q3io.md` | finished: validation record docs/validation/fx-q3io.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-q3lease.md` | finished: validation record docs/validation/fx-q3lease.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-q3lease2.md` | finished: 2 commit subjects name `fx-q3lease2` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-q3native.md` | finished: validation record docs/validation/fx-q3native.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-q3resp.md` | finished: validation record docs/validation/fx-q3resp.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-q3shortcut.md` | finished: validation record docs/validation/fx-q3shortcut.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-q3stab.md` | finished: validation record docs/validation/fx-q3stab.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-q3vbe.md` | finished: validation record docs/validation/fx-q3vbe.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-q3vise.md` | finished: outcome in docs/validation/fx-acc10b.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-quakeopen.md` | finished: validation record docs/validation/fx-quakeopen.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-quakepak.md` | finished: validation record docs/validation/fx-quakepak.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-r3dalloc.md` | finished: validation record docs/validation/fx-r3dalloc.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-rawdisk.md` | finished: validation record docs/validation/fx-rawdisk.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-reboot43.md` | finished: validation record docs/validation/fx-reboot43.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-redfix2.md` | finished: validation record docs/validation/fx-redfix2.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-redsa.md` | finished: outcome in docs/validation/fx-redsd.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-redsb.md` | finished: 1 commit subjects name `fx-redsb` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-redsmisc.md` | finished: 1 commit subjects name `fx-redsmisc` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-redswin32.md` | finished: outcome in docs/validation/fx-hangdiag.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-renameedit.md` | finished: validation record docs/validation/fx-renameedit.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-resizeowner.md` | finished: validation record docs/validation/fx-resizeowner.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-rottirq.md` | finished: validation record docs/validation/fx-rottirq.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-rtfm.md` | finished: outcome in docs/validation/fx-gap61-formats.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-safefirst.md` | finished: validation record docs/validation/fx-safefirst.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-savage16.md` | finished: validation record docs/validation/fx-savage16.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-savage3d.md` | finished: validation record docs/validation/fx-savage3d.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-savageagp.md` | finished: validation record docs/validation/fx-savageagp.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-savagecob.md` | finished: validation record docs/validation/fx-savagecob.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-schtasks.md` | finished: validation record docs/validation/fx-schtasks.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-semver.md` | finished: diary dev_diary/2026-10-29-03-semver-stadi-retcon.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-sentry-merge.md` | finished: 4 commit subjects name `fx-sentry` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-sessionend.md` | finished: validation record docs/validation/fx-sessionend.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-shell-gaps1.md` | finished: outcome in docs/validation/fx-mail.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-shell-gaps3.md` | finished: outcome in docs/design/font-installation.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-shell-gaps4.md` | finished: outcome in docs/design/common-dialogs.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-shell-gaps5.md` | finished: outcome in docs/design/accessibility.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-shotfix1.md` | finished: outcome in docs/design/common-dialogs.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-smallfix.md` | finished: validation record docs/validation/fx-smallfix.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-sshchk.md` | finished: validation record docs/validation/fx-sshchk.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-sshcmd.md` | finished: validation record docs/validation/fx-sshcmd.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-sshdisk.md` | finished: validation record docs/validation/fx-sshdisk.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-startbar.md` | finished: validation record docs/validation/fx-startbar.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-suitereds.md` | finished: outcome in docs/validation/fx-hangdiag.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-suitesred.md` | finished: validation record docs/validation/fx-suitesred.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-syscolor.md` | finished: validation record docs/validation/fx-syscolor.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-t23logs.md` | finished: validation record docs/validation/fx-t23logs.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-t23noise.md` | finished: validation record docs/validation/fx-t23noise.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-taskmgr.md` | finished: validation record docs/validation/fx-taskmgr.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-testfix.md` | finished: 1 commit subjects name `fx-testfix` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-testfix2.md` | finished: 1 commit subjects name `fx-testfix2` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-tfleak.md` | finished: validation record docs/validation/fx-tfleak.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-thumbnails.md` | finished: outcome in docs/design/file-operations.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-tlb.md` | finished: validation record docs/validation/fx-tlb.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-tmpfile.md` | finished: validation record docs/validation/fx-tmpfile.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-topmost-merge.md` | finished: 4 commit subjects name `fx-topmost` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-uafind.md` | finished: validation record docs/validation/fx-uafind.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-usbstick.md` | finished: validation record docs/validation/fx-usbstick.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-userr7.md` | finished: outcome in docs/validation/fx-bc-w32q.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-verifyinput.md` | finished: validation record docs/validation/fx-verifyinput.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-vmclock.md` | finished: validation record docs/validation/fx-vmclock.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-w16r7.md` | finished: outcome in docs/validation/fx-bc-w16c.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-w32audio.md` | finished: validation record docs/validation/fx-w32audio.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-w32console.md` | finished: outcome in docs/design/user-security-contract.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-w32exports.md` | finished: validation record docs/validation/fx-w32exports.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-w32fix.md` | finished: validation record docs/validation/fx-w32fix.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-w32green.md` | finished: diary dev_diary/2026-10-28-02-integrazione-7-primo-avvio-account.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-w32idle-r2.md` | finished: 8 commit subjects name `fx-w32idle` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-w32idle-r3.md` | finished: 8 commit subjects name `fx-w32idle` | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-w32idle.md` | finished: outcome in docs/validation/fx-acc-q3hung.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-w32write.md` | finished: validation record docs/validation/fx-w32write.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-wackyopl.md` | finished: validation record docs/validation/fx-wackyopl-host.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-war2b.md` | finished: validation record docs/validation/fx-war2b.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-war2fs.md` | finished: validation record docs/validation/fx-war2fs.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-war2lag.md` | finished: validation record docs/validation/fx-war2lag.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-war2ret.md` | finished: validation record docs/validation/fx-war2ret.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-winerecord.md` | finished: validation record docs/validation/fx-winerecord.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-winunits.md` | finished: validation record docs/validation/fx-winunits.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-wormsauto-r2.md` | finished: validation record docs/validation/fx-wormsauto.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/fx-wormsinst.md` | finished: validation record docs/validation/fx-wormsinst.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-wormsw16.md` | finished: validation record docs/validation/fx-wormsw16.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/fx-xprocwin.md` | finished: validation record docs/validation/fx-xprocwin.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/g32b-users-logon-completion.md` | finished: merged as `Merge wt/g32b` | 0 refs outside docs/validation and removed directives |
| `docs/directives/integ-beta-merge.md` | finished: validation record docs/validation/integ-beta-merge.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/integ-fix1-batch-integration-failures.md` | finished: validation record docs/validation/integ-fix1-host-integration.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/integ-fix2-post-merge-build-errors.md` | finished: index state: written 2026-10-23 02:16 (Files job_tick | 0 refs outside docs/validation and removed directives |
| `docs/directives/integ-periph-peripheral-integration.md` | finished: index state: written 2026-10-23 01:54 (one tree for 1; validation record docs/validation/integ-periph-peripher | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/integ-video-family-integration.md` | finished: index state: written 2026-10-23 01:51 (one tree for d; validation record docs/validation/integ-video.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/integ11-glue.md` | finished: validation record docs/validation/integ11-glue.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/integ12-glue1.md` | finished: outcome in docs/design/input-settings.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/integ12-glue2.md` | finished: 4 commit subjects name `integ12-glue2` | 0 refs outside docs/validation and removed directives |
| `docs/directives/integ12-glue3.md` | finished: validation record docs/validation/integ12-glue3.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/integ7-merge.md` | finished: validation record docs/validation/integ7-merge.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/integ8-glue.md` | finished: validation record docs/validation/integ8-glue.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/integ9-glue.md` | finished: validation record docs/validation/integ9-glue.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/integration-repair-2026-10-24.md` | finished: merged in `Merge wt/integ2: integration repair` | 0 refs outside docs/validation and removed directives |
| `docs/directives/r1-stable-releases.md` | finished: delivered: `scripts/release_stable.py` and `docs/release-process.md` | 0 refs outside docs/validation and removed directives |
| `docs/directives/review-fixes-101-dosvid2.md` | finished: merged as `Merge wt/101-dosvid2` | 0 refs outside docs/validation and removed directives |
| `docs/directives/review-fixes-101-sched.md` | finished: merged as `Merge wt/101-sched` | 0 refs outside docs/validation and removed directives |
| `docs/directives/review-fixes-fx-launch.md` | finished: outcome in docs/validation/fx-dllcache-2026-11-20.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/review-fixes-war2fix.md` | finished: merged as `Merge wt/war2fix` | 0 refs outside docs/validation and removed directives |
| `docs/directives/runner-01-parallel-slots.md` | finished: diary dev_diary/2026-10-12-05-fusione-in-main.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/runner-03-usb-input-pacing.md` | finished: index state: delivered and merged 2026-10-14 (consump | 0 refs outside docs/validation and removed directives |
| `docs/directives/runner-04-usb-pacing-baseline.md` | finished: index state: delivered and merged 2026-10-14 (probe p | 0 refs outside docs/validation and removed directives |
| `docs/directives/sec-firstboot.md` | finished: validation record docs/validation/sec-firstboot.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/sec-integ-fix.md` | finished: validation record docs/validation/sec-integ-fix.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/sec-integfix.md` | finished: outcome in docs/design/optical-drive-binding.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/sec-k01.md` | finished: validation record docs/validation/sec-k01-host.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/sec-k02.md` | finished: validation record docs/validation/sec-k02.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/sec-k08.md` | finished: validation record docs/validation/sec-k08.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/sec-k08b.md` | finished: diary dev_diary/2026-10-28-02-integrazione-7-primo-avvio-account.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/sec-runtime1.md` | finished: validation record docs/validation/sec-runtime1.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/sec-sysvc.md` | finished: validation record docs/validation/sec-sysvc.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/sec-sysvc2.md` | finished: validation record docs/validation/sec-sysvc2.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/sec-user-01.md` | finished: validation record docs/validation/sec-user-01.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/sec-wave3.md` | finished: outcome in docs/validation/fx-classaudit.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/sec-wave4.md` | finished: outcome in docs/validation/sec-k07.md | 0 refs outside docs/validation and removed directives; 1 validation ref(s) rewritten to git history |
| `docs/directives/sec-wire.md` | finished: outcome in docs/validation/fx-reboot-busy.md | 0 refs outside docs/validation and removed directives |
| `docs/directives/third-parts-2026-10-24.md` | finished: merged in `Merge wt/integ2` (the third parts) | 0 refs outside docs/validation and removed directives |
