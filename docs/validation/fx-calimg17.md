# fx-calimg17: DOS ownership records in the calibration staging paths

Integration fix on `wt/beta-img17` (9dc42dfb3). Host evidence only.

## Defect

On the merged tree `tests.host.test_dos_calibrate` failed with 6 failures and
3 errors. Every one traces to `scripts/test/dos_games.py` code added by
`fx-beta-uninstall` (e02c8973b), which ran `test_dos_games20` but never
`test_dos_calibrate`. `fx-relbeta2`, `fx-ipxcal`/`fx-gamecal`,
`fx-beta-dosproof` and `fx-beta-download` are not involved: the module was
green on them because none of them contains the ownership code.

1. `stage_install_media()` always built `OWNREG.BAT` from
   `title['installed']['files']`. The installer explorer stages a title's
   original installer *before* `pin-installed` measures its output, so the
   list is empty and `ownership_batch()` refused it ("ownership file
   count/duplicates"). The first calibration of any new installer title was
   impossible. The test fixture models exactly that state (`catalog_root()`
   empties doom's pins, unchanged since 0df34c4ae). This caused 3 errors in
   staging tests, 3 end-to-end exploration failures (outcome `fail` instead
   of `not_run`), and the false-sidecar test, whose refusal came before the
   sidecar check.
2. A direct-ZIP edition got `OWNREG.BAT` (the pinned list) on its media,
   besides its own `CALCOPY.BAT` registration (the ZIP members). There were
   two registrations of the same record id from two different lists. The
   design (`docs/design/program-ownership.md`, "DOS registration") gives
   `OWNREG.BAT` to original-installer media only.
3. `batch()` (G20RUN.BAT) and `CALCOPY.BAT` embedded the standalone batch,
   which repeats `@ECHO OFF` in the middle of a script. The gameplay-staging
   test (`CutBaseGameplayStagingTests`) asserts the exact script, which
   predates the record.

## Decisions

- `ownership_lines()` returns the commands. `ownership_batch()` is
  `@ECHO OFF` followed by those lines, for standalone `OWNREG.BAT`. G20RUN.BAT
  and CALCOPY.BAT embed the lines once, after the copies and before the game,
  in their own single echo-off context. The record format, validation and
  order are unchanged.
- `OWNREG.BAT` is staged only for original-installer media whose install is
  pinned, at the plan's target, for exactly the pinned files. An unpinned
  exploration publishes no record. The design's `C:\GAME\<name>` inferred
  discovery remains the fallback for installers without a record, so it
  covers this case too.
- A direct-ZIP edition registers only in `CALCOPY.BAT` (its copied members).
- Gameplay staging keeps registering the copied pins: the design decides
  this. The exact-script assertion now lists the full expected record
  literally. It still checks equality and was not loosened.

## Tests

- `test_dos_calibrate`: the unpinned exploration stages exactly the archive
  members (no `OWNREG.BAT`). The direct ZIP's `CALCOPY.BAT` has one
  `@ECHO OFF` and registers exactly its members after the copies. The cut-base
  G20RUN.BAT is compared line for line, including the record. A new test,
  `test_a_pinned_installer_title_carries_ownreg_for_its_plan_target`, covers
  pinned installer media.
- `test_dos_games20`: the new
  `test_every_catalog_title_stages_its_ownership_record` checks all 20 catalog
  titles and every LAN role. Each G20RUN.BAT has one `@ECHO OFF`. It registers
  every staged file once (COMMIT.DAT included), after the last COPY and before
  `CD`. Each title's `OWNREG.BAT` at its plan target lists exactly its pins.

On the old code the updated staging tests error or fail, and the catalog test
fails for every title and role (duplicate `@ECHO OFF`).

## Open runtime points (lead, QEMU)

- G20RUN.BAT now prints `CiukiOS ownership registered` on the first run and
  runs about three batch lines per pinned file before the game starts (about
  250 extra lines for Jazz). The 16 promoted gameplay calibrations were
  rebound on beta-img16 without these lines. Their rebind on the img17 image
  confirms that step timing and the captured regions are unaffected.
- `IF ERRORLEVEL n` tests the exit code of the last *program* run
  ([Microsoft `if` command](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/if)).
  `ECHO` is internal, so the checks after each `ECHO ...>>record.TMP` do not
  detect a failed write. At the prompt after an installer that exited with a
  non-zero code, they report a false `registration failed`. That failure is
  safe: no record is published and the fallback applies. Behaviour is
  unchanged here; the point is left to the `fx-beta-uninstall` owner.
