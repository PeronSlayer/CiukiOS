# XCDROM 2.2 (Startup Disk IDE CD-ROM driver)

`xcdrom22.zip` is the unmodified XCDROM 2.2 distribution by Jack R. Ellis:
the DOS CD-ROM device driver `XCDROM.SYS`, its complete NASM source
`XCDROM.ASM`, `XCDMSGS.ENG`, `XCDROM.BAT`, the manual `README.TXT` and the
GNU General Public License version 2 (`GNU_GPL.TXT`). `COPYING` is that
`GNU_GPL.TXT`, extracted byte for byte.

| Item | Value |
| --- | --- |
| Upstream URL | <https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/dos/cdrom/xcdrom/xcdrom22.zip> |
| Archive SHA-256 | `16d0b22bb687012bb48e098da2479ff5ee0d9a7643d4cb9ecd73b8502d2b0ddc` (39605 bytes) |
| `XCDROM.SYS` SHA-256 | `5844fe7693be8659582d8829e60bc93bbf0b9fd32d97e150dccddaf8d0dfdb3d` |
| `XCDROM.ASM` SHA-256 | `12a5a7663ce2787e3a5702219696fde0c010c24492e76ccbc3d9ba719047ae79` |
| Licence | GPL-2.0 (`GNU_GPL.TXT`); the FreeDOS 1.0 package record [`xcdroms.lsm`](https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.0/pkgs/xcdroms.lsm) gives `Copying-policy: GPL`, version 2.2 |

Checked 2026-12-19: the archive downloaded from the URL above has the SHA-256
above, the same bytes the Startup Disk used before (fx-bc-cp). FreeDOS 1.3
ships no XCDROM package (its CD driver is UDVD2), so this is the upstream
release archive rather than a FreeDOS 1.3 package.

The owner's private driver pack holds the same bytes as
`third_party/drivers/xcdrom.zip`. That copy stays private and unchanged; the
release audit admits this public archive only through its explicit
`private_duplicates` row in `config/release-sources.json` (fx-relaudit
round 3, `docs/release-process.md`).

`third_party/freedos/1.3/RESCUE.json` pins the archive and the members the
image build installs: `scripts/build_image.py` (`startup_disk_payloads`)
copies `XCDROM.SYS` to `/System/Rescue` and adds `README.TXT` and
`GNU_GPL.TXT` to `/System/Rescue/CDNOTICE.TXT`. The Control Panel's Startup
Disk writes both files to the diskette. The whole archive, with its source,
is in the unified DOS corresponding-source bundle (`UNIDOS.TXZ`,
`scripts/unified_dos.py`).
