# fx-usbstick — a 64 GB USB stick inserted on the trial machine was never read (2026-11-22)

Owner, 2026-11-22 00:44: "quando ho inserito una chiavetta da 64gb non me l'ha letta". Logs (private, read in place):
/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/t23-20261122/BOOT2.LOG (boot 57), BOOT1.LOG (boot 58, away from
the lab), BOOT.LOG (boot 59). In all three the only USB records are the boot-time enumeration of the three UHCI
controllers (the Logitech receiver 046d:c52b on usb-45xx port 1, port 2 empty): NO port connect/status event appears
after boot, so the inserted stick was never even seen (hot-plug), let alone bound by src/kernel/usb/usb_storage.c.
The stick's file system is unknown; a 64 GB stick ships formatted exFAT (FAT32 only if reformatted).
Area method, Windows 98 behaviour (and Windows 98 SE/ME's USB mass storage). Model claude-opus-5-5, effort xhigh
(kernel). Base wt/beta-img53L (dc66d4e46). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-usbstick. No commits, no QEMU, no
image builds. Driver rules (AGENTS.md): copy the working sequences of Linux (uhci-hcd root-hub polling, usb-storage,
the SCSI layer) and record the source file and version.

1. **Hot-plug:** UHCI has no root-hub change interrupt; Linux polls the root hub (uhci-hcd rh timer, 250 ms while
   ports are idle; hub_events). Find why CiukiOS never reports a status change after boot on the T23's ICH3-M UHCI
   controllers (polling never armed, stopped after enumeration, suspended ports, the legacy-support handoff, a lock)
   and make insertion and removal of any device work at any time, with the same records as at boot. Also hubs.
2. **Mass storage end to end:** bind (bulk-only transport, SCSI INQUIRY/TEST UNIT READY/READ CAPACITY(10) and (16)
   when needed, MODE SENSE, REQUEST SENSE retries as Linux usb-storage and the unusual-devices quirks), full-speed
   transfers on UHCI for USB 2.0 sticks, partition table (MBR and GPT protective), volume mount with a drive letter,
   AutoPlay prompt, Files/My Computer showing it, safe removal ("Remove Hardware"/eject) and surprise removal without
   corrupting the cache. Large sticks (64 GB and more).
3. **File systems on removable media:** FAT12/16/32 of any size, and **exFAT** — a 64 GB stick is exFAT out of the box.
   Windows 98 cannot read exFAT, but CiukiOS must read the media its users plug in: port the Linux exfat driver
   (fs/exfat, the version the tree pins for other Linux code or the current stable one; state it) as a whole behind
   the VFS, read and write, with fsck-clean writes (host tests against exfatprogs-made images if available on the host,
   otherwise fixtures built by the port's own mkfs logic) — never a hand-made exFAT. NTFS sticks: read through the
   existing NTFS read-only path.
4. Host tests for each stage (a USB device model on the host for hot-plug and BOT), suites green (USB, storage, fs,
   desktop AutoPlay/Files touched), docs/validation/fx-usbstick.md, report build/codex/fx-usbstick-report.md with the
   trial-machine checks (insert at desktop, at boot, remove, copy a file each way, exFAT and FAT32 sticks).

## Lead decisions on round 1 (2026-11-22 04:38) — round 2

Round 1 committed on wt/usbstick (a0a4af520).
1. Re-pin exFAT to the latest 6.12.y (the damaged-media hardening fixes), still whole and unmodified.
2. Directories of any size must list (Windows has no 512-entry limit): fix the limit for exFAT and NTFS (and wherever
   the VFS readdir path caps it), host tests with 10,000-entry folders.
3. Removable volumes: write data back after a short quiet period (Windows XP's "Optimize for quick removal" default
   for removable media), so a stick pulled without Safely Remove is clean in the common case; exFAT's dirty flag
   cleared by that sync.
4. Card readers with no card show their letter as Windows 98 does (removable drive with no media; "Please insert a disk").
5. Port Linux's block-0 read before MODE SENSE and update the asserted command counts; port the setup functions the 86
   quirk entries call; support 4 KiB-sector USB disks as Linux does.
6. The hot-plug root cause stays open until the next trial; keep the records you added and make sure fx-hangdiag2's
   soft-lockup report would name a USB worker stuck in a wait.
7. Suites green, report with the trial checks.

## Lead decisions on round 2 (2026-11-22 09:39) — round 3 (last)

Round 2 committed (014d55b9f) and merged in wt/beta-img53L.
1. Same medium after a UNIT ATTENTION: do what Windows does — verify the volume (serial/label/size, as FastFAT's
   verify) and keep it mounted with its handles; remount only if the medium really changed.
2. An empty card reader appears in Safely Remove Hardware (the device, not a volume), as on Windows.
3. FORMAT on 4 KiB-block disks: port the formatting with the disk's own sector size (the Linux mkfs.fat/mkfs.exfat
   logic the tree already uses for FAT/exFAT), host tests.
4. Removal policy as you implemented it (FastFAT's quick-removal behaviour on hot-plug media): accepted.
5. The Files 4,096 / file dialog 512 entry limits and the NTFS secondary-MFT index root writes get their own lanes.
6. Suites green, report with the trial checks.

## Lead decisions on round 3 (2026-11-22 13:02) — round 4 (last)

Round 3 committed (1149ca17b) and merged.
1. Windows' cluster table for FORMAT on 4 KiB disks: confirmed.
2. exFAT formatting: add it — port exfatprogs' mkfs.exfat as a whole (same rule as the driver), the ABI addition with its
   abi_layout rows, FORMAT /FS:EXFAT and the Format dialog's file-system list (exFAT offered for removable media and
   volumes over 32 GB as Windows does), fsck.exfat-clean results.
3. Keeping cache and open files after a verified UNIT ATTENTION and the 64 KiB label search: accepted (document them).
4. A card pulled from a reader is not a surprise removal of the device: no "removed without safe removal" warning for the
   medium of a reader (Windows shows nothing); keep the warning for a stick or disk pulled with dirty data.
5. Suites green, report.
6. (added 13:38) test_credits fails: third_party/linux-exfat and third_party/linux-usb-storage (and exfatprogs when you
   add it) have no rows in docs/credits.md and apps/desktop/credits.inc: add them as fx-redsmisc did for the others.

## Lead decisions on round 4 (2026-11-22 16:30) — round 5, last

Round 4 committed (4457b6e9d).
0. FIRST: the lead has started `git merge --no-commit wt/beta-img53L` in this worktree; two files conflict:
   apps/terminal/po/it.po (keep both sides' strings, msgfmt -c clean) and tests/host/desktop/test_about.py (re-pin the
   About credit/licence frames once on the merged tree, after checking the change is only the new rows of both sides).
   Do not commit; the lead commits the merge.
1. exFAT label: exFAT allows 11 characters of any script, so the format request must carry them. Extend the format
   record compatibly (record size/version checked by the kernel, the old size still accepted): a label field large
   enough for 11 UTF-16 characters in UTF-8 plus NUL, and a 64-bit sector count, so exFAT is offered up to its real
   limit for USB disks larger than 2 TiB. abi_layout rows one field per line, developer-api regenerated, host tests
   with an 11-character accented label and a > 2 TiB sparse image.
2. Media inserted into an existing card reader plays no device-connect sound (Windows plays none: the device is not
   new); a newly attached device still does. Implement now with a host test.
3. Rerun USB, storage, exFAT, FORMAT, ABI, desktop/About, terminal and l10n suites on the merged tree, plus
   host_kernel_tests.sh end to end; report.
