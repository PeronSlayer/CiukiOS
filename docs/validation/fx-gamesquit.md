# fx-gamesquit — Worms Armageddon Alt+F4, Half-Life time to menu, acc-hl power-off

Directive `docs/directives/fx-gamesquit.md` (in git history), base `wt/beta-img53L` (dc66d4e46).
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
| engine window → menu | ~7 s | "Half-Life" window, hw.dll, GL, menu settle (round 2, §6: no engine; the launcher's menu dialog, 3.9 s) | mixed |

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
accounts.c). Decision for the lead in the report. (Round 2: decided and changed, see §5.)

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

## Round 2 (lead decisions of 2026-11-21 22:29; written 22:55 CET)

### 4. Worms intro colours (directive item 5)

Evidence: `legacy/local/physical/upd12n/games/shots/games.worms-intro.bmp` (640×480, 24-bit) and the
boot 57 netlog (pid 34, token 21499).

- **The screen was right.** The lease was INDEX8 on the Savage's native 640×480×8 mode (mode 257);
  `[display] present_lease=palette token=21499 path=native-dac first=0 count=256 result=0` shows the
  program's palette reached the DAC, and frames went through the index identity (`path=convert`).
- **The capture was wrong.** All 156 colours of the BMP are exact expansions of RGB332
  (r·255/7, g·255/7, b·255/3). Read back as indices, the picture is two clean grey ramps
  (the WORMS logo and the MicroProse lettering) with no noise. The read-back
  (`display_capture_system` and the desktop's `W32_DISPLAY_CAPTURE`, `core/display_present.c`
  `capture_expand`) expanded every 8-bit pixel through the fbdev index encoding, which describes the
  desktop's own system palette (`fbdev.c indexed_layout`). For an INDEX8 lease the pixels are the
  program's indices, and their colours are whatever is on the DAC.
