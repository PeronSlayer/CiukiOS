# fx-playwl: private sustained-play plan recreated; staged help/graphics lanes in the play-gate resolver

Directive: `docs/directives/fx-playwl.md` (2026-11-24). Contract:
`docs/design/win32-play-gate.md`. Generic identifiers only: the private plan,
its titles, media, hashes and observer values stay in the ignored
`legacy/local/win32-play/` of the main tree.

## Findings

1. The private plan `legacy/local/win32-play/workloads.json` of the main tree,
   and the PE inputs beside it, were links into a worktree removed by the
   2026-11-15 prune. Every `play_gate` consumer reported
   `private sustained-play workload missing in this checkout`.
2. With the plan restored, every play-gate evaluation of the current
   integration build still failed before any census:
   `ValueError: builtin hash mismatch: hhctrl.ocx`. The image builder
   (`scripts/build_image.py` `win32_payloads`) installs from `staged/` every
   builtin-store entry flagged `wine_reused`, `wine_wsh`, `wine_help`
   (fx-winhelp) or `wine_d3d` (fx-d3dinteg), but
   `acceptance_census.provider_layout`/`provider_kind` knew only the first two
   and read the base folder's copy of the help and Wine 9 graphics PEs against
   the staged record's hash. The acceptance replay (`verify_capture`), the
   runner precheck (`static_demand`) and `evaluate` all call that resolver.

## Decisions

1. **One staged-lane definition.** `scripts/win32/upper_dlls.py` defines
   `STAGED_FLAGS = ('wine_reused', 'wine_wsh', 'wine_help', 'wine_d3d')` and
   `staged_entry(record)`; the image builder and the resolver both use it. A
   staged help or graphics PE is a Wine-built provider (`wine-reused` kind);
   reviewed classifications of that kind still require a qualified
   `config/wine-upper.json` row, so no export is promoted by this change.
2. **The plan stays checkout-local.** fx-acc26 (`docs/validation/fx-acc26.md`,
   "Private sustained-play workload format") requires the plan in the checkout
   and rejects symlinks and other checkouts; the fixture scan refuses links and
   sources that resolve outside the worktree. The integration worktree therefore
   sees the main tree's private folder through hard links (same inodes, no data
   copy, no symlink), not through a directory symlink, and the gate code keeps
   refusing symlinks. A file replaced by rename in one tree is no longer shared;
   in-place writes are.
3. **Records.** The recreated plan restores the two records of 2026-11-11 (the
   acceptance item-2 record and one F5 title record) with their original hashes,
   paths, dispositions and the fx-bc-q3gate amendment, and adds one further F5
   title record whose game PE exists in the local media. Records whose payload
   identity needs a reference install keep the schema's zero placeholder, so
   identity can never match and evaluation stays `not_run`. The remaining F5
   title records need either a reference-installed tree or (for multi-module
   titles) a gate rule for application-local DLL providers: static imports of a
   title's own DLLs resolve as `unresolved` today and would hold such a record
   `not_run` permanently.
4. **Observer and capture are not invented.** The item-2 record still has no
   `observer` or `capture` block; the generic `f5-play` case stays
   `play_gate_pending` until the lead's QEMU reference run confirms a progress
   address, the launch path, screen pins and a reference-qualified script. A
   statically derived candidate address and a draft script are kept privately,
   outside the record, for that run.

## Sources

- Image builder `win32_payloads` (`scripts/build_image.py`), `wine_help.stage`,
  `wine9_d3d.stage`, `wsh.stage`, `upper_dlls.stage_reused`.
- Microsoft [GetProcAddress](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getprocaddress)
  (optional runtime lookups need a reasoned disposition, as before).
- The private record's dispositions cite the reference workload's published
  engine source; the citations were re-verified against that source and the
  workload binary's strings and are kept in the private folder.

## Tests

`tests/host/test_win32_acceptance_census.py`
`StagedStoreAndClassificationTests.test_every_staged_lane_the_image_installs_resolves_from_the_stage`
fails on the previous resolver (`builtin hash mismatch: wine_help.dll`) and
passes now; it also checks that every staging flag written under
`scripts/win32/` is in `STAGED_FLAGS` and that the image builder uses
`staged_entry`. QEMU evidence (reference run, capture, acceptance replay) is
the lead's.
