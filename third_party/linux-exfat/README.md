# Linux exFAT driver for CiukiOS

These files come from Linux **v6.12** (the version the tree pins for its other
Linux code, the HID core in `third_party/linux-hid`):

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
git.kernel.org (tag v6.12) and checked byte for byte against the GitHub
mirror. **No upstream file is modified.** They compile against the Linux
service headers in `src/kernel/fs/exfat/include/` (`ciuki_exfat_linux.h`);
the services are `src/kernel/fs/exfat/linux_port.c` and the fs_ro adapter is
`src/kernel/fs/exfat/exfat_glue.c` (`exfat_ops`). `src/kernel/fs/exfat/build.py`
links them into one object that exports only `exfat_ops`. Every difference
from Linux's run-time behaviour is listed in `ciuki_exfat_linux.h` and in the
fx-usbstick exFAT notes.

**Not ported:** discard/FITRIM, direct I/O, mmap, `EXFAT_IOC_SHUTDOWN`, mount
options (the defaults are used: `iocharset=utf8`, `errors=remount-ro`), the
Linux page cache and dcache (the port has neither; see the shim header).

**Later upstream fixes:** the linux-6.12.y stable branch carries fixes to
`balloc.c`, `dir.c`, `fatent.c`, `file.c`, `inode.c`, `namei.c`, `nls.c` and
`super.c` (bitmap range validation, double-free detection, the zeroing of
`exfat_extend_valid_size`). They are not taken here; the port zero-fills
every temporary folio, which covers the last one.

**Host gate:** `nice -n 19 bash tests/host/fs/exfat/run.sh` (exfatprogs
images, `fsck.exfat -n` after every write scenario).

License: GPL-2.0 (`COPYING.GPL-2`; the fs/exfat files are GPL-2.0-or-later,
`include/uapi/linux/exfat.h` is GPL-2.0 WITH Linux-syscall-note,
`LICENSES/exceptions/Linux-syscall-note`). Notices: `NOTICE.txt`.
