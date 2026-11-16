# fx-accdos53L: DOS acceptance navigation and checkpoint audit

Host investigation of the five failures from image
`d23a3dd39d0b22a77aaee7ae2cee367d2422a0a0bccddbf9bff1e80c45491358`.
The supplied evidence is read-only under the lead's
`build/lead-scratch/prerun-fail/<title>/`. No guest execution is evidence
from this worktree. Full commands, limitations and lead work are recorded in
`build/codex/fx-accdos53L-report.md`.

## Primary contracts and implementation decisions

The directive names the repository's acceptance/calibration tooling and game
validation records, but no external specification or Resource Kit chapter.
This change concerns navigation in original DOS games, not NTVDM or Windows
resource management.

- [QEMU QMP `screendump`](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-screendump)
  captures a display into a file. Existing `acceptance.Session` barriers
  compare RGB row bytes with SHA-256 and require a second of matching pixels
  before releasing the next key. Use those barriers for known static screens;
  retain timeouts and the final natural-return/cleanup checks.
- [W3C PNG](https://www.w3.org/TR/png-3/#11IHDR) defines RGB8 scanlines,
  chunk checksums and lossless compression. Generate the gameplay review PNG
  from the measured PPM's pixels with Python's standard library. Previously
  the PNG was a second QMP snapshot, so even the lead's review image could
  differ from the measured checkpoint. Both formats must show one capture.
- [BStone's upstream menu implementation](https://raw.githubusercontent.com/bibendovsky/bstone/master/src/bstone/src/3d_menu.cpp),
  `CP_CheckQuick`, dispatches F10 to `Confirm(QuitToDosStr)` and `ExitGame`.
  The ESC path can return to gameplay. This maintained port is supporting
  evidence, not a new qualification of the pinned AOG DOS binary. Replace the
  ESC/ESC candidate with the explicit Quit command; the lead must review
  confirmation and outro pacing before promotion.
- [Raptor's released game source](https://raw.githubusercontent.com/skynettx/dosraptor/master/SOURCE/RAP.C),
  `RAP_DisplayStats` and its gameplay loop, updates shield levels and screen
  contents while the game runs. The current `[608,0,32,400]` checkpoint is
  time-sensitive; its final enter barrier and reviewed checkpoint even name
  different hashes of that same rectangle. A one-shot screenshot ten seconds
  after a barrier does not capture the barrier's state. Do not substitute the
  failure hash or relax the pixel comparison.
- Terminal Velocity's pinned `STARTUP.POD` is original title data. Its POD
  directory has `ART\REG1.RAW` / `REG1.ACT` (Episode Two) and `REG2.RAW` /
  `REG2.ACT` (Episode Three): 320×200 palette-index images and their palettes.
  Deterministic palette/scanout conversion reproduces all 640×400 pixels of
  the supplied Episode Three failure. The source assets remain private build
  inputs; no image or game bytes are added to tracked files. Add exact static
  page barriers and one Return per page, with no repeated speculative keys.
- [QEMU 11.1.2 VGA `c6_to_8`](https://raw.githubusercontent.com/qemu/qemu/v11.1.2/hw/display/vga_int.h)
  expands the low component bit into both low output bits. Use that actual
  capture conversion, not a different RGB scaling, when deriving the two
  Terminal Velocity anchors: `v = ACT_component >> 2`, then
  `(v << 2) | ((v & 1) * 3)`, with nearest-neighbor 2× scanout expansion.
  This reproduces the supplied REG2 capture byte-for-byte; it is not a
  proposed change to CiukiOS' palette conversion.

## Evidence and qualification boundary

An opt-in `wait_screen.checkpoint: true` retains the exact matching PPM for
the later gameplay check, avoiding a second asynchronous capture. The marker
must be the last input in `enter` (or `begin` when present), use the complete
checkpoint rectangle and, after promotion, the exact reviewed checkpoint hash.
The default one-second stability requirement remains; optional `stable: 0`
allows an animated checkpoint to be captured on the matching frame. This
retains the existing one-frame exact-hash predicate, with a bounded wait for
its observable state. Unknown frames, missing captures and timeout cannot
release subsequent keys or pass a checkpoint. No game is restarted or retried.

Raptor's candidate retains its full rectangle and existing entry anchor, but
captures it atomically; its earlier, different reviewed checkpoint remains
untouched until the lead reviews and promotes the changed capture state.
Hocus' candidate retains both its full rectangle and its exact reviewed hash;
it waits for that animated state and keeps the matching pixels. Neither
candidate replaces the expected hash with the supplied failure hash.

The three exit-timeout logs contain no `program returned` or lifecycle cleanup
record. Their final frames show Wacky Wheels' race menu, Blake Stone gameplay,
and Terminal Velocity's Episode Three promo respectively. They did not reach
the DOS return path in these runs; this evidence does not justify changing VM
teardown, filesystem layout, keyboard delivery or PIT behavior.

Wacky Wheels' mapped `fx-swcal` candidate was already unverified in this
checkout. The failed acceptance used the older promoted inputs: Up/Ctrl,
blind timed navigation and eight Down keys. Retain the mapped draft's visual
barriers and correct Alt throttle; promotion is still required to make that
route the acceptance recipe.

Raptor's failure frame is recognizable live flight. Hocus' is the first-level
tutorial panel, whose checkpoint rectangle includes the crystal illustration.
No renderer change is justified solely by these hashes or visually coherent
frames. Comparing the reviewed source captures and choosing a deterministic
capture state remains required before claiming either failure fixed.

Revised drafts remain `verified: false`. Existing catalog calibrations, exact
checkpoint predicates, acceptance cases, audio requirements and VM lifecycle
checks are not silently rewritten or promoted by this host investigation.
