# fx-triui host fixture reconciliation

The directive assigns the UI/desktop failures from triage17 to this lane.
Host evidence, reviewed frame inventories and exact verification commands
are recorded in `build/codex/triui-report.md`. These checks are host evidence.

Research and implementation decisions:

- The owner's Windows unit convention requires `32 MB` in the upload error
  and its Italian catalog. The upload byte limit remains unchanged.
- Microsoft's [SetCapture reference](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcapture)
  describes routing mouse events to the capturing foreground window. The
  keyboard-error replay must retain capture, clipping, focus and mouse-edge
  delivery. Captured routing and uncovered full-screen COVER routing have
  distinct flags; the fixture must check the route its geometry establishes.
- The [Wayland surface specification](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_surface)
  distinguishes pending damage/state from committed surface state and frame
  callbacks. CiukiOS uses its own protocol; its production `desk_frame_due`
  and redraw loop determine when the host oracle may compare a settled
  scene. A fixture must drive pending frame/completion work before asserting
  equality, preserving the exact pixel oracle and existing work bounds.
- Windows 98 Resource Kit chapter 2, `wrkc02_3.htm` (owner-provided,
  read-only `/home/peronslayer/Desktop/CiukiOS/build/rskt`), identifies
  WordPad among the Windows accessories. CiukiOS's explicitly removed
  developer demos remain absent from its Start inventory; no historical
  Windows inventory is used to restore CiukiOS development payloads.
- Frozen-parent controls keep the historical production tree unchanged and
  use fixtures from the matching regression era, avoiding references to
  later desktop state. Current code retains current regression fixtures.
- WordPad's two changed linked-object frames follow `6a8a098d0`, which
  corrected the metafile player's stock SYSTEM_FONT to bold. The pinned
  source at `91111af2f` reproduces the old hashes; the only changed pixels
  lie in the embedded letter A, inside `(25,102)..(32,112)`. Microsoft's
  [GetStockObject reference](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getstockobject)
  establishes the stock font identities; the historical Windows 98 font
  metrics are recorded in `docs/design/native-metafile.md` and the existing
  GDI32 `stock_specs` table, rather than inferred from modern Tahoma defaults.
- The graphics benchmark's original mismatch had pending damage and one
  completion debt rectangle (`repair=1`, no active animation/hold). It now
  finishes initial creation/repair through frame turns before measuring the
  steady scene. Both RAM composition and published scanout retain exact
  equality checks against the full reconstruction.
- The interaction fixture stopped its warm-up as soon as damage existed.
  It now advances animation/frame turns and only runs cache maintenance
  while no damage is pending, following the production loop. Cache validity,
  protected idle surfaces and all existing work/request bounds remain gates.
- The watchdog fixture also began new-work scenarios with unpaid initial
  repair debt. It now drains that setup and preserves the 500 ms detection
  boundary. Its render-record assertion includes a nonzero `painter_slots`
  sample as well as the existing frame, pixel, byte and timing totals.
- The seeded-wallpaper fixture now examines the first published wallpaper
  rows, rather than expecting the first bounded top-bar repair to contain
  the whole photograph. The 95% sample threshold, full settled pixel oracle,
  cache/permission combinations and publication deadlines remain checks.
- The theme/wallpaper performance wait includes damage and pending presents,
  so a worker's completion cannot be mistaken for completed scanout. Decode,
  scale and full-frame-count assertions are unchanged.

After the historical-fixture compatibility fix, the frozen-parent numerical
gate remains a failure: 4/156 modeled parent motions match all three numeric,
image and classification checks; `cd.filedlg` has no replay. All 78 modeled
current checks pass the area threshold, but only 75 pass refresh. These are
synthetic runs with no workload-equivalent trace; the gate is retained and
the lane does not claim hardware acceptance. This limitation was already
documented in `docs/validation/fx-animhw2.md`.

No public ABI change, new dependency or panic path was introduced.
