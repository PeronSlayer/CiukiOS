# fx-joliet83 — 8.3 short names for long CD names (GetShortPathName, DOS and 16-bit programs on CDs)

Gap 6 of fx-installcompat: the ISO 9660 driver (src/kernel/fs/iso9660.c) generates no short names for long Joliet / Rock
Ridge names, so GetShortPathNameA on a CD path fails or returns the long name, and DOS / Win16 programs cannot open long-named
files on CDs. Windows 9x CDFS exposes the ISO 9660 primary-volume 8.3 names to short-name callers (the PVD directory records
are the short names; Joliet SVD gives the long ones) — research and cite (ECMA-119, Joliet spec, Microsoft CDFS behaviour,
Linux isofs `map=`/`nojoliet`). Implement: short name = the matching ISO 9660 primary name of the same extent; a generated
~n alias only when no PVD record exists; GetShortPathName/FindFirstFile cAlternateFileName/DOS INT 21h lookups consistent.
Host tests with mkisofs/xorriso-built images (Joliet + PVD) failing on the old code. No QEMU, no image builds, no commits.
Report: build/codex/fx-joliet83-report.md.
