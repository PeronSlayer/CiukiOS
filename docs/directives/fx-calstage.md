# fx-calstage: stage the DOS installer media the way a user installs, on the real image

- **Written:** 2026-10-29 22:31 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`. **Priority: critical path of the 1.0 Beta.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal`, branch `wt/dos-cal` from integration 11b plus the lead's commit (one runner slot per calibration, `SLOT_MAX` 8).

## Finding

The lead ran `python3 -B scripts/test/dos_calibrate.py explore --title <id> --image …/CiukiOS-wt-integ11b/build/f0/ciukios.img` for all 20 titles. Every run failed in staging, before QEMU started, with `DOS games: nested partition bounds` (`scripts/test/dos_games.py:319`).

The real `SYSTEM/DOS/UNIFIED.IMG` is a cut image:
- the file is 54,607,872 bytes;
- its partition starts at LBA 63 with 262,081 sectors, so it ends at 134,217,728 bytes;
- `JOURNAL_SECTORS` is 262,144, and the bytes beyond the file read as zero.

Staging writes `C:\MEDIA\<ID>` into the nested FAT16 of the overlay's base. That cannot work on a cut file, which cannot grow inside the outer FAT entry. Since fx-dosc it is also the wrong model: the desktop C: is the base plus the per-user journal, and the base must stay identical to `UNIFIED.SHA`.

The host fixtures and the fake QEMU still write installed files directly into the base (the pre-fx-dosc model). That is why `test_dos_calibrate` now fails on the sidecar verification of `desktop_c()`.

## Scope

1. Choose a staging route that matches how a Windows 98 user installs a DOS game, and works with the current kernel. Read the code to decide, and record the decision with file and line evidence. The candidates:
   - **(a)** the installer files on a generated CD image attached to QEMU, used from the DOS CD drive letter (MSCDEX path in the DOS VM). The acc-desktop-cd case already generates CDs.
   - **(b)** the files in the outer system volume, at a path the DOS VM's read-only D: system view exposes; check its filtering.
   - **(c)** another existing removable path (E:).

   Prefer (a) if the DOS VM sees the CD. In every case the installer copies into `C:\GAME\<DIR>`, which persists in the journal.
2. Update every `tests/dos-titles/calibrate/<id>.json` step that uses `C:\MEDIA\<ID>` to the chosen location. Keep each step file otherwise as is.
3. **Extraction** after the run reads the installed tree from the desktop C: journal over the base, through `dos_games.desktop_c()`, as the fx-dosc patch already does. Make sure the explore path uses it and fails clearly when no journal exists.
4. **Fixtures and the fake QEMU:**
   - model guest writes as journal records (`tests/host/dos/journal_writer.c` exists), never as base edits;
   - fix `test_dos_calibrate` without weakening the sidecar check;
   - cover the real cut-image geometry (a base shorter than its partition).
5. The installation cases (`acc-install-*`) use the same staging function. Apply the same route there, or record why not.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds. The lead runs the 20 calibrations in parallel as soon as this lands.
- Run sequentially, with `nice -n 19`:
  - `python3 -B -m unittest discover -s tests/host -p test_dos_calibrate.py`;
  - `test_dos_games20.py`;
  - `test_dos_game_extract.py`;
  - `test_acceptance`;
  - `test_dos_desktop_c.py`.
- Write the report to `build/codex/fx-calstage-report.md`.
