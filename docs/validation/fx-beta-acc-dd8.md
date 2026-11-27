# Indexed DirectDraw acceptance

## Sources and implementation decision

- Microsoft [Surface7::Restore](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore): allocation recovery does not reload image data; a primary restores its implicit back buffers. The probe explicitly re-uploads its video sprite after every restoration.
- Microsoft [Palette::SetEntries](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawpalette-setentries): updates take effect immediately. Acceptance captures a changed palette without another blit or flip.
- Microsoft [SetCooperativeLevel](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-setcooperativelevel): exclusive and fullscreen flags are paired.
- Period Microsoft SDK [palette rotation tutorial, DirectX 6](https://library.thedatadungeon.com/directx6/devdoc/live/directx/ddtut_7wdz.content.htm) and [IDirectDraw2 changes, DirectX 3](https://library.thedatadungeon.com/directx3/html/dire9fmw.content.htm): palette animation uses SetEntries; display-mode signatures and restoration differ between generations. The probe dispatches the three-argument generation-1 SetDisplayMode separately and calls RestoreDisplayMode explicitly before returning to normal cooperation.

Repository checks: `sdk/win32/ddraw/surface.c` restores implicit attachments and clears restored allocations; `device.c` polls the lease before reporting loss; `objects.c` publishes palette changes; the existing engine fixtures cover those separately. The acceptance suite previously had no dedicated indexed Win32 workload. This change composes those paths using production COM calls, two indexed sizes and ten focus round trips per workload. It does not alter acceleration recovery or any public ABI.

Host evidence and exact commands are recorded in `build/codex/fx-beta-acc-dd8-report.md`. Host transports do not establish physical scanout or actual desktop focus delivery. The lead must run the new acceptance cases on the canonical image, then confirm the corresponding Savage transitions on hardware.

## Checkpoint and focus protocol

The canonical builtin builder stages `indexed-ddraw.exe` through the existing hashed fixture manifest. Its runtime arguments `--320` and `--640` select generation 1 at 320x200x8 and generation 7 at 640x480x8. The host sanitizer and PE replay additionally exercise generations 2 and 4 at both sizes. No commercial payload or alternate image is involved.

Each scene fills a back buffer with index 1, uploads a checkerboard sprite into an independent video-memory surface, blits it with index 0 keyed out, and flips. Space changes palette entries 1 and 2 without a new flip or blit. Acceptance checks a 96x64 logical region containing the entire sprite and surrounding background, scaled and centred according to the captured scanout geometry. The expected RGB bytes are independently generated; their SHA-256 must match the screenshot region. Initial and cycled colours differ, and every restored checkpoint must match the cycled golden. The pointer is moved out of that region before launch. The region deliberately excludes unrelated pointer pixels; it does not prove every scanout pixel.

For each of ten rounds, the runner sends Alt+Tab, waits for the application's observed loss and rejected access/Restore while inactive, checks the desktop's actual mode and layout colours, sends Alt+Tab back, waits for reactivation, Restore and explicit sprite re-upload, and checks the rendered golden again. Regrant alone is insufficient. Escape is accepted as successful completion only after all ten rounds. Exit must have code 00000000. A new CD player launch and Alt+F4 exit through the desktop verify keyboard routing after lease teardown; the desktop colour/layout check runs again afterward.

## Lead runtime verification

After the lead's canonical build, run the two cases sequentially through the capped acceptance runner:

```sh
nice -n 19 bash scripts/test/acceptance.sh --case acc-indexed-ddraw-320 --case acc-indexed-ddraw-640
```

On the Savage hardware, launch the same fixture with each argument, observe the initial red/green keyed checkerboard, press Space for blue/yellow, perform ten Alt+Tab round trips, and press Escape. Retain the serial records, scanout/mode transition observations and resulting image SHA-256. Verify the desktop colours and a fresh launch/close after each workload. These runtime results remain pending; host evidence is not a substitute.
