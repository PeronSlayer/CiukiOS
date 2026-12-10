# fx-calibrate-tool: scripted exploration of the twenty DOS installers

Directive: `docs/directives/fx-calibrate-tool.md` (in git history). Tool:
`scripts/test/dos_calibrate.py` (actions `generate`, `validate`, `explore`,
`review`, `promote`), step files `tests/dos-titles/calibrate/<id>.json`, host
tests `tests/host/test_dos_calibrate.py`. It turns steps 3–5 of
`docs/validation/fx-games20.md` into one unattended QEMU run per title plus a
review. Captures are proposals for the lead, never acceptance evidence. After
all phases are promoted, `write-cases` produces a runnable `acc-install-<id>`;
unpromoted titles remain blocking pending cases.

## Sources and decisions

fx-acccases repository check: installer promotions already contain executable
keys, settles and expectations, but `installation_case()` still emits a pending
case. Gameplay has only a manual manifest-edit procedure. Reuse the installer
session for strict acceptance replay, including the same media staging and
`desktop_c()` extraction after clean teardown; compare that tree to the installed
pin, allowing content changes only for named `config` files and extra files only
for named `installer_only` files. Missing pinned files still fail. Record the
promotion's image as provenance; a later image must run and face the comparison.
Gameplay exploration will use the existing complete Games-menu acceptance
recipe, replacing only the checkpoint assertion with a capture for review.
The QEMU QAPI, FUSE export documentation and Microsoft FAT specification linked
below were rechecked for these paths. The local Windows 98 Resource Kit chapter
25 (`build/rskt/wrkc25_3.htm`, “Running Games” and “Understanding the Apps.inf
File”) supports retaining the per-program full-screen behavior and orderly
return. No device, filesystem or DOS architecture change is needed.

