# fx-accresize: acceptance case acc-disk-resize

Directive `docs/directives/fx-accresize.md`; feature under test: `docs/validation/fx-diskresize.md` part B.
Code: `scripts/test/disk_resize.py`, suite `tests/suites/acc-disk-resize.json` (generated from the recipe:
`python3 scripts/test/disk_resize.py write-suite`), host tests `tests/host/test_disk_resize.py`.

## Run (lead, one QEMU)

    scripts/test/acceptance.sh --suite acc-disk-resize

(`--list` validates the case without QEMU.) Summary: `build/test-runs/acc-disk-resize/summary.txt`.

## Fixture (run time, no image copy)

On the run's qcow2 overlay: `qemu-img resize` to 4 GiB (backing file untouched), partition 2 (FAT32 type 0x0c,
LBA 1048576, 7340032 sectors) written into the overlay's MBR, D: formatted with `mkfs.fat -F 32 -s 8` through the
runner's FUSE slice (`Host.export_writable`) and filled with three files; three files planted on C:
(`C:\TESTS\RESIZE`, layout-aware paths). Sizes 1 B to 32 MiB, SHA-256 recorded in `result.json`
(`disk_resize_fixture`). The canonical C: must be 2048+1046528 sectors, otherwise staging refuses.

## UI script (keyboard; Win+R `diskmgmt`)

Tab order follows the layout (`apps/libdeskui/widgets.c` `nav_before`: y then x). D: row: Tab, Tab, Home, Down;
Shift+Tab twice reaches Resize/Move (Refresh sits to its right); the fields: Tab, Tab (extent bar, Free space
before), `512`, Tab, `3072`, Tab (Apply), Enter; the confirmation defaults to Cancel, so Shift+Tab, Enter. After
the completion box Disk Management is closed and reopened; C: row: Tab, Tab, Home; same button; fields: Tab, Tab
(bar, New size; Free space before is disabled for the system volume), `1023`, Apply, confirm. Restart:
Start > Shut Down > Restart. Screendumps of every stage are kept for review. These key counts follow the widget
code and have not been run: the first QEMU run may need adjustment (screendumps `resize-*`).

## Evidence

Kernel records (`src/kernel/fs/storage_resize.c`): `[resize] online disk=0 result=0` (D:), `[resize] scheduled disk=0
2048+1046528 -> 2048+2095104 result=0` (C:), `[resize] start-up disk=0 result=0` after the restart, none with a
negative result. fx-ldrresize: the second start (whose loader still read the old layout) restarts once more,
and the third start's loader mounts the grown C:: `[loader] stage=handoff completed=1 stalled=0 failed=0` between
`b2-reset` and `b3-quiet`, a `[storage] free_count` record, no further `[resize] start-up`, and no fatal loader
code (`L:FAT32`, `L:DISK`, ...) anywhere in the case (`resets` 2). A D: scheduled instead of resized online (free-space census still running: `v->fat.census`)
fails the step; the case waits for a background `[storage] free_count` record and 60 s first.
After shutdown (`disk_resize.verify`, from the overlay): MBR entries C: 2048+2095104 and D: 2097152+6291456;
BPB of both volumes (total sectors fit the partition, hidden sectors = start, FAT32); `fsck.fat -n` on both
slices clean; size and SHA-256 of every planted file on C: and D: unchanged.

No existing guest record reports a volume's size, so "C: size after restart" is the BPB/MBR read of the overlay
(about 1023 MiB) plus a reviewed screendump of Disk Management after the restart.
