# Kernel boot-map headroom, second round (lowmem2)

The integrated tree at `8431cdeb0` failed the boot-map guard of
`scripts/build_kernel.py` (fx-lowmem, `docs/validation/fx-lowmem.md`):

```
boot-map guard failed: __kernel_end=0xc0de8000 (physical end 0x00de8000); ...
remaining boot-map headroom=1110016 bytes, required=2097152 bytes
```

The guard reserves the worst-case 256 kernel page-table pages and nine
early ISA DMA pages inside the 16 MiB that `arch/entry.asm` maps, then
requires 2 MiB spare. Every byte of image `.data`/`.bss` is resident in that
window on every machine.

## Measurements

The same kernel recipe was linked for the previous green base `9d1552db1`
and for the integration tip, each with the pinned toolchain. The per-object
sizes come from the linker map.

| Tree | `__kernel_end` (physical) | Headroom |
| --- | --- | --- |
| `9d1552db1` (previous green base) | `0x00ce2000` | 2,183,168 bytes |
| `8431cdeb0` (integration tip, before) | `0x00de8000` | 1,110,016 bytes (guard fails) |
| `8431cdeb0` + lowmem2 (after) | `0x00c77000` | 2,621,440 bytes (guard passes) |

The tip grew by 1,073,152 bytes. Three of the new statics are 16 KiB or
more: the Mach64 `arena` (196,624 bytes), the tdfx `arena` (196,624) and
`ATIPreInit`'s `BIOS` (65,536, in the generated Mach64 DDX view). The rest
of the growth is code and constants that cannot leave the image:

| Object | Text and rodata |
| --- | --- |
| Mach64 DDX port | 169,657 bytes |
| nouveau DRM | 161,441 bytes |
| tdfx DDX port | 93,437 bytes |
| mach64 DRI1 | 25,643 bytes |

The base itself had only 86,016 bytes above the requirement. To reach the
lead's target of 2 MiB + 256 KiB (2,359,296 bytes), more than the new
statics had to leave the image. So the whole class was fixed: every large
buffer that only one driver or one diagnostic uses, at the time it uses it.

## Moved buffers

| Buffer | Before (image) | Now |
| --- | --- | --- |
| Mach64 DDX `arena` (`mach64/driver.c`) | 196,624 B `.bss` | 256 KiB NORMAL run, taken at driver start / provider enter, returned when the port's last block is freed |
| tdfx DDX `arena` (`tdfx/driver.c`) | 196,624 B `.bss` | 192 KiB NORMAL run, same lifecycle |
| S3 ViRGE DDX arena (`s3virge/driver.c` `state`) | 165,728 B `.data` (state now 1,900 B) | 160 KiB NORMAL run, same lifecycle |
| `ATIPreInit` `BIOS` (Mach64 generated view) | 65,536 B `.bss` | `calloc(1, BIOS_SIZE)` from the server heap (the port arena) for the duration of `ATIPreInit`, freed on return |
| 18 display activation-marker `struct vfs_table` (`attempt.c`, `native.c`, chipshiqv, cirrus, intel2d, mach64, matrox, neomagic, nv2d, radeon2d, rage128, riva128, s3legacy, sis, tdfx, trident, unichrome, vmwaresvga) | 18 × 20,620 = 371,160 B `.bss` | `fs/vfs_table_pages.h`: a 6-page NORMAL run per marker read or write, destroyed and returned at its end |
| timing stall record `stalls` (`core/timing.c`) | 240,000 B `.bss` | NORMAL run taken by the first `timing_stalls_begin` (the hardware-check SMI measurement, a task) and kept for later measurements |
| USB host records `hosts` (`usb/usb_core.c`) | 246,960 B `.bss` | NORMAL run taken when `usb_init` finds the first controller; permanent like the controllers |
| Savage configuration sweep `test` (`s3savage/owner.c`) | 34,760 B `.bss` | NORMAL run for the duration of `savage2d_hardware_sweep` (hardware-check boots only) |

The buffers sum to 1,515,492 bytes. The image shrank by 1,511,424 bytes
(369 pages); the new pointer fields and page rounding account for the
difference.

## Decisions

- **One allocator for the class.** `<ciuki/kpages.h>` is the shared form of
  the fx-lowmem (`dosvm_init`) and Savage (`s3savage/permanent.h`)
  allocations. It takes a zeroed `pmm_alloc_normal_run` charged to
  `MM_KERNEL` and gives it back page by page with `mm_free`. It never takes
  ISA DMA memory, and hosted fixtures use `calloc`/`free`. NORMAL pages are in
  the kernel's linear map (`P2V`), as for the DOS slots.
