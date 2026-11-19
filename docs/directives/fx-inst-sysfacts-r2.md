# fx-inst-sysfacts round 2 (upd12)
Lane 1 is merged. Finish its open list, following Wine 10.0, with tests:
GDI32 graphics-mode and world-transform functions, GetEnhMetaFileA, GetICMProfileA; USER32 CharNextExA, DrawAnimatedRects;
WINSPOOL GetPrinterDriverDirectoryA and the Delete* printer functions. Check whether the uninstaller fixture's wininit.ini
extra-line failure also fails on the integration branch and fix it. No QEMU, no image builds, no git commits.
Report round 2 in build/codex/fx-instcensus-report.md.
