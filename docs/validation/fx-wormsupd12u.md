# fx-wormsupd12u: Worms Armageddon on upd12u, no sound; crash in the 1024x768 match

Directive: `docs/directives/fx-wormsupd12u.md` (owner report 2026-11-27 12:42, trial machine on
upd12u, build 649229d24). Host evidence only (2026-11-27, worktree `wt/wormsupd12u`); no image
has been built from this state.

Evidence read in place, never copied: `build/codex/evidence/boot-084-upd12u.log` (boot 84,
wa.exe pid 52 from line 13835) and the owner's Worms Armageddon 3.0 files in
`legacy/local/backup-t23-20261121/C/T23Backup/Team17/Worms Armageddon/` (wa.exe link 372468D1h,
the log's `pe=372468d1:006ef000`; DirectSound.dll and DXMfc.dll of 26 April 1999), read with
`objdump` only.

## 1. No sound

### What Worms does

- Front end: wa.exe 0x481E28 calls DirectSound.dll `@_aeAudioQueryAudioMode@12` and
  `@_aeAudioOpenAudio@12` (2 channels, 22050 Hz, 16 bits) and ignores the result. DirectSound.dll
  (Team17's wrapper, imports `DSOUND.dll` ordinal 1) at 0x100010A0: `DirectSoundCreate(NULL)`,
  `SetCooperativeLevel(ghOwnerWindow, DSSCL_PRIORITY)`, `CreateSoundBuffer` of the primary buffer
  (20-byte DSBUFFERDESC, flags 1), `SetFormat`, `Play(0, 0, DSBPLAY_LOOPING)` on the primary
  (0x10001216); on a failure it releases both objects and returns 0x84000008, and every later
  `aeSample*`/`aeStream*` call returns 0 without doing anything. wa.exe 0x4898A0 then loads the
  28 `fesfx\*.wav` samples of the table at 0x543C68 (`aeSampleLoad`: mmio, `CreateSoundBuffer`
  flags 0xE2, `Lock`, `mmioRead`, `Unlock`).
- Match: wa.exe 0x4960C0 calls `DSOUND!DirectSoundCreate` itself; 0x4961D0 sets DSSCL_PRIORITY,
  creates the primary, `SetFormat` 22050 Hz 16-bit stereo; 0x49610B plays the primary looping and
  returns 0 (no sound for the match) when that fails. 0x496340 loads every effect and speech
  sample into its own secondary buffer (flags 0xE8, up to 499 slots at +0xD4, `Lock`/`fread`/
  `Unlock`); 0x496AC1-0x496B24 plays one with `SetCurrentPosition(0)`, `SetFrequency`,
  `SetVolume`, `SetPan`, `Play`.

### What CiukiOS answered

- `sdk/win32/audio/dsound.c play` refused `Play` on the primary buffer unless the cooperative
  level was DSSCL_WRITEPRIMARY (`DSERR_INVALIDCALL`, 0x88780032). Both engines play the primary
  at DSSCL_PRIORITY, so both gave up their sound: the trial's silence.
- The log agrees: `WINMM.dll` is loaded right after DirectSound.dll's lookups (line 14267: our
  DirectSoundCreate acquires the WinMM engine) and `[audio] transport start ... sources=1`
  follows (14268); the transport then runs until wa.exe exits (`idle-stop ... sources=0`, 17450).
  `transport running` says only that the process's `/dev/audio` stream is open
  (`src/kernel/audio/audio_dev.c`: `active = native_source_count() != 0`), not that anything
  audible was written. No `dsound.dll` library record exists because both modules import
  DSOUND statically (no LoadLibrary, no `demand` record).
- With the primary fixed, two further CiukiOS limits would have cut the match's sound: 64
  DirectSound buffers per process (the `buffers[WA_SOURCES]` table) and the 4 MiB private
  budget of `wa_alloc`, which held every buffer's samples. The match loads about 250 samples
  (123 effects of 3.0 MB in `DATA\Wav\Effects`, about 55 speech files of 1.6 MB per team bank).
  A host replay of the old code refuses the 64th buffer of the match (`CreateSoundBuffer #91
  -> 8878000a`, 28 front-end buffers before it).

### Windows 98 behaviour (sources)

- Microsoft, IDirectSoundBuffer8::Play
  (https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418074(v=vs.85)):
  DSBPLAY_LOOPING "must be set when playing a primary buffer"; DirectX SDK "Playing the Primary
  Buffer Continuously" (mirror https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/dsound_5l5w.htm):
  Play on the primary keeps the mixer running; only writing the primary needs DSSCL_WRITEPRIMARY
  ("Access to the Primary Buffer", https://techshelps.github.io/MSDN/DXFOUND/devdoc/good/directx/dsound_8qg4.htm).
- Wine 10.0 `dlls/dsound/primary.c`: `PrimaryBufferImpl_Play` checks DSBPLAY_LOOPING only
  (DSERR_INVALIDPARAM otherwise); `PrimaryBufferImpl_Lock`/`_Unlock` answer
  DSERR_PRIOLEVELNEEDED below DSSCL_WRITEPRIMARY; `primarybuffer_SetFormat` answers
  DSERR_PRIOLEVELNEEDED at DSSCL_NORMAL; `PrimaryBufferImpl_SetCurrentPosition` answers
  DSERR_INVALIDCALL. `dlls/dsound/buffer.c secondarybuffer_create`: DSBSIZE_MIN..DSBSIZE_MAX
  (4..0x0FFFFFFF) bytes; `dsound.c DirectSoundDevice_AddBuffer` grows the buffer array with
  `realloc` (no count); `mixer.c DSOUND_MixToPrimary` mixes the buffers that play.
- Windows 98 Resource Kit, chapter 12 "Overview of Multimedia" (`build/rskt/wrkc12_1.htm`):
  "A kernel-mode system-wide software mixer, which supports DirectSound, DirectShow, and MMSYS
  clients".

### Fix (`sdk/win32/audio/dsound.c`)

- Primary buffer, as Windows and Wine: `Play` at any cooperative level with DSBPLAY_LOOPING
  (DSERR_INVALIDPARAM without it); `Lock`/`Unlock` DSERR_PRIOLEVELNEEDED below WRITEPRIMARY
  (was DSERR_INVALIDCALL); `SetFormat` DSERR_PRIOLEVELNEEDED at DSSCL_NORMAL;
  `SetCurrentPosition` DSERR_INVALIDCALL. The primary's Play below WRITEPRIMARY is silence and
  sends no SoundSentry notice.
- Buffers: a list without a count; buffer objects and samples come from the process heap
  (`title_alloc`, HeapAlloc HEAP_ZERO_MEMORY), outside the personality's 4 MiB private budget,
  as the program's own memory (decision recorded for the lead in the report); size limits
  DSBSIZE_MIN..DSBSIZE_MAX instead of 30 seconds of the format.
- Voices: a buffer takes one of the engine's 64 mixer slots at `Play`; at a Play that needs a
  slot, every other buffer that has stopped, has been heard to its end and has no queued
  notification gives its slot back (`wa_unregister` keeps its position). 64 buffers that sound
  at the same moment remain the bound (`DSERR_ALLOCATED`, recorded).
- Records: `[dsound] close level= primary_plays= created= peak_live= peak_voices= peak_kib=
  refused=` when the process's last DirectSound object goes (once per session: the front end,
  each match), and `[dsound] refuse op=create|play flags= bytes= error= live= voices= kib=` for
  the first 8 refusals; at most 24 records per process.

## 2. The crash in the 1024x768 match

### What the log and the binary show

- `[win32] crash pid=52 tid=101 code=c0000005 module=wa.exe+00069c09 eip=00469c09
  r=00000045,00469bb0,00543c68,00000000,6c636438,00000000,...` (registers eax, ebx, ecx, edx,
  esi, edi, ebp, esp, eflags: `src/kernel/proc/win32/diagnostics.c w32_crash_capture`).
- 0x469BB0 is a CDXButton subclass's `OnMouseMove` (it ends with
  `CDXButton::OnMouseMove`, MFC import 0x517360): a hover sound and help text. When the
  hovered button changes it plays sample `[esi+0x560]` of the front-end table: ecx = 0x543C68
  (the table, `[0x712C80]`), eax = 0x45 = 23 * 3 (`fesfx\softclick.wav`), edi =
  `[0x543C68 + 0x45*4 + 8]` = 0, and 0x469C09 `mov ecx,[edi+4]` faults.
