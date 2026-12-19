# fx-hlspace: the Half-Life installer finds too little free space in acc-hl

Date: 2026-12-19. Directive: `docs/directives/fx-hlspace.md` (in git history).
Host tests and static analysis only; QEMU stays with the lead. The Half-Life
CD is the owner's private disc, read in place and never copied. Following the
acc-hl rule, this record keeps no commercial file sizes or hashes, only rounded
totals.

## Failure

Run ae1ba497 (suite acc-hl, image a2a28c938ca2fdfd of 6ee6fa421): acc-hl-install
and acc-hl-gl time out at step `copy-start`. After the welcome, licence and
destination pages (default `C:\SIERRA\Half-Life`), the setup shows its own
`HLSTR_NOT_ENOUGH_SPACE` message ("Non avete abbastanza spazio libero
sull'hard disk ...") and stops.

## What the installer asks and what CiukiOS answers

- **Who asks.** The InstallShield 5 engine started by the Half-Life setup. Just
  before the message it calls `GetWindowsDirectoryA` and enumerates
  `D:\DEMOS\*.*`. Then `setup.ins` calls the script's space-check function and
  compares its result with 0. On failure it shows `HLSTR_NOT_ENOUGH_SPACE_TITLE`
  / `HLSTR_NOT_ENOUGH_SPACE` (severe) and returns. No setup-type or component
  page comes before the copy: the component selection ("Selezione componenti")
  follows the copy. The case therefore cannot choose a smaller selection.
- **API.** The serial log has no `GetDiskFreeSpaceEx` demand lookup. The H1
  bring-up of this setup (`docs/design/installshield5-bootstrap.md`) traced
  `GetDiskFreeSpaceA`. There, a fixture volume reporting 128 MiB free was
  refused, and the copy of about 407 MB went through once the opt-in test
  reported 4 GiB.
- **Answer on the failed run.** On run ae1ba497's own overlay after the timeout,
  FSInfo free equals the FAT free count: 26,147 clusters of 4 KiB, or
  107,098,112 bytes (102.1 MiB). C: has 130,541 clusters, above the Windows
  95/98 limit of 65,536 (Microsoft KB 231497, `sdk/win32/kernel32/files.c`).
  `GetDiskFreeSpaceA` therefore reports 16 sectors per cluster, 512 bytes per
  sector and 13,073 free of 65,270 clusters, which is 107,094,016 bytes. The
  pager's `free_mib=107` record agrees: it is taken after the 16 MiB swap
  extent. The swap file is an ordinary FAT file, counted once.
- **Need.** The `data1.cab` header (InstallShield 5 cabinet format, as read by
  unshield) lists about 403 MB in its file groups. Of that, about 320 MB is the
  game data component (`pak0.pak`); the remaining components together come to
  about 84 MB. Cluster-rounded, the total is about 404 MB at 4, 8 or 16 KiB
  clusters. The answered 107 MB covers every component except the game data.
  The refusal therefore counts the game data, which matches the H1 copy of
  about 407 MB.

The answer is correct. The 2 GB adjustment (Windows 98 Resource Kit, ch. 10,
"Application setup") applies only to drives above 2 GB, and C: is 511 MiB.
The cluster scaling keeps the free bytes. No reservation is counted twice. So
this is not (a), a wrong answer.

## Free-space history of the canonical image

Free space on C: of the 512 MiB canonical image, measured on built images
(FSInfo equals the FAT count on each). The two oldest rows are payload sums
from `build-manifest.json`, which come out about 1 MiB below a measurement.

| Build | Free on C: at build |
| --- | --- |
| 2026-10-29, c18eff9cb (manifest) | about 136 MiB |
| 2026-11-10, bf7a91db2 (manifest) | about 111 MiB |
| 2026-11-24, upd12t 1059aff48 | 179.1 MiB |
| 2026-12-16, upd14d 677bca8d3 | 124.5 MiB |
| upd14e / upd14f / upd14g | 124.5 / 124.4 / 123.6 MiB |
| upd14h b1f8e6599 | 123.7 MiB |
| 2026-12-18, 6ee6fa421 (image a2a28c93) | 126.4 MiB |

Between upd12t and upd14d, C: lost 54.5 MiB net:

- `WINDOWS\SYSTEM`: +58.3 MiB, mostly the new Mesa drivers `CIUKIGL-*.DLL` (SVGA, R300, NV30, I915, softpipe).
- SoundFonts: +20.3 MiB.
- Kernel modules: +9.5 MiB (Intel, NVIDIA, Radeon).
- Win32 system files: +4.0 MiB.
- Licences: +2.3 MiB.
- Tests: +1.8 MiB.
- Quake III demo installer: −46.7 MiB.

At its best (179 MiB) the canonical C: never had the ~400 MB this setup
needs, before boot use is even counted. Every passing acc-hl install ran on a
1 GiB image passed with `--image`. The canonical image failed the same way on
2026-11-19, 2026-11-22 and 2026-12-11. The case never declared its disk size,
so a run on the canonical image looked valid.

So the cause is (b) in substance: the answer is correct and the image is too
small. The image did not become too full; it never had room. The missing piece
was in the case definition (c), which did not say the install needs a larger
disk.

## Options

| Option | Cost | Product or build change |
| --- | --- | --- |
| A. The case grows its own overlay to 1 GiB, and the production FAT32 resizer extends C: before the first boot | Host-side staging, about 2 s in the host test. The run's disk matches the 1 GiB hardware images. | None |
| B. Build a separate 1 GiB image and pass `--image` | A second full image build (about 15 min) per source state. It must match the tested commit, and nothing in the case requires it, which is how the canonical runs happened. | Build variant |
| C. Smaller component selection | Not possible: no selection page comes before the copy, and the game needs its data | n/a |
| D. A second data disk and another destination | Changes the install path, the steps and the acc-hl-play expectations | Case semantics |
| E. Delete content or enlarge the canonical image | Forbidden by owner decisions | Product |

Implemented: A.

## Change

- `tests/suites/acc-hl.json`: acc-hl-install and acc-hl-gl declare
  `"disk_grow": {"disk_mib": 1024, "reason": ...}`. acc-hl-play's
  `base_image` reason notes that the converted overlay is now a 1 GiB disk.
- `scripts/test/disk_resize.py`:
  - `validate_grow` checks the declaration: exactly `disk_mib` (an integer from 1024 to 65536) and a non-empty `reason`, and it refuses `base_image` and `disk_resize` alongside it.
  - `grow_geometry` and `grown_extent` give the disk geometry and C:'s extent.
  - `stage_grow` does the staging:
    1. It runs `qemu-img resize` on the run's own `run.qcow2` (the canonical image stays untouched).
    2. It runs the production `src/kernel/fs/fatresize.c` resizer, built for the host, on a writable export of the overlay.
    3. It checks the result: MBR entry, cleared sector 2047, hidden sectors, BPB, FSInfo equal to the FAT free count, unchanged used clusters, and `fsck.fat -n`.
- `scripts/test/run.py`: `_run_boot` stages `disk_grow` before the fixtures and the first boot. A shared overlay is refused. The disk inventory reads C: at the grown extent.
- `scripts/test/win32_inventory.py`: `overlay_delta(..., after=)` exports the overlay at the grown extent. That extent must keep C:'s start and must not shrink.
- `scripts/test/acceptance.py`: `disk_grow` is a case key and is validated.
- `docs/design/test-architecture.md`: documents `disk_grow`.

## Tests

`tests/host/test_disk_resize.py`:

- `GrowDeclarationTests`: geometry, refused declarations, and refusal of a foreign overlay or changed canonical geometry before any host call.
- `GrowStagingTests`: a real run through the runner `Host`, `qemu-img`, `qemu-storage-daemon` and the production resizer on a canonical-geometry 512 MiB FAT32 fixture. C: grows from 2048+1046528 to 2048+2095104 and free space from 506 to 1017 MiB; used clusters, file contents and the image hash stay unchanged; fsck is clean.
- `GrownInventoryTests`: the inventory reads the grown extent.

`tests/host/test_acceptance.py`:

- the acc-hl case definition: both install cases grow to 1 GiB, and acc-hl-play does not;
- the runner order: staging happens once, before QEMU; a staging refusal starts no QEMU; the inventory reads the grown extent; a case without `disk_grow` is unchanged.

All seven fail on base.

## Sources

- Microsoft, `GetDiskFreeSpaceA`: <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespacea>
- Microsoft, `GetDiskFreeSpaceExA`: <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdiskfreespaceexa>
- Microsoft KB 231497 (Windows 95/98 cap the reported cluster counts at 65,536), as applied in `sdk/win32/kernel32/files.c`.
- Microsoft, *FAT32 File System Specification* (fatgen103): FSInfo free cluster count.
- *Microsoft Windows 98 Resource Kit*, ch. 10, "Application setup": the free-space values that shell32 adjusts for drives above 2 GB.
- unshield (InstallShield cabinet header and file descriptor layout): <https://github.com/twogood/unshield>
- `docs/design/installshield5-bootstrap.md`: the H1 install of this setup.

## Lead reruns

On the canonical image, without `--image`, run
`scripts/test/acceptance.sh --suite acc-hl` (acc-hl-install, then acc-hl-gl).
The host needs `clang`, `qemu-img`, `qemu-storage-daemon` and FUSE, as for
acc-disk-resize. Then convert an acc-hl-gl overlay to the acc-hl-play base
image, as the case's `base_image` reason describes.
