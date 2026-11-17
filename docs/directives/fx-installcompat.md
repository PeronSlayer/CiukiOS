# fx-installcompat — installers of any period game work: audit and general fixes (no per-title microfixes)

Owner 2026-11-17 11:27: after the Worms Armageddon failure, "avrò problemi anche con altri giochi random che voglio
provare a installare? Le soluzioni non devono essere microfix ma fix generalizzati per un completo funzionamento".

Worms case (fixed narrowly in c2ef91ee4): the CD's PE SETUP.EXE sets lpCurrentDirectory to INSTALL\ and runs the 16-bit
InstallShield 5 stub by bare name `install.exe`; the kernel IS5 redirect (src/kernel/proc/win32/is5boot.h) passes argv[0]
verbatim to our substitute bootstrap `sdk/win32/is5boot`, which required an absolute path and failed with 193, showing the
wrong message. Note docs/design/win16-subsystem-contract.md: installer substitution "MUST NOT replace either the Worms
or IS3 original execution gate" — a real NE environment exists in sdk/win16 (fx-bc-w16c/w16rt/w16ui/w16r7 merged).

Part 1 — audit (deliverable first, in the report, then implement in this lane what is within reach):
a. Process creation semantics end to end against Windows 98/XP (cite Microsoft Learn CreateProcess, WinExec,
   ShellExecute(Ex), LoadModule, the search order, lpCurrentDirectory, quoting rules, PATHEXT-less .exe appending,
   16-bit WinExec from NE, DOS EXEC from a Win32 parent, command.com /c): kernel spawn (src/kernel/proc/spawn.c,
   win32 personality, is5 redirect), kernel32 CreateProcess/WinExec/ShellExecute in sdk/win32, Win16 KERNEL.WinExec,
   DOS 4B00 from Win32. List every divergence and fix them in one place each (relative argv[0], cwd inheritance,
   quoting, missing extension, long/short names, CD paths).
b. Installer technology matrix for 1995-2005 games: InstallShield 3 (16-bit), 5.x (16-bit stub + _INST32I engine),
   5.5/6.x/7 (32-bit IKernel/DCOM), InstallShield Express, Wise 16/32, Inno Setup, NSIS, Windows Installer (MSI 1.x/2.0),
   Microsoft ACME setup, Setup Factory, Ghost, self-extracting CAB/ZIP, DirectX redistributable DXSETUP, autorun
   launchers (VB5/VB6, MFC, Director). For each: what CiukiOS does today (real execution / substitution / unsupported),
   evidence (existing fixtures, acceptance cases f5-15a/f5-15b/f5-15c, IS5 bootstrap, Win16), and the gap.
c. Decide (with the contract) whether IS5 16-bit stubs must run on the real Win16 environment instead of the is5boot
   substitute; if the Win16 path can run them, make it the primary path and keep is5boot only as a documented fallback.
Part 2 — implement the general fixes from (a) and the highest-impact gaps from (b)/(c) with host tests that fail on the
old code; propose QEMU acceptance additions (fixtures without commercial payloads in tracked files; private originals in
legacy/local only) so every installer family has an automated case. No QEMU, no image builds, no commits.
Report: build/codex/fx-installcompat-report.md with the matrix, decisions, what was fixed, what remains (ordered).
