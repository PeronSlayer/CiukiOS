# fx-wormsinst — Worms CD installer stops part way (owner 2026-11-18 22:55, upd12a 6bb6c059)

The owner cannot install Worms on upd12a: "the installer stops". Earlier lanes: fx-wormsauto(-r2), fx-wormsw16,
fx-is5hl, fx-installcompat (Team17 menu `D:\Setup.exe`, IS5 16-bit `install.exe` chain, IE engine for the "Sold Out"
menu). Evidence: the T23 logs of the session in `legacy/local/physical/hl-upd12a-2242/ciuki-logs-close.txt` (and
earlier `worms-upd11-1157.log`, `hlworms-upd11-1148.log`), read in place, never copied into tracked files; the
lead adds a dedicated Worms log when the owner retries.

Required: find where the installer stops on the real machine from the log, reproduce it on the host (the owner's
Worms CD image or files under legacy/local/ if present; otherwise the authored fixtures), fix the whole class (every
step of the chain: autorun menu, setup.exe, 16-bit InstallShield, file copy, registry, shortcuts, DirectX check, end
dialog), and prove a completed install end to end on the host. Compare with Windows 98 behaviour (the Resource Kit
text in build/rskt). Report build/codex/fx-wormsinst-report.md with the exact T23 records to check.