- **Only the present card pays.** This follows the Linux driver model: private
  device state is allocated in `probe`, when a device is bound, and released
  when it is unbound
  ([driver-api/driver-model/driver](https://www.kernel.org/doc/html/latest/driver-api/driver-model/driver.html)).
  The DDX arenas back the X server records:
  - `xddx_open`'s `struct xddx`;
  - `ScrnInfoRec`;
  - the driver record;
  - the vgaHW save areas;
  - the mode pool.

  The X server allocates these records in `PreInit`/`ScreenInit`
  ([XFree86 DDX Design](https://www.x.org/releases/current/doc/xorg-server/ddxDesign.html)).
  `<p>_arena_reserve` takes the run in the driver's `start`/`enter` before
  any lease or register access. A refusal logs `reason=arena_no_memory` and
  leaves the firmware path, exactly as the other refusals do. The arena
  returns its run as soon as its last block is freed, which is when the port
  is destroyed (`xddx_destroy` frees the whole block list). An early refusal
  before the port opened also returns it (`<p>_arena_trim`).
- **LeaveVT keeps the records.** The DDX glue's `stop` is upstream `LeaveVT`.
  The X server keeps `ScrnInfoRec` and the driver private across VT switches
  and frees them only in `CloseScreen`/server exit (XFree86 DDX Design, LeaveVT,
  CloseScreen and FreeScreen). The port stays open across a temporary stop because the
  mode-provider lease path relies on it. So the run is held from driver
  activation until the port closes (failure, reconfiguration). This is
  memory of the present card only, outside the boot map. Closing the port
  on every stop would change the X lifecycle and touch hardware in
  `CloseScreen`, so it was not done.
- **ATIPreInit's BIOS image.** Upstream 6.9.7 declares
  `CARD8 BIOS[BIOS_SIZE]` on the stack (`upstream/src/atipreinit.c`, the
  release archive verified by `SHA256SUMS`;
  [xf86-video-mach64](https://gitlab.freedesktop.org/xorg/driver/xf86-video-mach64)).
  The port had made it `static`. The generated view now wraps upstream's body
  (renamed `ciuki_ATIPreInit`) in an `ATIPreInit` that allocates the buffer
  with the driver's own `calloc` and frees it on return. Inside the body,
  `#define BIOS (*ciuki_bios)` keeps the array type, so `SizeOf(BIOS)` and
  every use are unchanged. Two things are recorded:
  - the change is PATCHES.md item 3;
  - the Mach64 arena grew from 192 to 256 KiB for the 64 KiB buffer during
    PreInit.
- **Marker tables.** `vfs_table_open`/`vfs_table_close` publish the table
  pointer before `vfs_table_init`, so the owner's file-static pointer names
  the table being used (the host fakes assert that identity). An allocation
  failure is `-FS_ENOMEM`, a marker I/O error the callers already handle (no
  attempt is recorded, the firmware path stays).
- **Diagnostics.** The stall recorder never allocates in its IRQ paths. Its
  only writers run while `stall_active`, which requires the storage. Without
  storage a measurement is marked `dropped=UINT32_MAX` and never `complete`.
  The Savage sweep refuses with `-ENOMEM`.
- **Left in place.** These are resident owner records used by presenter or
  IRQ-side paths (`engine`/`device` of the Savage, i810, Mach64 and
  UniChrome 3D owners), plus the console history, boot log and lwIP pools
  that are needed before the heap exists. Moving them needs a separate audit.

## Regression test

`tests/host/test_kernel_boot_statics.py` compiles every changed translation
unit with the kernel's code-generation flags. That includes the generated
`atipreinit.c` with the Mach64 DDX recipe. The test fails on any data or
bss object of 16 KiB or more, apart from the Savage 2D owner `engine`
record, which is kept on purpose. On `8431cdeb0` it fails and names each
buffer above. `mach64_glue_test.c` and `s3virge_glue_test.c` also assert
that an arena returns its run with its last block and takes a new one
later.

Kernel ELF SHA-256 after the change:
`58d611be47ea174a3af19edb022892a19fc155cab5e71a81a366f80dd1fe0978`
(kernel-only evidence: no image, QEMU or hardware run).
