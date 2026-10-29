# fx-calibrate-tool: scripted exploration of the twenty DOS installers

Directive: `docs/directives/fx-calibrate-tool.md`. Tool:
`scripts/test/dos_calibrate.py` (actions `generate`, `validate`, `explore`,
`review`, `promote`), step files `tests/dos-titles/calibrate/<id>.json`, host
tests `tests/host/test_dos_calibrate.py`. It turns steps 3–5 of
`docs/validation/fx-games20.md` into one unattended QEMU run per title plus a
review. Captures are proposals for the lead, never acceptance evidence; the
`acc-install-<id>` cases stay blocked.

## Sources and decisions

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

1. **A desktop DOS Box keeps its writes in a transient private overlay.** A
   session without a catalog game (`apps/dosbox/dosbox.c:326`,
   `dosbox_game()` matches only the exact Programs > Games commands) opens
   `<private scratch>\VM<gen>.COW` (`src/kernel/vm/dosvm_disk.c:433`) with an
   in-memory sector index of at most `DOSVM_OVERLAY_SECTORS` = 1024 sectors
   (`dosvm_internal.h:30`, 512 KiB); a write to a 1025th distinct sector fails
   with `-ENOSPC` (`dosvm_disk.c:636`), and the overlay is deleted when the
   session ends (`dosvm_disk.c:745`). C: is the VM's FAT16 view over
   `UNIFIED.IMG` plus that overlay (`docs/validation/f3-57-unified-file-channel.md`).
   Consequences (from the code, not yet observed on QEMU): each of the
   eighteen original installers writes more than 512 KiB (DOOM's DEICE alone
   rebuilds a 2.4 MB archive), so it is expected to stop on a full disk; and
   no guest write reaches `UNIFIED.IMG` in the run
   overlay, so the directive's copy of `C:\GAME\<DIR>` with the FAT reader
   finds no tree (Hexen and Jazz: only the host-staged files, without the
   sound configuration). Persistent per-game stores (`dos_save_store`, 64 MiB)
   exist only for catalog games (`dosvm_disk.c:398`).
2. **No existing record carries the desktop DOS VM's text buffer.** The 80x25
   text captures of `dos_titles.py` belong to the f3 title probe and its
   private fixture disk. The owner-bound `CIUKI_DOSVM_TEXT_CHUNK` call (G17,
   used by the DOS Box clipboard) is the only reader, and nothing logs it.

Decision within the directive's scope (no kernel or application change): the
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
blinking cursor; sampled once per second), `timeout` (a fixed wait); `changed`
first waits for a state outside the previous step's final states; `timeout`
bounds every settle. An unmatched settle is recorded and the run continues.
A failed boot, a forbidden line, an unexpected reset or a QEMU exit stays
fatal (the acceptance bootstrap); a stopped DOS VM ends the steps.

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
