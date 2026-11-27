# fx-is5win16 — original InstallShield 5 16-bit stubs run on the real Win16 environment (is5boot becomes fallback)

Gap 2 of fx-installcompat: the Win16 contract (docs/design/win16-subsystem-contract.md) requires the original IS5 stub to
execute ("installer substitution MUST NOT replace the Worms or IS3 original execution gate"). Today the kernel redirects
IS5 stubs to the substitute sdk/win32/is5boot. Checked against the Worms Armageddon CD stub and its _SETUP.DLL: 23 of 166
static imports are unresolved in sdk/win16 (DrawText, IsDialogMessage, ExtTextOut, AnsiNext/AnsiUpper, SetErrorMode,
GetFreeSpace, ...). Private originals for host tracing: /home/peronslayer/Desktop/CiukiOS/legacy/local/worms-cd/
(Install.exe, _setup.dll, SETUP.INI; never copy into tracked paths; tests use synthetic NE fixtures).
Required: implement the missing KERNEL/USER/GDI exports with Windows 3.1/95 semantics following Wine's 16-bit modules
(krnl386.exe16, user.exe16, gdi.exe16 — port behaviour, cite files/versions), run the stub to its hand-off to the 32-bit
engine in a host trace, then make the Win16 host the primary path for IS5 stubs with is5boot as a logged fallback when an
import is still missing (`[win32] is5 path=win16|fallback reason=...`). Also check the Win16 search order against a
Windows 3.1 primary source (fx-installcompat gap 8). Host tests failing on the old code; proposed QEMU case with the
Worms CD on the trial machine. No QEMU, no image builds, no commits. Report: build/codex/fx-is5win16-report.md.
