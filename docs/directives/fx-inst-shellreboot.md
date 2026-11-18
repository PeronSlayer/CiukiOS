# fx-inst-shellreboot — what installers do to the shell and at restart, audited family by family

- **Origin:** fx-instcensus lane 7. **Implementer:** Codex `gpt-6.1-sol`, effort `high`. Builds on f5-15A (shell
  surfaces), f5-07B (virtual restart, `WININIT.INI`, `RunOnce`), fx-joliet83 (CD 8.3 aliases), fx-accuninst (uninstall).
- **Windows 98 SE behaviour to match (Platform SDK / KB):** Program Manager DDE groups mapped to Start menu folders
  (shell's `progman` DDE server), `IShellLinkA`/`IPersistFile::Save`, `SHChangeNotify`, the Uninstall key
  (`DisplayName`, `UninstallString`, `DisplayIcon`), `SharedDLLs` reference counts, `AddFontResource` + the `Fonts` key and
  `WM_FONTCHANGE`, `MoveFileEx(MOVEFILE_DELAY_UNTIL_REBOOT)` failing on 9x so installers write `WININIT.INI [rename]`,
  `RunOnce`/`RunOnceEx`/`RunServicesOnce`, `ExitWindowsEx(EWX_REBOOT)`, `GetDriveType`/`GetVolumeInformation` of CD drives,
  `autorun.inf` `open=`/`icon=`, multi-disc prompts (`Disk2` label checks), temp-folder rules (`GetTempPath` 8.3 form with
  trailing backslash, the profile `Local Settings\Temp`), `GetDiskFreeSpace` capped at 2 GB and `GetDiskFreeSpaceEx` exact.
- **Required:** for every census family, record which of these calls it makes (H1 trace) and check CiukiOS's answer
  against the Windows 98 SE value; fix every divergence once, with a host test; add the missing cases to
  `tests/host/win32/installers/` fixtures (authored, no commercial bytes).
- **Acceptance:** each completed census install has its Start menu group, Uninstall entry, working uninstaller and, where it
  asks, a processed restart; QEMU `acc-installer-restart` and `acc-installer-progman`.

Estimate: 1.5 days.
