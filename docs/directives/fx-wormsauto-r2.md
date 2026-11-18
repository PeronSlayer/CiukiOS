# fx-wormsauto round 2 — Worms Armageddon CD install end to end (owner, upd12)
Round 1 is merged (IE 5.00.2614.3500 facts, USER32 foreign windows). Report: build/codex/fx-wormsauto-report.md.
Private CD at /home/peronslayer/Desktop/CiukiOS/legacy/local/worms-cd/full (read in place, never tracked).
Use the H1 harness (tests/host/win32/installers/census.py; the H1 DESK_ACCESS_PUBLISH fix from fx-instcensus is merged).
1. Setup.now.exe form: fix the unpainted black band below the buttons in the class (WM_ERASEBKGND/class brush of VB
   ThunderRT5Form, client painting); before/after frames.
2. Shockwave: run SONOW\sw\swsetup.exe in H1, make it install as on Windows 98 (installer family, swflash.ocx
   DllRegisterServer, files in C:\WINDOWS\SYSTEM\Macromed); then the PreLoad check passes and setupmm.ex_ (the Team17 menu,
   possibly hosting the Flash control) starts and renders; implement what OLE in-place activation needs (Wine 10.0) or show
   with evidence where it stops.
3. Window directory owner field (wire change, ABI-oracle rows one field per line): GetWindow(GW_OWNER)/first child across
   processes.
4. D:\Setup.exe (Team17 launcher) reaches install.exe and the IS5 engine in H1 as far as possible.
Host tests for each; no QEMU, no image builds, no git commits. Report round 2 in build/codex/fx-wormsauto-report.md.