* [QEMU QAPI `qapi/ui.json`](https://github.com/qemu/qemu/blob/master/qapi/ui.json):
  `screendump` takes `format` (`ImageFormat`: `ppm`, `png`; since 7.1, default
  PPM). The captures ask for `png` explicitly; the quiet checks keep the PPM
  screendump of `acceptance.Session._pace_hash`. `input-send-event`: every key
  and typed character goes through the acceptance runner's own encoding
  (`acceptance._expand`/`_perform`, US layout, balanced press/release). The
  pinned QEMU is 11 (`config/toolchain.json`).
* [QEMU storage daemon, `BlockExportOptions`](https://www.qemu.org/docs/master/interop/qemu-storage-daemon-qmp-ref.html):
  staging uses the runner's writable FUSE slice of this run's qcow2 overlay
  (`run.Host.export_writable`, as `dos_games.stage`); the copy after the run
  uses the read-only slice (`export_readonly`). No image conversion, no
  canonical write.
* [Microsoft FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  the installed tree is read with the runner's FAT reader
  (`win32_inventory.FatVolume`) through `dos_games.nested_extent` (contiguous
  `C:\SYSTEM\DOS\UNIFIED.IMG`, nested FAT16 partition). Long or lowercase
  names are refused, never guessed into 8.3 aliases.

### What the current image provides (repository check, 2026-10-29)

1. **A desktop DOS Box keeps its C: in the user's profile (fx-dosc).** The
   check above (2026-10-29, before fx-dosc) found the transient overlay
   `<private scratch>\VM<gen>.COW`: an in-memory index of at most 1024
   sectors (512 KiB), `-ENOSPC` beyond, deleted at the end of the session.
   Since fx-dosc (`docs/validation/fx-dosc.md`) a window without a Games
   title opens the persistent journal of namespace 0
   (`src/kernel/vm/dosvm_disk.c`, `dos_save.c`), 256 MiB, sealed at an
   orderly close:
   `C:\Windows\Profiles\<root>\Settings\DOS\G0K2<UNIFIED.SHA>.COW`.
   Guest writes still never reach `UNIFIED.IMG`. Only a second window of the
   same user, opened while the first holds the journal, keeps a transient
   `VM<gen>.COW`. Persistent per-game stores of catalog titles are unchanged
   (`G<title>K2<sha>.COW`, 64 MiB).

   **Reading the installed tree.** `extract_installed` calls
   `dos_games.desktop_c(stream, base_sha)` on the read-only slice of the
   system volume. It finds the one journal named for the staged
   `UNIFIED.SHA` under `C:\WINDOWS\PROFILES\*\SETTINGS\DOS` (or the
   `profile` it is given), validates it as `dos_save_open` does (exact
   header, record checksums and sector hashes, chain digest; a tail after
   the last commit is ignored), and returns a `MergedDisk`: the contiguous
   `UNIFIED.IMG` extent with the committed sectors over it, zeros after a
   cut base. The FAT16 partition offset comes from that merged disk's MBR
   (LBA 63 × 512 for the unified layout). `FatVolume(disk, offset)` then
   reads `C:\GAME\<DIR>` exactly as before. Without a journal (an image
   before fx-dosc, or a run whose DOS Box never wrote C:), the tree is read
   from `UNIFIED.IMG` as before. Other `.COW` files are counted only for
   diagnosis. `run.json` records the journal path, committed bytes, seal
   and tail (`extraction.desktop_c`). Host evidence:
   `tests/host/test_dos_desktop_c.py` (journals written by the production
   `dos_save.c` through `tests/host/dos/journal_writer.c`) and
   `test_reads_the_tree_from_the_desktop_c_journal` here.

2. **No existing record carries the desktop DOS VM's text buffer.** The 80x25
   text captures of `dos_titles.py` belong to the f3 title probe and its
   private fixture disk. The owner-bound `CIUKI_DOSVM_TEXT_CHUNK` call (G17,
   used by the DOS Box clipboard) is the only reader, and nothing logs it.

Decision within the directive's scope (no kernel or application change; the
storage path was decided afterwards by fx-dosc, item 1): the
tool implements the directive's flow with the existing runner, exports and FAT
reader, records PNG frames and serial excerpts on the current image, writes an
explicit "not captured" marker in each `.txt`, and parses optional
`[dos-calibrate]` text records when an image emits them (`--text-records`).
When the tree is absent the run reports it, naming the transient `.COW` files
found on the system volume, and keeps the overlay for diagnosis. Which storage
path an installation session should use (and whether the DOS Box should log
its text screen) is the lead's decision; the options and the preserved Codex
draft are in `build/codex/fx-calibrate-tool-report.md`.

## Step files

`python3 -B scripts/test/dos_calibrate.py generate` drafts one file per title
from `fx-games20-playbook-A.md`/`-B.md` (deterministic; an existing file is
never overwritten). Fields per step: `name`, `group` (an `install20.json`
phase, in order), `screen`, `instruction` (the playbook line), `source_line`,
`actions` (`keys`/`text` only), `settle`, `expectation`, `verified` (always
`false` in a draft). The generator types only explicit keys (`press X`,
`Keys: X`), never menu indices, ignores quoted screen text, types the
`install20.json` destination where the playbook edits a path (End, 40
Backspace, the path, Enter), starts each phase's `install20.json` command
from its own directory, and does not type a setup program the installer
starts itself (DOOM, Heretic, Quake). Known gaps to calibrate: unknown menu
positions (empty actions), Quake's default destination `\QUAKE_SW`, and IRQ5
versus the desktop VM's IRQ7 (`fx-games20.md`).

Settles: `text` (the expectation appears in a text record frame), `quiet`
(for `seconds` the screen stays one state, or toggles between two states, a
blinking cursor; sampled once per second; on a VGA text screen also up to
four states, cursor x attribute blink, that all recurred within the
lookback before the window, see `fx-bioquiet.md`), `timeout` (a fixed wait), `idle`
(the guest waits for input again and the screen is quiet for `seconds`: the
last two `[dosvm] perf vm= gen=` records of this VM since the settle began show
DOS idle interrupts, INT 16h keyboard waits or an interruptible HLT,
`idle_2f/idle_28/idle_16/idle_hlt` of `src/kernel/vm/dosvm_perf.inc`; a blocked
copy or extraction shows none. Added 2026-10-30 because copy and extraction
time depends on the write path and on the host load, so no fixed quiet window
is safe); `changed`
first waits for a state outside the previous step's final states; `timeout`
bounds every settle. An unmatched settle is recorded and the run continues.
A failed boot, a forbidden line, an unexpected reset or a QEMU exit stays
fatal (the acceptance bootstrap); a stopped DOS VM ends the steps.

**Orderly close** (lead, 2026-10-29). The desktop C: journal is sealed when the
DOS Box closes in order (fx-dosc): `dosvm_disk_close` commits it between the
VM's `[dosvm] lifecycle stage=stop … reason=` and `stage=cleanup … result=
data_loss=` records (`src/kernel/vm/dosvm.c`). A step file therefore ends with a
step whose actions are exactly `{"text": "EXIT"}, {"keys": ["ret"]}`. Only that
final step may stop the VM, and only after its keys were sent. It ignores its
quiet settle and waits up to its `timeout` for both records: `matched` when the
stop reason is 0 (`DOSVM_EXIT`, `src/kernel/include/ciuki/dosvm.h`) and the
cleanup reports `result=0 data_loss=0`; `unmatched` on any other stop reason, a
failed or lossy cleanup, or the timeout. The run is then complete,
`run.json` records `vm_closed` (both lines) with `vm_stopped: null`, and
`promote` accepts it. A stop at any earlier step, or before the EXIT keys were
sent, still ends the exploration incomplete (`vm_stopped`, steps `not_run`).

## Lead procedure for one title (from the main checkout)

1. `python3 -B scripts/test/dos_calibrate.py validate`, then edit
   `tests/dos-titles/calibrate/<id>.json` where the draft is insufficient.
2. `python3 -B scripts/test/dos_calibrate.py explore --title <id>`
   (`--replace` after an earlier run, `--archive-dir DIR`, `--image PATH`).
   It holds every runner slot, refuses a foreign QEMU, uses
   `build/f0/ciukios.img`, qemu-t23 and the runner's capped scope; Win+R
   starts `dosbox --name=Calibration`; the captures go to
   `build/calibration/<id>/<nn>-<step>.{txt,png,log}` with `run.json`; the
   tree to `build/downloads/dos-titles/<id>-installed`; the pin and compare
   commands are printed, never run.
3. `python3 -B scripts/test/dos_calibrate.py review --title <id>`, open
   `build/calibration/<id>/review.html`, fix keys and explore again, or set
   `"verified": true` on each confirmed step.
4. `python3 -B scripts/test/dos_calibrate.py promote --title <id> --reviewer NAME`
   copies the confirmed keys, settles and capture hashes into each phase of
   `install20.json` (`status: calibrated`, reviewer, `date -u`, image, run).
   It refuses unconfirmed steps, step files changed since the run, incomplete,
   stopped or unclean runs, unmatched settles, unmatched expectations, changed
   captures, non-PNG frames, a missing or changed installed tree, and any phase
   already calibrated (a calibration is never overwritten). Then
   `dos_games.py pin-installed`, `compare-installed` and `write-cases`.

## Promoted installation acceptance (fx-acccases)

`dos_games.py write-cases` embeds the reviewed actions, settles and expectations
of every phase, in order, in `dos_install.steps`. All phases must come from the
same image/run/step identity. The generated bootstrap opens the same desktop
DOS Box; staging calls the same `dos_calibrate.stage` function. Original media
remain at `D:\SYSTEM\MEDIA`; any `C:\MEDIA` copy is executed by the reviewed
steps themselves. The acceptance validator refuses edited or shortened recipes.

The session fails on an unmatched settle, incomplete replay, unexpected VM
stop, or missing orderly EXIT/cleanup. After verified teardown it reads
`desktop_c()` and extracts to this run's `installed-tree/`, preserving the
lead's cached installed tree. It compares every path/size/hash to the pin:
missing files always fail, named `config` files may differ, and only named
`installer_only` additions are allowed. `reference_only` describes absent
archive files and does not exempt missing installed pins. Results record the
promotion's image/run and this run's actual image independently. A newer image
runs these checks; image mismatch does not block installer replay.
Promoted cases retain the explorer's 7200 s session deadline. Their reviewed
worst-case budgets (including boot and input) are 5932.91 s for Wolf3D,
6651.19 s for Keen 4 and 5073.63 s for Jazz; the earlier pending-case 2400 s
placeholder would truncate valid reviewed settles. Other DOS cases keep their
2400 s limit, and host suite-budget checks account for the three promoted cases.

## Single-player gameplay calibration (fx-acccases)

Gameplay previously required hand-editing `games20.json`. Use the same CLI
with `--gameplay`:

```sh
python3 -B scripts/test/dos_calibrate.py generate --gameplay --title keen4
python3 -B scripts/test/dos_calibrate.py validate --gameplay
python3 -B scripts/test/dos_calibrate.py explore --gameplay --title keen4
python3 -B scripts/test/dos_calibrate.py review --gameplay --title keen4
python3 -B scripts/test/dos_calibrate.py promote --gameplay --title keen4 --reviewer NAME
python3 -B scripts/test/dos_games.py write-cases
```

Generation never overwrites `tests/dos-titles/gameplay/<id>.json`. The draft
contains `enter`, `play`, `quit` key arrays from the catalog, a proposed pixel
`region: [x,y,width,height]`, `profile: qemu-t23`, and `verified: false`. Edit
the keys and region before exploring. The default region is only a proposal;
choose an identifying, deterministic portion of the first in-game screen that
fits the actual full-screen geometry. Fixed pacing is the acceptance recipe's
own pacing (enter settle 5 s, checkpoint settle 10 s, play 30 s).

### Timed waits in game input (lead decision 2026-10-30 09:35)

Each key in `enter`, `play` and `quit` is held 0.2 s (`GAME_HOLD`), with 1 s
(`GAME_PAUSE`) after it. A game drops keys pressed while it fades or loads
a screen. Wolf3D's `IN_StartAck` clears them, and each transition takes 3-5 s
with six guests (calibration wolf3d sound-setup-4..6). The gameplay run
ff89e80b on image 90e64163 sent one key every 1.2 s and reached the menu on
the fourth `up`. An input list may therefore hold timed pauses with no key:

```json
"enter": [{"wait": 5}, "ret", {"wait": 7}, "ret", {"wait": 8}, "up", "ret"]
```

A wait is `{"wait": seconds}`, with 0 < seconds <= 120. Each phase allows at
most 600 s of waits in total and still needs 1..64 key chords; the 64 limit
counts keys only. `dos_games.input_actions` turns the list into acceptance
actions: consecutive keys become one `keys` action and each wait becomes a
`sleep` that adds to the 1 s after the previous key. Key-only lists produce
exactly the actions they produced before waits existed. Padding keys (keys
assumed to be harmless on some screens) are not used, because they tie the
route to engine details. The same grammar applies to the promoted phases in
`games20.json`. IPX `host_input`/`join_input` stay key-only. Host tests:
`GameplayTests.test_waits_are_timed_pauses_and_the_key_limit_counts_keys_only`,
`test_exploration_with_waits_sleeps_without_pressing_keys`, and
`CatalogTests.test_timed_waits_in_title_inputs_are_sleeps_and_mouse_stays_before_play`.

### Optional `start` phase (lead decision 2026-10-30)

Some games wait for a key in text mode before they switch to graphics:
- Hexen demo's DOS/4GW banner, "4 Level Demo Version. Press any key to continue."
- Keen 4's and Bio Menace's detection screen, "Ready - Press a Key".

The acceptance recipe sent input only after `graphics` and `fullscreen`, so
such a game and the case waited for each other until the 900 s graphics
timeout (runs `ac17ae76`, `64fd8171`). A title or gameplay step file may now
carry `start`, with the same grammar as `enter` (1..64 keys and timed waits).

When `start` is present, `dos_games.acceptance_case` adds a `start-game` step
right after `vm` and before the `graphics` wait. Its keys go to the DOS Box
window, which has focus at that point; the same applies to the IPX host and
join roles. A title without `start` gets exactly the case it had before. An
empty `start` is refused, because an absent one already means none.

In a gameplay step file, `start` counts in `steps_identity`. A start that the
catalog has but the step file lacks is dropped from the exploration
(`dos_gameplay.with_inputs`), and promotion copies the step file's phases into
`games20.json`.

Host tests:
- `CatalogTests.test_start_phase_runs_between_vm_and_graphics_and_absent_start_changes_nothing`:
  the whole suite regenerates byte-identically, no case without start gains a
  step, and the order is vm, start-game, graphics.
- `GameplayTests.test_start_phase_grammar_identity_and_order`.

### Optional `begin` phase (lead decision 2026-10-30)

For a title whose music must be proven at the main menu (Terminal Velocity
mixes its music into the digital stream), `enter` stops at the menu. The
single-player case then adds these steps right after `enter-game`:
- `menu-digital`: the first `[vm-audio] … play_dma=`, since boot.
- `menu-music-1` and `menu-music-2`: two cadence windows, each
  `[vm-audio] vm=<<game_vm>> cadence blocks=≥20 …`.
- `begin-game`: the `begin` inputs, same grammar as `enter`.

`begin` counts in the gameplay `steps_identity`. Titles without it are
unchanged, and the IPX roles never get these steps.

Host tests:
- `CatalogTests.test_begin_phase_proves_menu_music_before_entering_the_game`
- `GameplayTests.test_begin_phase_counts_in_identity_and_follows_the_menu_music`

Exploration stages the pinned installed tree and the temporary Games shortcut,
then executes the complete single-player acceptance recipe, including actual
fullscreen, digital/OPL/MIDI observations, play, natural return, VM cleanup and
desktop. At the gameplay checkpoint it captures pixels instead of asserting an
unreviewed hash. `build/calibration/gameplay/<id>/` contains `checkpoint.ppm`
(the exact hashed pixels), `checkpoint.png` (explicit QAPI PNG), serial excerpt,
`run.json` and the generated `review.html`. `--replace` and `--image PATH`
work as for installer exploration. An exploration always reports NOT_RUN,
never an acceptance pass. Failed checks prevent promotion.

Review the first in-game checkpoint, input and all acceptance checks, then set
`verified: true` in the step file and promote. Promotion refuses changed input,
changed region/captures/installed pins, incomplete or unclean runs, and existing
calibrations. It atomically copies the keys and `calibration` (reviewer, date
from `date -u`, image, profile, run ID, step identity, capture hashes and `single`
region/hash) into `games20.json`. `acc-dos-<id>` then uses that checkpoint;
gameplay checkpoints remain specific to their calibrated image. No checkpoint
is invented by a host test. IPX host/join calibration remains a separate lead
procedure; this single-player tool leaves those roles null.

### Gameplay staging on cut images (lead decision 2026-10-30, option A)

Images since fx-calstage ship a cut DOS base: on image 67674443
`SYSTEM\DOS\UNIFIED.IMG` is 54,607,872 bytes while its MBR declares a FAT16
partition at LBA 63 of 262,081 sectors (134,217,728 bytes); the VM reads zeros
past the file. The former `dos_games.stage()` wrote the installed tree into that
nested FAT16 and refused the geometry ("nested partition bounds", wolf3d
gameplay run 3483eeca), so neither the gameplay exploration nor the `acc-dos-*`
cases could run.

`stage()` now stages the pinned installed tree read-only at
`D:\SYSTEM\MEDIA\<DIR>` (the system view, as fx-calstage stages installer
media) with a generated `G20RUN.BAT` there: it creates `C:\GAME\<DIR>` and its
subdirectories, copies every pinned file with one `COPY /B` line each (exact
names, no wildcards; the DOS base has no XCOPY), registers those files as
`C:\CIUKOWN\<DIR>.OWN` (fx-beta-uninstall, `docs/design/program-ownership.md`;
skipped once the record exists), changes to `C:\GAME\<DIR>` and starts the game. The Games-menu link starts `D:\SYSTEM\MEDIA\<DIR>\G20RUN.BAT`
(apps/dosbox/autorun.h types it as `D:`, `CD …`, `G20RUN.BAT`). The base and
`UNIFIED.SHA` are only read. The copy runs in the DOS Box, so the kernel writes
the desktop C: journal over the untouched base, as for a user's installed game.
After the verified teardown, `run.py` calls `dos_games.verify_copied()`: the
journal (read with `desktop_c`, as `extract_installed` does) must hold every
pinned file byte for byte, except the plan's `config`/`installer_only` names,
which the game may rewrite; files the game adds are reported
(`result['dos_game_tree']`, and the gameplay report's `tree`). A missing
journal, a missing or a changed file fails the run. Host evidence:
`CutBaseGameplayStagingTests` in `tests/host/test_dos_calibrate.py` (the real
cut geometry, journals written by the production `dos_save.c`).

Rejected:

- B, a journal pre-staged in the profile before boot: the desktop DOS Box's
  journal lives under `C:\Windows\Profiles\u000003e8\Settings\DOS`, and the
  canonical image holds only an empty `PROFILES`. The account service
  provisions the profile at first boot of every run (`[owner] store open …
  fresh=1 profiles=0`, `[accounts] first boot: provisioning seed promoted`);
  `dos_identity_prepare` creates only below a provisioned profile, and the
  owner service stages a fresh profile tree that refuses existing entries
  (apps/accounts/owner_kernel.c `stage_fresh`). A pre-created profile would
  collide with provisioning or need a product hook.
- C, growing `UNIFIED.IMG` in the overlay and writing the nested FAT16: it
  changes the shipped base (and its sidecar) and needs the outer file to stay
  contiguous; excluded by the lead.

Cost: the copy runs in every gameplay run (wolf3d 1.3 MB, keen4 0.8 MB, jazz
3.3 MB). Titles whose copy hits an open write defect (Quake's 18 MB PAK0) wait
for fx-dosperf amendment 6.
