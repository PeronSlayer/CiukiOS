# Linux exFAT driver for CiukiOS

These files come from Linux **v6.12.118**, the newest tag of the v6.12.y
stable branch on 2026-11-22 (the tree pins v6.12 for its other Linux code,
the HID core in `third_party/linux-hid`; the exFAT driver follows the stable
branch for its fixes on damaged media, fx-usbstick round 2):

- `fs/exfat/`: the whole exFAT driver: `super.c` (mount, VolumeDirty, statfs,
  sync), `inode.c` (inodes, block mapping, address space operations),
  `namei.c` (lookup, create, mkdir, unlink, rmdir, rename), `dir.c`
  (directory entry sets, readdir), `file.c` (truncate, setattr, write
  path, attribute ioctls), `fatent.c` (FAT and cluster allocation),
  `balloc.c` (allocation bitmap), `cache.c` (cluster-chain cache), `nls.c`
  (up-case table, UTF-16 names), `misc.c` (timestamps, checksums), the
  headers `exfat_fs.h` and `exfat_raw.h`, and `Kconfig`/`Makefile` for
  reference.
- `fs/nls/nls_base.c` and `include/linux/nls.h`: the UTF-8/UTF-16
  conversions the driver uses with `iocharset=utf8` (its default here).
- `include/uapi/linux/exfat.h`: the `EXFAT_IOC_SHUTDOWN` ioctl numbers that
  `exfat_fs.h` includes.

`SHA256SUMS` and `UPSTREAM.json` record the original bytes, fetched from
git.kernel.org stable (tag v6.12.118) and checked byte for byte against the
GitHub mirror (gregkh/linux). **No upstream file is modified.** They compile against the Linux
service headers in `src/kernel/fs/exfat/include/` (`ciuki_exfat_linux.h`);
the services are `src/kernel/fs/exfat/linux_port.c` and the fs_ro adapter is
`src/kernel/fs/exfat/exfat_glue.c` (`exfat_ops`). `src/kernel/fs/exfat/build.py`
links them into one object that exports only `exfat_ops`. Every difference
from Linux's run-time behaviour is listed in `ciuki_exfat_linux.h` and in the
fx-usbstick exFAT notes.

**Not ported:** discard/FITRIM, direct I/O, mmap, `EXFAT_IOC_SHUTDOWN`, mount
options (the defaults are used: `iocharset=utf8`, `errors=remount-ro`), the
Linux page cache and dcache (the port has neither; see the shim header).

**Stable fixes included:** the 41 v6.12.y commits since v6.12 that touch
these files (listed in the fx-usbstick round-2 report): bitmap range
validation of the allocation bitmap, cluster-chain loop checks, the infinite
loops of `exfat_readdir`, `__exfat_free_cluster` and
`exfat_find_last_cluster`, out-of-bounds and uninitialised directory-entry
reads, the double free in `delayed_free`, the damaged up-case table, the
zeroing of new buffers and of post-EOF data on extension, rename/move entry
ordering and checksums, and the UTF-16/UTF-8 conversions of `nls_base.c`.

**Host gate:** `nice -n 19 bash tests/host/fs/exfat/run.sh` (exfatprogs
images, `fsck.exfat -n` after every write scenario).

License: GPL-2.0 (`COPYING.GPL-2`; the fs/exfat files are GPL-2.0-or-later,
`include/uapi/linux/exfat.h` is GPL-2.0 WITH Linux-syscall-note,
`LICENSES/exceptions/Linux-syscall-note`). Notices: `NOTICE.txt`.
