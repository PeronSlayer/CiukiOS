# fx-hlaccel: launcher, message polling and game cleanup

Directive: `docs/directives/fx-hlaccel.md`. Host implementation and evidence;
physical acceptance remains with the lead.

## Research and implementation decisions

- Microsoft's [PeekMessage contract](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea)
  makes `PM_NOYIELD` control publication to `WaitForInputIdle` waiters. It
  does not specify a timed sleep. Retain the existing input-idle latch and
  remove the unconditional scheduler yield from public empty peeks, as the
  directive requires. `GetMessage` and message waits retain their blocking
  behavior. [Wine's win32u implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/message.c)
  does yield on an empty public peek; this is a deliberate difference requested
  by this directive, not evidence that Wine never yields.
- The read-only Windows 98 Resource Kit, `wrkc25_5.htm` (Multitasking),
  describes preemptively scheduled Win32 threads with separate message queues;
  Win16's cooperative queue model does not justify sleeping Win32 polls.
  `wrkc12_1.htm` describes DirectDraw's blits and buffer flipping.
- The supplied private netlog shows **no hw.dll load or WGL context for
  pid 189 or 195**. Loading opengl32 for `gl_board_query` is a capability
  query, not evidence of rendering. The launcher draws with GDI/DirectDraw.
  The existing retail-binary analysis in `fx-hlplay-gl.md` identifies
  `Eng_Load` (0x42aa30): the CD check precedes the engine DLL load. Therefore
  changing WGL admission cannot make this observed launcher use GL.
  Valve's [GoldSrc command-line reference](https://developer.valvesoftware.com/wiki/Command_line_options#GoldSrc)
  was requested but the web reader could not retrieve it; the retail binary
  and its bundled readme are the build-specific primary sources. The
  [Valve retail manual, Video Options](https://www.dosdays.co.uk/media/games/halflife/Half-Life_Manual.pdf)
  also distinguishes OpenGL, Direct3D and software renderers; none turns the
  retail launcher's GDI calls into OpenGL calls. Microsoft's
  [DirectDraw primary surface description](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nn-ddraw-idirectdraw7)
  distinguishes the GDI primary from a 3D context.
- `display_present.c:frame` selects page flipping for CPU frames while no
  render3d owner is active, and explicitly excludes those frames from its
  pinned-span `direct` branch. Thus `flip-damage` is the GDI CPU upload into
  a hidden page. The word `direct` alone is not proof of GPU rendering.
  Quake III's actual GPU evidence is `mesa phase=open result=opened`,
  `path=render3d ... reason=mesa` and
  `[3d] present method=blit reason=drm-swap`; those are present for pids
  185/187/193 and absent for both Half-Life launches in the supplied run.
- [IsDialogMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-isdialogmessagea)
  translates dialog keyboard input. [Wine's dialog implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/user32/dialog.c)
  sends the default button's command for Enter. A test must target the
  active confirmation and must verify actual process exit; merely sending
  Enter or observing a window disappear does not prove a successful quit.
- The private log shows `GetVolumeInformation(D:)` returning error 21
  before the first post-quit dialog (0xc916). The next dialog (0xc919)
  loads string block 15, containing the retail quit prompts (235/236).
  Both are application-created `CreateDialogIndirectParamA` dialogs; they
  are not a second system exit dialog. Their logged text is empty because
  the application paints its own message instead of using STATIC controls.
  Do not invent text or claim a runtime quit fix from these empty records.
- The retail quit handler (0x45f000 through 0x45f11f), inspected read-only,
  selects string 236 when no engine is running (a quit confirmation), then
  proceeds to engine cleanup and MFC's close only for dialog result 1.
  The log records result 1 for the older CD prompt (0xc916) and result 2
  for the newer quit confirmation (0xc919). The self-test's first-new-window
  search reactivated the older prompt. Confirmation now addresses only a
  focused, shown, new window, once per window, without reactivating an older
  dialog. This fixes a demonstrated driver defect; no application-specific
  runtime behavior is added to USER.
- Cleanup after a quit timeout must use the desktop's existing termination
  authority, with the self-test authentication gate, and must finish before
  the next check. Forced cleanup remains a failed quit. If cleanup itself
  fails, still attempt termination of all known family members and stop the
  run instead of disturbing subsequent checks. A full tracking table also
  fails closed rather than silently omitting descendants.
- `GetMessage`'s process-start notification is cached after its first
  successful publication under USER's lock. The kernel's
  `w32_start_finished` already performs its work once per process; message
  retrieval still pumps, filters, retrieves and blocks as before.

Exact host commands, results, measurements and physical confirmation records
are recorded in `build/codex/hlaccel-report.md`.

## Round 2 research and implementation contract

Microsoft's [DD_BLTDATA](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_bltdata)
describes surface-to-surface blits and fills, and
[DD_FLIPDATA](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-dd_flipdata)
names the current and target surfaces. A
[Flip](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip)
exchanges their display-memory association, synchronized to vertical blank.
[VIDMEMINFO/VIDEOMEMORYINFO](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-videomemoryinfo)
identifies the primary's offset and pitch in video memory and documents the
Windows 98/Me heap-list differences from the Windows 2000 structure.
[GetGDISurface](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-getgdisurface)
identifies the same primary memory for GDI. These are the surviving Microsoft
DDI references; the old Windows 98 DDK itself was not available for inspection.
The local Resource Kit `wrkc12_1.htm`, DirectX overview and DirectDraw HAL
with VPE, corroborates offscreen video memory, accelerated blits and flipping.

The current authored DirectDraw allocates its ordinary surfaces in RAM
(`surface.c:allocate_pixels`); USER likewise keeps its GDI primary in RAM
(`display.c:primary_enter`). `FRAME` uploads those pixels, rather than naming
a resident video-memory surface. Its engine-page writer also bypasses the
existing qualified write-combined offscreen upload used by DISPLAY_ACCEL.
Using that qualified alias for these uploads removes costly host-data engine
writes but must not be reported as resident GDI/DirectDraw acceleration.

Disc preparation uses the existing `/dev/media` image mount interface; its
publication is already machine-wide (`isomount.c:optical_image_visible`).
It must check mounted data volumes, including file-backed images, rather
than only physical ATAPI slots. The optional image path is machine-local
test configuration, never a distributed payload. Missing media is a
not-run result; mount/transport errors remain failures. Runtime CD-read
failures in the evaluated log must also prevent a launcher-only pass.

## Disc configuration and acceptance

`scripts/test/t23_games.py --host <machine> --games hl,hlnew --hl-disc
"<absolute ISO path on machine>"` writes only that path to
`/Documents/SelfTest/hl-disc.txt` on the machine. It never transfers the ISO.
The setting persists for subsequent runs and can also be created locally as
one UTF-8 path line. `games.hl` and `games.hl.newgame` attach it through
`MEDIA_IMAGE_MOUNT`, reuse an existing matching attachment, and verify the
mounted filesystem generation and directory access. With no setting they
use an already mounted data CD (physical or image); an unavailable source
also permits an inserted data CD. No test ejects or replaces another disc.
The game still performs its own retail-disc validation; this prerequisite
does not bypass it or identify a disc from its filename.

No media gives `CHECK SKIP ... reason=hl_disc_absent outcome=NOT_RUN` in
the existing report protocol, and `t23_games.py` displays `NOT_RUN` (exit 3
when every selected check is skipped). A permission, filesystem, generation,
or mount error fails preparation before launching the game. A failed setting
transfer stops the script before starting a check or reading a stale report.
Report evaluation fails with `hl_disc_not_ready` on `GetVolumeInformation`
error 21 for this game's prepared `disc_drive`, even if a launcher appeared
to settle. A probe of another empty optical drive or another process's
failure is not that evidence. The New Game check additionally
requires these actual records for the game's PID:

```text
[win32] module pid=<pid> name=hw.dll ...
[gl] mesa phase=open result=opened error=0 ...
[gl] path=render3d phase=select ...
[3d] present method=blit reason=drm-swap pid=<pid> ... error=0
```

Only the process-tagged `hw.dll` and GPU-present predicates bind `%PID%`;
USER's GL diagnostic lines carry the enclosing `[user <pid>]` tag. The
checks run sequentially. The lead must confirm that tag in physical logs.
New Game must still render the required played seconds and quit normally.
An initial window timeout now invokes the same family cleanup as a failed
quit; an unidentified launch stops the run instead of using an old family.

The page writer now uses the driver's already qualified offscreen WC alias,
with the same idle proof, extent/pitch validation and write drain as the
existing DISPLAY_ACCEL uploader. A missing or inconsistent alias falls
back before writes; a failed idle proof never replays on the engine.
It retains hardware display-start flipping, damage accumulation and
conversion fallback on every family. Host pixel and failure tests cover
both the alias and the existing engine/VBE paths. This is still a CPU
upload from a RAM frame; it does not satisfy Round 2's resident-primary
requirement. That part of the directive remains unimplemented.
