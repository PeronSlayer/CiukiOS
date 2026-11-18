# fx-q3lease3: 3D owner markers vetoed 2D activation; revoke loop under the secure desktop

Date: 2026-11-18. Worktree `wt/q3lease3`. Host tests only; QEMU and hardware
evidence belong to the lead.

## Evidence (trial logs, upd9, records only)

Quake III (`build/codex/t23-q3-1013.log`, private):

- Boot: the 2D activation at mode 280 wrote and cleared its keyed marker
  (`[accel] savage phase=marker_write ... error=0`, `marker_clear ... error=0`).
- The background 3D probe then ran `marker_begin`, which ended after
  5,167,976 us with `error=-205` (`VFS_ETIMEOUT`, `src/kernel/fs/fs_port.h:23`):
  `[3d] diagnostic reason=marker_begin error=-205 marker=unknown
  admission=unchanged`, then `result=qualified ... marker=unknown`. The BEGIN
  had been committed: the file stayed non-empty. `marker_unknown` never
  authorises a CLEAR (DM8 contract, `display_driver.h`: "clear requires a
  successful fresh BEGIN"), so it stayed on disk.
- Quake III's lease: `mode=277 800x600x32`, `present_lease=grant ...
  generation=5691`, then at once
  `[accel] attempt retained driver=s3savage pci=5333:8c2e
  file=C:/system/settings/accel-3d-s3savage-5333-8c2e.cfg`.
- From then on `[3d] probe phase=mode_ready generation=5691 waited_us=2000xxx
  result=-110` on every QUERY and OPEN, `[gl] mesa phase=open result=refused
  error=-110 attempts=3 waited_ms=6021`, and presentation by CPU copy
  (`present at=periodic path=copy us=25000`).

Half-Life (`build/codex/t23-hl-1020.log`, private; the same boot):

- Lease `mode=273 640x480x16`, `path=copy`: no 2D either, same cause (the
  lag).
- `[display] present_lease=attention holder=22`, then `present_lease=revoke
  result=0` and `[security] secure attention source=keyboard`: this was
  Ctrl+Alt+Del, not the game's dialog. The kernel had already restored mode
  280.
- The desktop's own revoke then got `result=-1` (EPERM) 44 times, from the
  attention until `[security] console leave session=1`, after which the next
  attempt returned `result=0`. Three refusals made the terminal state
  (`restore=failed`), then one failing retry per second.
- `[cpu] top=desktop#47:779k...` is recorded after `console enter session=1`,
  while the desktop's console was hidden: the spin that fx-lockspin
  (0309e1fab, 64e7b9295, both in this base) removes.

## Root causes

1. **3D owner markers vetoed 2D (whole class).** `display_attempt_prepare`
   (`src/kernel/drivers/video/attempt.c:205-219`) reports any non-empty
   declared attempt file as retained unless its bit is in
   `attempt_3d_mask`. fx-3dgate decided that "declared 3D attempt history does
   not veto 2D activation, including at cold boot"
   (`docs/validation/fx-3dgate.md`), but three production descriptors
   declared their 3D owner's marker without the bit:
   - `s3savage` (`s3savage/register.c:59-60`, `accel-3d-s3savage-5333-%04x`);
   - `mach64` (`mach64/driver.c:296`, `accel-3d-mach64-1002-%04x`);
   - `intel2d` gen2 and gen3 (`intel2d/driver.c:524`,
     `accel-intel3d-8086-%04x`).

   A 3D marker left on disk (storage timeout, retained attempt) therefore
   switched off 2D on the next mode set, and with it every 3D path:
   `fbdev_render3d_prepare` answers `-EBUSY` while `acceleration` is NULL
   (`src/kernel/drivers/fbdev.c:1650-1660`), so the owner's `mode_ready` wait
   (`savage3d_owner.c:856-880`) ran out its 2 s bound on every call. On the
   next boot the same marker would have blocked 2D at the boot activation
   too.
2. **The 2 s wait on a mode that can never become ready.** Nothing told the
   3D owners that 2D had been refused for the generation; every GL QUERY
   (several per `ChoosePixelFormat`/`DescribePixelFormat`) and OPEN spent the
   whole bound. That is the grey screen of several seconds before software.
3. **Revoke loop.** The desktop counted EPERM (the kernel's "this process is
   not the display owner": `grants_display_owner` requires `user_active()`,
   `src/kernel/proc/grants.c:73,295`) as a restore failure
   (`apps/desktop/client.c` `desk_v3_revoke`). While the secure desktop owns
   the console that answer is expected and says nothing about the driver.

The fx-hlvideo present lease is not involved: Mesa opens with the lease's
own generation (`sdk/win32/opengl32/present.c:142-151`), which is the
generation `mode_ready` waited for (5691 in both records).

## Pixel format (task 2)

`[gl] path=mmx-sse1 phase=select ... c=16 ... depth=24` does not record a
16-bit colour request: `c=` is the context handle
(`sdk/win32/opengl32/census.c:312`, `field(&l," c=",c->handle)`), and
`[gl] wgl phase=create ... c=16` is the HGLRC (`gl_wgl_record`). The display
was 800x600x32. `target_unqualified` came from the failed QUERY (root
cause 1), not from the format.

The closest-match rule already holds. `ChoosePixelFormat`
(`sdk/win32/gdi32/pixelformat.c:79-115`) ranks accelerated formats first and
then by smallest precision shortfall. The kernel QUERY refuses RGB565 with
D24S8 (`src/kernel/drivers/video/render3d_transport.c:23`), as Mesa 7.11.2
offers depth 16 at cpp=2 and depth 24 with stencil 8 only at cpp=4
(`third_party/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c:993-996`,
`savageInitScreen` → `savageFillInModes`). So a 16/24 request gets the
accelerated RGB565/D16 format. No code change; a regression case pins it
(`tests/host/win32/gl/kernel_replay.c` `default_formats`). Quake III enumerates
with `DescribePixelFormat` itself and skips `PFD_GENERIC_FORMAT`, which the
same QUERY sets.

Sources:

- Microsoft, ChoosePixelFormat: the function "attempts to match an
  appropriate pixel format supported by a device context to a given pixel
  format specification" and returns the closest one:
  <https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-choosepixelformat>
- Wine, `dlls/opengl32/wgl.c` `wglChoosePixelFormat` (best-match scoring on
  colour, depth and stencil, never an exact-match failure):
  <https://gitlab.winehq.org/wine/wine/-/blob/master/dlls/opengl32/wgl.c>
- Mesa 7.11.2 Savage visuals, `savage_xmesa.c` (also in `third_party/`):
  <https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-7.11.2/src/mesa/drivers/dri/savage/savage_xmesa.c>

## Decisions

- **Masks** for the three descriptors (`1u<<1`). The keyed 2D marker can still
  never be exempted (attempt.c rule). The 3D owner keeps its marker history
  (retained/unknown stays a diagnostic, as fx-3dgate and DM8 require); no
  CLEAR of an unknown BEGIN was added, because the contract allows CLEAR only
  after a successful fresh BEGIN.
- **Class check.** The production-descriptor test preprocesses every display
  driver descriptor (macros expanded, as `test_accellost.py` does), collects the
  3D owner keys from the `display_attempt_marker`/`bg_marker` call sites and
  `MARKER_KEY`, and requires each declared 3D owner marker to be masked. It
  then runs production `attempt.c`: the owner's own BEGIN left on disk must
  not retain 2D, while the keyed 2D marker must. The i810 3D marker
  (`3d-i810`) is not declared at all, so it cannot veto 2D; a user retry
  (Control Panel) does not clear it either. That is outside this directive and
  is recorded for the lead.
- **`fbdev_render3d_mode_refused(generation)`** (new, `fbdev.c`): true when
  this generation's 2D activation ended without an accelerator
  (`accel_blocked`, no accelerator, nothing queued or initializing). The
  Savage `mode_ready` and `revalidation_pin` waits and the UniChrome
  `mode_ready` wait stop at once with `-ENODEV` (software, as Windows 98 does
  when the display driver has no acceleration). It is weak in the owners, so
  fixtures without fbdev are unchanged. `fbdev_render3d_prepare` keeps its
  `-EBUSY` (`ge_cleanup` would treat another code as a loss).
- **Revoke under the secure desktop.** EPERM from REVOKE keeps the tuple and
  composition fenced, spends no failure, and retries once per second; the
  first retry after the console returns completes the restore (shown by the
  trial log), and the program can request its mode again. The first EPERM of
  a tuple is recorded and repeats are not. Windows 98 behaves the same way:
  the program receives WM_ACTIVATEAPP(FALSE) and loses exclusive mode, and the
  desktop repaints on return
  (<https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp>).
  No kernel security rule changed (`grants_display_owner` still requires the
  active user session).
- **Dialogs.** In the trial, the game's first dialog was answered
  (`CreateDialog ... result=2`), and the revoke came from the keyboard
  attention, not the second dialog. Under fx-hlvideo the program's dialogs
  keep the mode, and Alt+Tab, Alt+F4 and Ctrl+Alt+Del revoke it
  (`tests/host/desktop/v3_test.c` `input_and_lease`, `hl_application_lease`).
  With 2D back, the GDI presenter's partial frames are accelerated again.
