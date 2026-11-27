# Startup Disk FAT32 checker

The upstream GPL DOSFSCK source is kept unmodified under `upstream/`.
`UPSTREAM.json` records immutable transport provenance and hashes. The
separate `port/` patch and adapter support the pinned Open Watcom compiler
and its self-contained CauseWay extender, plus host file-backed repair.

Run `python3 scripts/rescue_fsck.py` to build only the DOS utility. The normal
image recipe installs that program among the runtime Startup Disk inputs.
This does not build an OS image or restore the retired floppy profile.
The unified DOS corresponding-source bundle includes this entire directory
and the build recipe. Original authors, license and changes are in NOTICE.txt.

The host fixture uses the canonical FAT32 geometry on an independent sparse
volume, injects consistency defects, repairs through this engine and checks
with independent dosfstools/mtools. Neither host evidence nor DOSBox file
access qualifies BIOS boot or physical-disk I/O. Those remain lead checks.
