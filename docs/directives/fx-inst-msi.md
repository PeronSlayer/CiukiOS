# fx-inst-msi — Windows Installer 1.1/2.0 (MSI) as on Windows 98 SE with InstMsiA 2.0

- **Origin:** fx-instcensus lane 3. **Implementer:** Codex `gpt-6.1-sol`, effort `xhigh`.
- **State:** the kernel refuses `*.msi`, `MSIEXEC.EXE` and `MSI.DLL` by name (`src/kernel/proc/win32/loader.c
  w32_refuse_image_name`, `W32_REFUSE_MSI`, error 120); fx-msi round 1 stayed unmerged. Census: the Windows Installer 2.0
  redistributable for 9x (`instmsia.exe`, IExpress + `msiinst.exe`) does not get past its extractor (see fx-inst-engines).
- **Why it matters:** InstallShield 7+ "Basic MSI", Wise for Windows Installer and many 2001–2004 game installers ship
  `instmsia.exe` + `*.msi`; their `setup.exe` (`ISSetup`/`InstMsi` bootstrap) checks `msi.dll` version via
  `GetFileVersionInfo`/`DllGetVersion` and `HKLM\Software\Microsoft\Windows\CurrentVersion\Installer`.

## Required

1. Port Wine 10.0 `dlls/msi` (msi.dll, the whole engine: database, custom actions DLL/EXE/script types 1/2/17/18/34/50,
   costing, file copy, registry, shortcuts, `RemoveExistingProducts`), `programs/msiexec` and the `msi` COM classes, as
   reused upper DLLs (config/wine-upper.json qualification, as for setupapi/advpack); list every change to upstream.
2. Remove the name refusal; `.msi` association `msiexec /i "%1"` in the registry (Windows 98 SE + InstMsiA 2.0 values).
3. Report Windows Installer 2.0 installed (msi.dll FILEVERSION 2.0.2600.x, the `Installer` key) so `instmsia.exe` and
   bootstrappers skip the engine install; `instmsia.exe` itself completes as an IExpress package without replacing builtins.
4. Install/uninstall through the f5-15A shell surfaces (Add/Remove Programs lists MSI products from the Uninstall key with
   `WindowsInstaller=1`).
5. Host tests with an authored `.msi` (built by the test with Wine's or msitools' table writer, no commercial bytes) and
   the census run of a lawful MSI-based installer (e.g. an MSI redistributable of the period).

## Acceptance

An authored MSI and a lawful period MSI package install and uninstall in the census harness; QEMU `acc-installer-msi`.

Estimate: 3 days.
