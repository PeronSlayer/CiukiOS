# fx-instcensus — every 1996–2004 game installer family works (census + plan + first wave), owner 2026-11-18 11:56

Owner, angry: "dobbiamo implementare tutto completamente … voglio che anche altri giochi si installino". Not a Worms
microfix: a complete, family-by-family Windows 98–compatible installer platform. Branch wt/instcensus from the integration
branch. AGENTS.md rules: research Windows 98 behaviour first, complete features, no microfixes, all licences allowed, no
commercial payloads in tracked files.

## Phase A — census (deliver first, within ~1 hour, as build/codex/fx-instcensus-plan.md)
1. Installer families used by games 1996–2004 and what each needs from the OS, with sources:
   - InstallShield 3 (16-bit `_INST16`, DDEML, WIN87EM), 5, 5.5, 6 and 7 (IKernel COM, the `_ISDEL` and `_ISREG` registration);
   - InstallShield Express;
   - Wise Installation System (`WISE0001.EXE` style, Win16 and Win32);
   - Microsoft ACME Setup and the MS Setup Toolkit (`setup.lst`, `_MSSETUP.EXE`);
   - Windows Installer 1.x and 2.0 (MSI);
   - Inno Setup;
   - NSIS;
   - Setup Factory;
   - Ghost and Gentee installers;
   - self-extracting CAB and ZIP (IExpress, WinZip SE);
   - custom VB5/VB6 or Delphi autorun menus;
   - DirectX redistributable `DXSETUP` and `DSETUP`;
   - DirectX version checks.
2. The system facts these installers probe on Windows 98 SE, each with the values Windows 98 SE reports:
   - registry keys: IE version, DirectX version, Common Controls/ComCtl32 and Shell32 versions, `MSVCRT`, MFC and VB runtimes;
   - `GetVersionEx` and file version resources;
   - free disk space APIs (including `GetDiskFreeSpaceEx` behaviour above 2 GB);
   - drive types and CD detection, autorun, the `RunOnce`/`wininit.ini` reboot paths, DDE to Program Manager (`progman` groups);
   - shortcuts (IShellLink), uninstall registration;
   - fonts, temp-folder rules and 8.3 names;
   - long file name handling on CD (Joliet/ISO).
3. **Measure CiukiOS today** for each family:
   - Use real redistributable installers you can download legally: shareware and demo game installers of the era, public freeware built with each family (Inno, NSIS, Wise, IS demos, MSI redistributables such as InstMsiA.exe), and the DirectX 7/8/9 redist. Put them under `legacy/local/installers/` (private, never tracked), each in its own directory. Treat them as untracked data and never run their code on the host; run them only through the CiukiOS host harnesses (`tests/host/win32`, `tests/host/win16`) as the earlier installer lanes did.
   - Also use the owner's private media already present: `legacy/local/worms-cd/full` and `legacy/local/win32-play`.
   - For each family, record how far it gets in the harness and the first blocker, with an evidence line.
   - Existing docs and directives to build on: `docs/design/installshield5-bootstrap.md`, `docs/design/cd-setup-plan.md`, `docs/directives/f5-15*`, `fx-is5boot`, `fx-is5win16b`, `fx-installcompat`.
4. **Plan:** a prioritised list of implementation lanes (one per coherent subsystem, not per game). For each lane give scope, acceptance (which real installers must complete in the harness and on QEMU), the files and areas involved, and an estimate. Write each lane as a ready directive in `docs/directives/fx-inst-<name>.md`.

## Phase B — first wave (continue right after A)
Implement the highest-value lane that does not overlap the Worms lane (fx-wormsauto, which owns Setup.now and VB5 autorun
rendering, the IE/Shockwave presence checks and the IS5 install.exe chain). Good candidates:
- Windows 98 SE system facts in the registry and version resources (IE 5.0, DirectX 7.0a/8.1 as CiukiOS provides,
  ComCtl32 5.81, Shell32 4.72), coordinated with fx-wormsauto through the report;
- MSI;
- Inno, NSIS and Wise;
- the InstallShield 6/7 IKernel path.

Host tests for every fix, with real installers where possible.

## Limits
- Heavy work runs under `systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G` with `nice -n 10`. Never run suites in `/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L`.
- No QEMU, no image builds, no git commits.
- Report to `build/codex/fx-instcensus-report.md` and send the plan as soon as Phase A is done.
