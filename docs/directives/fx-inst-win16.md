# fx-inst-win16 — 16-bit installer families on the Win16 host: InstallShield 3, Wise 16, MS Setup Toolkit/ACME, 16-bit SFX

- **Origin:** fx-instcensus lane 6. **Implementer:** Codex `gpt-6.1-sol`, effort `xhigh`. Coordinate with fx-wormsauto and
  fx-wormsw16, which own the IS5 16-bit `install.exe` chain on the same Win16 host: no edits to `is5boot` or the IS5
  admission; shared Win16 exports are added once (KERNEL/USER/GDI/SHELL/DDEML/WIN87EM/LZEXPAND/VER).
- **Families:** InstallShield 3 (`SETUP.EXE` NE + `_INST16.EX_`/`_SETUP.LIB`, `_ISDEL`, DDEML to Program Manager, WIN87EM
  floating point), Wise 16-bit (`WISE0001` NE engine), Microsoft Setup Toolkit (`SETUP.EXE` + `_MSSETUP.EXE`, `SETUP.LST`,
  `MSCOMSTF/MSDETSTF/MSINSSTF/MSUILSTF/MSSHLSTF.DLL`, VB3/VB4-16 setup1) and ACME 16-bit, PKSFX/WinZip 16-bit self-extractors.
- **Samples:** `legacy/local/installers/ar30-16` (`AR16E30.EXE`, InstallShield 3 16-bit self-extractor), the f5-15B
  `NFS2SEA.EXE` (NE, ZIP payload); more lawful 1996–1997 shareware setups to be added with receipts.

## Required

1. Static closure (`scripts/win16/closure.py`) and a dynamic host trace (`tests/host/win16` host) for each sample; implement
   the missing exports following Wine 10.0 `krnl386.exe16`, `user.exe16`, `gdi.exe16`, `ddeml.dll16`, `win87em.dll16`,
   `lzexpand.dll16`, `ver.dll16`, `shell.dll16` semantics (cite file and version for each).
2. Program Manager DDE (`[CreateGroup]`, `[AddItem]`, `[ShowGroup]`, `[DeleteGroup]`) from a Win16 client lands in the
   CiukiOS Start menu as the 32-bit path does (f5-07B), `WIN.INI`/`SYSTEM.INI` profile edits, `VER.DLL` `VerInstallFile`.
3. Each sample to a completed install on the host; NE stubs that hand off to 32-bit engines (`WinExec` of a PE) keep the
   fx-installcompat semantics.

## Acceptance

`is3-16` and one Wise16 and one MS Setup Toolkit installer complete on the Win16 host; QEMU `acc-installer-is3`.

Estimate: 3 days.
