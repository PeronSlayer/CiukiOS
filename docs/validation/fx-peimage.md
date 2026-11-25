# fx-peimage: demand-paged image sections for PE views past 32 MiB (2026-11-25)

Directive `docs/directives/fx-peimage.md`, lane `wt/peimage` (base `4651c51d9`).
Contract: `docs/design/win32-personality-contract.md`, section "fx-peimage"
(and the amended "Accepted images" and "Sections, heaps and file mappings"
rules). Research sources are cited there.

## What changed

| Place | Change |
| --- | --- |
| `src/kernel/proc/fdtable.c` | `image_snapshot` pages a PE view past `CIUKI_ELF_BYTES_MAX` for keyed opens only (`paged_ok`); `file_image_backing` (held/detached, 64 KiB run, in-use list, adopt); paged `ciuki_file`; refusal while the file is open for writing; FAT key re-check under the hold; `[proc] image paged` record. |
| `src/kernel/proc/posixpath.c` | `image_mapped` also answers for files held by a paged image (Win32, native, DOS/Win16 legacy paths). |
| `src/kernel/proc/win32/sections.c`, `image_section.h` | Paged image sections: layout, page-in on fault/kernel read, per-page commitment, second-chance discard with alias revocation, relocation dirty pages, paged clones, view holds, `w32_image_paged_trim`. |
| `src/kernel/proc/win32/imagecache.c` | Paged entries: references hold the backing, hit reattachment (adopt) or stale, EXE digest before the serialization, no whole-copy fallback, OPEN of a retained paged source refused, paged trim in the pressure round. |
| `src/kernel/proc/win32/exception.c` | `STATUS_IN_PAGE_ERROR` (0xC0000006) for a failed page-in of a paged view. |
| `src/kernel/proc/uaddr.c`, `w32_objects.h` | `ua_w32_shared_frame`: probe/revoke one shared section translation, pins respected, no yield. |
| `src/kernel/include/ciuki/files.h` | Kernel-private backing API. No `abi.h`, SDK or syscall change. |

## Host evidence

| Harness | What it proves |
| --- | --- |
| `tests/host/win32/kernel_paged_test.inc` (in `kernel_core_test`, via `tests.host.win32.test_kernel_core`) | Generated 64 MiB + 8 KiB `_winzip_`-like EXE (unsigned, signed) and DLL over a model of the backing: miss hashes the view once while streaming, no copy (fewer than 64 metadata pages for 16,388 image pages); spawn maps the seed view; pages in on touch; fingerprint = SHA-256 of the view; HEADERS binds the retained entry; memory ceiling (16,386 payload pages read with 48 free frames, resident 53, 16,352 discards); pressure trim (commitment follows residence); medium loss (`STATUS_IN_PAGE_ERROR` with 0xC000000E / 0xC0000185 through `w32_fault`, delivered frame checked); relocated paged DLL (fixup and ImageBase pages dirty, kept under pressure; clean pages re-read); OPEN of a retained paged path refused; idle detach, hit reattach without read or hash, changed file makes a new entry; idle budget eviction and pressure trim; every backing released, commitment back to baseline, no leaked page. |
| `tests/host/proc/files_test.c` `test_paged_image` (production fdtable/posixpath/VFS) | Generated ISO 9660 CD (virtual block device, no disc file) with a signed 64 MiB + 8 KiB SFX: snapshot open refused, keyed open paged (first run + list page + run buffer held), view bytes read on demand, overlay/certificate outside the view, detach at the last hold, adopt, no leak, medium change gives ENXIO while the validated headers stay readable. FAT32 fixture (32 MiB + 64 KiB view): refused while open for writing; while held write opens and deletion refused, read and rename allowed; released: write and delete allowed. |
| `tests/host/proc/accinst_snapshot_test.c` (via `tests.host.test_accinst`) | fx-accinst's regression extended: signed and unsigned 64 MiB+ SFX views are paged for keyed opens (first run only, size = view) and still refused by the plain open; the mapped-payload boundary unchanged. |

QEMU, the canonical image and hardware were not run in this lane (lead
reruns in `build/codex/peimage-report.md`).

## Round 2 (2026-11-25)

Directive section "Round 2": the compatibility fingerprint and a removed
medium as Windows does them, the lead's command list for a 128 MiB profile,
and the `test_kernel_loader` base failure. Contract:
`docs/design/win32-personality-contract.md`, "fx-peimage round 2" (R1-R6,
sources cited there).

### What changed

