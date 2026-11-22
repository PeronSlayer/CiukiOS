# fx-hlacc3 — Half-Life after installation: Start-menu folder, CD-key prompt, intro and play in acc-hl (2026-11-22 15:55)

Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-hlacc3 (branch wt/hlacc3, from the
integration head d4b3f7aa6). No commits, no git commands that change the index or history, no QEMU runs and no image
builds (the lead runs every QEMU case and reports back). Never print, log, commit or copy the Half-Life CD key
(legacy/local/halflife/cdkey in the main checkout): it is the owner's private data.

## Evidence (QEMU acc-hl-gl on the 1 GiB image abe8a730, integration 4358a6ec1)

Run directory: /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/test-runs/acc-hl/c68b3d46 (serial.log,
result.json, screens screen-*.ppm, qmp.log). Read-only: do not delete or modify it.
- The installation now completes: Welcome, licence, destination, copy, Sierra Utility and DirectX messages, files
  hl.exe and hw.dll on disk, engine exit.
- Step menu-refresh opened Start > Programs (screen-23-hl-start-programs): NO Sierra / Half-Life folder, although the
  IS5 engine told the user "Il programma di setup ha messo le Utility Sierra nel vostro menu Avvio". hl-start
  therefore timed out; the Run-dialog fallback started C:\SIERRA\Half-Life\hl.exe (pid 16).
- hl.exe then showed its own prompt "Inserire il codice di autenticazione riportato sulla confezione di HalfLife"
  (screen-28-fail) and spent ~70 % user CPU waiting; the case waited for the intro AVI window and failed (hl-intro).
- The disk check lists only the first 20 Start-menu links (all system ones) and reports menu_link_ok False: the listing
  is truncated, so it cannot say whether a Half-Life link exists anywhere.

The lead converted that run's overlay to a raw image with Half-Life installed:
/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/hw/ciukios-test1024-hl.img (sha256 985cb1379ffd9cf7...). Use it
read-only (host FAT32 tools of the repository, mtools, or a copy under build/ in your worktree; never /tmp) to see
where the installer wrote its shortcuts, its registry data (system/user hives) and its INI files.

## Work

1. Start-menu folder (real OS defect unless proven otherwise). Find how the IS5 engine (_INS5576._MP / ISRT) creates
   its program folder and shortcuts on Windows 98 (DDE to Progman "CreateGroup/AddItem" answered by Explorer,
   IShellLink + IPersistFile, or SHGetSpecialFolderLocation(CSIDL_PROGRAMS / CSIDL_COMMON_PROGRAMS) + file writes),
   research the upstream behaviour (Microsoft docs, Wine shell32/dde sources, InstallShield 5 documentation) and trace
   what happened here: which calls the engine made, which path they resolved to, whether the files exist on the
   converted image, and why the CiukiOS Start menu does not show them. Fix the cause completely for every installer
   that uses the same path (all Win98 Start-menu locations: per-user profile, All Users / common, C:\WINDOWS\Start Menu,
   folders created while the desktop runs must appear without a re-logon, as Explorer does on shell change
   notifications). Host tests that fail on the old code.
2. Disk check of acc-hl: list every Start-menu link (no 20-entry truncation, or filter for the game), and report the
   Half-Life link it found and its target.
