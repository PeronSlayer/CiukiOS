# fx-inst-acceptance — one automated case per installer family (host census + QEMU installers tier)

- **Origin:** fx-instcensus lane 8. **Implementer:** Codex `gpt-6.1-sol`, effort `high` (host part); the lead runs QEMU.
- **Required:** turn `tests/host/win32/installers/census.py` into a local-only test (`test_census_media.py`, skipped when
  `legacy/local/installers/<id>` is absent) with an expected stage per family that only moves forward; publish the per-family
  table into `docs/validation/fx-instcensus.md` from its JSON output; add `acc-installer-<family>` cases to
  `tests/suites/f5-installers.json` with authored fixtures (Inno, NSIS 2/3, IExpress, CAB SFX, MSI built by the test) and
  local-only cases for lawful downloads and the owner's media (never copied into tracked files or images).
- **Acceptance:** the lead's `acc-installers` run on `qemu-t23` lists every family with its stage; upd12 ships only with all
  families `completed`.

Estimate: 1 day after the other lanes.
