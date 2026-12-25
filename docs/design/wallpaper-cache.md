# Decoded wallpaper persistence and reduced decoding (fx-wallcache)

The runtime worker used to read disk frames but gated every disk write with
`!w`: only the synchronous build-seed API persisted frames. A chosen wallpaper
could exist in the worker's memory cache throughout a session without ever
being written to disk. Thus ENOENT on the next boot follows directly from the
implementation; it does not establish a FAT timestamp defect.

## Primary sources and decisions

The Windows 98 Resource Kit, chapter 6, describes graphics and HTML as Active
Desktop backgrounds (`build/rskt/wrkc06_1.htm`, “Using the Active Desktop”; the
owner's read-only extracted copy). Chapter 6's architecture description
(`wrkc06_6.htm`) describes the selected wallpaper as the HTML background.
Microsoft's [IActiveDesktop::SetWallpaper documentation](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-iactivedesktop-setwallpaper)
accepts a source filename. These establish the shell/background model;
they do not specify a decoder algorithm or prove that every Windows 98 SE
JPEG choice creates the particular `Internet Explorer Wallpaper.bmp` filename.
The implementation decision is to persist the already rendered native frame
and reuse it on subsequent logons, independently of that historical filename.

Microsoft's [File Times](https://learn.microsoft.com/en-us/windows/win32/sysinfo/file-times)
and [timestamp resolution](https://learn.microsoft.com/en-us/windows/win32/fileio/setting-and-getting-the-timestamp-of-a-file)
document FAT local time and two-second write-time resolution. CiukiOS
`px_stat_locked` in `src/kernel/proc/posixpath.c` obtains mtime from the FAT
entry through `clock_fat_utc`, which applies the timezone rule for the stamp's
own instant (`src/kernel/proc/clock.c`). The same stat path is used before and
after reopening a source. Keep mtime in mutable-source keys: ignoring it or
rounding arbitrary host times would hide edits without fixing the disabled
writer. The existing immutable `/system/` seed exception and seed names stay.
Host tests round-trip the source timestamp and frame through FAT and perform
the cache read in a fresh process. This is FAT fixture evidence, not a native
kernel mount or physical power-cycle qualification.

The [IJG project](https://www.ijg.org/) provides integer reduced IDCT decoding;
the [libjpeg API documentation](https://github.com/libjpeg-turbo/libjpeg-turbo/blob/main/doc/libjpeg.txt)
describes setting `scale_num/scale_denom` before starting decompression.
Use private IJG 9f decoder units from the existing
[Wine 10.0 distribution](https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0/libs/jpeg),
not a host shared library. Choose 1/2, 1/4 or 1/8 only while both reduced axes
still cover the rendered target. Fit adjusts that target to the source aspect
ratio. Center and Tile require original pixel geometry and retain full decode.
The current source limits remain 4096 per side, 16 Mi pixels and 24 MiB encoded.

The [PNG specification](https://www.w3.org/TR/PNG/)
and [libpng row/interlace documentation](https://www.libpng.org/pub/png/libpng-1.2.5-manual.html)
require the prior unfiltered row for filtering and separate handling for Adam7.
For oversized, non-interlaced PNG, inflate consecutive IDAT chunks into two
source rows and reduce with a premultiplied area average, rather than holding
a full expanded source. Handle grayscale, RGB, palette, gray-alpha and RGBA,
all valid depths, tRNS, all five filters, CRC and zlib checksum/trailer checks.
Adam7 retains the existing stb decoder. The inflater is a private namespaced
copy of the already pinned [zlib 1.3.1](https://github.com/madler/zlib/tree/v1.3.1).

## Publication, storage and durability

Runtime frames live in `<personal settings directory>/wallpaper-cache`, which
survives logoff/reboot and inherits the profile's filesystem access controls.
A profile-less process does not write machine settings. Boot first tries that
profile cache, then the read-only `/System/cache/wallpaper` build seeds. A miss
keeps the existing solid-colour first frame; decode submission remains gated
by `first_frame_presented`. No decode runs on the input thread.

The worker retains a separate persistence copy, publishes the completed frame
under its short mailbox lock, and notifies the UI **before** any cache write,
rename, fsync or journal promotion. Rendering errors remain errors; optional
persistence failures do not remove a usable wallpaper. Cache operations log
operation, exact key and errno, distinguishing missing entries, wrong length,
short/failed reads and failed writes/syncs. A source change during decode
returns EAGAIN without caching a frame under newer source metadata.

The writer streams bounded transfers to `.new`, syncs the bytes, renames,
syncs again through the retained descriptor and syncs the parent directory.
The native implementation of `file_sync_locked` commits the FAT volume,
including the directory mutation; hosted POSIX tests sync the parent explicitly.
No whole-volume sync is added to the UI thread. The three-entry disk journal
and bounded in-memory reuse stay. The retained decoded source is reused only
when its geometry is suitable for the new request.

The writer runs on the wallpaper worker after publication, so a later wallpaper
request can queue behind a cache write. Native file syscalls release the VFS
lock between bounded transfers (`src/kernel/proc/syscalls_file.c`, `byte_io`).
Physical storage throughput and filesystem contention still require the trial
below; host milliseconds are not a T23 throughput prediction.

## Validation and named trial

Host regression commands and measured results are in
`build/codex/wallcache-report.md`. Tests cover fresh processes/FAT timestamps,
3 MiB readback, publication while the writer is blocked, optional ENOSPC/EIO/
rename denial, source invalidation, truncation, read-only cache, LRU, unchanged
seed goldens, 4000×3000 baseline/progressive JPEG and PNG budgets, and PNG rows
against independent full decode plus area-average reference.

**Trial `wallcache-two-boots-t23`:** choose a large JPEG in Display Properties,
wait for `wallpaper-cache operation=write ... error=0`, shut down normally and
boot the same installed image twice without changing wallpaper/theme/geometry.
The next boots must report `wallpaper source=preload`, identical keys, no decode,
and the chosen picture in the first frame. Record image SHA-256, cache-read
milliseconds, encoded size/mtime, normal serial/disk logs and first-frame timing.
Also repeat with a large non-interlaced PNG and a failed/read-only cache: the
solid desktop and input must appear before background decoding completes.
Do not claim a few-tens-of-ms 3 MiB T23 read until it is measured; that depends
on actual storage throughput. Keep private source paths and trial captures
outside tracked documentation.

## Integrated review corrections (fx-u13wallcache)

Research before the corrections confirmed the following decisions against the
integrated implementation. The Resource Kit chapter 6 and Microsoft wallpaper
API cited above still establish the source/background model; they do not prove
a particular Windows 98 SE cache filename or native durability measurements.

- Keep `busy` set until persistence and journal promotion finish. Publishing a
  frame and notifying its consumer remain independent of this shutdown barrier.
- Track confirmed persistence separately from memory availability. A decoded
  frame starts dirty, a successful disk read starts clean, and only a successful
  atomic write makes a dirty frame clean. Retry dirty memory hits after
  publication; disk eviction also invalidates their persistence confirmation.
- The [upstream IJG API manual, Memory usage and Error handling](https://raw.githubusercontent.com/libjpeg-turbo/libjpeg-turbo/main/doc/libjpeg.txt)
  describes full-image progressive coefficients (six bytes per pixel for 4:4:4)
  and destruction after fatal errors. Local `jdcoefct.c` requests these arrays
  regardless of reduced IDCT. Keep the 96 MiB private cap, destroy the private
  decoder after resource errors, then allow the existing stb fallback. Malformed
  input errors remain failures. No memory limit increase is qualified here.
- [PNG section 11.2.3](https://www.w3.org/TR/png/#11IDAT) recommends ignoring
  unused trailing IDAT bytes. Local streaming inflate rejected those bytes.
  Accept padding after a complete, checksum-validated stream and exactly the
  expected rows, including consecutive IDAT chunks, while checking every chunk
  CRC and retaining consecutive-IDAT ordering and excess-output rejection.

The focused regressions reproduce the original JPEG, padding and early-busy
failures before correction. Final commands, results and remaining native checks
are recorded in `build/codex/u13wallcache-report.md`; the lead owns the package's
Italian development-diary entry.