3. CD-key prompt. Half-Life asks for its CD key on the first run. Add to the acceptance runner a private-input action:
   the case names a secret file (legacy/local/halflife/cdkey, path relative to the main checkout's legacy/local/),
   the runner reads it at run time and types it with QMP, and the value never appears in qmp.log, serial captures,
   result.json, summaries, screenshots taken after typing, exceptions or test output (redact the QMP log line, take
   no screendump while the field shows it, unit tests proving the redaction with a fake key). If the file is
   missing the step ends NOT_RUN with a clear reason. Use it in acc-hl-gl and acc-hl-play: wait for the prompt
   (find the record hl.exe produces for it in serial.log: window/dialog creation), type the key, confirm.
4. Then the rest of the play part (intro AVI window, OpenGL default, lease, window show, New Game): check the steps
   against what hl.exe really does after the key prompt (Valve's order: key prompt, then intro videos, then the
   menu) and make acc-hl-play start from the converted image above (its description says overlay of acc-hl-install:
   make the image path a case parameter so the lead can run it on ciukios-test1024-hl.img).
5. Host suites for everything you touch (acceptance runner self-tests, shell/desktop, win32 shell32/dde as touched,
   native-layout classification of your files). Report build/codex/fx-hlacc3-report.md with: cause of the missing
   folder, fix, the exact commands the lead runs in QEMU (acc-hl-play on the converted image first, then acc-hl-gl
   complete), and what each new step expects.

## Lead decisions on round 1 and QEMU evidence (2026-11-22 17:50) — round 2

Round 1 committed (77bb8d1e8) and merged (cc56dc839). The canonical build of the integration is blocked by the kernel
boot-map guard (separate lane fx-bootmap), so acc-hl-gl with the kernel fix has not run yet.

QEMU acc-hl-play on build/hw/ciukios-test1024-hl.img (run 802cca85, runner from the integration tree, kernel of that
image = before your fix): hl-start FAIL as expected (no shortcut on that image), Run fallback started hl.exe (pid 12);
the CD-key dialog (#32770 with ODBorderlessEdit/Edit) appeared, was filled and closed; intro input passed; then the
HalfLifeLauncher window (hwnd 1032, DirectDraw 640x480 menu: Nuovo gioco, Percorso addestramento, Configurazione, Carica
gioco, Multigiocatore, Visualizza testo readme, Preview, Esci — screen-21-fail.ppm in
/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/test-runs/acc-hl/802cca85) was on screen and correct, but the
case waited for `[win32] window pid=<<hl>> ... event=show title="Half-Life" class="Half-Life"` without choosing
"Nuovo gioco" first, and failed at hl-window after 180 s. The disk check of that run reported hl.exe=missing,
hw.dll=missing, menu links 0: it inspected the --image path, not the case's base_image.
1. acc-hl-gl and acc-hl-play: after the launcher menu appears (HalfLifeLauncher create/show record), choose "Nuovo gioco"
   the way a user does (find what the launcher accepts: mouse click on the item at its position in the 640x480 lease,
   or keyboard), then the difficulty choice if the launcher asks, then wait for the engine window and continue with
   the GL/lease/New Game assertions. Base every step on records hl.exe really produces (read 802cca85/serial.log).
2. The disk check reads the disk the case actually ran on (base_image when set).
3. Deleting/renaming/writing a running EXE or loaded DLL through Win32 returns ERROR_ACCESS_DENIED (5), as Windows 98
   ("Access is denied ... file may be in use") and NT both report it; ERROR_SHARING_VIOLATION (32) stays for real
   share-mode conflicts. DOS/Win16/native codes as in round 1. Update tests.
4. CiukiOS built-in system DLLs stay unprotected (updates and SSH copies replace them): accepted. Cancelling the
   finish-page hl.exe at its key prompt: accepted.
5. Measure _ISDEL's retry loop on the host model: if it spins without sleeping, make sure the kernel's answer to its
   failing delete does not turn the loop into a CPU hog (Windows 98 returns at once too; check what _ISDEL itself does
   between retries in its code) and report the CPU share it would take on the T23.
6. Rerun the runner self-tests, acceptance validate, fs/is5hl, win32 kernel_core and file-API suites; report the exact
   QEMU commands again.

## Lead decisions on round 2 and QEMU evidence (2026-11-22 18:15) — round 3

Round 2 committed (516bb0bf3, not yet merged). Decisions: follow the NT FAT driver (fastfat): delete of a running image
ERROR_ACCESS_DENIED (5), open for write ERROR_SHARING_VIOLATION (32), rename of the running image itself allowed
(refused only when it is the target being replaced); DOS/Win16/native codes follow the same three cases. Alt+N fallback
counts as pass with a logged notice.

QEMU acc-hl-play with your round-2 steps (run 9850381e, evidence in this worktree's build/test-runs/acc-hl/9850381e):
key prompt, intro, launcher menu, "Nuovo gioco" and the difficulty page (screen-21-hl-difficulty) all work. After the
difficulty choice Half-Life shows "Inserire il CD di Half-Life" (screen-23-fail) although the case inserted
private-hl/hl.iso (QMP blockdev-change-medium) and the kernel mounted it as D: ([optical] bind ... drive=D
reason=mounted; caps audio_play=1 cdda_read=0). So Half-Life's CD check fails on CiukiOS: the trial machine check
(games.hl) only reaches the menu, so New Game may fail there too with the owner's real CD.
1. Find exactly how this hl.exe/launcher (and hw.dll/sw.dll if they check) decides the CD is present: trace its calls
   (GetLogicalDrives, GetDriveType, GetVolumeInformation label/serial, FindFirstFile/CreateFile of a CD file, MCI
   cdaudio status/TOC, DeviceIoControl, registry CD path from the installer) in serial.log and with the host model,
   disassembling only locally (never commit or copy the binaries). Compare with the original CD's metadata (label,
   serial, file tree, audio tracks) and with how private-hl/hl.iso was generated (xorriso: label HALFLIFE, data only?).
2. Fix the cause where it is: in CiukiOS (API result differing from Windows 98: drive type, label, serial, MCI TOC with
   audio tracks, file paths/case) for every program that checks its CD the same way, and/or in the test medium
   (generate it as the original disc: same label, serial if checked, the audio tracks as a mixed-mode CUE/BIN if the
   check or the game's music needs them; private, never committed). Host tests for the OS part.
3. Then the steps after the CD check up to the in-game frame (GL provider, lease, window show, New Game started),
   based on records hl.exe really produces.
4. Rerun runner self-tests, acceptance validate, fs/is5hl, win32 file/MCI suites; report the QEMU commands.
