# fx-calibrate-tool: a scripted calibration session for the 20 DOS installers

- **Written:** 2026-10-29 16:31 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-calibrate-tool`, branch `wt/fx-calibrate-tool` from `main`.
- **Purpose:** the acc-t23 per-title DOS cases stay NOT_RUN until the lead has done three things for each title (`docs/validation/fx-games20.md` steps 3–5):
  1. run the original installer and sound setup in the CiukiOS DOS VM;
  2. copied the installed tree and pinned it (`dos_games.py pin-installed`);
  3. calibrated the screens.

  The draft playbooks `docs/validation/fx-games20-playbook-A.md` and `-B.md` give the expected screens and keys, unverified. The lead needs a tool that makes each title one short unattended QEMU run plus a review, instead of an interactive session.

## Scope

Add an `explore` action to `scripts/test/dos_games.py`, or a sibling script under `scripts/test/` if that is cleaner. It is driven by a per-title step file: a new `tests/dos-titles/calibrate/<id>.json`, generated from the playbooks with every step marked unverified.

1. **Start.** Use the existing acceptance/runner machinery on the canonical image, with a qcow2 overlay under `build/test-runs/`, the `qemu-t23` profile and the capped scope used by the runner. Stage the pinned archive members at `C:\MEDIA\<ID>` the way the installation cases do, and open the desktop DOS VM path.
2. **Each step** sends its keys or text through QMP, waits for a settle condition (a text-screen match, a quiet period or a timeout) and saves:
   - the text screen (the DOS VM text buffer, through the existing capture records);
   - a PNG of the frame;
   - the serial excerpt;

   all into `build/calibration/<id>/<nn>-<step>.{txt,png,log}`. The run continues through the whole step list. An unmatched settle is recorded, not fatal.
3. **After the last step**, copy the installed tree out of the overlay. Use the existing FAT reader the runner uses for disk checks: `C:\GAME\<DIR>` goes to `build/downloads/dos-titles/<id>-installed` with uppercase 8.3 paths. Then print the exact `pin-installed` and `compare-installed` commands for the lead. Do not pin automatically: the lead reviews the screens first.
4. **A `review` action** writes one HTML or Markdown page per title with the screens in order, for the lead to confirm. A `promote` action copies the confirmed keys into `tests/dos-titles/install20.json`, with the status set from `needs-lead-calibration` to `calibrated`, recording who and when. It follows the existing rule that calibration never overwrites a non-null expectation.
5. Commercial data never enters tracked files. Only the pinned shareware, demo and freeware archives are used. Captures stay under `build/`.

## Tests

Host tests:
- the step-file schema;
- generation of the step files from the playbooks;
- the QMP key encoding (reuse the runner's);
- the settle logic with a fake runner;
- tree extraction from a fixture FAT image;
- the review page;
- promote with its refusal rules.

The real QEMU run is the lead's. Run `tests/host/test_dos_game_extract.py`, `tests/host/test_acceptance.py` and the new tests sequentially with `nice -n 19`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-calibrate-tool-report.md`.