- The table entries are 0 during every match: wa.exe 0x483E40 (start of a match) unloads all
  front-end samples (0x489920) before it runs the game (0x48B1D0) and reloads them afterwards
  (0x4898A0). So the crash needs a WM_MOUSEMOVE to a front-end button while the match runs. It
  is not a DirectDraw, palette or Savage 8-bpp mode defect: the mode set worked (`[display]
  mode=261 1024x768x8 pitch=1024 result=0`, 29 flips in the first 2 s, `[ddraw] lease-frames
  ... mode=1024x768x8`).
- The match window (`Worms2`) is created under the WS_EX_TOPMOST `WAGame` frame and the
  front-end screen it owns (fx-wormsmatch); wa.exe 0x483FBA `SetCapture(Worms2)` routes every
  mouse message to it. On the 640x480 match (no mode change) the route was armed for the captor
  (`[input] lease route=armed holder=52 ... cover=0 window=5`, line 17189) and nothing crashed.
- The 1024x768 match releases the 640x480 lease and requests the new mode
  (`user32 display.c w32_user_display_lease` -> `release_window` -> `DESK_V3_LEASE` 0):
  `present_lease=revoke token=29471`, desktop mode 280, `present_lease=grant ... mode=261`.
  The desktop ended that revoke with `desk_v3_pointer_release`
  (`apps/desktop/client.c desk_v3_revoke`), which sends `DESK_V3_POINTER_STATE` without
  CAPTURE; USER then drops `u32_capture` (`sdk/win32/user32/desktop.c`, case
  DESK_V3_POINTER_STATE). The new lease has no `route=armed` record: with no captor the focused
  match window is "covered" by the front end (`[desktop] lease ... route=covered`, the record
  before the crash), so motion went to the desktop path and USER's `point_search` found the
  front-end button under the cursor. The owner moved the mouse: crash about 6 s after the grant.

