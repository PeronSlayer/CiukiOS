# Windows 98 review fixes

The eight findings in `build/codex/review.md` are accepted. Host regressions
exercise production shell input, clipboard transport, and USER move/size tracking.

Research and implementation decisions:

- [Microsoft WM_RENDERFORMAT](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-renderformat):
  a delayed read requests its source from the owner. The shell must return to
  its event loop while rendering completes, preserve the edit selection on
  failure, and bound the pending request by the existing clipboard deadline.
- [Wine 10.0 defwnd.c](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/win32u/defwnd.c),
  `start_size_move`: the first arrow chooses an edge; pointer hit testing can
  choose any sizing border. Neither selection itself changes geometry.
- [Microsoft SystemParametersInfoA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa),
  `SPI_GETDRAGFULLWINDOWS`: honor the preference for top-level tracking too.
  A desktop-composited outline previews the proposal; acceptance applies it.
  Cancellation and window teardown erase the outline. This follows CiukiOS's
  Effects contract, including where Wine's top-level implementation differs.
- [Microsoft standard shortcuts](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/bb246447(v=vs.85)):
  the shell processes system accelerators before an edit popup and dismisses
  that popup when the accelerator changes focus or opens another shell menu.
- [Microsoft Button Messages](https://learn.microsoft.com/en-us/windows/win32/controls/button-messages):
  activating presses use the same capture and release processing as active
  controls; releasing outside cancels the click. Shutdown uses its real outer
  frame as dialog geometry, leaving caption input to the desktop frame.
- Independent edit selection, caret and Undo state belong to each control;
  painting another field must not replace them. Shell menus take pointer
  priority over controls beneath them.

No image or guest validation is claimed. See the implementer report for exact
commands, results, and finding-to-regression mappings.

The read-only Windows 98 Resource Kit `wrkappg_1.htm` shortcut table was
also checked for the window-switching and system-menu chords.

The SDK desktop protocol appends `DESK_V3_TRACK_OUTLINE` (117), a
client-to-desktop request carrying five little-endian words: visible (0/1),
signed screen x/y, and positive outer width/height. Coordinates are bounded
by +/-8192 and dimensions by 8192. It uses the existing authenticated
window/generation and RESULT handling. Only the window owning the active
outline can update or hide it; another tracker receives EBUSY. Window
teardown removes it. It changes neither placement nor the backing surface.
The compositor damages both old and new bounds and excludes the outline
from client-only painting and window-copy regions.

Each Run, system-icon rename and filesystem rename editor retains its own
UI instance and edit history. The active input pointer is independent of
painting; resetting one control does not reset another. Focus changes
release input capture and popups while preserving edit history.

[Wine's EDIT_WM_Paste](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/comctl32/edit.c)
replaces the selection after a successful data retrieval, even for a valid
zero-length string. Therefore the toolkit distinguishes retrieval errors
from a successfully retrieved empty string; only errors preserve the selection.
Both single-line edits and text areas use that status. No upstream code is copied.

All eight regression assertions fail against the corresponding original
implementations at `78e13b26b8026cc9293fceca10d31750bb548ebb`. The current
shell/USER regressions pass. V3 protocol/presenter fixtures pass, including
all 42 existing screenshot hashes, without changing any golden.

The broader window-model suite passes every deterministic row in software,
engine and engine+cache, plus all six randomized sequences in software and
engine. Its engine+cache sequence 4 fails at step 144, operation 43 (the
Show Desktop/Minimize shortcuts): window 7's screen pixel (467,135) is
`2b4a63`, while its surface is `070708`. Original HEAD production code,
using the same fixture and only that exact seed, reproduces the identical
failure. This pre-existing renderer defect needs a separate lead directive;
it is not counted as a passing broad-suite result.

The clipboard suite and ABI fallback runtime reach their assertions but
LeakSanitizer cannot inspect processes in this sandbox. Leak detection has
not been disabled. The ABI oracle includes opcode 117, its i686 compilation
succeeds, and the fallback reports 4325 target/native checks before the
scanner fails. The generated API reference is updated. Leak-enabled runtime
qualification remains for the lead outside this sandbox.
