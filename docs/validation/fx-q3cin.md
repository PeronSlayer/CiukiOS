# fx-q3cin: Quake III cinematics played their sound without a picture

Date: 2026-12-04. Package on the trial machine: upd13f (Savage/IX-MV, Mesa savage path, 800x600x16).

## Symptom

Quake III Arena 1.32: a cinematic chosen in the Cinematics menu plays its sound while the screen keeps showing the menu.
The id logo at start-up is not affected.

## Cause

Every mouse click reached Quake III twice, because USER kept queuing mouse messages while the DirectInput mouse was
acquired in exclusive mode (`sdk/win32/user32/input.c`, `input_event`, pointer branch: `u32_input_notify` to DirectInput
and `u32_queue` of the `WM_*` message for the same event). `docs/validation/fx-dinputdirect.md` recorded this as a known
difference from Windows ("Windows stops generating mouse messages in that mode. Removing them would be a separate
change"). This is that change.

Quake III reads both paths (GPL source, https://github.com/id-Software/Quake-III-Arena):

| File | What it does |
| --- | --- |
| `code/win32/win_input.c` `IN_InitDIMouse` (line 317) | `SetCooperativeLevel(DISCL_EXCLUSIVE \| DISCL_FOREGROUND)` |
| `code/win32/win_input.c` `IN_DIMouse` (lines 434-438) | `DIMOFS_BUTTON0` -> `Sys_QueEvent(SE_KEY, K_MOUSE1)` |
| `code/win32/win_wndproc.c` `MainWndProc` (lines 399-420) | `WM_LBUTTONDOWN` .. `WM_MOUSEMOVE` -> `IN_MouseEvent(MK_* flags)` |
| `code/win32/win_input.c` `IN_MouseEvent` (lines 597-620) | a changed button flag -> `Sys_QueEvent(SE_KEY, K_MOUSE1 + i)` |

On Windows the second path is silent while the device is acquired, so one click is one `K_MOUSE1`. With both paths live
the Cinematics menu ran its item twice in one frame, and the sequence below follows from the source:

1. `code/q3_ui/ui_cinematics.c` `UI_CinematicsMenu_Event` (lines 104-109): sets `nextmap` to `ui_cinematics <n>` and
   appends `disconnect; cinematic <name>.RoQ`. Two activations append it twice.
2. First `cinematic`: `code/client/cl_cin.c` `CIN_PlayCinematic` opens the RoQ, closes the menu
   (`UI_SET_ACTIVE_MENU, UIMENU_NONE`, line 1532) and sets `CA_CINEMATIC`.
3. Second `disconnect`: `code/client/cl_main.c` `CL_Disconnect_f` (line 999) -> `SCR_StopCinematic` -> `RoQShutdown`
   (`cl_cin.c` lines 1333-1361) closes the file, sets `CA_DISCONNECTED` and appends the `nextmap` command.
4. Second `cinematic`: the RoQ is opened again and plays (`CA_CINEMATIC`, sound through `S_RawSamples`).
5. The appended `ui_cinematics <n>` then pushes the full-screen Cinematics menu back. `code/client/cl_scrn.c`
   `SCR_DrawScreenField` (lines 458-464, 498) skips `SCR_DrawCinematic` while `UI_IS_FULLSCREEN` is true and draws the
   menu: `RE_StretchRaw` is never called, so no texture is uploaded and no cinematic quad is drawn.

## Evidence in the trial log (private, summarised)

- Start-up id logo (no click involved): one RoQ handle for 2.2 s, 524288 bytes uploaded on every frame, one draw of
  112 vertex bytes per frame. The rendering path works.
- Three cinematics chosen in the menu (id logo, intro, tier 1, identified by their offsets in `pak0.pk3`): each time the
  RoQ is opened, closed after 9-13 ms, opened again 17-33 ms later, and read at the normal rate for about one second.
  This is steps 2-4.
- During those seconds the frames keep the menu's geometry (about 72 KB of vertices per frame at 55-64 frames a second)
  and the per-second upload count is 0. This is step 5.
- `[user32] click-delay ... msg=201` records for the game's window while its DirectInput mouse is acquired: USER
  delivered `WM_LBUTTONDOWN` to it.

## Sources for the Windows behaviour

- Microsoft, DirectInput, "Cooperative Levels": "when an application has exclusive access to the system mouse [...]
  Windows is not allowed any access and no mouse messages are generated."
  (https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416848(v=vs.85))
- Microsoft, "Understanding DirectInput": "When using the system mouse in exclusive mode, DirectInput suppresses mouse
  messages". (https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418998(v=vs.85))
- Wine 10.0 `dlls/dinput/dinput_main.c` line 248: an exclusive device is registered with `RIDEV_NOLEGACY`;
  `server/queue.c` `queue_hardware_message` (line 1939) frees the hardware message for such a process instead of
  queuing it. (https://github.com/wine-mirror/wine/tree/wine-10.0)
- The Microsoft pages state this for DirectInput as a whole, without a Windows 9x or NT exception. No DOS session
  (V86 or NTVDM) is involved.

## Decision

While `u32_input_exclusive` is set (DirectInput mouse acquired, exclusive, foreground), a pointer event (motion, button,
wheel) goes to the DirectInput sink only. USER does no hit test (`WM_NCHITTEST`), runs no `WH_MOUSE` hook and queues no
`WM_MOUSEMOVE`, button, double-click or wheel message.

Two things stay current, so that messages after the acquisition ends are correct:
- the cursor position (`GetCursorPos`, as before);
- the buttons' key state (`GetAsyncKeyState(VK_LBUTTON)` and the `MK_*` flags). Wine drops this too; we keep it because
  a button released during the acquisition would otherwise stay "down" in every later mouse message.

Nothing else changes: keyboard messages, a non-exclusive DirectInput mouse, `SetCapture` without DirectInput, and the
kernel's routed lease records (`desktop.c` `lease_input_drain`) behave as before. The fix is in USER, so it holds for
every display family and for windowed and full-screen programs.

No change to Mesa savage or any upstream code.

## Tests (host)

| Test | What it shows |
| --- | --- |
| `tests/host/win32/input/session_test.c` `q3keys_session` (`test_input.py`) | Quake III's two paths modelled from its source. One click under exclusive DirectInput is one `K_MOUSE1` and zero mouse messages (old code: 2 and 4). 7485 routed events give no mouse message. After `Unacquire` the messages return with the true button flags. |
| `tests/host/win32/user32/user32_test.c` (`test_user32.py`) | Routed lease records under exclusive DirectInput: raw delta and both button transitions at the sink, no mouse message, cursor position and key state current. The `SetCapture` case still gets `WM_MOUSEMOVE` and the buttons. |
| `tests/host/mesa_q3cin.inc` in `mesa_savage_test.c` (`test_mesa_savage.py`) | `RE_StretchRaw`'s call sequence on the complete Mesa savage driver at 16 bpp: `glTexImage2D(GL_RGB8, 512x256)` once, `glTexSubImage2D` on seven more frames, one `GL_QUADS` and a swap per frame. Each frame's texels are in card texture memory and each quad is in the command stream. Guards the rendering half, which the log shows working. |

## Records to check on the trial machine

Choose a cinematic in Quake III's Cinematics menu with the mouse:
- `[win32] file-load pid=<q3> ... name=pak0.pk3` shows one handle per cinematic that stays open for the cinematic's
  length, not a 10 ms handle followed by a second one;
- `[user <task>] [gl] second` shows `upload_bytes` of about 524288 x frames and `vertex_bytes` of about 112 x frames
  while it plays;
- no `[user32] click-delay` record for the game's window while it is in the menus or in play.
