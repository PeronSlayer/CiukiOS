# fx-w32exports — no "missing export" for period games and installers: complete system DLL export coverage

Trial machine upd7 (2026-11-17 18:13): the Worms Armageddon CD autorun `Setup.now.exe` fails with
`[win32] refuse missing-export pid=15 module=KERNEL32.dll:FlushInstructionCache error=127` ("linked to missing export").
Owner: fixes must be general, not per title. Any import missing from our system DLLs makes a program unloadable.
Required:
1. Inventory: for every system DLL CiukiOS provides (our own sdk/win32/* and the Wine-upper set in config/wine-upper.json:
   kernel32, user32, gdi32, advapi32, shell32, shlwapi, comctl32, comdlg32, ole32, oleaut32, winmm, version, wsock32/ws2_32,
   msvcrt, ddraw/dsound/dinput, opengl32, imm32, ...) compare the exported names/ordinals with Wine 10.0's .spec files and
   with the Windows 98 SE export lists (cite sources), and list what is missing, classified: trivial on x86 / Win98 semantics
   (e.g. FlushInstructionCache -> TRUE, no-op on x86 per Microsoft Learn and Wine kernelbase), stub-with-correct-error
   (SetLastError ERROR_CALL_NOT_IMPLEMENTED where Windows 98 itself lacks the feature), real implementation needed.
2. Implement all trivial and stub classes now, with Windows 98 behaviour; implement the real ones that period games/installers
   commonly import (use import tables of the private game/installer media in legacy/local and of the acceptance fixtures to rank;
   never copy commercial files into tracked paths).
3. A guard test: an import-closure check over every PE in the image (scripts/win32 closure tooling) and over the private media
   when present, failing on any unresolved import of a supported DLL.
4. Host tests for new functions; refresh config/wine-upper.json hashes if Wine-upper DLLs change; regenerate docs/developer-api.md
   if public headers change; kernel_compile.py if kernel files change. No QEMU, no image builds, no commits.
Report: build/codex/fx-w32exports-report.md with the before/after missing counts per DLL.