### Windows 98 behaviour (sources)

- Microsoft Learn, SetCapture (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcapture)
  and the MSDN text it replaced (https://msdn2.microsoft.com/library/ms646262.aspx: "Only one
  window at a time can capture the mouse"); capture ends with ReleaseCapture, the window's
  destruction, WM_CANCELMODE (DefWindowProc) or another thread's activation (WM_CAPTURECHANGED,
  WM_CANCELMODE). A display mode change by the capturing program is none of these.

### Fix (`apps/desktop/client.c`, `apps/desktop/desktop.h`)

- `lease_request`: the lease holder's own release while its application keeps the focus
  (`desk_lease_same_app(d, d->focus, pid)`) sets `v3_revoke_keep_pointer`; `v3_revoke` then
  keeps the capture and a relative, hidden pointer (DirectInput's exclusive mouse) at completion
  and on the first failed attempt, and resets the cursor clip as an application's display change
  does (Wine 10.0 `dlls/win32u/sysparams.c display_mode_changed`: `NtUserClipCursor(NULL)`
  "if an application changed the display settings", capture untouched): `v3_pointer_unclip`
  sends the window its new state (`DESK_V3_POINTER_STATE` still with CAPTURE, so USER keeps its
  capture and forgets its confirmed clip, `input.c pointer_wire`); a clip alone is released as
  before. `desk_v3_revoke`, the entry every revocation the desktop starts uses, clears
  the flag unless it continues a revoke in progress (state 2), and every such site (Alt+Tab,
  Ctrl+Esc, activation of another application, client end) still releases the pointer as before.
  The kernel route is armed again for the captor after the new grant.

### Audit of the class (desktop releases of a program's pointer state)

| Site | Trigger | Windows 98 | Here |
| --- | --- | --- | --- |
| `v3_revoke` completion / first failure | the holder's own release (mode change, RestoreDisplayMode) | capture kept, clip reset (Wine) | capture, relative, hidden kept; clip reset (fixed) |
| same | Alt+Tab, Ctrl+Esc, other activation, end, Alt+Enter | capture lost with activation / end | released (unchanged) |
| `desk_focus` (`input.c`) | any focus change | lost only when another thread activates | released on every change, also inside the holder's application (unchanged: no trial evidence; Worms calls SetActiveWindow before SetCapture). Open for the lead. |
| `CIUKI_INPUT_RESYNC` (`input.c`) | console changed hands, lost input | not a Win98 notion | released (unchanged; no RESYNC in this log) |
| client drop, DOS exclusive mouse | end, DOS policy | lost | released (unchanged) |

## Host evidence (2026-11-27, this worktree)

`tests/host/win32/audio/pcm_test.c wormsupd12u` (production dsound.c and mix.c, the production
4 MiB private budget enforced in the test's `wa_alloc`):

```
TRACE fx-wormsupd12u primary Play(DSBPLAY_LOOPING) at DSSCL_PRIORITY: 00000000
TRACE fx-wormsupd12u front end: 28 samples loaded, softclick peak 9000
TRACE fx-wormsupd12u match: 300 buffers, 9021 KiB of samples, private 0 KiB, voices 1
TRACE fx-wormsupd12u [dsound] close level=2 primary_plays=1 created=29 peak_live=29 peak_voices=2 peak_kib=1240 refused=0
TRACE fx-wormsupd12u [dsound] refuse op=play flags=e8 bytes=28672 error=8878000a live=301 voices=64 kib=9012
TRACE fx-wormsupd12u [dsound] close level=2 primary_plays=1 created=302 peak_live=302 peak_voices=64 peak_kib=10737 refused=2
PASS fx-wormsupd12u DirectSound: primary Play at DSSCL_PRIORITY, primary level rules, 302 buffers beyond the private budget, voices only while heard
```

The same test against the upd12u `dsound.c` (scratch copy, not kept): `primary Play(...): 88780032`
and, with the primary forced through, `CreateSoundBuffer #91 -> 8878000a` in the match.

`tests/host/desktop/v3_test.c wormsupd12u_mode_change_capture` (production desktop):

```
TRACE fx-wormsupd12u own release: pointer_window=2 capture=1 state_messages=0
TRACE fx-wormsupd12u exclusive mouse after the mode change: window=2 flags=d
PASS fx-wormsupd12u desktop: the holder's own lease release (a mode change) keeps its capture and its route, resets its clip; Alt+Tab releases it
```

Against the upd12u `client.c`: `own release: pointer_window=0 capture=0 state_messages=1` and the
assertion fails.