- Windows 98 reference: on a palettised primary, `IDirectDrawPalette::SetEntries` changes the
  hardware palette ("the palette of the display hardware", DirectX 6 SDK
  `IDirectDrawSurface::SetPalette`;
  https://learn.microsoft.com/windows/win32/api/ddraw/nf-ddraw-idirectdrawpalette-setentries). A
  read-back of an 8-bit screen gets its colour table from that palette (GDI `GetDIBits`,
  `DIB_RGB_COLORS`). The VBE route is function 09h, Set/Get Palette Data (VESA BIOS Extension 3.0).
  X.Org does the same for a PseudoColor screen (`xf86cmap.c` `CMapRefreshColors` → `LoadPalette`).
- Fix: `display_present.c` keeps `dac_shown[256]`, the XRGB colour of every index as it is on the
  DAC:
  - The grant starts from the mode transaction's system palette, which the fbdev encoding describes.
  - Each *successful* DAC load overwrites its entries with the bytes it sent (after gamma), in load
    order.
  - A refused load leaves the old colours, as on the screen.

  Both read-backs of an 8-bit scanout that is an INDEX8 lease of the same fbdev generation expand
  through a copy of that table, taken under `lease_lock` into one extra page after the band (SSH
  capture) or after the pixels (desktop capture). Direct-colour modes are unchanged, and so is the
  desktop's own 8-bit mode (masks).
- Host test (`tests/host/display_present_frames_test.c` `indexed_capture`) runs the production lease,
  palette loader and fbdev on the fixture's 640×480×8 mode, with both read-backs, under
  ASan/UBSan. It checks:
  - the system palette before the first load;
  - `SetEntries(0,256)`;
  - a refused DAC load (the old colour stays);
  - a fade step;
  - an inverting gamma ramp;
  - the extra page counts.

  On the round-1 `display_present.c` it fails:
  `FAIL after SetEntries(0,256): ssh capture pixel 0,0 index 169: b64855 expected 8c230d`.
- Not covered: a six-bit DAC (Savage `lease8_bits=6`) shows the top six bits of each component. The
  capture reports the eight bits sent, a difference of at most 3/255 per component.

### 5. Registry identity: the link is the token (lead decision 2)

Windows NT checks access when a handle is opened, against the caller's access token, and keeps the
granted access on the handle. Later calls on the handle check that access mask, not the account
(https://learn.microsoft.com/windows/win32/secauthz/access-tokens;
https://learn.microsoft.com/windows/win32/sysinfo/registry-key-security-and-access-rights: the
access is requested with `samDesired` at `RegOpenKeyEx`/`RegCreateKeyEx`). The token is built at
logon and does not follow later account changes.

- CiukiOS before: every request re-read the caller. `rb_exchange` → `current()` → `inspect`: two
  `QUERY_PEER` and one ACCOUNTS round trip. The Win32 path did it again after the operation, and on
  every hive I/O (`io_live`).
- Now (`apps/registry/broker.{h,c}`, `kernel_adapter.c`): `struct rb_authority` has an optional
  `live` callback (production: `QUERY_PEER`, the endpoint generation and the 64-byte kernel
  credential unchanged).
  - `current()` returns the identity checked by `rb_connect` (the full inspect: account enabled,
    groups, profile, installation SID). That identity is the link's token.
  - The two commit points that publish machine-wide state as an administrator (a native System or
    Programs root COMMIT, a Registry Checker snapshot BEGIN) still run the full check at that moment
    (`fresh()`).
  - Fixtures without `live` keep the old per-call check.
- "Account disabled" follows from the existing rule. ACCOUNTS refuses to disable, delete or retype
  an account, or to reset another user's password, while the account has a live console or REMOTE
  session: `apps/accounts/service.c` "destructive" → `active_uid` → `live_session` answers
  `-EBUSY`, and User Accounts shows "This account is logged on. It can be changed after the user
  logs off". `security_session_query` covers REMOTE sessions too. An administrator who wants it at
  once logs the user off (LOGON `FORCE_LOGOFF`, sec-user-04). A link of such an account therefore
  never outlives the change: its process has ended, and the next request fails the live check
  (`[registry] link refused id= check=live`). The refusal records are kept.
- Measured on the host (the trial records are the next step):
  - HL launcher replay, production broker and w32srv, 538 Win32 requests
    (`tests/host/security/win32_broker_test.c` `token_cases`): per-call checks 1,097 inspects
    (2.04 a request, i.e. 2.04 ACCOUNTS lookups and 4.08 `QUERY_PEER` in production). With the
    token: 1 inspect at open and 1,096 live checks (2.04 `QUERY_PEER` a request, 0 ACCOUNTS).
  - Production server, kernel adapter and kernel `QUERY_PEER` (`registry_adapter_test.c`
    `test_token`), 200 requests: account lookups 201 → 1, and `peer_checks` (new `link-cost`
    field) 600 → 400.
- Expected effect on the trial machine: on the boot 57 slow requests, the ACCOUNTS lookups were
  100–312 ms of 100–343 ms (`[registry] slow-request op=16 ... account_ms=`). The launcher's 6.2 s
  registry phase loses the two ACCOUNTS round trips per call. The trial's `[win32] load
  check=registry-rpc` (client wait) and `[registry] link-cost ... account_calls= peer_checks=` give
  the new figure.

### 6. Half-Life: from the second movie to the menu (lead decision 4)

Round 1 called this span "engine window → menu, ~7 s". Boot 57 shows no engine in it: the window
the self-test waits for is the **launcher's own "Half-Life" menu** (`CreateDialog title="Half-Life"`,
New Game, Hazard Course, and so on, owner-drawn), shown after `media\valve.avi`.

| time (boot ms) | event | hl.exe main thread |
| --- | --- | --- |
| 277,1xx | `valve.avi` window destroyed; hidden `Half-Life` window and a `SysAnimate32` created | |
| 277.2–278.9 s (1.7 s) | menu resources: 25.8 MB of allocations, 1,668 page faults in one second, owner-draw bitmaps loaded | 257 ms user + 256 ms kernel per second |
| ~278.9 s | `CreateDialog "Half-Life"` (modeless), the buttons shown | |
| 278.9–281.1 s (2.2 s) | the menu animates; the self-test's settle check (`wait_settled_as`, animated windows allowed) passes at t=47 | 374–490 ms user per second |
| after | the same profile continues in the menu | ~750 ms user per second |

- The menu loop is the program's own. hl.exe's launcher is MFC (`CWinThread::Run`: `PeekMessage
  PM_NOREMOVE` then `OnIdle` while it returns TRUE; https://learn.microsoft.com/cpp/mfc/idle-loop-processing),
  plus a `MsgWaitForMultipleObjects` helper at 45BD70h (disassembly of the owner's hl.exe,
  read-only). The trial counted about 2,400 empty peeks a second (`System:266:6`, W32_S_YIELD:
  `PeekMessage` on an empty queue yields as in Wine 10.0 `NtUserPeekMessage` and ReactOS
  `co_IntGetPeekMessage`).
- CiukiOS's share of one empty peek, measured (`tests/host/win32/user32/user32_test.c`
  `test_peek_yield`, 29 windows, the launcher's shape): 1 kernel call, 1 yield, 3.5 µs of host
  time. At 2,400 peeks a second that is under 0.1 s of the 0.75 s per second, even at ten times the
  host cost. The rest is the launcher's idle work (user32 and gdi32 drawing, the animation;
  profile buckets 0x704xxxxx = user32, 0x703bxxxx = gdi32 in this build's layout, 0x70020640
  unresolved: a relocated PE, likely Wine comctl32's Animate control).
- No change made: the profile cannot be symbolized against the trial binaries. This repository
  holds no copy of the upd12n image's user32.dll/gdi32.dll, and a local build's layout does not
  match (its offsets put the AVI phase in `w32_gdi_draw_text`). Decision for the lead in the report.
- Round 1's estimate of the menu cost was 4–6 s of "engine". The measured span is 3.9 s from the
  end of the movie to a settled menu, of which 1.7 s is the dialog's construction.

## Round 3 (lead decisions of 2026-11-22 01:44; written 02:17 CET)

### 7. Symbol maps of a build (lead decision 1)

- The canonical image build writes `symbol-map.json.gz` beside the image
  (`scripts/build_image.py write_symbol_map`, format and resolver in
  `scripts/symbol_map.py`, procedure in `docs/build-and-run.md` "Symbol map of a build").
  Records: the kernel (`build/f0/VMM.ELF` `.symtab`, per-PT_LOAD ranges), every native ELF the
  image installs (`.symtab`, kept by `--strip-debug`), every PE the build produced (lld-link map,
  or the export table when no map of that link exists). Keyed by the installed identity (SHA-256
  of `/System/SFC.LST`, `scripts/make_update.py identity_of`), the name of the deploy's log folder.
- Linker maps: `make apps` sets `LINK=/map`. lld-link prepends the `LINK` environment variable
  to its command line and appends `_LINK_`, as MSVC link.exe does (checked with LLD 23.1.4:
  `LINK=/map` leaves `<stem>.map` beside the output; an explicit `/map:<file>` given later on the
  command line wins, so `opengl32.py`, which reads its own `opengl32-objects/opengl32.map`, is
  unchanged; `/lib` runs ignore it). With `/brepro` the PE linked with and without `/map` is
  byte-identical (the image's recorded hashes do not move). A map is accepted only when it
  describes the same link: preferred base, timestamp (lld writes `Timestamp is 00000000 (Repro
  mode)` for `/brepro`; the built-ins link with `/timestamp:0`), and every exported address of the
  PE present in the map.
- Measured on the main checkout's existing build outputs (read-only, no maps there yet): 98
  modules (kernel, 39 native programs, 58 PEs from exports), 54,943 symbols, 480 KB compressed,
  0.1 s. Export-only resolution is misleading inside a PE (`0x704daac0` came out as
  `UnregisterHotKey+0xab5c0`), so the resolver prints the module offset first and the export only
  as a hint (`USER32.DLL+0xfaac0 ~UnregisterHotKey+0xab5c0`).
- `scripts/ciuki_deploy.py` copies the map into the deploy log folder when its identity is the
  deployed one (journal step `symbol-map`: `copied`, `other-identity`, `absent`).
- Profile records resolved (`symbol_map.py profile`): `[3d] prof` (4 KiB pages), `[3d] prof64`
  (64-byte lines) and `[fault] ... eip=`. All native programs are ET_EXEC at 0x400000, so an
  address there resolves against the program the pid runs (`[launch-stage] name= pid=`, present in
  the trial netlogs: `name=quake3.exe pid=28`).
- Limits: the Wine "upper" DLLs (and the other cached Wine builds) come from cached builds whose
  recipe strips the PEs; until that cache is rebuilt with maps they are export-only. No record
  gives a DLL's actual load base, so a DLL relocated away from its preferred base does not
  resolve. The round-2 bucket at `0x70020640` lies just past ntdll's range (0x70000000-0x7001d000
  in the current layout); the trial build's own map decides whether it is a built-in.

### 8. A client dying mid-request (lead decision 2)

- Windows: terminating a process closes its handles; the objects stay valid for everyone else
  ("All kernel objects are closed ... an object will remain valid after a process that is using it
  terminates if another process has an open handle to it",
  https://learn.microsoft.com/windows/win32/procthread/terminating-a-process). The registry is a
  kernel component; a call that has entered it completes. Wine's server does the same for a dead
  client: `process_killed` ("its last thread died") calls `close_process_handles` and nothing else
  of the registry (Wine 10.0 `server/process.c`,
  https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/server/process.c).
- Before: `win32_dispatch` checked the link again after the operation and set `b->faulted` when
  the peer had gone; `apps/registry/main.c` then destroyed the service and rebuilt it (every other
  link dropped). The teardown skipped `wr_exit` because the broker was faulted, so the dirty hives
  were never committed. During the operation, each storage I/O re-queried the peer (`io_live` →
  `QUERY_PEER`), so a client dying inside a `W32R_FLUSH` refused the commit half-way.
- Now (`apps/registry/broker.c`): the caller is checked once, when the request begins
  (`rb_exchange` → `current`); the operation and its storage I/O complete; the reply path
  (`server.c answer`) finds the dead lease, `frame` fails and `close_client` retires that link
  alone (`rb_disconnect`: `wr_exit` closes its handles and commits the lazily held hives). Only a
  failed cache barrier still faults the broker. One `QUERY_PEER` per request instead of one plus
  one per I/O plus one after.
- Host test (`tests/host/security/registry_adapter_test.c test_dead_client`, production server,
  kernel adapter, kernel `QUERY_PEER` and w32srv registry): the client process is killed
  (`stop_collect`) at the mutation's cache barrier (request admitted, operation not yet run) and
  at the first hive write of its `W32R_FLUSH`. Each time the key exists, the broker is not faulted,
  the hive was committed by the dead link's exit, all links and leases are released, and a new
  client then opens both keys. The round-2 broker fails it at the first check
  (`registry_adapter_test.c:344: !kill_armed&&!kill_victim&&!s->broker.faulted`).

### 9. Six-bit DACs and DOS sessions in screenshots (lead decision 3)

- Lease read-back (`display_present.c`): `dac_shown` now holds what the DAC shows. Each load
  scales an 8-bit component to the DAC precision with rounding, `(c*63+127)/255` for six bits
  (s3savage `load_indexed`/`dac_scale`, `vesa_ddx_palette`). The VGA DAC has 64 levels per gun
  (18-bit colour, 6 bits per channel: https://en.wikipedia.org/wiki/Video_Graphics_Array), and the
  read-back reports a level as `(v<<2)|(v>>4)` (0 → 0, 63 → 255), the expansion the VGA window
  presenter and the RGB565 read-back already use. The precision is the one that load used:
  `display_present_dac_bits()` (display.c), from the provider's new optional `lease_dac_bits` hook
  (Savage: the SR1B precision verified at the lease's begin, `lease8_bits`) or its
  `indexed_dac_bits`, else the VESA driver's DAC width after its last 4F02h/4F08h
  (`biosvm_video_dac_bits`). Host test: `display_present_frames_test.c indexed_capture`, "six-bit
  DAC" (253,128,3 → 255,130,4; 1 → 0; 127 → 125; 128 → 130).
- DOS sessions in a window: the window presenter already expands the session's VGA DAC the same
  way (`vga_presenter.c pack`, `dosvm_vga.c rgb`, `dosvm_vga_vbe.c`), and the desktop's read-back of
  its direct-colour mode is exact; covered by the Mode X and Hocus VGA presenter tests
  (`dosvm_modex_test.inc mx_rgb`, `dosvm_hocusvga_test.inc hvg_rgb`).
- DOS sessions in full screen: the desktop's fbdev is stopped for the session
  (`display_fullscreen_begin` → `fbdev_change_begin`), so every screenshot answered `-EIO`. Now
  `display_capture_system` reads a packed VBE full screen (the linear transport keeps the
  session's picture in the display's framebuffer, `display_fullscreen_lfb`) at its own geometry:
  8 bpp through the colours the session's DAC loads put on the adapter
  (`dosvm_fullscreen_capture_info`: the loaded copy `fullscreen_dac` with `fullscreen_mask`,
  converted as each load converted it, 4F09h unchanged or `dac_native`, six-bit values expanded as
  above), 15/16/32 bpp through their masks. Refused, explicitly: `-EOPNOTSUPP` for a VGA-mode
  full screen (mode 13h, Mode X: the pixels are the adapter's planes, held by the session) and a
  banked VBE mode (no kernel mapping); `-EBUSY` during a transition and while the session holds
  the DAC ports (`linear_stale`: the adapter may hold colours the copy never saw; reading the
  hardware DAC disturbs a triplet the guest is writing, which only the reclaim at a stopped guest
  does). The mapping is checked again before every band (a user copy may yield). Host tests:
  `display_capture_system_test.c check_dos_capture` (101h with pitch padding, 111h, 121h, 123h; a
  session that leaves mid-capture; the refusals) and `dosvm_fullscreen_test.inc` (the table: entry
  0 R63 G32 B16 shows 255,130,65 on the six-bit and the eight-bit CLUT; the DAC mask; a running
  update; `linear_stale` → `-EBUSY`; mode 13h → `-EOPNOTSUPP`; after the return → `-EOPNOTSUPP`).

## Round 4 (lead decisions of 2026-11-22 02:41; written 03:06 CET)

### 10. Link maps for the Wine "upper" DLLs (lead decision 1)

- `scripts/win32/wine_upper.py`: every DLL and program of the recipe links with
  `-Wl,-map:<cache>/pe/<stem>.map` (`MAP`, `map_flag`, `map_path`); a link that writes no map
  fails the build. Typelibs (data only) get none.
- Source checked: Wine 10.0 `tools/winegcc/winegcc.c` (the pinned archive, read in place): the
  `-Wl,` parser consumes only its own options (`--image-base`, `--wine-builtin`, `-delayload`,
  ...) and appends every other one to `linker_args` unchanged, the path `-Wl,-timestamp:0`
  already takes. It splits at commas, so `map_flag` refuses a path with commas or blanks.
- The map is a side file of lld-link (MSVC `/MAP` semantics: Microsoft Learn, "/MAP (Generate
  Mapfile)"); the stripped PE is byte-identical with and without it (host test on a real link,
  same flags as the recipe), so the record's PE hashes do not move. The recipe key now includes
  `map`: the first `make upper` after the change rebuilds the set once (the adoption check also
  requires `map` in `build.json`), which the lead runs with fx-sshchk's patch 0047 and then
  re-records `config/wine-upper.json` (`record` copies `map` into `recipe` when present; the
  generated table names it when recorded).
- `LDFLAGS` is unchanged on purpose: `wsh.py`, `wine_help.py` and `wine9_d3d.py` key their caches
  on it, so they are not rebuilt and stay export-only (decision listed in the report).
- `scripts/win32/upper_dlls.py copy_link_map`: the staged copy of each qualified DLL and program
  gets its map beside it, where `scripts/symbol_map.py` looks. `build_image.py` names every image
  source explicitly, so no map enters the image.

### 11. DOS full screens whose picture only the adapter holds (lead decision 2)

Windows behaviour: the Windows 95 DDK describes the VDD reading back the four VGA planes and
handing them to the grabber, which converts them to a device-independent bitmap ("About Virtual
Display Device", https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2812.HTM); the Windows 3.1
VxD reference gives the grabber the adapter state of the VM at the moment of its grab
(`VDD_Get_GrbState`, https://fragglet.github.io/dos-help-files/vdag31qh.hlp/VDD_Get_GrbState.html);
PRINT SCREEN is one of the keys Windows reserves for itself over an MS-DOS program unless its PIF
gives it away (Windows 98 Resource Kit ch. 25, Table 25.2, `psc`/`aps`). The VDD reads the state
back while the VM that owns the display is not running (Microsoft Q75008, already cited by
fx-t30-dosvga and fx-dosvesa).

Implementation (`src/kernel/vm/dosvm_fullscreen.c`, "fx-gamesquit round 4"):
- `snapshot_begin` takes `fullscreen_busy` as the service task (returns, mode sets, VBE services
  and power wait for it as for any display transaction) and refuses a transition with `-EBUSY`.
- `snapshot_park` sets the hold and waits at most `FS_SNAPSHOT_PARK_MS` (100 ms) for the owner's
  checkpoint (`dosvm_fullscreen_checkpoint`: the guest stopped at an exit, its clocks corrected
  for the pause). Nothing is revoked: no `fullscreen_revoked`, the aperture PTEs and the port
  grant stay; `snapshot_end` clears the hold and wakes the VM, and the next switch to its task
  grants the same profile. A guest that does not park in time is refused and resumes.
- VGA modes (`dosvm_fullscreen_vga_snapshot`): a scratch copy of the model, then
  `vga_hardware_snapshot_registers` (the owner read of `capture`: registers, DAC, indexes and
  flip-flop from the adapter in the direct profile; the exact shadow cursors in the filtered
  one), the internal palette only for 16-colour layouts in the direct profile (3C0h is the
  owner's; it reads back only with the display disabled, for 16 reads), then
  `cvga_scanout_bytes` (new, `virtual_vga.c`: every plane byte `cvga_render_row8` reads) limited
  to the pages written since the model last matched the adapter (`collect_dirty` without
  clearing, `dirty_planes`: the return capture's rule), read by `vga_hardware_snapshot_bytes`
  through capture's CPU-plane window, which it restores. Mode 13h reads 16,000 offsets of each
  plane at most, Mode X 320x240 19,200: the minimum for the picture. Text modes are refused
  (their cells need the odd/even transfer, fx-fstext). Rows are rendered after the release.
- 8-bit VBE owners holding the DAC ports (`dosvm_fullscreen_dac_snapshot`): the DAC read of
  `linear_dac_capture` (16-entry slices, the write index restored) into the shot's table only:
  no reclaim, the copy, model and grant stay.
- `display_present.c`: `capture_info` answers 1 when the table must come from the adapter;
  `dos_vga_capture` serves VGA modes (a size query parks too: a register-programmed raster is
  known only to the adapter). One record per shot: `[dosvm] fullscreen_snapshot vm= generation=
  kind=vga|dac ... park_ms= hold_ms= bytes= profile= result=`.

Known limits, shared with the return's capture and Windows 98: a DAC triplet half written at
the park restarts at its index; the latches afterwards hold the last byte read (no standard
latch readback); on an IBM-compatible adapter the attribute flip-flop's data state cannot be read
and is left in its index state (QEMU's std VGA reveals it and it is restored).

Host tests: `dosvm_fullscreen_test.inc test_fullscreen_snapshot` (planar fixtures on the stateful
card: Mode X with a page flip and DAC written on the adapter only, chain-4 13h on the QEMU-like
bus with a half-written attribute pair, mode 12h with the internal palette written on the
adapter only; image equal to the card's own scanout, bytes read exactly the visible bytes of
written pages, registers/indexes kept, model untouched, grant kept, park timeout and transition
refused), `test_fullscreen_vbe` (held DAC: adapter table, mask, write index, no reclaim, park
timeout), `display_capture_system_test.c check_dos_held_dac`, `check_dos_vga`.

### 12. `[win32] module` records for relocated DLLs (lead decision 3)

- `sdk/win32/ldr/loader.c module_record`: a module mapped away from its preferred base (not a
  data file) sends `module check=relocated:<preferred>:<base>:<size> module=<name>`, eight
  lower-case hex digits each (PE/COFF: `ImageBase` is the preferred address, relocations apply
  the difference; Microsoft Learn, "PE Format").
- `src/kernel/proc/win32/diagnostics.c`: the payload is untrusted; the kernel accepts only the
  exact grammar, a page-aligned base whose whole range the caller maps itself (`ua_range`), a
  different preferred base and a non-zero size, at most 64 per process (then one
  `[win32] module pid= suppressed`), and writes
  `[win32] module pid=<pid> name=<dll> preferred=<hex> base=<hex> size=<hex>`.
- `scripts/symbol_map.py`: `profile` applies a pid's records until its `[win32] exit`; an address
  inside resolves against the map's module of that name and size at its preferred base
  (`DLL!symbol @<base>`), or as `<dll>+<rva>` for a DLL the build did not produce;
  `lookup --relocated NAME:PREF:BASE:SIZE`. Documented in `docs/build-and-run.md`.

## Verification

See `build/codex/gamesquit-report.md` (all rounds) for commands and exit codes. QEMU and the trial machine were
not used.
