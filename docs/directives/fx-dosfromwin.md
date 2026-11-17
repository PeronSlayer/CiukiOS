# fx-dosfromwin — DOS programs started from Windows programs (installers, launchers) run like Windows 98

Gap 1 of fx-installcompat (docs/validation/fx-installcompat.md): DOS programs (MZ EXE without a PE/NE header, .COM,
.BAT, .PIF, `command.com /c ...`) started from a Win32 or Win16 caller (CreateProcess, WinExec, ShellExecute, system(),
LoadModule) are refused with error 193. Period installers and autoruns do this (batch post-install steps, DOS setup
helpers, DOS4GW games launched from a Windows autorun).
Windows 98 behaviour (research and cite: Win98 Resource Kit — `build/rskt/` in the main tree, Microsoft Learn CreateProcess
"To run a batch file", WinOldAp / conagent, PIF settings, KB articles): the program runs in a DOS VM window owned by the
caller's session, with a process handle the caller can wait on (WaitForSingleObject, GetExitCodeProcess with the DOS exit
code), environment and current directory inherited, PIF/`_DEFAULT.PIF` settings applied, the window closing on exit
when "Close on exit" is set. Implement it on the existing DOS VM (dosvm) and the desktop's DOS window launch: one path in the
kernel spawn for all callers, the exit code propagated, stdout redirection for console callers where Windows supports it.
Host tests for each caller kind (failing on the old code); proposed QEMU cases. No QEMU, no image builds, no commits.
Report: build/codex/fx-dosfromwin-report.md.
