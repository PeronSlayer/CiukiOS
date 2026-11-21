# fx-gamesquit — Worms Armageddon Alt+F4, Half-Life time to menu, acc-hl power-off

Directive `docs/directives/fx-gamesquit.md`, base `wt/beta-img53L` (dc66d4e46).
Written 2026-11-21 22:15 CET. Evidence read in place (private, never copied):
the trial machine's upd12n self-test (`legacy/local/physical/upd12n/games/AREAREPORT.TXT`),
its netlog `legacy/local/physical/unknown/net/boot-000057-70a5bc3c-*.log` (build dc66d4e46c32),
the earlier netlogs of boots 45 and 47, the acc-hl runs under
`CiukiOS-wt-beta-img53L/build/test-runs/acc-hl/` (5ceebbb2 install, b21173a7 gl, 3f53718d play),
and the owner's installed binaries in `legacy/local/backup-t23-20261121/` (read-only disassembly
with `objdump`; nothing extracted into the tree).

## 1. Worms Armageddon and Alt+F4

### What Windows 98 delivers

- Alt+F4 is `WM_SYSKEYDOWN VK_F4` to the focus window; `DefWindowProc` *posts*
  `WM_SYSCOMMAND SC_CLOSE` to the root window (Wine 10.0 `dlls/win32u/defwnd.c`
  `default_window_proc`, `case WM_SYSKEYDOWN`, `if (wparam == VK_F4)` →
  `NtUserPostMessage(top, WM_SYSCOMMAND, SC_CLOSE, 0)`; the posted, not sent, delivery under
  Windows is confirmed with Spy++ in the wine-devel thread "winex11.drv: WM_SYSCOMMAND/SC_CLOSE
  should be posted not sent", 2007-07, https://www.winehq.org/pipermail/wine-devel/2007-July/058229.html).
  `DefWindowProc(WM_SYSCOMMAND, SC_CLOSE)` sends `WM_CLOSE` (Microsoft, WM_SYSCOMMAND,
  https://learn.microsoft.com/windows/win32/menurc/wm-syscommand).
- Worms Armageddon's front end is MFC 4.2 dialogs from Team17's `DXMfc.dll`. Their message maps
  (decoded from the `AFX_MSGMAP` tables of the owner's 1999 `wa.exe` and `DXMfc.dll`):
  - `CDXDialog` has no `WM_SYSKEYDOWN` handler; `CDXButton` forwards it to `CWnd::Default`
    (10007E74h → 10011FE0h). Only `CDXEdit::OnSysKeyDown` (10011987h, imported by wa.exe)
    swallows the keys. So in the main menu Alt+F4 reaches `DefWindowProc` and becomes
    `SC_CLOSE` posted to the main-menu dialog.
  - The main-menu dialog's base class handles `WM_SYSCOMMAND` (4115F0h): SC_MINIMIZE/MAXIMIZE/
    RESTORE are its own, anything else goes to `CWnd::Default` → `WM_CLOSE`.
  - The main menu's `OnClose` (4331D0h) is `push 0Fh; call 411260h`: a palette fade-out
    (`CDxPalette::InitialiseFade(palette, m_254)`, `m_254` = 16 frames, set at 41120Fh), then
    `m_254 + 50` = 66 calls of `CDXDialog::OnIdle` (one front-end frame each), then
    `EndDialog(15)`. WA then leaves `InitInstance` and exits.
  - `CDXDialog::RunModalLoop` (1000F476h) polls `PeekMessage(NULL, 0, 0, PM_NOREMOVE)` and calls
    `OnIdle` every pass, so a posted SC_CLOSE is seen on the next pass.
- So on Windows 98 Alt+F4 in the WA main menu quits after a 66-frame fade: about one second at
  60–75 Hz. No Team17 or community document describes it; the claim rests on the binaries above.

### What CiukiOS did (trial upd12n, boot 57, pid 34)

The desktop's Alt+F4 is the close button's path: `DESK_CLOSE_REQUEST` → user32 posts
`WM_SYSCOMMAND SC_CLOSE` (desktop.c, T23 c42f556e). The netlog shows exactly the Windows
sequence, only slow:

| netlog line | t (self-test) | record |
| --- | --- | --- |
| 9107 | 60 s | `[user32] close phase=request hwnd=28747 lease=0` (main-menu dialog) |
| 9111–9381 | 60–77 s | wa.exe#112 busy 810–940 ms/s user, `[display] present` ~6 frames/s |
| 9423 | ~82 s | `[win32] ui ... api=CreateDialog title="Worms Armageddon" ... result=15` (EndDialog(15)) |
| 9424 | ~82 s | `close phase=request hwnd=28723 lease=1` (the self-test's End Task, 15 s after Alt+F4) |
| 9425 | ~82 s | `close phase=declined-by-program hwnd=28747 message=274` |
| 9431–9530 | ~82 s | dialog, frame, T17 window destroyed; `exit pid=34 code=0000f060 reason=normal` |

The exit code 0xF060 is `SC_CLOSE`: MFC's `CWinApp::ExitInstance` returns `m_msgCur.wParam`, the
last message pumped. The 20 s are the 66 fade frames at about 300 ms each. The game thread's
samples (lines `[3d] prof pid=34`, mapped with the dc66d4e46 builtin store and a byte-identical
relink of `ddraw.dll` with a map file): ~42 % `gdi32.dll` +0x1000–0x1900 (`w32_dib_raw`,
`w32_dib_put`, `w32_gdi_rop3`), ~53 % `ddraw.dll` `dd_blt` and `k32_udiv`/`k32_urem` (two 64-bit
divisions per pixel). `dd_blt` transferred pixel by pixel through cross-DLL calls.

Boot 47 (older build, the direct-`WM_CLOSE` close path that T23 c42f556e replaced) ended WA in
about one second, and there the `WAGame` frame was destroyed before the main-menu dialog, so the
main menu's fade did not run; boot 57 delivers SC_CLOSE to the dialog (the desktop's modal
target), as Windows' Alt+F4 to the focused dialog does.

### Fixes

1. `sdk/win32/ddraw/blit.c`: Blt works span by span (as Wine 10.0
   `dlls/wined3d/surface.c surface_cpu_blt`: memcpy of whole rows for an unscaled same-format
   copy, fixed-point stepping for a stretch). Disjoint clip lists are walked rectangle by
   rectangle; overlapping lists and sub-byte formats keep the per-pixel walk. Exact integer
   stepping replaces the per-pixel divisions; unscaled SRCCOPY rows are one copy, source-keyed
   8/16-bit rows a tight loop, fills a memset or byte stores. Every result equals the old loop's
   (masked unused bits included). The clip list comes from the heap only when a clipper is
   attached (the function had a 17.6 KiB frame; now within the 4 KiB limit).
2. `sdk/win32/user32/messages.c` + `dialog.c`: a dialog that called `EndDialog` while handling
   the desktop's close is ending: no `DESK_CLOSE_ACK` decline and no `declined-by-program` record
   (`u32_dialog_ended`). Before, the desktop left its "Closing..." state for a program that was
   quitting.

Host cost of one 640×480 Blt (`tests/host/win32/ddraw` benchmark, this workstation, -O2, no
SSE): copy 8 bpp 3 926 µs → 16 µs, keyed copy 8 bpp 4 186 µs → 134 µs, fill 8 bpp 1 810 µs → 9 µs,
copy 16 bpp 4 325 µs → 32 µs, keyed 16 bpp 4 455 µs → 155 µs, fill 16 bpp 2 008 µs → 97 µs.

The self-test keeps Alt+F4 as Worms' quit: Alt+F4 is the game's own quit path on Windows 98 too
(above). Its 15 s End Task escalation stays; with the fix the fade should end in about a second.

## 2. Half-Life: 47.6 s to the menu

Breakdown from boot 57 (pid 32), cross-checked with boot 45 (pid 28, menu 46.9 s: same shape,
6 s of registry waits, same movie spans):

| span | time | what | whose cost |
| --- | --- | --- | --- |
| launch → spawn | 0.6 s | shell launch, ELF of the Win32 host | CiukiOS |
| loader begin → ready | 1.3 s | 23 images, 15 cache misses (8.3 MB), headers 0.9 s | CiukiOS |
| ready → 237.5 s | 1.7 s | HL_Res.dll, 58 opens / 494 reads (file-cost 1.0 s), 1 registry hive commit (424 KB) | mixed |
| 237.5 → 243.7 s | 6.2 s | main thread blocked 860–950 ms/s in `IPCReceive peer=3:registry` | CiukiOS |
| 243.7 → 247.9 s | 4.2 s | hl.exe user CPU 1.2 s, launcher window, 26 controls | mostly hl.exe |
| launcher window | t = 13.5–14.2 s | `open_ms=14246` | |
| lease → sierra.avi end | ~15 s | `media\sierra.avi`: 240 frames × 66.667 ms = **16.0 s** | content |
| valve.avi | ~9–10 s | `media\valve.avi`: 150 frames × 66.667 ms = **10.0 s** | content |
| engine window → menu | ~7 s | "Half-Life" window, hw.dll, GL, menu settle | mixed |

The movies (26.0 s, read from the AVI headers of the owner's installation) play at their own
speed. They are not skipped by the self-test's 96 `Z` keys on Windows 98 either: hl.exe opens them
with MCI `open %s type AVIVideo ... wait`, `break %s on 27 wait`, then a waiting play (strings and
calls at 4657B0h–465A55h): only VK 27, Escape, breaks the wait (MCI `break` command,
https://learn.microsoft.com/windows/win32/multimedia/break; CiukiOS `sdk/win32/audio/mci.c` implements the break key).

Windows 98 reference on this hardware: **not measured** (no Windows 98 install on the trial
machine). Estimate for a Pentium III 1.13 GHz: launcher window 2–3 s, movies 26 s, engine to menu
4–6 s, about 32–35 s. CiukiOS's excess is about 12–15 s, of which the 6.2 s registry phase is the
largest identified part.

The registry phase: every Win32 registry call is one REGISTRY round trip, and the broker
re-checks the caller twice per call (`rb_exchange` → `current()` before and after the
operation): each check is two `QUERY_PEER` calls and one ACCOUNTS round trip
(`apps/registry/kernel_adapter.c inspect`, `apps/registry/accounts.c rb_account_current`). No
single request exceeded the 100 ms slow-request threshold except the first (135 ms, 6 account
calls, the hive commit), so the 6 s are hundreds of calls of roughly 10 ms each. The existing
client counters (`registry-rpc`, `registry-cache` in `sdk/win32/ntdll/registry_*.h`) never
reached the log: the kernel keeps only loader diagnostic events and `=`/`,` are not tokens there.

Changes for item 2 (measurement; no behaviour changed):

- ntdll: every 256 registry calls a kept record
  `[win32] load check=registry-rpc:256.rpcs:N.wait_ms:W.max_ms:M module=ntdll.dll pid= tid=`
  (wall time of each call, `CIUKI_SYS_CLOCK_GETTIME` monotonic), and
  `registry-cache:256.hits:N`.
- registry service: `[registry] link-cost endpoint= pid= why=batch|end requests= win32=
  service_ms= max_ms= account_calls= account_ms=` every 256 requests of a link and at its end
  (16 or more). The client's wait minus `service_ms` is transport and scheduling.

No speculative change was made to the per-call identity checks: they are a recorded security
property ("disabling an account or changing its groups takes effect at the next registry call",
accounts.c). Decision for the lead in the report.

## 3. acc-hl: the power-off that never came, the installation not saved

Run 5ceebbb2 (acc-hl-install, image a01a5caf):

1. After the copy the IS5 engine showed "Informazioni" (DirectX is current), a MessageBox with
   OK only (`buttons=00000002`). The case's `post-1` sent `N`: no key of an OK box, on
   Windows 98 either. `post-2`/`post-3` timed out; `post-finish`'s Enter closed the box.
2. The engine then showed "Selezione componenti" (Opzione1..9, < Indietro, Avanti >, Annulla).
   No step answered it.
3. `w-shutdown` sent Esc, Esc, Ctrl+Esc, U, S, Enter: the first Esc opened "Esci
   dall'installazione" over the page, the second chose Riprendi; Start → Shut Down began the
   session end and the running setup refused it (`end-session cancelled action=2 at=0 of=2`,
   "Shut down cancelled" on screen) — Windows 98 also cancels a shutdown that a program refuses in
   `WM_QUERYENDSESSION`.
4. The engine finished by itself afterwards (`IsUn0410.exe`, "Installazione completata.",
   exit 0), after `w-power` had already started its 240 s wait. QEMU was stopped without an
   orderly shutdown, so the lazily written files never reached the overlay: `disk FAIL: hl.exe
   missing`, and acc-hl-play (3f53718d), which starts from that overlay, found no `hl.exe`.

No OS defect: the installer, the message box keys and the shutdown veto behave as on
Windows 98. The case is fixed (`tests/suites/acc-hl.json`, acc-hl-install and acc-hl-gl):
`post-info` answers an OK-only box with Enter, `post-question` a Yes/No box with N,
`post-components` presses Enter (Avanti), and `engine-exit` is required (600 s, fallback Enter
for a finish page) before `w-shutdown`. Host test
`tests/host/test_acceptance.py ...test_hl_install_answers_the_post_copy_pages_by_their_buttons`
replays the 5ceebbb2 record sequence through the runner. acc-hl-gl's `hl-window` timeout in
b21173a7 is the CD-key dialog the checklist recorded on 2026-11-20 (no key in QEMU), outside this
directive.

## Verification

See `build/codex/fx-gamesquit-report.md` (commands, exit codes). QEMU and the trial machine were
not used.
