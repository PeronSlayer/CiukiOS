# fx-tmpfile: SDK libc tmpfile() returned NULL with errno 9 (EBADF)

## Sources

- POSIX.1-2017 `tmpfile`: https://pubs.opengroup.org/onlinepubs/9699919799/functions/tmpfile.html
  (creates a unique regular file opened as `w+b`, as if by `fopen` with `wb+`; the file is removed when closed or at
  program termination; the name is not visible).
- Upstream newlib `tmpfile.c` (the SDK's pinned 4.5.0.20241231 libc, `newlib/libc/stdio/tmpfile.c`): `open` with
  `O_RDWR|O_CREAT|O_EXCL`, then `unlink` while open, then `fdopen(fd, "wb+")`; the unlink-while-open lifetime is what
  provides the removal on close or exit.
- `docs/design/posix-subset.md` (tmpfile: O_EXCL, unlink after open, under `/tmp`).
- `sdk/libciuki/posix.c` `tmpfile`, which overrides newlib's to place the file in `TMPDIR` (sec-user-05).

## Cause

`sdk/libciuki/posix.c` `tmpfile()` calls `temp_ready(dir)` (sec-user-05), which `stat`s each component of the temporary
directory and `mkdir`s the missing ones. The kernel has `/tmp` in its namespace (supervisor default `TMPDIR=/tmp`, F2
probes open it as a directory), so `stat("/tmp")` succeeds there. The host shim `sdk/tests/libc_host.c` modelled `STAT`
only for the eight modelled files and did not handle `MKDIR` at all. In the shim `stat("/tmp")` therefore returned
ENOENT, `mkdir("/tmp")` fell through to the descriptor switch, where the pointer argument is not a valid fd, and
returned `-EBADF`; `temp_ready` failed and `tmpfile` returned NULL with errno 9. The same shim already served
`open("/tmp")` as a directory, so the model was inconsistent with the kernel and with itself. The production path
(libc, syscalls, VFS) is not affected: the kernel VFS retains open-unlinked chains (`src/kernel/fs/vfs.c`, f2-03
note 4), `O_CREAT|O_EXCL` returns EEXIST, and `/tmp` exists, so a native program on the image does not fail this way.
The `original` (read-only) shim mode expects errno 30 (EROFS) from the first `open` with `O_CREAT`; it now reaches it.

## Fix

- `sdk/tests/libc_host.c`: `STAT("/tmp")` reports a directory; `MKDIR("/tmp")` returns EEXIST (EROFS in the read-only
  mode, as the kernel answers a mutation on a read-only mount); other paths stay unmodelled (ENOSYS). No Linux
  filesystem call is made.
- `sdk/libciuki/posix.c`: `fdopen(fd, "w+b")` instead of `"w+"`, naming the POSIX mode exactly (identical on this
  platform, which has no text mode).
- Contract points already held by the code and exercised by `libc_smoke.c`/`files.lua`: unique name via `O_EXCL` retry
  under a mutex with a per-pid/per-call seed; unlink while open; removal when the last descriptor closes.
