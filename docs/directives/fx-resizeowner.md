# fx-resizeowner — a resized C: must keep the OWNER store, accounts and logon working

QEMU acc-disk-resize (2026-11-17 02:00, head c4be50bc5): D: moved online, C: 512 MiB -> 1023 MiB at the next start,
all file hashes intact, then `[owner] store unavailable ... error=-5`, `[accounts] open refused; every request is
answered with EIO`, `[logon] screen unavailable`: lockout after a successful resize.
Required:
1. Find the step returning -EIO and why (stores/fingerprints bound to cluster numbers, LBAs, geometry).
2. Audit the whole class on C: (crash recorder, loader fingerprints, update identity, DOS images/stamps, pager file,
   hives, Setup/OTA records, ScanDisk state) and list each binding.
3. Fix so a resize keeps every one valid: layout-independent keys where the design allows, otherwise remap inside the
   resize journal (power loss old-or-new). Document in docs/validation/fx-diskresize.md.
4. Host tests: provisioned OWNER store + accounts, resize, store and accounts open; power cuts per phase.
5. No QEMU, no image builds, no commits. Report build/codex/fx-resizeowner-report.md.