| Place | Change |
| --- | --- |
| `src/kernel/proc/win32/imagecache.c` | Paged sections get a unique identity instead of a whole-view SHA-256 (no whole-file read at the first start, EXE and DLL paths); action 1 returns an empty SHA-256 for a paged image; `w32_compat_attributes` reads CheckSum, TimeDateStamp, SizeOfImage and the RT_VERSION data from the headers and the resource pages only (image or file layout); `w32_image_cache_source_attributes`. |
| `src/kernel/proc/win32/diagnostics.c`, `records.c` | W32_COMPAT action 3; the "insert the disk" prompt (`w32_hard_error`: crash-mailbox record `W32_REPORT_HARD_ERROR`, wait, `W32_REPORT_ANSWER`, unqueue, SEM_FAILCRITICALERRORS and no-desktop Cancel). |
| `src/kernel/proc/win32/sections.c`, `exception.c` | `w32_paged_media_prompt`: the fault path of a paged view whose medium is gone prompts (serialized) and retries the access after a successful Retry; Cancel keeps STATUS_IN_PAGE_ERROR. |
| `src/kernel/proc/fdtable.c`, `files.h` | The backing records the file's absolute path, version key and volume identity (serial, label, ISO PVD identity); `file_image_backing_medium` (live / reattach the same file on the same disk / ENXIO empty drive / EXDEV another disk); adopt and reattach move the path. |
| `src/kernel/proc/win32/system.c`, `process.c`, `w32_core.h`, `w32_objects.h`, `sdk/win32/kernel32/modules.c` | `W32_S_ERROR_MODE` (SetErrorMode/GetErrorMode in the kernel), inherited by children unless CREATE_DEFAULT_ERROR_MODE. |
| `ciuki/w32_diagnostics.h` (kernel and SDK copies) | `W32_COMPAT_ATTRIBUTES`, `struct ciuki_w32_compat_attributes`, `W32_REPORT_HARD_ERROR`, `W32_REPORT_ANSWER`, `W32_HARD_ERROR_*`; ABI oracle rows in `tests/host/abi_layout_test.c`. |
| `sdk/win32/ntdll/shims.c`, `shims.h`, `sdk/win32/services/ciuki.c`, `assets/win32/SHIMS.INI` | Identity with CheckSum, binary versions and version strings (VS_VERSIONINFO reader, Translation's table); keys `CheckSum`, `bin-file-version`, `bin-product-version` and the seven string names; ranks; empty SHA-256 neither matches nor conflicts. |
| `apps/desktop/client.c`, `shell.c`, `win32_native.c`, `desktop.h`, `po/it.po` | `DESK_DIALOG_HARD_ERROR`: "<program> - No Disk/Wrong Volume" with Retry and Cancel (closing is Cancel), `W32_REPORT_ANSWER`; Italian catalog entries. |
| `sdk/mesa/drivers/radeon/radeon.c` | `cm_radeon_usleep(unsigned int)`: the PE build's compat `<unistd.h>` has no `useconds_t` (still on the integration head). |

### Host evidence

| Harness | What it proves |
| --- | --- |
| `kernel_paged_test.inc` (`tests.host.win32.test_kernel_core`) | The 64 MiB + 8 KiB EXE now carries a `.rsrc` VS_VERSIONINFO, CheckSum and TimeDateStamp. Miss: under 256 bytes hashed (the section identity), at most 2 pages read; action 1's SHA-256 empty; action 3 returns CheckSum, TimeDateStamp, SizeOfImage, view size and the exact version bytes, every backing read inside the headers or the `.rsrc` raw range, 14,768 bytes read from the view in total by then; the same attributes from the file layout; malformed directory or data size: no version; read error: -EIO; changed-file reopen not hashed. Prompt: Cancel = 0xC0000006/0xC000000E with the record's drive D:, serial, label WINZIPSE, pid/tid; Retry with the disk back retries the access and reads the page; another disk = Wrong Volume and a second prompt; SEM_FAILCRITICALERRORS (W32_S_ERROR_MODE, query, bad bits 87, record bounds) and no desktop: no prompt; read error: no prompt (0xC0000185); ANSWER record bounds, non-desktop ANSWER denied, a second answer finds nothing. |
| `kernel_core_test.c` `test_exe_cache` | Action 3 over a snapshot (file layout) and the cached entry (image layout) give identical attributes, nothing hashed. |
| `files_test.c` `test_paged_image` (production fdtable/VFS/ISO 9660) | The backing's path, serial and label; removal: ENXIO; another disc (other PVD, other serial): EXDEV; the same disc again: reattached (dead attachment and node released), reads resume, release frees the backing, its path and its attachment, the volume detaches. |
| `tests/host/win32/shims` | VS_VERSIONINFO fixed and string fields from the Translation's table (first table without it), trailing blanks, non-ASCII as '?', every cut length and noise safe; new keys, ranks, the empty SHA-256 of a paged image; invalid key values refused. |
| `tests/host/desktop/test_v3` | The prompt's caption and text for No Disk (label and serial) and Wrong Volume (original disk), drawn; Enter answers Retry with the prompt id, Esc answers Cancel. |
| `scripts/test/host_kernel_tests.sh --abi` | The new constants and record (size 2,072, offsets) in the ABI oracle. |
