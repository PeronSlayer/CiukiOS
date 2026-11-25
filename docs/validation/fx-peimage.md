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
