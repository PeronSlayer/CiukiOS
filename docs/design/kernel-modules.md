# Loadable kernel driver modules (Windows 98 dynamic VxD model)

Status: contract draft for directive `fx-kmod`, round 3, written on
2026-11-25 16:37 by the implementer (round 2: 14:46).

Round 3 applies two inputs:

- **The owner's decisions of 15:10 on round 2 (R2-1 to R2-7).** Section 7.2
  records them. R2-2 adds a new on-disk record, `CKA1`, for the audio and
  NIC attempt keys (KM11).
- **The second Codex design-conformance review**
  (`build/codex/review-kmod-2.md`): three P1 findings, six P2 findings and
  two partial first-review findings. Section 10 maps each one to the place
  that closes it.

Round 3 is again contract only.

Round 1 (14:10) was written from the lead's decision recorded in the
directive: the beta must support every 1998–2004 PC with complete 3D for
every graphics family (owner, 2026-11-25). Driver families therefore become
loadable kernel modules, loaded at device detection and only for the
hardware that is present.

Round 2 applied three inputs:

- **The owner's decision of 14:35.** Modules unload as Windows 98 dynamic
  VxDs do. This replaces the lead's decision 4 ("no unload after binding"),
  and KM10 is rewritten.
- **The lead's decisions of 14:18** on round 1's section 7. Section 7.1
  records them.
- **The Codex design-conformance review** (`build/codex/review-kmod-1.md`):
  three P1 findings and ten P2 findings. Section 9 maps each finding to the
  place that closes it.

Round 2 was contract only, and went back to the lead and to a second
review.

Measurements use the integration tree `484ed4603` (a descendant of the
directive's head `e1bb10b45` that adds the `integfix2` merge). Its `VMM.ELF`
and `VMM.map` were linked at 13:52 on 2026-11-25. They were measured read-only
with `llvm-size`, `llvm-nm`, `llvm-readelf` and a parser of the link map.
The prototype modules in section 3.4 were linked in the session scratchpad
from that tree's object files. Nothing was linked into an image.

## 1. Problem

Every driver is linked statically into `VMM.ELF`. The boot-map guard
(`scripts/build_kernel.py:26-35`, `check_boot_memory` at 336-353) requires at
least 2 MiB to remain below 16 MiB after the image, 256 worst-case page-table
pages and nine early DMA pages. The integration image fails that guard.

| Measurement (integration ELF, 13:52) | Value |
| --- | ---: |
| `.text` | 8,669,238 bytes |
| `.rodata` (+ 17-byte `.modinfo`) | 1,620,472 bytes |
| `.data` | 66,536 bytes |
| `.bss` | 2,899,968 bytes |
| `__kernel_end` (physical end) | `0xc0da6000` (`0x00da6000`, 13.65 MiB) |
| Boot-map headroom (required 2,097,152) | **1,380,352 bytes: the guard fails by 716,800** |

`build-clock.json` in that tree still shows the 24 November kernel, because
`main()` writes it only after `audit_boot_memory` passes
(`build_kernel.py:743-749`).

The link map assigns 12,704,510 bytes of input sections to 929 object files.
The rest is linker-merged strings. Grouped by driver family:

| Group | Objects | text | rodata | data | bss | Total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 17 GPU families (2D, DDX port, 3D owner, Mesa/DRM glue) | 118 | 2,600,036 | 209,900 | 34,488 | 69,915 | **2,914,339** |
| Shared GPU layers: `linuxdrm` 153,209, AGP 50,382, `drm` DRI1 11,824, `xddx` 8,557 | 13 | 205,985 | 11,403 | 376 | 6,208 | 223,972 |
| Linux audio ports: audiomore 413,204, emu10k1 136,065, audiotrident 91,580, crystal 70,921, audioroute 57,294, maestro3 21,605 | 78 | 497,325 | 63,913 | 3,384 | 226,047 | 790,669 |
| Native audio drivers, including the shared AC'97 codec layer | 11 | 77,612 | 27,888 | 640 | 1,001 | 107,141 |
| Linux NIC ports (`netlinux`) | 15 | 151,437 | 10,170 | 48 | 65 | 161,720 |
| Native NIC drivers (2–5 KB each) | 11 | 31,562 | 726 | 0 | 0 | 32,288 |

The largest GPU families are SiS (604,924 bytes), Savage (415,668), VMware
SVGA (362,101), Mach64 (301,805), NV (201,350), 3dfx (198,543) and Radeon
(181,612). None of the following is linked yet:

- The radeon KMS module is staged but not linked (`RADEON_KMS_LINK = False`,
  `build_kernel.py:204`). The staged object `radeon_kms_staged.o` has
  269,597 bytes of text, 28,052 of data and 16,544 of bss.
- Nouveau's 230 units (`nouveau-complete-module-plan.md`).
- i915.
- More X.Org DDX family objects on `xddx`.

A 64 MB baseline PC holds every family resident although it has one graphics
adapter, at most one sound card and usually one network card.

## 2. Research

### 2.1 Windows 98 (owner's Resource Kit, `build/rskt`; Windows 95 DDK)

| Source | What it establishes |
| --- | --- |
| RK ch. 28, `wrkc28_3.htm` l. 26 ("The Virtualization Driver") | "Windows 98 dynamically loads VxDs — albeit only those that are needed at any given time are loaded into memory." |
| RK ch. 5, `wrkc05_3.htm` l. 55–57 | Static VxDs are bound into `Vmm32.vxd`. A VxD file placed in `\Windows\System\Vmm32` is loaded instead of the bound copy. |
| `wrkc05_3.htm` l. 115–123, 139 | Driver models such as IOS and network "support dynamically loaded device drivers … loaded by a device loader". "Configuration Manager attempts to find any device node that has a DevLoader= entry". The protected-mode Configuration Manager builds the hardware tree "by enumerating devices and loading dynamically loadable device drivers". |
| RK ch. 28, `wrkc28_6.htm` l. 22–36 | Configuration Manager calls the bus enumerators. "A driver is loaded for each device." Arbitrators assign resources, and the driver is then informed of its configuration. |
| RK ch. 24, `wrkc24_2.htm` l. 129 | The device ID selects the INF entry. `DevLoader=`/`DriverDesc=` go to the driver key, and `Driver=` goes to the Enum entry. |
| RK ch. 24, `wrkc24_1.htm` l. 200 | Legacy ISA devices are detected during Setup by polling. Their configuration is stored as static registry values. |
| RK ch. 5, `wrkc05_4.htm` l. 643–681 | Bootlog.txt has records such as "Dynamic load device", "Dynamic init device", "Dynamic load success" and "LoadFailed". "If you see an entry such as DynamicInitDevice=PPPMAC but there is no matching entry such as DynamicInitSuccess=PPPMAC, that VxD failed to load." |
| RK ch. 5, `wrkc05_8.htm` l. 278 | "When starting Windows 98 in Safe Mode, only the mouse, keyboard, and standard VGA device drivers are loaded." |
| [Win95 DDK S3504/S3505/S3506](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S3505.HTM) (Microsoft DDK text, mirror) | Dynamic VxDs are marked DYNAMIC. They receive `SYS_DYNAMIC_DEVICE_INIT`/`EXIT` instead of `Device_Init`/`Init_Complete`, and "the control procedure has the option of rejecting either the load or the unload request". "No cleanup is performed by the services that unload the device." |
| [DDK S350F](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S350F.HTM) `VXDLDR_LoadDevice` | Returns the DDB address. Failures set carry with `VXDLDR_ERR_BAD_DEVICE_FILE`, `DEVICE_REFUSED`, `DUPLICATE_DEVICE`, `FILE_OPEN_ERROR`, `FILE_READ`, `OUT_OF_MEMORY` and others. |
| [DDK S3507](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S3507.HTM) | "If a dynamically loadable VxD provides VXD services, it cannot be dynamically unloaded." |
| [DDK S2305](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2305.HTM), [S2301](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2301.HTM) | A VxD exports one entry, its DDB, at ordinal 1. Services are appended only, and `Get_Version` comes first. |
| [DDK S22F5](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S22F5.HTM) | `_ITEXT`/`_IDATA` are discarded after init. "When the VMM loads the virtual device, it fixes all offsets" (fixups). |
| [DDK S2F58](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2F58.HTM) | IOS drivers live in `SYSTEM\IOSUBSYS`. IOS reads the driver's data from the DDB returned by the loader, and "any port driver that fails to locate hardware … will be unloaded". |
| [KB Q140731](https://techshelps.github.io/MSDN/KB/Source/win32ddk/q140731.htm) | `DevLoader=*CONFIGMG` with `DeviceDriver=MYDEVICE.VXD`. Configuration Manager sends `PNP_NEW_DEVNODE`. |
| [RK ch. 27, Microsoft Learn](https://learn.microsoft.com/en-us/previous-versions/cc768197(v=technet.10)) | Driver signature checking applies at install time and is opt-in. No source says the loader verifies a VxD when it loads it. |

### 2.2 Linux v6.12

| Source | What it establishes |
| --- | --- |
| [`arch/x86/kernel/module.c`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/arch/x86/kernel/module.c?h=v6.12) `apply_relocate` l. 39–79 | i386 accepts `R_386_32` (`*location += sym->st_value`), and `R_386_PC32` and `R_386_PLT32` (`+= st_value - location`). Any other type: "Unknown relocation", `-ENOEXEC`. `X86_32` selects `MODULES_USE_ELF_REL`, so RELA is refused. |
| [`kernel/module/main.c`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/kernel/module/main.c?h=v6.12) `load_module` l. 2854–3064 | The sequence is signature check, ELF validity (`ET_REL`, machine, symbols), layout, `simplify_symbols`, `apply_relocations`, `post_relocation`, icache flush, `module_enable_rodata_ro`/`text_rox`, `do_init_module`. Failure unwinds through labels in reverse (l. 3011–3062). |
| same, `simplify_symbols` l. 1392–1461 | `SHN_COMMON`: "please compile with -fno-common", `-ENOEXEC`. A missing import: "Unknown symbol", `-ENOENT`. The loop reports every missing symbol before failing. |
| same, `do_init_module` l. 2514–2642 | An init error frees the whole module. After a successful init, the `.init*` sections are freed. |
| same, `delete_module` l. 700–776 | Unloading needs `CONFIG_MODULE_UNLOAD`, a zero refcount and no dependants, and calls `exit()`. |
| [`kernel/module/strict_rwx.c`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/kernel/module/strict_rwx.c?h=v6.12) | "section %s (index %d) has invalid WRITE\|EXEC flags" refuses the module. Text becomes ROX, rodata RO and data NX. |
| [`kernel/module/version.c`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/kernel/module/version.c?h=v6.12), [kbuild modules](https://www.kernel.org/doc/html/v6.12/kbuild/modules.html) | Each exported symbol has a CRC of its full prototype, kept in `Module.symvers` and in the module's `__versions`. A mismatch gives "disagrees about version of symbol", and the load is refused. |
| [`include/linux/export.h`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/include/linux/export.h?h=v6.12) | `EXPORT_SYMBOL` records become `__ksymtab`. `find_symbol` searches only those tables, so non-exported kernel globals are invisible to modules. |
| [`scripts/mod/file2alias.c`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/scripts/mod/file2alias.c?h=v6.12) `do_pci_entry` | `MODULE_DEVICE_TABLE` becomes `pci:v…d…sv…sd…bc…sc…i…` aliases. udev loads the module whose alias matches the device's `MODALIAS`. |
| [module signing](https://www.kernel.org/doc/html/v6.12/admin-guide/module-signing.html) | An appended signature is checked first in `load_module`. With enforcement, unsigned or mismatched modules are refused. |

### 2.3 ELF i386

| Source | What it establishes |
| --- | --- |
| [SCO i386 ABI (1997)](https://www.sco.com/developers/devspecs/abi386-4.pdf) | "The Intel386 architecture uses only Elf32_Rel relocation entries, the field to be relocated holds the addend." `R_386_32` (1) = S+A, `R_386_PC32` (2) = S+A−P, `R_386_PLT32` (4) = L+A−P. |
| [i386 psABI](https://gitlab.com/x86-psABIs/i386-ABI) | `R_386_16/PC16/8/PC8` are "not conformant to this ABI". |
| [Linux bb73d07148c4](https://git.kernel.org/tip/bb73d07148c405c293e576b40af37737faf23a6a), [LLVM a084c0388e2a](https://github.com/llvm/llvm-project/commit/a084c0388e2a59b9556f2de0083333232da3f1d6) | "clang-12 -fno-pic … can emit R_386_PLT32". "As far as the kernel is concerned, R_386_PLT32 can be treated the same as R_386_PC32." |

### 2.4 Repository precedents

- **Relocatable family object.** `stage_radeon_kms` (`build_kernel.py:212-334`)
  and `scripts/linuxdrm_combine.py` `combine_module` (100-122) already build
  one `ld.lld -r` object per family. They keep only listed globals
  (`--keep-global-symbol`), namespace the shared layer, dry-run the link
  against the kernel objects, audit FPU/SIMD and list large statics.
- **Kernel-side hash verification of a driver package.** The NDIS store does
  this: `ndis_package_admit` (`ndis/package_kernel.c:23-90`) and `ndp_verify`
  (`ndis/package.c:68-97`) check a `manifest.ndp` with per-file SHA-256 and a
  seal, then `system_admit`. The kernel has SHA-256 in `lib/sha256.c`
  (`include/ciuki/sha256.h:12-16`).
- **Firmware files.** They are read from `Y/Firmware` without a hash check
  today. Section 4.9 and decision N6 of `gpu-platform-complete.md` (727-737)
  propose an image-written manifest checked by the kernel.
- **Memory.**
  - `<ciuki/kpages.h>` (44-62) allocates NORMAL runs and never ISA DMA.
  - The ledger owners are in `include/ciuki/ledger.h:9-14`.
  - The direct map at `0xC0000000+phys` reaches 768 MiB (`vmm.c:12`). It uses
    4 MiB pages where `direct_large` allows them (`vmm.c:104-135`), and "a
    4 MiB page is never remapped or split after vmm_init".
  - Kernel text and rodata are read-only with `CR0.WP` set
    (`arch/entry.asm:55-56`; `boot-memory.md:760`).
  - Non-PAE i686 has no NX (`execution-abi.md:1322`).
  - The kernel is uniprocessor (`include/ciuki/cpu.h:1`).
- **Binding today.**
  - The PCI inventory is `registry.c` `pci_scan` (370-428) with
    `struct pci_func` (`registry.h:23-30`).
  - Display uses `drivers[]` (`drivers/video/registry.c:30-53`) and the
    declarative `display_match` (`display_driver.h:10`), and selection checks
    `system_admit`, `owns` and `probe` (registry.c:121-192).
  - Audio uses an ordered `if` chain (`audio/backend.c:583-642`).
  - NICs use `net_drivers[]` (`drivers/net.c:118-127`).
  - Policy is `system_admit` (`system_settings.h:255-258`) with
    `hwprofiles.cfg` `driver=`.
  - Automatic Skip Driver uses `class_begin`/`class_end`/`skipped`
    (`core/init.c:162-172`, `bootstat.h:20-32`), and per-device display
    markers come from DM8 (`drivers/video/attempt.c`).

### 2.5 Unloading (round 2)

**Windows 95/98 DDK** (Microsoft DDK text on the techshelps.github.io mirror;
pages under `https://techshelps.github.io/MSDN/WIN95DDK/HTML/`):

| Source | What it establishes |
| --- | --- |
| S3511 `VXDLDR_UnloadDevice` | "Unloads a VxD from memory." The VxD is named by device ID, or by module name when the ID is −1. Failure sets carry with an error code in EAX. |
| S350F (shared error list) | `VXDLDR_ERR_DEVICE_REFUSED` ("Specified device operation not allowed"), `DUPLICATE_DEVICE`, `NO_SUCH_DEVICE`. "You must call either the VXDLDR_DevInitSucceeded or VXDLDR_DevInitFailed service … before calling VXDLDR_UnloadDevice." |
| S3505 | "The control procedure has the option of rejecting either the load or the unload request." At `SYS_DYNAMIC_DEVICE_EXIT` "it should release any resources and hooks it has acquired. No cleanup is performed by the services that unload the device." It must call `Unhook_V86_Int_Chain` and `Cancel_Call_When_Idle`. |
| S351A | The refusal is the carry flag (`call [VSAMPLED_Control]` / `jc error_handler`). |
| S3507 | "If a dynamically loadable VxD provides VXD services, it cannot be dynamically unloaded. Dynamically loadable VxDs must release any acquired resources when they are unloaded; the system does not release the resources automatically." |
| S2574 `CONFIG_TEST` (`CAN_STOP`, `CAN_REMOVE`) | "The driver should not grant permission if it cannot stop using its current configuration or is not prepared for the device to be removed." |
| S2575 / S2576 | After a refused test the driver "should continue operation as before". After a granted test it prepares for `CONFIG_STOP` or `CONFIG_REMOVE`. |
| S256F `CONFIG_REMOVE` | The driver deallocates the devnode's instance data and stops "using the device node, the associated hardware, and the allocated configuration". "This message is not always preceded by the CONFIG_TEST_CAN_REMOVE message." |
| S2512 `CONFIGMG_Disable_DevNode` | `CM_DISABLE_POLITE` asks the driver and lets it refuse; `CM_DISABLE_ABSOLUTE` stops it anyway. A devnode that "failed the CONFIG_TEST/CONFIG_TEST_CAN_STOP message" is `CR_NOT_DISABLEABLE`. |
| S2AC0 | "The Configuration Manager unloads the device node's VxD when the device enable count is zero." |
| S24A8 (sample) | Per-instance accounting: the dynamically loaded VxD is unloaded when its last instance leaves (`CONFIG_REMOVE` → `LeaveInstance`). |
| S2745, S2794 (VCOMM) | "When a driver's open count reaches 0, it is unloaded from memory." "Plug-and-play port drivers are unloaded when all ports supported by the driver are closed." |
| S34BD, S279D | `VPICD_Force_Default_Behavior` "unvirtualizes an IRQ"; a port driver removes its interrupt handler this way when it closes the port. |
| S32E6, S31A9 | `Cancel_Time_Out` takes a time-out "which has not yet been processed or canceled"; the callback zeroes the handle first, so cancellation cannot race it. |
| S2542 | Removal detected only after the fact "does not give applications the opportunity to close their files". |
| Win32 SDK, "Loading and Opening the VxD" / "Closing a VxD" (`devio_0yqs`, `devio_0nac`) | "The system maintains a reference count for dynamically loadable VxDs." "If the reference count is decremented to zero, the VxD receives the SYS_DYNAMIC_EXIT message and is subsequently unloaded." |

**Windows 98 Resource Kit** (owner's copy in `build/rskt`):

| Source | What it establishes |
| --- | --- |
| `wrkc24_3.htm` l. 163, 165 | "Disable in this hardware profile" in Device Manager. "If you see a message prompting you to restart your computer, click Yes." |
| `wrkc24_3.htm` l. 188 | Resolution changes happen "without restarting the computer when using display drivers that support this functionality". |
| `wrkc15_7.htm` l. 80 | Removing a PC Card network adapter: "an orderly shutdown of the affected network components. Windows 98 notifies applications that the network is no longer available and automatically unloads any related drivers or protocols." |
| `wrkc10_6.htm` l. 34 | Block device drivers are "loaded or unloaded as needed without restarting the computer". |
| `wrkc24_1.htm` l. 109 | Configuration Manager "dynamically loads, initializes, and unloads drivers in protected mode". |

**Linux v6.12** (`raw.githubusercontent.com/torvalds/linux/v6.12/<path>`):

| Source | What it establishes |
| --- | --- |
| `kernel/module/main.c` 700–772 `delete_module` | Refuses with dependants (`-EWOULDBLOCK`) or a module that is not LIVE (`-EBUSY`). "If it has an init func, it must have an exit func to unload" (740–745). Then `try_stop_module`, `mod->exit()`, `free_module`. |
| same, 668–681 `try_stop_module`; 831–856 `try_module_get`/`module_put` | A module is marked GOING only when unused. `try_module_get` fails once the module is no longer live. |
| same, 1294–1311 `free_module` | "Unlink carefully: kallsyms could be walking list." `list_del_rcu`, then `synchronize_rcu()`, then the memory is freed. |
| `kernel/irq/manage.c` 2017–2024 `free_irq` | "The function does not return until any executing interrupts for this IRQ have completed. This function must not be called from interrupt context." |
| `kernel/time/timer.c` 1679–1687, 1727–1734 | `timer_delete_sync`: "Upon exit the timer is not queued and the handler is not running"; the caller must not hold locks the callback needs. `timer_shutdown_sync` also refuses any later rearm. |
| `kernel/workqueue.c` 4355–4370 `cancel_work_sync` | On return the work "is guaranteed to be not pending or executing". |
| `drivers/pci/pci-driver.c` 460–500; `drivers/base/dd.c` 1242–1287 | Unbind order: notify, driver `remove()`, free the IRQ, clear `dev->driver`, release managed resources. |
| `drivers/gpu/drm/drm_drv.c` 439–496 | `drm_dev_unplug` works "while there are still open users": it marks the device unplugged, waits with `synchronize_srcu` for every section opened with `drm_dev_enter`, and clears the CPU mappings. |
| `net/core/dev.c` 10662–10727 | Unregistering a netdevice waits for every reference, rebroadcasts the event every second and warns after 10 s. |
| `sound/core/init.c` 488–567 `snd_card_disconnect` | Open files get dummy operations that return `-ENODEV`; `synchronize_irq`; `snd_card_disconnect_sync` waits until the files are closed. |
| `kernel/module/tracking.c` 26–55; `main.c` 3385–3404 | Oopses print the unloaded (tainted) modules and "[last unloaded: …]". |

**Repository building blocks for unbinding (they exist today):**

- **`irq_chain_remove`** (`registry.h:99-129`). Runs in thread context and
  "invalidates pending callbacks before returning". It returns `-EINVAL`
  while its own callback runs (retry), and `-ENOENT` when the member is
  already detached.
- **`ktimer_cancel`** (`sync.h:16-41`). "A false cancel result means a
  callback is executing: retain owner/storage until it returns."
- **`registry_quiesce`** (`registry.h:80-87`). An idle proof. Release is
  barred "while the claim still has an attached IRQ handler", and a false
  proof quarantines.
- **The display recovery ladder** `recover_mode` (`core/display.c:929-1039`),
  which is the hand-back to VESA:
  1. stop the writer and prove it idle (`fbdev_change_recover_begin`);
  2. end a native present provider;
  3. set the desktop mode through the video BIOS (`apply`, 358–378);
  4. on failure, the driver's `display_reset` (`recovery_reset`, 862–868);
  5. then safe firmware modes;
  6. then VGA text.
- **fbdev change admission** (`fbdev.c:1799-1913`). It refuses while
  initialization, a batch, a present lease or a job is in flight, and stops
  the accelerator. A transient stop refusal refuses the change.
- **DM8 keyed attempts and their Automatic Skip Driver record**
  (`video/attempt.c:86-145`, 178–296, 430–626).

### 2.6 Round 3 sources

**Linux v6.12.** Each file was read at tag `v6.12` (from
`git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/<path>?h=v6.12`,
and `raw.githubusercontent.com/torvalds/linux/v6.12/<path>`), and each line
below was checked in the downloaded file.

| Source | What it establishes |
| --- | --- |
| `kernel/time/timer.c` 1682, 1713 | `timer_delete_sync`: "Callers must prevent restarting of the timer"; for teardown it sends the caller to `timer_shutdown_sync()`. |
| same, 1726–1762 `timer_shutdown_sync` | "Shutdown a timer and prevent rearming". When it returns, the timer is not queued, its callback is not running, and "@timer cannot be enqueued again. Any attempt to rearm @timer is silently ignored." |
| `kernel/module/main.c` 654–681 | `try_release_module_ref`, then `try_stop_module`: "If it's not unused, quit unless we're forcing", `return -EWOULDBLOCK`. Only then "Mark it as dying", `MODULE_STATE_GOING` (677). |
| `drivers/gpu/drm/drm_drv.c` 439–491 | `drm_dev_enter` "marks and protects the beginning of a section that should not be entered after the device has been unplugged", and `drm_dev_exit` ends it (466). `drm_dev_unplug` (482) waits with `synchronize_srcu` (491) before it unregisters the device. |
| `lib/debugobjects.c` 959–1019; `mm/slub.c` 2273 | `debug_check_no_obj_freed` walks the freed range. An object still `ODEBUG_STATE_ACTIVE` there is reported ("free") and fixed up (987–990). Slab free calls it. |
| `drivers/base/devres.c` 510–517 | `devres_release_all`: "Release all resources associated with @dev. This function is called on driver detach." |

**LLVM.** The [`llvm-objcopy` guide](https://www.llvm.org/docs/CommandGuide/llvm-objcopy.html)
describes `--dump-section <section>=<file>`: "Dump the contents of section
<section> into the file <file>." The option is keyed on a section name.

**Repository** (worktree head `e1bb10b45`):

| Fact | Where |
| --- | --- |
| `pmm_free` changes the bitmap, the zone counts and the ledger, and never a mapping | `core/pmm.c:325-343` |
| Kernel PDEs 768–1022 point at page tables shared by every address space, and 4 MiB pages are never placed below 16 MiB | `core/vmm.c:110-135`, 235-248 |
| The read-only image is `[__text_start, __rodata_end)`, and `vmm.c` is the only user of `__rodata_end` | `core/vmm.c:10-21`, 274-276; `linker.ld` |
| The reclaim wake is called under PMM exclusion; the reclaim slice runs in the worker | `core/reclaim.c:45-54`, 265-339 |
| `recover_record` stores the caller's `trigger`/`why` pointers, and the evidence reader returns them | `drivers/fbdev.c:140`, 1977-1986, 1597-1598 |
| `ktimer_arm` cancels and re-arms unconditionally; `ktimer_cancel` has no sticky state | `core/sync.c:370-402` |
| `stop_locked` masks, stops, detaches, releases and frees; `quarantine_locked` masks and revokes bus mastering | `drivers/net.c:271-292`, 298-346 |
| `change_admit` refuses before the stop with `changing` cleared, and treats `-EBUSY`/`-EAGAIN`/`-EINTR` from `stop` as a refusal that keeps the accelerator | `drivers/fbdev.c:1799-1913` |
| `recover_mode` records a refused admission as `BLOCKED`, and its ladder ends in NORMAL, SAFE, TEXT or BLOCKED | `core/display.c:929-1039` |
| Sector 9 is CBS1; Setup's formatter leaves 9–31 zero; the black box is at 32–159 | `bootstat.h:17`, `sdk/libdisk/disk.c:353`, `blackbox.h:8` |
| `EALREADY`, `EINPROGRESS`, `ETIMEDOUT` and `ECANCELED` are CiukiOS errno values | `abi.h:568-575` |

## 3. Measurements of the module boundary (host, this round)

### 3.1 Relocation census

`llvm-readelf -r` over the 1,263 object files of the integration build
(including debug sections) found these relocation types:

| Type | Count |
| --- | ---: |
| `R_386_32` | 2,098,153 |
| `R_386_PC32` | 152,777 |
| `R_386_PLT32` | 17 |
| Any other type | 0 |

All 17 `R_386_PLT32` relocations come from the jitterentropy units, which
are compiled at `-O0`.

### 3.2 Section census

- No `COMMON` symbols.
- No `.tdata`/`.tbss`, no `SHT_GROUP` (COMDAT), no `.eh_frame` and no
  `.init_array`/`.ctors`.
- `.text.unlikely.` appears in four objects.
- The probe tables (`.f1probes`–`.f6probes`) appear only in `probes_*`,
  `drivers_ata_probe`, `drivers_fbdev_probe` and `drivers_i8042_probe`, none
  of which is a module candidate.
- `.modinfo` (17 bytes, `version=13.4.0.0`) comes from the X.Org VMware DDX
  (`vmware_drv_modinfo`). No relocation references it.

### 3.3 Interface census

For each group: the symbols it imports from built-in code, and the symbols of
its own that built-in code references. The union of the built-in symbols
imported by all candidates is **241**: functions, the libc helpers, and the
data objects `g_ticks`, `g_cpu_tsc`, `g_tsc_per_ms` and `__stack_chk_guard`.

| GPU family | Imports | Referenced by built-in code |
| --- | ---: | --- |
| SiS | 94 | `sis300_driver`, `sis315_driver` |
| Savage | 114 (+29 AGP/DRI1) | `s3savage_driver`, `render3d_qualification_report` |
| VMware SVGA | 86 (+157 `linuxdrm`) | `vmwaresvga_driver` |
| Mach64 | 90 | `mach64_driver` |
| Radeon | 99 | `radeon2d_driver`. Built-in code also holds weak references to `radeon_kms_backend*`, which no object defines. |
| Intel i740/i810/i830+ | 109 | four `*_driver` |
| S3 Trio64/ViRGE | 75 | two `*_driver` |
| Every other GPU family | 39–91 | one `*_driver` |

| Audio and NIC group | Imports | Referenced by built-in code |
| --- | ---: | --- |
| emu10k1 | 52 | 11 |
| audiomore | 52 | 10 |
| audioroute | 38 | 4 |
| crystal | 36 | 3 |
| maestro3 | 19 | 2 |
| audiotrident | 35 | 0 (its 16 entry points are called by the 83-byte native wrapper `drivers/trident.c`) |
| `netlinux` | 30 | 1 (12 more are called by the native wrappers `drivers/net_{forcedeth,r8169,sis900}.c`) |

So every GPU family already has the shape of one exported descriptor. Audio
and NIC families need their match/ops/resources entry points folded into one
descriptor first (KM3).

### 3.4 Prototype modules

Each prototype is built in four steps:

1. `ld.lld -m elf_i386 -r` of the family's linked objects.
2. `llvm-objcopy --strip-debug`, which also removes `.comment`,
   `.note.GNU-stack` and `.llvm_addrsig`.
3. Localisation of every global except the family's driver symbols.
4. Measurement with `llvm-size`, `llvm-readelf` and `llvm-nm`.

All seven linked without a duplicate definition. In this table "text+rodata"
is the allocated read-only part, and "Imports" are the undefined symbols,
libc included.

| Prototype | Objects | File bytes | text+rodata | data | bss | Relocations (`R_386_32` / `PC32`) | Imports |
| --- | ---: | ---: | ---: | ---: | ---: | --- | ---: |
| SIS | 9 | 830,496 | 624,278 | 10,592 | 1,300 | 8,193 / 9,233 | 94 |
| SAVAGE (+ AGP) | 10 | 580,136 | 456,077 | 424 | 40,636 | 7,823 / 2,245 | 138 |
| VMSVGA (+ private `linuxdrm`) | 12 | 781,784 | 556,997 | 6,956 | 6,000 | 8,866 / 6,717 | 97 |
| MACH64 | 9 | 429,516 | 320,984 | 3,796 | 2,308 | 4,804 / 3,539 | 99 |
| TDFX | 13 | 271,352 | 198,745 | 2,616 | 6,872 | 3,366 / 1,433 | 91 |
| EMU10K1 | 22 | 213,356 | 150,906 | 0 | 1,832 | 2,369 / 2,340 | 55 |
| CIRRUS | 2 | 18,100 | 11,591 | 8 | 260 | 327 / 80 | 39 |

- **File overhead.** Relocations, symbols and strings add 30–40 % on disk.
  They are not resident.
- **Private `linuxdrm`.** Linking it into VMSVGA leaves only kernel imports:
  the shared-layer approach of KM1 works.
- **Savage `engine`.** The 35 KB `engine` object that fx-bootmap had to keep
  in the image's bss moves to NORMAL memory with its module.

## 4. Decisions

### KM1 Scope: what becomes a module, what stays built in

**Modules.** A module is an optional device-driver family whose device is
enumerated on a bus and which is not needed to read the system volume, show
a picture or accept a key. Names are 8.3 and upper case:

- **Every accelerated graphics family**, one module per family, containing
  the 2D driver, DDX port, 3D owner, Mesa/DRM glue and any AGP or Linux DRM
  layer the family uses:
  - `CIRRUS.CKM`, `TRIDENT.CKM`, `CHIPSHQV.CKM`, `NEOMAGIC.CKM`,
    `RIVA128.CKM`
  - `S3.CKM` (Trio64/ViRGE/legacy), `SAVAGE.CKM`, `MATROX.CKM`
  - `MACH64.CKM`, `RAGE128.CKM`, `RADEON.CKM` (radeon2d plus the KMS module)
  - `NVIDIA.CKM` (nv2d plus nouveau), `SIS.CKM`, `UNICHROM.CKM`, `TDFX.CKM`
  - `INTEL.CKM` (i740/i810/i830+), `VMSVGA.CKM`

  Every graphics family is a module, even below 16 KiB (Cirrus is 9 KB). The
  display table then holds only stubs and the built-in VESA path, so there is
  one display path to test. DM12, "generic code never names a driver", is
  thereby enforced by the linker.
- **Linux audio ports:** `AUDMORE.CKM`, `EMU10K1.CKM`, `AUDTRID.CKM`,
  `CRYSTAL.CKM`, `MAESTRO3.CKM` and `AC97ICH.CKM` (audioroute).
- **Linux NIC ports:** `FORCEDTH.CKM`, `R8169.CKM` and `SIS900.CKM`. Each one
  links its own private copy of the 40 KB `netlinux` service layer, after
  the conversion described below.

The lead accepted this scope on 2026-11-25 at 14:18 (section 7.1, items 2
and 7).

**Shared layers.** Shared code that a module family needs is linked
privately into each module that uses it: `linuxdrm`, AGP and the `netlinux`
services. The build namespaces it as `combine_module` does today. One display
family binds per boot (DM1, `display-driver-model.md:50-61`) and one audio
backend is selected, so a private copy costs disk space, not RAM.

This contract has **no module-to-module imports**. So there is no dependency
order between modules and no reference count between them, and none of the
waiting Linux needs for that (`ref_module`, `resolve_symbol_wait`). The
unload counts of KM10 are per module and per binding only.

**A private shared layer names no other family (review finding 4).**
`netlinux/native.c` does name other families today:

- `port_for()` (44–51) compares the driver name with the three ports and
  returns `nlc_forcedeth_port`, `nlc_sis900_port` or `nlc_r8169_port`.
- `nlc_native_idle()` (68–81) branches on the same three ports.
- Built-in code calls into the layer:
  `nlc_native_firmware_bind(&storage_get()->vfs)` (`core/init.c:349`).

K4 converts the layer before any NIC becomes a module:

- `struct netif_driver` gains `data`, the Linux `driver_data` analogue.
  `NLC_NATIVE_DRIVER` (`netlinux/native.h`) stores the port in it, and
  `port_for()` returns `d->driver->data`.
- Each port's register-level idle test moves into the port as its own
  `idle`. The wrapper's `netif_driver.idle` (`net.h:32`) points at it.
- The `init.c` call is removed. Each private copy of the core asks for the
  system volume at its first `init`, through an exported accessor that
  returns the value `init.c` passes today.

After the conversion the core references no port symbol, and no built-in
code names a netlinux symbol. The KM14 import check enforces this: a module
whose undefined symbols include a symbol that is not exported, such as
`nlc_sis900_port`, fails the build.

**Built in.** Each item has its reason:

- **Boot-critical, per the directive:**
  - ATA/IDE and the chipset timing drivers, storage and the filesystems,
    because the system volume must be readable before anything can load.
  - The LFB console, fbdev, the VESA DDX port (DM6, the universal mode
    setter) and the display core (`video/registry.c`, `attempt.c`, `swdib`,
    the `render3d` framework).
  - `xddx` services and the DRI1 core. Built-in code references 13 `drm_*`
    symbols.
  - The PS/2 i8042 driver and firmware input.
  - PIC/PIT, the PCI inventory and ACPI/APM/power.
- **Not device drivers**, outside this contract: the audio framework
  (`audio_*`), the network core and lwIP, the DOS VM, Win32, USB host and HID
  (217 KB).
  - USB is a candidate for a later revision, once USB keyboards are boot
    input on legacy-free boards. BIOS legacy emulation covers boot input
    today (`hardware-baseline.md:25`).
- **Small native drivers:**
  - Native NICs: `e100` 4,850 bytes, `rtl8139` 2,476, `ne2000` 2,904,
    `rhine` 3,981 and the rest, 32,288 in total.
  - Native audio: 107,141 bytes, of which the AC'97 codec layer that the
    ports import is 37,159.

  An audio or NIC family becomes a module only when it is at least 16 KiB
  resident, the same line `tests/host/test_kernel_boot_statics.py` uses. A
  module costs at least two pages plus its manifest record and load time, and
  a 3 KB driver would waste most of a page.
- **The ISA PnP enumerator.** `drivers/audiomore/pnp_port.c` sits inside the
  audio port today. It becomes a built-in bus service that reports EISA IDs.
  - fx-bootmap2 already moves its 173,476-byte workspace out of `.bss`, into
    a NORMAL allocation made after heap initialization
    (`bootmap2-measure.log`: 173,476 → 620 bytes).
  - K3 allocates the workspace when the scan starts and frees it after the
    scan.

### KM2 Module file format

- **Container.** ELF32 `ET_REL`, `EM_386`, `ELFDATA2LSB`, `EV_CURRENT`,
  `e_flags` 0, with no program headers. It is produced by
  `ld.lld -m elf_i386 -r` from the family's existing objects, compiled with
  the unchanged kernel `CFLAGS` (`build_kernel.py:45-54`): `-fno-pic`, the
  4 KiB frame limit and the stack protector. There is no new compiler mode.
- **Extension.** `.CKM` (Ciuki Kernel Module). `.SYS`, `.VXD`, `.DRV` and
  `.KO` stay reserved for the Windows and Linux formats, which CiukiOS never
  loads into ring 0 (`ndis-loader-boundary.md`).
- **Allocated sections allowed.**
  - `.text` and `.text.*`: `AX`.
  - `.rodata`, `.rodata.*` including the mergeable `.rodata.str*`/`.cst*`,
    and `.ckm.info`: `A`.
  - `.data`, `.data.*`: `WA`.
  - `.bss`, `.bss.*`: `WA` `NOBITS`.
- **Non-allocated sections allowed.** `.symtab`, `.strtab`, `.shstrtab`,
  `.rel<allocated section>`, `.ckm.meta`, `.ckm.versions` and
  `.ckm.versions_ext`.
- **Refused at build and at load.** Any other section, and specifically:
  - `SHT_RELA`.
  - Any section with `SHF_WRITE|SHF_EXECINSTR`.
  - `SHF_TLS`, `SHT_GROUP`.
  - `.init_array`/`.fini_array`/`.ctors`/`.dtors`/`.preinit_array`.
  - `.eh_frame` (also discarded from the kernel, `linker.ld:87`).
  - `.f1probes`–`.f6probes`. Probe tables stay built in.
  - `.modinfo`. The build drops the VMware DDX's unreferenced one.
  - Debug sections, which are stripped but kept in the host sidecar of KM12.
  - `.note*`, `.comment`, `.llvm_addrsig`.
  - Any section with alignment above 4096.
- **Symbols.**
  - After `ld -r`, the build localizes every defined global except
    `ckm_module`, with `--keep-global-symbol` as `combine_module` does. Like
    the VxD DDB at ordinal 1 (DDK S2305), there is exactly one entry.
  - Undefined symbols stay global. They are the module's imports.
  - `SHN_COMMON` is refused. The census found none, and clang defaults to
    `-fno-common`.
  - A weak undefined import is an ordinary import: it must be exported and
    never silently resolves to 0.
- **`.ckm.meta` (non-allocated).** This replaces round 1's `.ckm.ids`. It
  holds the family's declarative records, written with `CKM_PCI_IDS(...)`,
  `CKM_ISAPNP_IDS(...)`, `CKM_PROVIDER(...)` and `CKM_COMPANION(...)`. The
  records are fixed-size, hold their strings inline and contain no pointers,
  so the build can parse them without applying relocations. This is the
  analogue of `MODULE_DEVICE_TABLE`. There are three kinds:
  - **Providers:** the stable ID, the class, and for display the attempt
    files and the 3D mask.
  - **Device IDs:** each one names the provider that claims it.
  - **Companions:** see KM8.

  The build copies them into the manifest (KM7). The loader never parses
  them. It compares the relocated descriptor with the manifest's copy
  instead (KM9 step 11).
- **`.ckm.versions` (non-allocated).** One record per import whose name is
  fewer than 60 bytes (excluding NUL),
  `struct { uint32_t version; char name[60]; }`, the analogue of Linux
  `__versions`. The build stamps it from the export table (KM4); its existing
  64-byte records are unchanged.
- **`.ckm.versions_ext` (non-allocated, optional).** Imports with names of
  60 bytes or more use a second section: a sequence of a little-endian u32
  version followed immediately by the full NUL-terminated name, without
  padding or a fixed name limit. Records are sorted strictly by name; empty,
  short, repeated or out-of-order names and incomplete records are refused.
  At most one section of each version format is allowed. The loader checks
  the entire extended section before resolving imports, reads unaligned
  CRCs byte-wise and compares full names through their terminating NUL.
  Only the diagnostic record's copy is bounded (`kmod_error.symbol`).

  **fx-kmodext source check.** Linux's extended modversions separate the
  u32 CRC array (`__version_ext_crcs`) from concatenated NUL-terminated names
  (`__version_ext_names`): [upstream modpost, `add_extended_versions`](https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux.git/+/85cdaca6970028bf6f544c355c90035586836ddf/scripts/mod/modpost.c),
  [Linux v6.14 `version.c`, `check_version` and the extended iterator](https://github.com/torvalds/linux/blob/v6.14/kernel/module/version.c), and
  [kbuild's version information formats](https://docs.kernel.org/kbuild/modules.html#version-information-formats).
  The directive cites v6.13, but that tag's
  [modpost](https://github.com/torvalds/linux/blob/v6.13/scripts/mod/modpost.c)
  and [Kconfig](https://github.com/torvalds/linux/blob/v6.13/kernel/module/Kconfig)
  have no extended modversions. CKM adopts the full-name/CRC mechanism,
  packing each CRC beside its name to meet the directive's single additional
  section requirement. Short imports stay in the fixed table; unlike Linux's
  extended-table preference, both tables are checked and a missing version
  always refuses the load. No descriptor or user ABI record changes.

### KM3 Descriptor (the one entry)

The descriptor is declared in a new kernel-internal header,
`src/kernel/include/ciuki/kmod.h`. It is not part of the user ABI. The user
ABI changes only for Device Manager (KM13).

```c
#define CKM_MAGIC         0x314D4B43u  /* "CKM1" */
#define CKM_CONTRACT      1u
#define CKM_PROVIDERS_MAX 8u
enum ckm_class { CKM_DISPLAY = 1, CKM_AUDIO = 2, CKM_NET = 3 };
struct ckm_provider {
    uint32_t class;                 /* equals the module's class */
    uint32_t meta;                  /* its record among the module's manifest providers */
    const void *ops;                /* the class schema, inside the read-only run */
};
struct ckm_module_info {            /* section .ckm.info, symbol ckm_module */
    uint32_t magic, size, contract;
    uint32_t exports_version;       /* KM4 whole-table version built against */
    uint32_t layout_version;        /* KM4 ckm_layout: these structs and the class schemas */
    char name[13];                  /* 8.3 file name; equals the manifest record */
    int (*init)(void);              /* NULL, or 0 / -errno */
    void (*exit)(void);             /* required when init is set; KM10 step 9 */
    uint32_t provider_count;        /* 1..CKM_PROVIDERS_MAX; equals the manifest */
    const struct ckm_provider *providers;
};
```

**Provider `ops` types (the class schemas of KM4).**

- **`CKM_DISPLAY`:** a `const struct display_driver *`
  (`display_driver.h:101-212`). For example, SIS provides `sis300_driver`
  and `sis315_driver`. Unbinding uses entry points that already exist: the
  accelerator's `stop`, `quarantine`, `fallback`, `display_reset` and the
  mode provider's `end`/`complete` (KM10.6). No member is added.
- **`CKM_AUDIO`:** a new `struct audio_backend_driver { name, kind, match,
  ops, resources, remove }`. It is distilled from the entry points that
  `audio/backend.c` calls today: `*_match`, `*_ops`, `*_resources`, and the
  emu10k1 and audiomore extras. `remove(dev)` is new. It does five things:
  - stops the engine and its DMA;
  - removes its IRQ chain member;
  - cancels its timers;
  - stops its tasks;
  - frees what `ops` allocated for the device.

  It runs only after the audio core has proven that no stream is open
  (KM10.4).
- **`CKM_NET`:** a `const struct netif_driver *` (`net.h:27-46`). The native
  wrappers `net_forcedeth.c`, `net_r8169.c` and `net_sis900.c` move into
  their modules. `struct netif_driver` gains two members:
  - `remove(struct netif *)`, the undo of `init`. The netlinux native owner
    keeps its seven-page arena and its driver context across `stop`
    (`netlinux/native.c:8-10`, 92–115), so `stop` alone frees nothing.
  - `data`, the Linux `driver_data` analogue (KM1).

**Rules.**

- **`init`** may allocate private state and must undo itself when it fails.
  It must not register IRQs, timers, tasks, work, devices or files. Those
  belong to the provider start paths, which run only after binding.
- **`exit`** is required whenever `init` is set.
  - Linux refuses to unload a module that has init but no exit
    (`delete_module`, `main.c` 740–745), and every CiukiOS module can be
    unloaded.
  - `exit` runs once, after every binding is gone. It frees what `init`
    kept, and it cannot refuse.
  - Refusal happens earlier, at the binding's query step (KM10.4), just as
    a VxD's `CONFIG_TEST` refusal (DDK S2574) comes before `CONFIG_REMOVE`.
  - `exit` also runs when every provider rejects its binding at load
    (KM9 step 16). Nothing that a successful `init` kept can leak (review
    finding 10).
- **Tables of code pointers live in the read-only run.** That covers the
  descriptor, the provider array, every class schema and every table they
  reach statically, such as a `display_mode_provider` or a
  `render3d_family`. KM9 step 11 checks it.
- **A module never registers itself in a kernel table.** The loader returns
  bindings to the subsystem that asked for the load (KM8), just as VXDLDR
  returns the DDB and IOS reads `DDB_Reference_Data` from it (DDK S2F58).

### KM4 Exported kernel interface and versioning

**Markers in the headers.** Module-facing declarations in the kernel headers
carry one of three markers, each of which expands to nothing in C:

- `CKM_EXPORT`, for example `CKM_EXPORT void klog(const char *fmt, ...);`.
- `CKM_EXPORT_RETAINS(<table>, <release>)` on a registration call that
  stores a caller's pointer (KM10.7).
- `CKM_SCHEMA(<class>)` on the class schema struct definitions.

**The generator.** The canonical build's generator,
`scripts/kmod_exports.py`, does four things:

1. **Collects** every marked declaration from the headers under
   `src/kernel/include` and the subsystem headers that modules include.
2. **Versions** each symbol over its complete canonical type graph (review
   finding 5). The graph comes from the target compiler:
   `clang --target=i686-unknown-elf <kernel CFLAGS> -fsyntax-only -Xclang
   -ast-dump=json` runs on one generated unit that includes the
   module-facing headers. Sizes and offsets are measured as
   `scripts/test/abi_layout_dump.py` measures `abi.h`.

   Starting at the declaration, the generator serializes, recursively and
   in member order:
   - **The function type:** return type, every parameter type, the variadic
     flag and the calling-convention attributes (`regparm`, `stdcall`,
     `noreturn`). For an object, its type and qualifiers.
   - **Every record reached** by value, pointer or array: its kind, size and
     alignment. For every member: name, canonical type, offset, bit-field
     width and array extent.
   - **Every function-pointer member's full signature.**
   - **Every enum reached:** its underlying type and each constant's name
     and value.
   - **Every typedef**, resolved to its canonical type. The typedef's own
     name is not hashed.
   - **An incomplete (opaque) struct**, by its tag only.

   Parameter names, comments and the order of declarations are not hashed.
   The version is the first 32 bits of the SHA-256 of the serialization.
   This is the role genksyms' CRC plays in Linux (kbuild "Module
   Versioning"), with the layout added. An ops callback that gains an
   argument therefore changes the version, even when the size and offset
   of its pointer do not.
   - **Schema roots.** Interfaces reached only through `const void *` (the
     provider `ops`) are roots of their own:
     - `CKM_SCHEMA(CKM_DISPLAY)` on `struct display_driver`;
     - `CKM_SCHEMA(CKM_AUDIO)` on `struct audio_backend_driver`;
     - `CKM_SCHEMA(CKM_NET)` on `struct netif_driver`.
   - **`ckm_layout`** is the version of `struct ckm_module_info`,
     `struct ckm_provider` and the three schemas. It plays the part of the
     `module_layout` symbol that Linux checks first
     (`kernel/module/version.c`, `check_modstruct_version`). It is stamped
     into the descriptor's `layout_version`.
3. **Writes** two generated units:
   - `kmod_exports.c`: a name-sorted
     `const struct ckm_export { const char *name; const void *addr; uint32_t version; } kmod_exports[]`
     with binary search, plus `kmod_exports_version` (the first 32 bits of
     the SHA-256 of the sorted (name, version) list) and
     `kmod_layout_version`.
   - `kmod_schemas.c`: for each class, the pointer members of its schema and
     of the structures it reaches. Each entry is (offset, kind, pointed
     schema), and the kinds are code, data, string, or array with its count
     member. KM9 step 11 walks this table.
4. **Writes** `build/f0/modules/exports.tsv`, the analogue of
   `Module.symvers`. It is used to stamp both version sections (KM2) and to check every
   module.

**What modules can see.** Only marked symbols resolve. Every other kernel
global is invisible to modules, as with Linux `find_symbol` over
`__ksymtab`. The first list is the measured union of 241 symbols, reviewed
symbol by symbol:

- The libc set `KERNEL_LIBC` (`build_kernel.py:183-184`), including
  `__stack_chk_guard` and `__stack_chk_fail`, which every module imports
  because of `-mstack-protector-guard=global`.
- Mutable data exports (`g_ticks`, `g_cpu_tsc`, `g_tsc_per_ms`,
  `__stack_chk_guard`) are allowed only by name and must be reviewed. A
  read-only accessor is preferred when one exists.

There are no symbol namespaces or licence classes in this version. Every
module comes from the in-tree canonical build. Linux's GPL-only and namespace
gates serve out-of-tree modules, which CiukiOS does not load.

**Load-time check.**

- The descriptor's `exports_version` must equal `kmod_exports_version`, and
  its `layout_version` must equal `kmod_layout_version`.
- Every import needs a `.ckm.versions` or `.ckm.versions_ext` record whose
  full name and version equal the kernel's.
- A mismatch refuses the load: `reason=exports_version`,
  `reason=layout_version`, or `reason=import_version symbol=<name>`.
- A missing record also refuses it. That is stricter than Linux's warn-once
  "no symbol version".

### KM5 Symbol resolution and relocations

- **Symbols.**
  - `SHN_UNDEF` resolves through `kmod_exports` by name and version.
  - `SHN_ABS` keeps `st_value`.
  - A defined symbol, or `STT_SECTION`, becomes its section's load address
    plus `st_value`.
  - `SHN_COMMON` and any other reserved index are refused.
  - All unresolved imports are reported, with up to 16 records, before the
    refusal, as `simplify_symbols` does.
- **Relocation sections.** Only `SHT_REL` sections whose `sh_info` names an
  allocated, non-`NOBITS` section and whose `sh_link` names `.symtab`.
- **Types.**
  - `R_386_NONE` (0) is ignored.
  - `R_386_32` (1): `*P += S`.
  - `R_386_PC32` (2) and `R_386_PLT32` (4): `*P += S - P`. There is no PLT
    in the kernel. This follows Linux `apply_relocate`, bb73d07148c4 and the
    census in 3.1.
  - Any other type refuses the module: `reason=relocation_type type=<n>`.
    That covers GOT, TLS and the 16/8-bit types the psABI calls
    non-conformant.

**Bounds, with checked arithmetic (review finding 3).** The i386 ABI
computes relocation values modulo 2^32: `S + A` and `S + A − P` fill a
32-bit field. No address-bound calculation may wrap, though. Every sum and
product of values taken from the file is computed with
`__builtin_add_overflow`/`__builtin_mul_overflow`, and an overflow refuses
the module.

- **ELF header.**
  - `e_ehsize` is 52, `e_shentsize` is 40 and `e_shnum` is 1..256.
  - `e_shstrndx < e_shnum`.
  - `e_shoff + e_shnum × 40 ≤` the file size.
- **Sections.**
  - Every section that is not `NOBITS` satisfies
    `sh_offset + sh_size ≤` the file size.
  - `sh_addralign` is 0, 1 or a power of two up to 4096.
  - `.symtab` has `sh_entsize` 16 and `.rel*` has 8, and `sh_size` is a
    multiple of it.
  - `sh_link` and `sh_info` are below `e_shnum`.
- **Strings.** Every name offset is below its table's size, and a NUL ends
  the name inside the table.
- **Symbols.**
  - `st_shndx` is below `e_shnum`, or is `SHN_UNDEF` or `SHN_ABS`.
  - A defined symbol has `st_value ≤` its section's size. For
    `STT_OBJECT`/`STT_FUNC`, `st_value + st_size ≤` that size too.
- **Relocations.**
  - The target section is at least 4 bytes, and `r_offset ≤ sh_size − 4`,
    computed without wrapping. `r_offset = 0xfffffffe` is therefore refused.
  - The symbol index is below the symbol count. It is not 0, except for
    `R_386_NONE`.
- **Layout.** The RO and RW run sizes, including alignment padding, are
  summed with checks and rounded to pages. They must equal the manifest's
  page counts, or `reason=layout`.
- **Reasons.** Any other violation gives `reason=elf_header`,
  `elf_section`, `elf_symbol` or `relocation_range`.

Relocations are applied while the image is still writable (KM6). The value
written at `P` wraps modulo 2^32, as the ABI defines; only the location `P`
is bounded.

The SHA-256 of the file is checked before any of this (KM7). In the
canonical system these checks therefore catch build defects, and they keep
the loader safe on any input. The host tests run them on crafted and
mutated files (section 6).

### KM6 Memory placement and W^X

**Two runs per module.**

- **RO run.** Every executable and read-only allocated section, with
  `.text*` first, then `.rodata*`, then `.ckm.info`. It is page-aligned, and
  each section's `sh_addralign` is honoured.
- **RW run.** `.data*` followed by `.bss*`, page-aligned.

The split mirrors Linux `MOD_TEXT`/`MOD_RODATA`/`MOD_DATA`. Init sections are
not separated in this version, because the ported code has no `__init`
placement today. A later revision can add an INIT run that is freed after
`init`, as Linux and `_ITEXT` do.

**Why the RO run needs a special place.** Modules use the kernel's direct
map. Above 16 MiB that map uses 4 MiB pages wherever `direct_large` allows
them, and a 4 MiB PDE is never split after `vmm_init`, because every address
space has cloned it (`vmm.c:104-135`, 241-249, 542-543). Module text placed
under such a PDE would keep a writable alias.

**The module band.** The contract therefore defines a band: physical
`[16 MiB, 24 MiB)`, the first 8 MiB of NORMAL. `direct_large` gets one more
exclusion, "not intersecting the module band", beside the existing
read-only-image rule. The final map then covers the band with 4 KiB PTEs.

- **Page tables.** Two page tables, already inside the 256-page worst case
  of the boot-map guard (`BOOT_TABLE_PAGES`).
- **Not a reservation.** The band stays ordinary NORMAL memory. The PMM
  serves ordinary NORMAL requests from outside the band first, and from the
  band only when the rest of NORMAL is exhausted ("band last"). Modules load
  late in `drivers_init`, so they find the band free, and on a 64 MB machine
  no RAM is withheld.
- **Later loads.** A reload at run time (KM10.9) can find part of the band
  taken by ordinary allocations under memory pressure. It is then refused
  with `memory`; the band is never bypassed.

**Allocation.**

- The RO run is one physically contiguous run taken from the band.
- The RW run is any NORMAL run through the `kpages` path:
  `pmm_alloc_normal_run`, zeroed, never ISA DMA.
- If the band has no run left, the load is refused with `reason=memory`.
  W^X is never relaxed.

**Protection.** After relocation the loader makes every RO-run PTE read-only
through a new `vmm_kernel_protect(void *va, uint32_t pages, bool writable)`,
with an `INVLPG` per page. `kmap` is static today (`vmm.c:68`). Because
`CR0.WP` is set (`entry.asm:55-56`), a ring-0 write to module text then
faults just as a write to kernel text does. The protection probe
(`probes/probes.c:483-496`) extends to one module RO page. A rollback
restores the PTEs to writable before it frees the run.

**Invariant: a page leaves the module code path only writable (review 2,
finding 1).** `pmm_free()` changes the allocation bitmap, the zone counts
and the ledger, and nothing else (`pmm.c:325-343`). It never touches a
mapping. A band page given back to the PMM while its direct-map PTE is
still read-only would be handed to an ordinary allocation, which would
fault on its first write. So the contract fixes one rule:

- **Every band frame the PMM holds as free has a writable direct-map PTE.**
- **Every band frame that is reused for relocation is writable while it is
  written.**

Only two kmod functions change the protection of a band run, and every path
goes through them:

| Function | Steps, in order | Called by |
| --- | --- | --- |
| `kmod_run_unprotect(run)` | `vmm_kernel_protect(va, pages, true)`, which sets `PTE_W` and runs one `INVLPG` per page | everything below |
| `kmod_run_return(run)` | 1. `kmod_run_unprotect`; 2. zero-fill; 3. `mm_release(MM_MODULE)` and `pmm_free` per page | load rollback in steps 12–14 (KM9), retired-list trim, reclaim hook |

The run passes through four situations:

1. **Load rollback.**
   - A refusal before KM9 step 12: the run never left the writable state.
     It is zero-filled and freed directly.
   - A refusal in steps 12–14, before any module code has run:
     `kmod_run_return`.
   - A refusal in step 15 (a companion disagreement or a failed `init`):
     module code has run, so the run is retired exactly as at unload
     (situation 2), and the retained-reference scan of KM10.7 runs first. A
     reference found makes the module `DEFUNCT` (KM10.8).
2. **Unload (KM10.5 step 11).**
   1. The module record is withdrawn (KM12).
   2. `kmod_run_unprotect`.
   3. The run is filled with `0xCC` (`INT3`) and made read-only again
      (`vmm_kernel_protect(.., false)`, with `INVLPG`).
   4. It is put on the *retired* list.
   5. The RW run is zero-filled and freed at once. It was never read-only.
3. **Reuse.** A retired run is reused first by the next load that fits in
   it. The loader takes it off the list and calls `kmod_run_unprotect`
   before KM9 step 10 copies a byte into it. Step 12 protects it again.
4. **Return to the PMM** (`kmod_run_return`). This happens in two cases:
   - when the retired list holds more than 256 pages. The `kmod` worker
     trims the oldest runs at retire time;
   - when the memory manager reclaims. The hook is one step of
     `reclaim_slice()`, which runs in the reclaim worker task
     (`reclaim.c:265-339`). It is never called from `reclaim_wake()`: M1
     calls that under PMM exclusion, and it "only capture[s] a deferred
     wake" (`reclaim.c:45-54`). The step returns at most one run per slice,
     inside the slice's 500 µs guard. K1 attaches it there.

**Locking.** The retired list has its own short `irq_save` exclusion. It
does not use `kmod_lock`, so the reclaim worker never waits for a long
unbind. The loader and the hook each *take* a run off the list under that
exclusion before they change its PTEs, so a run is never in both places.
Kernel PDEs 768–1022 point at page tables shared by every address space
(`vmm.c:235-248`), and the kernel is uniprocessor, so one PTE store plus one
`INVLPG` per page reaches every context.

**Check of the whole class.** K1 adds two checks:

- **`pmm_free()` panics on a read-only band frame**
  (`pmm_free: read-only band page %08x`). It reads one PTE through the
  recursive window, beside the existing double-free and pinned-page panics.
- **The host test** (section 6) drives every path above through a fake PTE
  table. It asserts that no frame reaches the PMM, and no frame is copied
  into, while its PTE is read-only.

Until a retired run is returned, a stale call into the unloaded module traps
on `INT3`. It is reported as `<NAME>+0x<off> unloaded` (KM12). A stale write
faults on the read-only page. `MM_MODULE` is released for each run when the
run goes back to the PMM.

**What W^X means here.** Non-PAE i686 has no NX: CR4.PAE is cleared at entry
and `execution-abi.md:1322` says so. Data pages therefore stay fetchable,
exactly like the kernel image's own `.data` (`boot-memory.md:760`). For
modules, W^X means no writable mapping, in any alias, of text or read-only
data after relocation. That is the image's own guarantee, matching Linux
`module_enable_text_rox`/`rodata_ro` and `module_enforce_rwx_sections`.

**Accounting.**

- A new kernel-internal ledger owner, `MM_MODULE` (`ledger.h:9-14`). It is
  not part of `abi.h`.
- `ledger_commit(MM_MODULE, file pages + RO pages + RW pages)` runs before
  allocation, following M1 in `win98-class-resource-management.md:607-642`.
- The temporary file buffer is freed before `init`, and its commitment is
  released.

**Other rules.**

- The kernel is uniprocessor (`cpu.h:1`), so there is no IPI and no TLB
  shootdown.
- Every byte is written before the first call, and the call follows the
  `INVLPG`.
- **Band guard (build).** The RO pages of the largest display module, plus
  the largest audio module, plus the two largest NIC modules, must total at
  most half of the band, 1,024 pages. The measured worst case today is
  202 pages: SiS + EMU10K1 + R8169.

### KM7 Location, manifest and kernel-side verification

**Folder (lead decision 7, accepted).**

- A new folder ID 90, `MODULES`: `Y/Modules`, which is
  `/CiukiOS/System/Modules`, with compatibility path `/System/Modules`.
- Policy SEALED, like `VMM.ELF` and `Drivers`
  (`native-layout-contract.md:212-228`), and `view_kind` `machine`. The last
  ID in use is 89 (`config/native-layout-folders.json`).
- It is not `/System/Drivers`. That folder is the user-installed NDIS store,
  and updates may not write there (`update_manifest.c:9-21`).
- This is the analogue of `\Windows\System\Vmm32`, the individual VxDs beside
  `Vmm32.vxd` (RK `wrkc05_3.htm` l. 55–57).

**Manifest, compiled into `VMM.ELF` (lead decision 1).** The build generates
`kmod_manifest.c`, and its data goes into the input section
`.kmod_manifest`.

**A separate output section (review 2, finding 9).** Linker boundary symbols
do not keep an input section's name in the final section table. If the data
were merged into output `.rodata`, `llvm-objcopy --dump-section
.kmod_manifest=<file>` ("Dump the contents of section <section> into the
file <file>", LLVM `llvm-objcopy` guide) would find no such section. So
`linker.ld` gets a separate output section, placed directly after `.rodata`
in the same read-only program header:

```ld
    .kmod_manifest ALIGN(4) : AT(ADDR(.kmod_manifest) - KERNEL_VBASE)
    {
        __kmod_manifest_start = .;
        KEEP(*(.kmod_manifest))
        __kmod_manifest_end = .;
        __rodata_end = .;          /* moved here from .rodata */
    } :rodata
```

- **It stays read-only.** `__rodata_end` moves to the end of the new
  section. `vmm.c` maps `[__text_start, __rodata_end)` read-only
  (`vmm.c:20-21`, 274-276), so the manifest is covered, and it remains the
  only user of `__rodata_end`.
- **Build check (KM14 step 6).** `VMM.ELF` has exactly one section named
  `.kmod_manifest`, of type `PROGBITS` with flags `A` (not `W`, not `X`).
  Its address and size equal `__kmod_manifest_start` and
  `__kmod_manifest_end - __kmod_manifest_start`. It lies inside
  `[__text_start, __rodata_end)` and inside the read-only `PT_LOAD`, and its
  first bytes are the manifest magic.
- **Tools** read the manifest by section name, with `llvm-objcopy
  --dump-section .kmod_manifest=<file>`, from any `VMM.ELF`, an older
  kernel's included (KM16). A kernel from before K1 has no such section, and
  it has no modules.

The manifest has a header (magic, version, the table counts,
`kmod_exports_version` and `kmod_layout_version`) and four tables:

- **Modules:**
  - the 8.3 name;
  - the class;
  - the file size and the SHA-256 of the file;
  - the RO and RW page counts;
  - the module's ranges in the other three tables.
- **Providers:**
  - the stable provider ID, 1–15 characters of the DM8 key grammar
    (`attempt.c:73-84`, `key_path`);
  - the class and the module index;
  - the name Device Manager shows, at most 47 characters (the width of
    `driver_display_name`);
  - for display, the attempt files and the 3D mask, exactly as the provider
    declares them (`display_driver.h`, `attempt_files` and
    `attempt_3d_mask`).
- **Device IDs.** Each entry holds:
  - the kind, `PCI` or `ISAPNP`;
  - the vendor and device, or the EISA ID;
  - the subvendor and subdevice, or any;
  - the class, subclass and prog-if masks;
  - the **provider** index, not only the module index (KM8 policy).
- **Companions:**
  - the master's vendor and device;
  - the subordinate's vendor and device;
  - the subordinate's function range;
  - the provider index (KM8).

The build prints the manifest size. The estimate is still at most 16 KiB.

**Built-in code that must see every provider, loaded or not, reads the
manifest.** One case is `display_attempt_file()` (`registry.c:91-99`). It
tells the security policy which SETTINGS leaves are sealed display attempt
files, and today it walks `drivers[]`. With stubs, it walks the built-in
entries and the manifest's display providers. Any other walk over a driver
table is converted the same way in K2–K4.

**Verification.** The loader opens the file, reads it whole into a
temporary buffer and closes it, before it interprets a single byte (KM9
step 3). It then checks two things:

1. **Size.** The byte count must equal the record, or `reason=file_size`.
2. **Hash.** The SHA-256, computed with `lib/sha256.c`, must equal the
   record, or `reason=hash`.

Files in the folder that the manifest does not list are ignored.

**Why the manifest is embedded, not a file.** The trust anchor has to be in
the kernel either way: the NDIS seal sits in the kernel, and N6 proposes an
image manifest checked by the kernel. Compiling the manifest in brings three
benefits:

- It removes a second parser.
- It removes a file whose pairing with the kernel would have to be proved on
  Previous-version boots (KM16).
- The ID, provider and companion tables and the module names are available
  before the system volume mounts. Device Manager and the display topology
  (KM8) need them.

The cost is the record size in `.rodata`, inside the boot map. Human-readable
listings come from `SFC.LST`, because module files enter the SFC baseline
(KM15).

### KM8 Detection and binding (Configuration Manager role)

**Enumeration does not change, and stays built in:**

- the PCI inventory (`registry_init`, `main.c:97`);
- the ISA PnP bus service (KM1);
- the legacy detectors, which keep their built-in native drivers, for
  example SB16 at `0x220`.

**Each subsystem keeps its selection loop, its order and its policy.** The
entries for modular families become *stubs*. A stub holds only a manifest
provider index. It is matched, admitted and nominated from built-in data
alone. Module code runs only after two things: the subsystem has nominated
the stub, and the device-keyed attempt of KM11 is durable.

**Policy before the load (review finding 6).** For a nominated stub, the
loader runs, before reading the file, the same policy the subsystem runs for
a built-in driver, with the stub's own provider ID:

- **Class policy.**
  - Display: `system_admit(CIUKI_DEVICE_ACCELERATOR_ID, <provider id>)`.
  - Audio and network: Safe Mode and the class skip bits, as today.
- **Device policy.** `system_admit(system_pci_id(bus, dev, fn), <provider id>)`.
  `system_device_allowed` (`system_settings.c:82-89`) refuses a device with
  `disabled=1` or with a `driver=` naming another driver, so
  `hwprofiles.cfg` `disabled=1`, `driver=-` and `driver=<other>` all keep
  the module unloaded.

A module with several providers, such as SIS with `sis300` and `sis315`, is
checked per provider. The stub that matched the device carries the provider
ID. A profile that chooses `sis315` therefore admits that provider and
refuses `sis300`, exactly as today. Nothing passes `NULL`. After the load,
the subsystem's own `system_admit` calls run unchanged.

**Binding handshake (review finding 2).** `kmod_bind()` returns a
*binding*, `{module, provider, device}`, not bare pointers. The subsystem
ends every binding with exactly one of two calls:

- **`kmod_binding_commit(b)`:** the subsystem now retains the provider. The
  module's binding count rises by one.
- **`kmod_binding_reject(b, reason)`:** nothing was retained.

The subsystem commits at the moment it first stores a provider pointer, not
at activation. Bindings end only through `kmod_binding_end(b)` (KM10.4). A
module is released only when it has no committed and no pending binding.
There is no implicit "release when not activated" rule any more: round 1's
KM9 step 14 is withdrawn.

**Display (review findings 2 and 7).**

- `drivers[]` becomes a table of entries, each of which is built in or a
  stub.
- **Topology first, from declarative data.**
  - `display_driver_select()` (`registry.c:173-191`) counts display
    functions before it matches. `companion()` (161–172) asks each driver's
    callback whether a function is a subordinate die.
  - For a stub, the registry answers from the manifest's companion records.
    For 3dfx those are: master 121a:{Napalm IDs} at function 0, subordinate
    121a:{the same IDs} at functions 1–3 on the same bus and device
    (`tdfx/driver.c:433-438`). A Voodoo5 therefore counts as one display
    before `TDFX.CKM` is loaded.
  - After the load, KM9 step 15 calls the module's `companion()` on the same
    functions and refuses the module if the two disagree. That is module
    code, so it runs only after protection, publication and the durable
    breadcrumb (steps 12–14), not inside step 11's structural check.
  - The ownership and ambiguity rules (`owns`, `displays != 1`) do not
    change.
- **Nomination.** The first entry whose declarative match and `owns()`
  accept the function is nominated. For a stub, `probe()` runs only after
  the load, inside the attempt.
  - If `probe()` refuses, the binding is rejected and the module is
    released.
  - Selection then runs again without that provider, so the table order and
    the "first match wins" rule hold.
- **Where and when the module loads.**
  - The display marker worker (`DISPLAY_ATTEMPT_WORKER`,
    `fbdev.c:471-568`) loads it, inside a DM8 attempt on the provider's key.
  - First `display_attempt_prepare` runs. A retained key loads nothing, and
    the display shows the software reason `attempt_retained`. Otherwise:
    BEGIN, then the load (KM9), `init` and `probe`.
  - If the activation policy admits (`display_accel_disabled`, `eligible`),
    activation continues in the same attempt as today, and its CLEAR ends
    the attempt.
  - Otherwise the attempt is cleared after `probe` (a load-only attempt).
    The provider stays bound for modes and status, as a bound but inactive
    driver is today.
  - The selection itself still happens where `display_driver_bind` runs
    today (`registry.c:194-214`). Until the load completes, a stub has no
    mode provider, so modes go to the generic VESA path
    (`display_driver_mode_owner`).
- **When display commits.** Display commits when the registry replaces the
  stub with the loaded provider in `bound`. That is before `eligible()` and
  before activation, because:
  - fbdev retains `adapter` from that moment;
  - the mode provider is bound "independent of 2D policy/activation"
    (`display_driver.h`).

  If `eligible()` refuses and the provider sets no modes for this adapter
  (`mode_adapter` false), fbdev ends the binding explicitly. The software
  reason is then a static label and the module is released (KM10.5). In
  every other case the binding stays until KM10 ends it.
- **The retained display pointers into a module.** Round 2 listed seven
  slots. That list missed retained strings such as fbdev's
  `evidence.recover_why` (review 2, finding 2). Round 3 audited every class.
  The display inventory now lives in KM10.7.1: about twenty slots in fbdev,
  display.c, the video registry, hangdiag, the render3d service, the DRM
  client, the DRI1 core and the DOS VM's LFB window. Each slot is copied,
  cleared at unbind, guarded by a query refusal, or moved into the module.
  The display unbind (KM10.6) applies the table, and the slot checks of
  KM10.7 prove it.

**Audio.** The `if` chain in `backend.c:583-642` becomes a priority table of
`audio_backend_driver` entries, built in or stubs, in today's order:

1. Intel ICH
2. es137x
3. via82xx
4. maestro
5. audiomore
6. maestro3
7. emu10k1
8. cmipci
9. ymfpci
10. crystal
11. trident
12. ali5451

ISA PnP cards match the manifest's `ISAPNP` IDs when no PCI device is bound,
as `audio_backend_init` does today (618–622). The backend commits on
selection, and rejects when `match` or `probe` refuses.

**Network.** `net_drivers[]` (`net.c:118-127`) gets stubs. Several NICs can
bind, up to `NETIF_MAX`. Each NIC is one binding. A second NIC of the same
family reuses the loaded module and commits a second binding.

**IDs choose, the module decides.** The declarative IDs only choose which
module to load. The module's own `match`/`probe` still decides whether it
binds, as with Linux `id_table` plus `probe()` and with IOS, where "any port
driver that fails to locate hardware … will be unloaded" (DDK S2F58). A host
test checks that each predicate accepts only devices inside its declared IDs
(section 6).

**Timing.**

- **At boot**, loads run in today's class order: audio (`init.c:337-342`),
  network (346–352), then the accelerated display in its marker worker
  (`fbdev_accel_schedule`, 386–387). The audio and network loads run in the
  `drivers_init` task, after the system volume and the layout are bound,
  and after the hang diagnostics have started (KM11).
- **Later loads** run in the `kmod` worker task of KM10: Enable in Device
  Manager, a driver override, or a reload after an unload.
- Nothing loadable is needed earlier: fbdev/VESA, input and ATA are built
  in.
- An earlier call returns `-EAGAIN`, `reason=volume_not_ready`.

**Duplicates.** A module is loaded at most once at a time. A second binding
reuses it.

### KM9 Load sequence, init and rollback

Every load runs in one task, under `kmod_lock`. At boot that is the
`drivers_init` task, or the display marker worker for display; afterwards it
is the `kmod` worker. Each step undoes the earlier ones on failure, like
Linux's reverse labels, and each refusal has a fixed `reason=` value.

1. **Admit.** All of these must hold:
   - not Safe Mode (otherwise `safe_mode`);
   - the class is not skipped (`class_skipped`);
   - the KM8 policy admits the stub's provider for this device (`policy`);
   - the device-keyed record of KM11 does not hold the key (`asd_skipped`).
2. **Attempt.** The KM11 device-keyed attempt is BEGUN and committed. For
   display, the marker worker has already done this.
   - A failed BEGIN refuses the load (`attempt_marker`). The exception is a
     boot without a writable store by design (step 14).
   - Every refusal after this step CLEARs the attempt as part of its
     rollback. A refusal is not a hang, so it is not counted.
3. **Commit.** `ledger_commit(MM_MODULE, file pages + RO pages + RW pages)`,
   or `memory`.
4. **Read (review finding 10).**
   - The path is `folder_path(.., FOLDER_ID_MODULES, name)`. The search
     order on Previous-version boots is in KM16.
   - A VFS table is opened for this load only.
   - The file is opened with `vfs_open(VFS_READ, VFS_DENY_WRITE)`.
     `vfs_stat` must equal the manifest size.
   - The file is read whole with `vfs_read` into a `kpages` buffer.
   - Then `vfs_close` and the table's close run **on every path**, success
     included, before step 5. A loaded module therefore never holds its
     file open, and an update or an SFC repair can replace it.
   - Failures: `file_open`, `file_size` or `file_read`.
5. **Verify.** SHA-256 against the manifest, or `hash`.
6. **ELF.** The header, section table, string tables and symbols, with the
   checked bounds of KM5 and the section rules of KM2. Failures:
   `elf_header`, `elf_section`, `elf_symbol` or `wx_section`.
7. **Descriptor symbol.** There must be exactly one global defined symbol,
   `ckm_module`. Its `st_size` is `sizeof(struct ckm_module_info)`, and it
   lies wholly inside `.ckm.info`. Otherwise `descriptor`.
8. **Imports.** Resolve and version-check every import (KM4/KM5). Failures:
   `import_missing` or `import_version`, each naming the symbol.
9. **Allocate.** The RO run in the band and the RW run (KM6), or `memory`.
   The run sizes must equal the manifest's page counts, or `layout`.
10. **Copy and relocate.** Copy the sections, zero the bss and apply the
    relocations. Failures: `relocation_type` or `relocation_range`.
11. **Validate the relocated descriptor (review finding 3).** This runs
    before anything is published or called. Every pointer and extent is
    checked, with checked arithmetic, against the module's own runs.
    - **Header.** `magic`, `size` and `contract` must match, `name` must
      equal the manifest record, and `exports_version` and
      `layout_version` must equal the kernel's. Failures: `contract`,
      `exports_version` or `layout_version`.
    - **`init` and `exit`.** Each is NULL or inside the module's text, and
      a set `init` requires a set `exit`. Otherwise `descriptor`.
    - **Providers.** `provider_count` is 1..`CKM_PROVIDERS_MAX` and equals
      the manifest. `providers` is aligned, and
      `providers + count × sizeof(struct ckm_provider)` lies inside the RO
      run. Otherwise `provider`.
    - **Each provider.** Its `class` equals the module's class, its `meta`
      names this module's manifest provider records in order, and its `ops`
      is aligned with the whole schema inside the RO run. Otherwise
      `provider`.
    - **Schema walk.** The walk uses `kmod_schemas.c` (KM4) and checks:
      - every code pointer is NULL, inside the module's text, or the address
        of an exported kernel function;
      - every data pointer is NULL or an object wholly inside the RO run.
        Arrays are checked with their count member, for example `matches`
        with `match_count`. Nested schemas such as `display_mode_provider`
        are followed to a depth of 4;
      - every string ends with a NUL inside the RO run;
      - no table of code pointers lies in the RW run.

      A violation gives `schema field=<name>`.
    - **Declarations agree with the manifest.** The provider IDs and names,
      the display `attempt_files` and `attempt_3d_mask`, and each display
      provider's `matches[]` must equal the manifest's records for it. The
      IDs that chose the module are therefore inside what the module
      declares. Otherwise `meta field=<name>`.
    - **No module code runs in this step (review 2, finding 4).** Every
      check above reads relocated data only. The module's pages are still
      writable here, and no record or breadcrumb exists yet, so a callback
      would run outside the coverage that steps 12–14 provide. The one
      behavioural check, `companion()`, runs in step 15.
12. **Protect.** Make the RO run read-only, free the file buffer and release
    its commitment.
13. **Publish.** Add the module record (KM12) *before* any module code runs,
    so a fault in `init` is attributed, as Linux's unformed-module state
    allows.
14. **Durable breadcrumb (review finding 8).**
    - Log `[kmod] init name=… device=…`, then run `blackbox_checkpoint()`
      (`core/blackbox.c:143-170`, bounded at 2 s).
    - Together with step 2's committed BEGIN, this leaves the module's name
      and device on disk when module code hangs or resets the machine.
    - **If the checkpoint fails:**
      - On a boot that has a writable boot-status store, the load is
        refused (`checkpoint`) and rolled back.
      - Some boots have no such store by design: Setup mode, a test-request
        probe, or a read-only medium on which `bootstat` is not bound. There
        the load continues, logged with `asd=unavailable`, exactly as
        built-in drivers run on those boots today.
15. **Behavioural checks, then init.** This is the first step that runs
    module code. Text is read-only (step 12), the record is published
    (step 13) and the breadcrumb is on disk (step 14), so a hang or fault
    here is attributed and counted on the device's key.
    1. **Companion agreement (display).** The provider's `companion()` runs
       on every display function of the slot. It must agree with the
       manifest's companion records (KM8). Otherwise the load is refused
       with `meta field=companion`. `init` has not run, so there is no
       `exit`.
    2. **Init.** Call `init()`. If it returns non-zero, the load is refused
       with `reason=init error=<n>`. A positive return value counts as
       failure. Linux only warns there.

    On either refusal the retained-reference scan (KM10.7) runs. If it is
    clean, the record is withdrawn and the RO run is retired as at unload
    (KM6, load rollback). A reference makes the module `DEFUNCT`.
16. **Bind.** The bindings go to the subsystem, which commits or rejects
    each one (KM8). When every binding is rejected, the module is released
    through KM10.5 from step 6, with no device to unbind. The record is
    `[kmod] released reason=not_bound`.

**What `init` may do.** It may allocate private state. It must not register
IRQs, timers, tasks, work, devices or files (KM3). It undoes itself on
failure. It runs with interrupts enabled. The NMI watchdog, the hung-task
scan (both started before the first load, KM11), the keyed attempt and the
black-box breadcrumb all cover it.

**When a load fails, the device keeps today's fallback:**

- display: VESA mode setting with the software engine and no 3D;
- audio: no device;
- network: no device.

**Temporary resources, on every path.**

- The VFS handle and table are closed at step 4.
- The file buffer and its commitment are released at step 12, or at the
  step that fails.
- A failed `init` has released its own state.
- A successful `init` is undone by `exit` (mandatory, KM3) whenever the
  module is released. That includes the case where every provider rejects
  its binding.

**Concurrency.**

- Loads and unloads are serialized by `kmod_lock`, a `kmutex`.
- The module records are safe for NMI readers (KM12).

### KM10 Unload (Windows 98 dynamic VxD model)

Owner decision 2026-11-25 14:35: modules unload as Windows 98 dynamic VxDs
do. A module unloads when its last binding ends. A binding ends in four
cases:

- its device is removed or disabled;
- a policy change excludes the device;
- its driver changes;
- the owner explicitly unloads the module.

This replaces round 1's "no unload after binding" (lead decision 4).

#### 10.1 Model

**Windows 98** (section 2.5):

- Configuration Manager unloads a devnode's VxD "when the device enable
  count is zero" (DDK S2AC0), VCOMM when "a driver's open count reaches 0"
  (S2745), and a dynamic VxD opened through Win32 when its reference count
  reaches zero (`devio_0yqs`).
- A driver may refuse a stop or remove when it is asked (`CONFIG_TEST`,
  S2574). After a refusal it continues as before (S2575).
- A driver must release every resource and hook itself: "No cleanup is
  performed by the services that unload the device" (S3505, S3507).

**Linux** (`delete_module`, `try_stop_module`, `try_module_get`,
`free_module`):

- A GOING state refuses new references.
- A module with `init` but no `exit` cannot be unloaded.
- Memory is freed only after its list removal is synchronized with every
  reader.

**CiukiOS takes from Windows 98:**

- counts per binding, and an unload when they reach zero;
- a query step that can refuse with no side effect (`CONFIG_TEST`);
- cleanup owned by the driver.

**CiukiOS takes from Linux:**

- the GOING state that refuses new entries;
- the `init`/`exit` pairing;
- freeing after synchronized withdrawal.

**CiukiOS adds:** the kernel checks the driver's cleanup (10.7), because
"the system does not release the resources automatically" (S3507) and a
missed hook would crash later.

**How the Configuration Manager rules map onto the unbind (review 2).**

- **`CONFIG_TEST` refused.** After a refused `CONFIG_TEST_CAN_STOP`/
  `CAN_REMOVE` the driver "should continue operation as before" (S2574,
  S2575). In CiukiOS that holds for 10.4 steps 1–3 only: the query, the
  binding fence and drain, and the subsystem fence and drain. Each refusal
  there undoes what came before it.
- **`CONFIG_REMOVE`.** The driver stops using the device. The message "is
  not always preceded by the CONFIG_TEST_CAN_REMOVE message" (S256F). This
  is 10.4 step 4, the point of no return. A failure after it is a
  quarantine, never "continue as before".
- **`CM_DISABLE_POLITE` and `CM_DISABLE_ABSOLUTE` (S2512).**
  - A run-time request is polite: it can be refused in steps 1–3.
  - There is no absolute disable at run time. A persisted Disable applies
    absolutely at the next start, where the module is not loaded.

"If a dynamically loadable VxD provides VXD services, it cannot be
dynamically unloaded" (S3507). CiukiOS modules export no services: KM1
allows no module-to-module imports, and KM2 keeps only `ckm_module` global.
Every module can therefore be unloaded.

#### 10.2 Triggers

| Trigger | What ends | When the unload is refused |
| --- | --- | --- |
| Device Manager **Disable** (`hwprofiles.cfg` `disabled=1`) | that device's binding | the setting applies at the next start; Device Manager asks for a restart |
| Device Manager **Remove** | that binding; the device is detected again at restart (`system-tools.md` decision 5) | restart prompt |
| **Update Driver**, a driver override (`driver=<id>` or `driver=-`) | the binding; selection runs again and binds the new provider (built in, another module, or VESA) | restart prompt |
| A **policy that excludes a class or device** for this session: a System Configuration class switch applied at once, or the accelerator device disabled in the profile (`CIUKI_DEVICE_ACCELERATOR_ID`) | every binding of the class or device | restart prompt |
| **Safe Mode** (chosen at restart) | nothing at run time; the next boot loads no module (KM11) | — |
| A **CiukiOS update** carrying new modules | nothing at run time: kernel and modules change together at restart (KM16, lead decision 5) | — |
| The **owner's explicit unload** (the KM13 control request) | every binding of the module | reported to the caller, no prompt |

**Persist first.** A setting is written before the unbind starts. A refusal
or a crash therefore leaves the change to the next start, as Windows 98
does: "If you see a message prompting you to restart your computer, click
Yes" (RK `wrkc24_3.htm` l. 165). Today Disable "needs a restart only when
the device is working" (`system-tools.md` decision 5). With modules, a
working module-bound device is disabled at once, and the restart remains
only for a refusal or a built-in driver.

**What "Safe Mode switch" and "driver update" mean (owner decision R2-1,
2026-11-25 15:10).**

- **Safe Mode switch.** Safe Mode chosen at restart, plus the run-time class
  switches of System Configuration, which apply at once.
- **A driver change in Device Manager** applies at once, through an unload
  and a reload.
- **A CiukiOS update** applies at restart.
- **A device in use** refuses the unload and asks for a restart, as in
  Windows 98.

#### 10.3 States and counts

**Module states.**

- `LOADING` → `LIVE` → `GOING` → `RELEASED`.
- `GOING` → `LIVE` when a refusal comes before anything was freed.
- `GOING` → `DEFUNCT` (10.8).

**Bindings are kernel records, addressed by handle (review 2, finding 3).**

- **Storage.** A binding lives in a fixed table in `.bss`
  (`KMOD_BINDINGS_MAX`, 32), and its record is never freed.
- **Handles.** A handle is `{index, generation}`, like a registry claim and
  its generation (`struct netif` `claims[]`/`claim_generation[]`,
  `net.h`). A stale handle is refused by its generation, so a caller never
  touches an ended binding's record.

**Binding states.**

- `PENDING` → `BOUND` (commit) or `ENDED` (reject), as in KM8.
- `BOUND` → `STOPPING` (10.4 step 2).
- `STOPPING` → `BOUND`: a refusal in the reversible part (10.4 steps 1–3).
- `STOPPING` → `QUARANTINED`: a failure after the point of no return
  (10.4 step 4). The binding is kept, and the module stays loaded.
- `STOPPING` → `ENDED` (10.4 step 5). The generation advances.

**Counts.**

- **Per module, `bindings`.** This counts the `PENDING`, `BOUND`,
  `STOPPING` and `QUARANTINED` bindings. The module is released only when
  the count is zero.
- **Per binding, `entries`.** These are the in-flight calls into provider
  code from paths that do not hold the subsystem's own serialization.
  - **Admission.** Each such path enters with `kmod_enter(h)` and leaves
    with `kmod_leave(h)`.
    - `kmod_enter` succeeds only when the handle's generation matches, the
      binding is `BOUND` and its module is `LIVE`.
    - It never waits. When it fails, the caller gives its built-in answer;
      for example, the device's state reads `stopping`.
    - The check and the increment are one `irq_save` section, which is
      enough on the uniprocessor kernel.
  - **Linux precedent.** This is the per-device admission of Linux
    `drm_dev_enter`/`drm_dev_exit`, which mark "a section that should not
    be entered after the device has been unplugged" (`drm_drv.c:439`,
    446, 466). `drm_dev_unplug` waits for those sections
    (`synchronize_srcu`, 491) before it unregisters the device.
  - **Examples:** Device Manager and status readers that call a display
    `summary`/`snapshot`/`record`/`evidence` without the presenter, and the
    self-test entry points.
  - **No module-level entries.** Every call into module code from an
    unlocked path is made on one binding. Draining a binding (10.4 step 2)
    therefore covers that binding's callers even while another device keeps
    the same module `LIVE`.
  - **Inventory.** Each class lists its unlocked paths in its K-phase
    directive. A host test fails if a provider entry point is reachable
    without the subsystem lock or `kmod_enter` (section 6).
- **No count for the module's own asynchronous contexts** (its IRQ handler,
  timers, tasks and work). The teardown order of 10.4 step 4 stops them,
  and the checks of 10.4 and 10.7 prove it.

**Subsystem serialization drains every other path:**

- display: the presenter mutex and fbdev's `changing` admission
  (`change_admit`, `fbdev.c:1799-1913`);
- audio: the backend lock;
- network: the netif mutex.

#### 10.4 Ending one binding (unbind order)

**Where it runs.** The unbind runs in the `kmod` worker, a kernel task at
`P_NORMAL`. It never runs in the requesting process or in interrupt
context. Linux `free_irq` "must not be called from interrupt context", and
a timer must not be deleted while holding locks its callback needs
(`timer.c:1682`). The requester's wait and the request's lifetime are KM13's.

**Two phases (review 2, finding 6).**

- **Steps 1–3 are reversible.** A refusal there undoes exactly what the
  earlier steps set, in reverse order, and leaves the device as it was.
  This is Windows 98's "continue operation as before" after a refused
  `CONFIG_TEST` (S2575).
- **Step 4 is the point of no return**, like `CONFIG_REMOVE` (S256F). From
  there, a failure quarantines the device and never returns the binding to
  `BOUND`.

1. **Query.** This is the analogue of `CONFIG_TEST_CAN_REMOVE`. The
   subsystem checks, with no side effect, whether the device can stop now.
   The refusal reasons are fixed:
   - **Display:**
     - `busy_fullscreen`: a DOS full screen or a Win32 present lease, the
       states `display_set_impl` already refuses on (`display.c:615-622`);
     - `busy_3d`: an OpenGL context or a `render3d` preparation;
     - `busy_change`: a mode change or a recovery;
     - `busy_selftest`.
   - **Audio:** `busy_stream`. An open PCM stream: Win32 `waveOut`, the DOS
     VM Sound Blaster source, or the MIDI service.
   - **Network:** none. The network is never busy (R2-4).

   A refusal changes nothing and is reported with `step=query`.
2. **Binding fence and drain of the unlocked entries.**
   - The binding goes `STOPPING`, and `kmod_enter` fails for it from now
     on.
   - The worker waits, with a 2 s bound, until the binding's `entries`
     reaches 0. It holds no subsystem lock while it waits, so an unlocked
     caller that needs the presenter or the netif mutex can finish.
   - **On timeout** the binding returns to `BOUND`, which undoes this step.
     The request is refused with `drain_timeout kind=entries`.
3. **Subsystem fence and drain, still reversible.**
   - **Display.** fbdev's change admission (`change_admit`,
     `fbdev.c:1799-1913`), up to and including the accelerator's `stop`.
     - Every refusal before the stop clears `changing` and returns
       (1805–1845). `mode_prepare_wait` is bounded at 5 s (1823–1835).
     - The `stop` call is module code that may settle, so the unbind record
       and the checkpoint of step 4 run just before it.
     - A transient stop result (`-EBUSY`, `-EAGAIN`, `-EINTR`, 1869) also
       returns with `changing` cleared and the accelerator kept (1879).
     - Both cases are reversible. The refusal reads `busy_change`, and
       step 2 is undone.
     - Any other stop result is settled, and the unbind is at step 4.
     - The display provider contract states what fbdev already assumes: a
       transient `stop` result leaves the engine running and usable. A host
       test checks it for `CIRRUS.CKM` in K1, and for every other display
       provider in K2.
   - **Audio.** New streams are refused (the stream fence). There is
     nothing to drain, because step 1 found no open stream. The undo lifts
     the fence.
   - **Network: nothing here.** Its unbind is the orderly shutdown that
     Windows 98 performs when a PC Card adapter is removed (RK
     `wrkc15_7.htm` l. 80). `stop` itself completes the in-flight
     transmissions as failed (`net_tx_complete(d, i, false)`,
     `net.c:314`). The administrative down and the address withdrawal
     change what the stack sees, so they are not a fence: they belong to
     step 4.
4. **Point of no return: stop the device.**
   - **The unbind record and `blackbox_checkpoint()` come first** (KM12),
     before the first call into module code that may be irreversible. For
     display that is the `stop` call inside step 3's admission.
   - **Display:** a settled accelerator stop (clean, or abandoned and
     counted, `fbdev.c:1880-1891`), then the hand-back of 10.6.
   - **Audio:** `ops` stop, then `remove`.
   - **Network:**
     - applications are told the network is gone: the netif goes
       administratively down (`net.h:86`), its addresses are withdrawn, and
       the sockets on it fail;
     - then `stop` with its idle proof (`stop_locked`, `net.c:298-346`);
     - then `remove`.

   Inside these paths the driver releases, in this order:
   1. **Interrupts.**
      - It masks the device's interrupt source first (for a NIC,
        `irq_enable(false)`, `net.c:310`).
      - Then it removes its IRQ chain member with `irq_chain_remove`. It
        retries on `-EINVAL`, which means its own callback is running.
        `-ENOENT` means the chain already detached it.
      - The kernel is uniprocessor, so once the call returns no handler of
        that member can be running. Linux's `free_irq` gives the same
        guarantee through `synchronize_irq`.
   2. **Timers: shut down, not only cancelled (review 2, finding 5).**
      - **Why `ktimer_cancel` alone is not enough.** `ktimer_arm` cancels
        and then re-arms unconditionally (`sync.c:381-402`), so queued work
        or a task could arm the timer again after the cancel.
      - **The Linux model.** `timer_delete_sync` requires that "Callers must
        prevent restarting of the timer" (`timer.c:1682`) and sends
        teardown to the shutdown variant (1713). After
        `timer_shutdown_sync`, "@timer cannot be enqueued again. Any
        attempt to rearm @timer is silently ignored" (1726–1762).
      - **What K1 adds:** `ktimer_shutdown_sync(t)` in `sync.c`.
        - `struct ktimer` gains a sticky `shutdown` flag.
          `ktimer_shutdown_sync` sets it under `irq_save` and cancels.
          While the callback is executing (a false cancel), it yields and
          retries within the stop bound.
        - `ktimer_arm` on a shut-down timer arms nothing. It counts
          `rearm_refused` in `ktimer_stats` and logs `[kmod] rearm_refused`
          once per timer, naming the module from the callback address
          (KM12).
        - `ktimer_cancel` leaves the flag set. Only `ktimer_reset(t)` clears
          it, for storage that a later start reuses.
      - **Order.** Every timer of the device is shut down **before** its
        tasks and work are stopped. From then on no producer can arm it
        again: not a task, not queued work, not another timer's callback.
   3. **Tasks and deferred work.**
      - Every kernel task the driver created is told to exit and is
        joined.
      - Queued work is cancelled, and running work is waited for, with the
        `kwork_cancel_matching` and `kwork_flush_matching` that K1 adds.
        `kwork` has no such call today (`work.h:28`; 10.7). This is the
        analogue of Linux `cancel_work_sync`.
      - The render3d probe workers, which today wait for ever, get an exit
        request (10.7.1).
      - Work that tries to re-arm a shut-down timer is refused by the
        kernel, as above.
   4. **Resources.**
      - Claims are quiesced and released through `registry_quiesce` and
        release (`registry.h:80-87`), which refuse while an IRQ handler is
        still attached.
      - `remove` frees the DMA and firmware buffers and the per-device
        state.
   5. **Checked frees.** Memory that the module gives back through its
      exported free calls is checked before it can be reused.
      - **The Linux model.** Linux checks freed memory for active tracked
        objects: `debug_check_no_obj_freed` (`lib/debugobjects.c:959-1019`)
        is called on slab free (`mm/slub.c:2273`).
      - **The check.** The freed range must not contain a live IRQ chain
        member, an armed or due `ktimer`, a task's control block or stack,
        or a hang reporter.
      - **A hit.** The memory is kept, not freed, and
        `[kmod] retained_on_free name= kind= count=` is logged. The step
        fails.
      - **Why CiukiOS keeps the memory.** Linux warns and calls a fixup
        instead (`debugobjects.c:987-990`). Keeping the memory means a
        leftover registration never points into reused storage.

   **Failure.** If the driver cannot prove the device idle, or a check
   above fails, the device is quarantined exactly as today:
   - the claim stays `QUARANTINED`;
   - for display, `accel_block()` runs;
   - for a NIC, `quarantine_locked` masks the device and revokes bus
     mastering (`net.c:271-292`).

   The binding becomes `QUARANTINED`. It does **not** end, the device stays
   on its fallback, and the module stays loaded (10.8). Nothing returns the
   binding to `BOUND`.
5. **End.**
   - The subsystem clears every pointer it retained (the per-class tables
     of 10.7.1) and calls `kmod_binding_end(h)`. The handle's generation
     advances.
   - The device is now on its class fallback:
     - display: VESA with the software engine, or the TEXT state of 10.6;
     - audio: no sound device;
     - network: no NIC.
   - For a driver override, selection runs again and may bind another
     provider.

#### 10.5 Releasing the module (no binding left)

Each step's record is in KM12.

6. **Dry-run scan.** The retained-reference scan of 10.7 runs while the
   module is still intact. If anything is found, the module stays `LIVE`
   with no binding, and the refusal reads `retained`.
7. **GOING.** The module state becomes `GOING`. From now on `kmod_bind` and
   `kmod_enter` fail for it (Linux `try_stop_module` marks the module
   `MODULE_STATE_GOING` only after its references are released,
   `main.c:668-681`).
8. **No entries can remain.** Entries exist only on bindings (10.3), and
   every binding of the module has ended after its own drain. The
   per-module total is therefore zero by construction. K1 asserts it, and a
   host test proves it. A non-zero total is a loader defect: the module
   goes back to `LIVE` with no binding, and the refusal reads `entries`.
9. **Exit.** Log, then `blackbox_checkpoint()` (KM12), then `exit()`.
10. **Final scan.** The scan of 10.7 runs again. A reference found now makes
    the module `DEFUNCT` (10.8).
11. **Withdraw and free.**
    - The record goes `UNLOADING`, through one store that NMI readers see
      atomically (KM12).
    - `kmod_run_unprotect`, then the RO run is filled with `INT3`,
      protected again and retired (KM6, situation 2).
    - The RW run is freed and `MM_MODULE` is released for it.
    - The record becomes `UNLOADED`, and its name and ranges are kept for
      fault attribution.
12. **Log** `[kmod] unloaded name=<NAME.CKM> trigger=<…> ms=<n>`.

A module whose every provider was rejected at load (KM9 step 16) is
released by the same steps 6–12.

#### 10.6 Display: hand-back to VESA before the binding ends

**What must hold first.** A display module's binding ends only after the
display no longer uses the module. The display is then either on a firmware
graphics mode or in the recovery's TEXT state.

**Built from the existing ladder.** The hand-back is one display transaction
built from the existing recovery ladder (`recover_mode`,
`display.c:929-1039`). K2 splits that function into its admission and its
ladder. The split is needed because the recovery records a refused
admission as `BLOCKED` (944–949), while a refused hand-back must leave no
trace.

1. **Query** (10.4 step 1). A busy state refuses.
2. **Binding fence and entry drain** (10.4 step 2).
3. **Admission, still reversible.** `fbdev_change_recover_begin()`
   (`change_admit`) does four things:
   - waits for initialization;
   - fences new jobs with `changing`;
   - drains the presenter;
   - asks the accelerator to stop.

   Three outcomes leave `changing` cleared and the accelerator in place
   (10.4 step 3): a refusal before the stop, a bounded wait that expires,
   and a transient stop result. The unload is then refused with
   `busy_change`, no recovery state is recorded, and step 2 is undone.
4. **Point of no return.** The unbind record and the checkpoint come before
   the stop.
   - The stop is settled when it is clean, or abandoned and counted
     (`fbdev.c:1880-1891`).
   - A stop that is neither transient nor CPU-safe (`unsafe`, 1879) goes to
     the ladder's qualified reset, with the module's `display_reset`
     (`recovery_reset`, as `recover_mode` does at 937–943).
   - If that also fails, the hand-back ends `BLOCKED` (step 8).
5. **Present provider.** A native present provider (`present_provider`) is
   ended with `end` and `complete`, as the recovery does (952–961).
6. **Firmware desktop.** `biosvm_video_prepare()`, then `apply(<current
   desktop mode>)` through the video BIOS (INT 10h 4F02h,
   `display.c:358-378`), then the frame is committed.
7. **If the firmware mode set fails:**
   1. the module's own `display_reset` runs, since the module is still
      loaded, and the mode set is retried (`recovery_reset`, 966–973);
   2. then the safe firmware modes (979–995);
   3. then VGA text (1001–1028).

   This is the existing ladder, unchanged.
8. **Outcome (review 2, finding 7).** The ladder ends in one of four states,
   and each has its own continuation:

   | Ladder state | Picture | Binding | Desktop |
   | --- | --- | --- | --- |
   | `NORMAL`: the desktop mode | firmware linear framebuffer | ends (step 9) | repaints with the software engine |
   | `SAFE`: a 640×480 or 800×600 firmware mode | firmware linear framebuffer | ends | repaints with the software engine at the safe mode |
   | `TEXT`: mode 3 | VGA text console, no graphics framebuffer | ends | graphics are withdrawn; the console shows the recovery's existing notice, "Graphics could not be restored. Your session is still running. Press F5 to retry graphics." (1024–1025); F5 retries the firmware ladder only, since no module provider is bound any more |
   | `BLOCKED`: even text failed, or an unproven frame could not be withdrawn (997–1000) | unknown | kept, as `QUARANTINED` | none; the refusal is reported as `reason=handback error=<n>` |

   **In the TEXT state nothing may assume a framebuffer.**
   - fbdev keeps no adapter and no mapping.
   - The desktop compositor does not resume until a later mode set
     succeeds: an F5 retry, or a module bound again by Enable or a driver
     override.
   - The `[kmod] handback` record carries `state=text`.
   - Device Manager shows the device with the reason `module_unloaded` and
     a restart prompt.

   **Ending the binding in TEXT is safe.** The module has already done all
   it can, because its `display_reset` ran in step 7.1. Keeping it loaded
   would retain module code with no use.
9. **Unbind** (NORMAL, SAFE or TEXT).
   - Every pointer in the display table of 10.7.1 is cleared. The
     diagnostic strings were already copied into built-in storage when they
     were retained (10.7.1).
   - The registry's `bound` and `owner` are cleared, and `software_reason`
     becomes the static label `module_unloaded`.
   - fbdev's `adapter`, `acceleration` and `accel_recovered_2d` are cleared.
   - 2D stays blocked, with reason `module_unloaded`, until a new binding.
   - `hangdiag_display_reporter(NULL)` runs.
   - The DM8 key's open marker is settled: a CLEAR, not a failure.
10. **End.** `fbdev_change_end()` and `changed()`, which report the state of
    step 8.

Windows 98 changes resolution without a restart "when using display drivers
that support this functionality" (RK `wrkc24_3.htm` l. 188). Returning to
the standard driver is the same transition Safe Mode makes at boot
(`wrkc05_8.htm` l. 278).

#### 10.7 Retained-reference scan

Windows 98 leaves the cleanup to the VxD (S3505, S3507). CiukiOS checks it
before freeing.

**Three rules for built-in code (review 2, finding 2).** Round 2's display
list was not exhaustive. It missed retained strings such as fbdev's
`evidence.recover_why`: `recover_record` keeps the pointer the driver passed
(`fbdev.c:1984-1985`), and the self-test later formats it
(`selftest_checks.c:1256-1257`). Round 3 audited every class (10.7.1), and
these rules replace a list that could again miss a slot:

1. **Copy on retain.**
   - Built-in code keeps no pointer to characters that a module supplied
     once the call that supplied them returns.
   - Every such slot becomes a fixed `char` array in the built-in record. It
     is filled by a bounded copy (`ksnprintf("%s")`) when the string is
     stored, and readers receive the copy.
   - This covers diagnostic strings (reasons, triggers, steps, sources),
     registry claim and IRQ owner strings, and lock-order names.
   - The origin of a string cannot be checked cheaply, so the slot changes
     type for every caller, built-in or module. Truncation is visible (the
     last kept character becomes `~`), and owner comparisons use the stored
     copy on both sides.
2. **Clear on unbind.**
   - Every remaining slot that holds a pointer to module code, rodata,
     data or module-allocated state is listed in 10.7.1, together with the
     step that clears it.
   - The class's slot check verifies each listed slot at the binding's end
     (10.4 step 5), and again in both module scans below.
   - A slot that only the query can keep empty is guarded by a query
     refusal. The check still runs.
3. **No identity across a reload.**
   - No built-in cache decides "same driver" by comparing a stored module
     address with a later one. A reload can place a new module in the same
     retired run, so equal addresses do not prove the same driver.
   - Such caches are reset at unbind, or they carry the binding generation.

**The scan, in three parts:**

- **Registration exports.** Every exported call that stores a
  caller-supplied pointer is marked `CKM_EXPORT_RETAINS(<table>,
  <release>)` (KM4). These are the tables, from the 10.7.1 audit:

  | Export | Retained | Release |
  | --- | --- | --- |
  | `irq_chain_add` | handler and context (owner copied, rule 1) | `irq_chain_remove` |
  | `ktimer_arm` | the node, callback and owner | `ktimer_shutdown_sync` (10.4) |
  | `task_create_kernel` | entry and argument (`task.c:1170-1171`) | exit and join |
  | `kwork_queue` | the ring's `fn` and `arg` (`work.c:75-76`) | the new `kwork_cancel_matching` and `kwork_flush_matching` (below) |
  | `kwork_latch_raise` (fx-irqchain round 2, 2026-11-28) | the latch node, its `fn` and its `arg`, while raised or running; table `kwork` (`kwork_references` counts both) | `kwork_latch_cancel_sync` (withdraws the raised latch, waits for a running callback, drops raises meanwhile); also `kwork_latch_cancel` and `kwork_latch_flush` (`ciuki/work.h`, `irq-continuations.md` section 9) |
  | `hangdiag_display_reporter` | the reporter | the same call with `NULL` |
  | `gameport_admit_borrowed` | the `io` callbacks and context (`gameport.c:220`) | `gameport_withdraw` (`gameport.c:246-248`) |
  | `dri1_kernel_bind` | `slots[].dev` (`dri1_irq_kernel.c:193`) | `dri1_kernel_bind(NULL)` |
  | `render3d_init` and the DRM client open | the service's `backend`, `device` and checkpoint, and the client's `driver` and `private` | `render3d_close` and the DRM close; the service is freed |
  | `netif_attach` (through the stub) | `netif.driver` and `driver_context` | the binding end clears both (10.7.1) |
  | `net_set_input`, `net_bridge_tap_register`, `midi_service_byte` | callbacks and owners | their release calls. The audit found no module user today |

  - **The `kwork` gap.** `kwork` has no cancel or flush today: `work.h`
    offers only `kwork_queue` (28). emu10k1 queues module work
    (`emu10k1/port.c:348`), and `emu_linux_work_cancel` leaves the ring
    entry in place (352–357). K1 adds `kwork_cancel_matching(fn, arg)`,
    which removes queued entries, and `kwork_flush_matching(fn, arg)`,
    which waits for a running entry. They are the analogue of Linux
    `cancel_work_sync`.
  - **The scanners.** Each table provides `<table>_references(lo, hi)`,
    which counts the entries whose code, context, owner or storage address
    falls in the module's runs. The checked frees of 10.4 step 4 use the
    same scanners over the range being freed.
  - **Build checks.** The build refuses two things:
    - a `RETAINS` export whose table has no scanner;
    - a module that imports a `RETAINS` registration without its paired
      release.
- **Stacks.** For every task other than the worker, the saved EIP and the
  EBP chain inside its kernel stack must hold no address inside the
  module's text. The kernel is built with `-fno-omit-frame-pointer`
  (`build_kernel.py:48`), and the walk is the one hangdiag already does
  (`hangdiag.c:481-495`). A task blocked inside module code fails the scan,
  which is why the render3d probe workers need an exit request (10.7.1).
- **Subsystem slots.** The display, audio and network unbinds each check
  the pointer slots of their table in 10.7.1.

The scan runs twice: as a dry run before `GOING` (step 6) and after `exit`
(step 10). Most leaks therefore refuse the unload while the module is still
intact and usable, rather than leaving it `DEFUNCT`.

##### 10.7.1 Retained-pointer inventory (audited 2026-11-25, round 3)

**Method.** A read-only audit of the worktree at `e1bb10b45` looked for every
place where built-in code stores, beyond the call, a pointer obtained from a
driver call or argument. It covered:

- static and global variables and struct fields;
- cached registry pointers;
- pointers handed on to other built-in services;
- registered callbacks;
- whole-struct copies.

The spot checks in the verification record of `build/codex/kmod-report.md`
re-read the cited lines.

**Treatment codes:**

- **Copy:** rule 1.
- **Clear:** rule 2, with the step that clears it.
- **Refuse:** the query (10.4 step 1) refuses while the slot can be set.
- **Moves:** the code moves into the module, so no built-in code holds the
  slot.
- **Convert:** a link-time reference becomes a provider operation, which the
  KM14 import and weak-reference checks enforce.

**Display** (K1 for the class and `CIRRUS.CKM`, K2 for the families):

| Slot (store) | Holds | Treatment |
| --- | --- | --- |
| fbdev `evidence.recover_trigger`, `recover_why` (`fbdev.c:140`, 1984–1985); `struct fbdev_selftest` `last_recover_trigger`/`last_recover_why` (`fbdev.h:138`, filled at `fbdev.c:1597-1598`) | the driver's `recoverable`/`recover` reason; Savage's `render3d_fault` trigger (`s3savage/owner.c:3019`) | Copy: `char[32]` in the evidence and in the self-test record |
| self-test `report3d` `.result`, `.reason`, `.marker`, `.phases[].name` (`selftest_checks.c:316`, 319–398) | Savage literals, through the weak `render3d_qualification_report` | Convert to a provider operation that fills `char` arrays; called under `kmod_enter` |
| display.c `step_name` (89; 106, 152) | the provider's `"native-claim"` step (`mach64/driver.c:800` and others) | Copy: `char[24]` |
| display.c `fullscreen_provider` (25; 1732) | the mode provider of a DOS full screen | Refuse (`busy_fullscreen`); Clear at step 5 |
| display.c `present_provider` (26; 707, 730) | the native present provider | Clear: 10.6 step 5 |
| DOS VM `vbe_direct.lfb` (`dosvm_vga_vbe.c:960`) | the provider's LFB window | Refuse (`busy_fullscreen`); revoked when the full screen ends (1016) |
| fbdev `acceleration`, `adapter`, `accel_recovered_2d` (40, 41, 133) | ops and descriptor | Clear: 10.6 step 9 |
| fbdev `lease_flip.ops` (2720; 2923) | `acceleration` | Clear: `flip_forget` in the admission (1817) |
| fbdev `scanout_ops` (90; 1158, 3094) | `acceleration` or `lease_flip.ops` | Clear at 10.6 step 9. Today only the generation makes it inert |
| fbdev `render3d_cancel_prepare` (85; 2244) | Savage's `cancel_prepare` code | Refuse (`busy_3d`); Clear |
| fbdev `render3d_pin_acceleration` (2359; 2379) | `acceleration` while a 3D claim is parked | Refuse (`busy_3d`); Clear |
| video registry `bound`, `owner` (`video/registry.c:54-55`; 196–198) | the descriptor, and the built-in PCI record | Clear: 10.6 step 9 |
| video registry statics `recorded`, `recorded_engine` (200–201; 207) | `bound->id` and `bound` | Rule 3: made file-scope and reset at unbind |
| video registry `software_reason` (259) | built-in literals only today | Copy. Round 2 assumed it could come from a module; the audit found no module store, and the copy makes that permanent |
| hangdiag `hd.event_source`, `hd.event_reason` (`hangdiag.c:88`; 686) | Savage's `"savage"` and its reason literals (`s3savage/owner.c:525`) | Copy: `char[16]`, `char[32]` |
| hangdiag `hd.display` (596) | Savage's `hang_report` (`s3savage/owner.c:3165`) | Clear: `hangdiag_display_reporter(NULL)` (`RETAINS`) |
| render3d service `backend`, `device`, `allocation_checkpoint` (`render3d.c:71`; `render3d_transport.c:133`, 379) | backend ops, driver state, driver code | Refuse (`busy_3d`) while open; closed and freed at unbind. A service that cannot close (`render3d.c:975`, quarantined) keeps the binding `QUARANTINED` |
| DRM client `driver`, `private` (`drm.c:202-227`) | the driver's `drm_driver` and state | As the render3d service (closed at `drm.c:100`) |
| render3d probe worker tasks (`render3d_probe_worker.h:94`, eight families; `savage3d_owner.c:2065`) | task entry in module text; the task waits for ever (`render3d_probe_worker.h:51`) | K2 adds an exit request that the stop path sends, then joins the task. Otherwise the stack scan refuses the unload |
| DRI1 core `slots[].owner` (`dri1_irq_kernel.c:68`) | driver literal | Copy |
| DRI1 core `slots[].dev` (193) | the driver's `dri1_device` | Clear: `dri1_kernel_bind(NULL)` in the stop path (`RETAINS`) |
| `linuxdrm/adapter.c` `registered`, client `owner` (18, 50) | the driver's owner record | Moves: `linuxdrm` is private to each module (KM1) |

**Audio** (K3):

| Slot (store) | Holds | Treatment |
| --- | --- | --- |
| `audio_dma_device` `ops` (`backend.c:596-610`; `playback_aux.inc:16-20`) | the family's ops table | Clear at step 5. Today `backend_dma_shutdown` (`backend.c:385-455`) leaves it set |
| `codec_read`/`codec_write` (`backend.c:120`), `voice_codec_read`/`write`, `voice_restore`, `capture_ops`, `capture_source` (set by each family's `native.c`, for example `audiomore/native.c:238-253`) | module functions and function-local `static const` tables | Clear at step 5: the binding end zeroes every module-filled field of the device record after `remove` |
| `audio_dma_device.audioroute` (`audioroute/native.c:555`) | a record the module allocated | Clear (`remove` releases it; it is kept today on quarantine, 523 and 536) |
| `d->reason` and the global `audio.reason` (`backend.c:563`, 624, 629) | module literals; readers include `devices.c:487`, 646, `selftest_checks.c:722` and the probes | Copy: `audio.reason` becomes `char[32]`; `d->reason` is read only at the store |
| `static sleep_dma` (`backend.c:685`, 716) and `auxiliary[i].saved` (`playback_aux.inc:211`) | whole-struct copies of the device, with every pointer above | Clear at step 5 |
| `es137x_ops` and `trident_ops` (`drivers/es137x.c:20`, `drivers/trident.c:10`) | built-in tables made of audiotrident code (`AT_NATIVE_OPS`, `audiotrident/api.h:22`) | Moves: both shims move into the audiotrident module |
| Direct calls from built-in code into family functions: `backend.c` (`*_match`, `*_resources`, `audioroute_native_release`, `audiomore_isapnp_init`, `audiomore_sb16_configure`, `audiomore_power_save`, `audiomore_awe_ready`, the `emu10k1_*` publish, prefetch, DMA mask, suspend and restore calls), `audio/lines.c:39`, 242, 373, 427, `audio_dev.c:883`, 885, `drivers/sb16.c` (`audiomore_awe_ready`) | link-time references | Convert: operations of `audio_backend_driver`, reached through the bound provider |
| registry claim owners `"audiomore"`, `"isapnp"` (`audiomore/native.c:67`, `awe_native.c:83`, `pnp_port.c:49`) | module literals | Copy (shared row below) |
| `kwork` ring (`work.c:75-76`), from `emu10k1/port.c:348` | module `fn` and module `arg` | `RETAINS` `kwork_queue`, with the new cancel and flush. Since fx-irqchain (2026-11-27, `irq-continuations.md` IC-7 and decision 2) the EMU10K1 hand-off is a work latch per context (`port.c` `work_latch[3]`), not a ring entry: a latch is static kernel storage with no cancel and `kwork_latch_raise` is not exported, so the step that builds `EMU10K1.CKM` needs a latch a module may own (exported raise, cancel and flush) or keeps the three latches built in. Round 2 (2026-11-28, lead decision 2) provides it: `kwork_latch_raise` is a `RETAINS` export of table `kwork` released by `kwork_latch_cancel_sync`, with `kwork_latch_cancel` and `kwork_latch_flush`; `port.c` `emu_linux_work_cancel` withdraws the raised latch and the release (`native.c` `emu10k1_restore` -> `emu_linux_work_shutdown`) leaves it neither raised nor running, so the three latches, `work_run` and the contexts can move into the module unchanged |
| `gameport` `ports[].io` (`gameport.c:220`), from `audiomore/alsa.c:39` | module callbacks and context | `RETAINS`; `gameport_withdraw` (`alsa.c:47`) |

**Network** (K4):

| Slot (store) | Holds | Treatment |
| --- | --- | --- |
| `netif.driver` (`net.h:58`; `net.c:364`) | the module's `netif_driver` (`net_forcedeth.c:12` and others), whose ops are netlinux code | Clear at step 5, with `touched` and `ready`. The readers that do not check `running` are gated on the binding: `net.c:598`, 947, `devices.c:312`, `selftest_checks.c:840`. K4 makes `net_shutdown` (780–788, which calls `netif_stop` on every record) skip a record with no driver, so it never calls `stop` on an ended binding. `netif_attach` already refuses a record whose `driver` is set (360), and clearing it lets a reload attach again |
| `netif.driver_context` (`net.h:97`; `netlinux/native.c:98`) | a record the module allocated | Clear: `remove` frees it. Today it is cleared only on a clean stop (349) |
| `net_drivers[]` entries and the address comparisons (`net.c:118-121`, 371–374, `netlinux/resource.h:9`) | module descriptors | Convert: stubs (KM8), and the BAR choice becomes driver data (KM1) |
| `nlc_native_firmware_bind` (`init.c:349`) | weak call into netlinux | Convert (KM1) |

**Shared services** (K1):

| Slot (store) | Holds | Treatment |
| --- | --- | --- |
| registry `res[].owner` (`core/registry.c:99`, 139) | claim owner literals | Copy. `registry_release` keeps the pointer (269), and released or quarantined slots are still read: `registry_check_leaks` (285, reached from `fbdev.c:418-421`), `com.c:71`, `devices.c:132`, 472, 553–569, `init.c:278`. With a copy, every reader is safe, and `registry_inventory` (310) copies characters too |
| registry `takeover_owner[h]` (202) | successor strings (`"savage-vga"`, `"savage-ddx"`) | Copy |
| IRQ chain `members[].owner` (800) | owner literals (`"mach64-dri1"`) | Copy; the handler and context are `RETAINS` |
| lock-order records `order_pairs[]` `.name`, `.init_site` (`core/sync.c:762-763`) | lock-class names and init sites of a module's `kmutex` | Copy the names. Entries whose init site lies in the module are dropped at release. No module owns a `kmutex` today |
| IRQ `budget_site` (`core/registry.c:672`) | a handler address kept as a number | Harmless: printed as hex, never dereferenced |
| `crit_label` (`timing.c:67`), `drivers_storage_add` (`init.c:134`) | section and reason pointers | No module user. Built-in only, kept |

**Already safe** (the audit re-checked these):

- **Character copies:**
  - `console_splash_accel` (`console.c:527-538`);
  - `display_driver_info`'s `driver_text` (`video/registry.c:58-63`);
  - Device Manager's `string()` (`devices.c:66-71`);
  - task names (`task.c:1136-1138`);
  - `crit_owner` (`timing.c:85-91`);
  - the IRQ `detached` and `budget_owner` copies (`core/registry.c:587-589`, 675–678);
  - hangdiag `copy_name` (177–190);
  - `system_settings` `choices[].driver` (61);
  - attempt.c `open_paths` (34–46);
  - `mm_pin` copied by value (`ledger.c:356`).
- **Formatted at once:** `klog` (`output.c:58-61`).
- **Built-in pointers only:** `failed_stage` (`display.c:347`), the flip and present method strings, and audio `name`, `backend_name` and `playback_owner`.
#### 10.8 Failure path: the unload is refused

| Where it fails | Module afterwards | Binding | Device | Report |
| --- | --- | --- | --- | --- |
| Query refuses, busy (step 1) | `LIVE` | `BOUND` | unchanged, working | `[kmod] unload_refused name= device= step=query reason=busy_*`; Device Manager asks for a restart |
| Unlocked entries do not drain (step 2) | `LIVE` | back to `BOUND` | unchanged, working | `step=drain reason=drain_timeout kind=entries` |
| Display admission, its bounded wait or a transient stop refuses (step 3) | `LIVE` | back to `BOUND` | unchanged, working; no recovery state recorded | `step=drain reason=busy_change` |
| Stop not proven idle, or a checked free finds a live registration (step 4) | `LIVE` | `QUARANTINED` | quarantined, on its fallback | `step=stop reason=stop error=<n>`, or `reason=retained_on_free kind= count=` |
| Hand-back ends `BLOCKED` (10.6 step 8) | `LIVE` | `QUARANTINED` | display recovery state `BLOCKED` | `step=handback reason=handback error=<n>` |
| Dry-run scan finds a reference (step 6) | `LIVE`, no binding | — | fallback | `step=scan reason=retained kind=<table> count=<n>` |
| Entries found at step 8 (a loader defect) | `LIVE`, no binding | — | fallback | `step=entries reason=entries` |
| Scan after `exit` finds a reference (step 10) | `DEFUNCT`: memory kept, never entered again from the loader, record kept with state `defunct` | — | fallback | `[kmod] defunct name= reason=retained kind= count=` |

A hand-back that ends in TEXT is not a refusal. The binding ends and the
module is released as usual (10.6 step 8).

- **Reversible rows (steps 1–3).** They leave the device exactly as it was:
  the fences are undone in reverse order and the binding is `BOUND` again.
  A host test compares the subsystem's state before the request and after
  the refusal (section 6).
- **`QUARANTINED` rows.** They never return to `BOUND`. The binding ends
  only at the next start, where a persisted setting (Disable, a driver
  override) applies. This is the Windows 98 restart prompt (R2-4).
- **Memory.** A refused unload never frees memory.
- **`DEFUNCT` (R2-5).** A `DEFUNCT` module is not loaded again during this
  boot, because a second copy would duplicate its leftover registration.
  The next boot starts clean.
- **Reporting.** Device Manager shows the state and reason (KM13).

#### 10.9 Reload

A device enabled again, or a new driver override, loads the module again
with the full KM9 sequence: file read, hash, relocation. A module is never
revived from a retired run. The device-keyed record of KM11 applies to every
load. A reload can be refused for `memory` when ordinary allocations have
used the band under pressure (KM6).

### KM11 Safe Mode, startup choices and Automatic Skip Driver

- **Safe modes.** Safe Mode, Safe mode command prompt and Safe mode without
  disks (`startup-recovery.md:134-192`, `CBI_F_SAFE_MODE`) load **no
  module**.
  - `kmod_bind` returns `-EPERM` with `reason=safe_mode`, and
    `[kmod] state=disabled reason=safe_mode` is logged once.
  - Audio, network, USB and accelerated display are already off in Safe
    Mode (`audio_dev.c:882`, `net.c:366`, `registry.c:105`). The new effect
    is on display: no native mode provider is available either, so modes go
    to the VESA BIOS. That matches Windows 98's "only the mouse, keyboard,
    and standard VGA device drivers are loaded" (`wrkc05_8.htm` l. 278).
- **Hardware check and Self-test.** These boots keep today's choices. The
  accelerated display stays off (`init.c:386`). The self-test report lists
  the `[kmod]` records.
- **Step-by-step and selective startup.** A class skipped through
  `CBI_F_SKIP_SHIFT` loads none of its modules.
- **Automatic Skip Driver: one device-keyed record per module attempt
  (review finding 1).** Windows 98 ASD "tracks device load failures by
  identifying the specific device(s)" (RK ch. 27, the basis of DM8). Module
  code is entered only inside a durable, device-keyed attempt.
  - **Display.**
    - The key is DM8's, `accel-<provider id>-<vvvv>-<dddd>`
      (`attempt.c:73-84`).
    - The marker worker runs `display_attempt_prepare` and BEGIN *before*
      the load (KM8). The load, `init`, `probe` and activation all fall
      inside one DM8 attempt.
    - If `SAVAGE.CKM` hangs in `init`, the marker stays on disk. The next
      boot's DM8 ASD step counts it: two failures retain the key
      (`BOOTSTAT_SKIP_AFTER`), and a retained key loads nothing.
    - The display class stays keyed (`BOOTSTAT_KEYED_CLASSES`,
      `bootstat.h:34-45`): bootstat blames it but never counts it.
  - **One policy, two stores.**
    - `keyed_attempt.c` holds the policy that DM8 implements today,
      generalized as pure functions over a record value:
      - the phases (held, counted, armed, activated);
      - the failure count and `BOOTSTAT_SKIP_AFTER`;
      - the unrelated-panic exemption;
      - the user's retry (Enable in Device Manager).

      The source is `attempt.c:178-296` and 430–626.
    - Display keeps DM8's files (`accel-*.cfg`), unchanged.
    - Audio and NIC modules use the raw record below (owner decision R2-2,
      2026-11-25 15:10).
    - The host tests run the same policy vectors on both stores.
  - **Audio and network: a raw attempt record in reserved sectors (R2-2).**
    - **Key.** `{provider ID, kind, vendor, device}`:
      - the provider ID of KM7, in the DM8 key grammar;
      - the kind, PCI or ISA PnP;
      - the PCI vendor and device, or the EISA ID's vendor and product.
    - **BEGIN and CLEAR.**
      - BEGIN is durable at KM9 step 2.
      - CLEAR follows when the binding's activation returns, or after `init`
        when every provider rejected its binding.
      - In between, the key's entry is `open`, which plays the part of
        DM8's marker file.
    - **Where.** Partition sectors 10 and 11 of the system volume hold two
      copies of one record, `CKA1`.
      - They lie in the reserved range that Setup's formatter leaves zero
        (`sdk/libdisk/disk.c:353`, `DISK_R_RESERVED` 9–31). That range sits
        between the boot-status sector 9 (`bootstat.h:17`) and the black
        box (32–159, `blackbox.h:8`).
      - Sectors 12–31 stay reserved.
      - The real-mode loader never reads or writes sectors 10 and 11.
      - `scripts/build_image.py` writes both sectors as zero, and a T1 check
        proves it.
      - In K1, `startup-recovery.md` 2.1 and `docs/boot.md` record the
        assignment.
    - **Layout `CKA1`** (little-endian, 512 bytes per copy):

      | Offset | Size | Field |
      | --- | --- | --- |
      | 0 | 4 | magic `CKA1` |
      | 4 | 2 | version = 1 |
      | 6 | 1 | entry count, 0–14 |
      | 7 | 1 | flags: bit 0 `recovered` |
      | 8 | 4 | sequence: the valid copy with the higher sequence is current |
      | 12 | 4 | the boot-status number of the last write |
      | 16 | 4 | `recovered_boot`: the boot that rebuilt a damaged record, or 0 |
      | 20 | 12 | zero |
      | 32 | 448 | 14 entries of 32 bytes |
      | 480 | 28 | zero |
      | 508 | 4 | CRC-32 (zlib polynomial, as CBS1) of bytes 0–507 |

      Each entry:

      | Offset | Size | Field |
      | --- | --- | --- |
      | 0 | 16 | provider ID, NUL-padded: 1–15 characters of the DM8 grammar |
      | 16 | 1 | kind: 1 PCI, 2 ISA PnP |
      | 17 | 1 | `open`: 1 between BEGIN and CLEAR |
      | 18 | 1 | failures, 0–`BOOTSTAT_SKIP_AFTER` |
      | 19 | 1 | exempt, 0 or 1 |
      | 20 | 1 | phase: 0 held, 1 counted, 2 armed, 3 activated |
      | 21 | 1 | context: the task that ran the attempt, 1 `drivers_init`, 2 the `kmod` worker. The exemption reads it as DM8 reads the marker worker's identity in the black-box `group=context` record |
      | 22 | 2 | zero |
      | 24 | 2 | PCI vendor, or EISA vendor |
      | 26 | 2 | PCI device, or EISA product |
      | 28 | 4 | boot of the last BEGIN, count or exemption |
    - **Writes.**
      - Each change builds the whole record in memory and increments the
        sequence.
      - It writes the record to the copy that is *not* current, then
        flushes. This is a `blkdev` write and flush, as `bootstat`'s
        `store()` does (`bootstat.c:45-47`).
      - The new copy becomes current only after the flush succeeds.
      - A cut during the write damages only that copy, and the other still
        holds the previous state. This is DM8's "a cut leaves the old or the
        new record".
    - **Reads.**
      - At bind, both copies are read.
      - A copy is valid when all of these hold:
        - the magic, version and CRC are correct;
        - the entry count and every entry field are in range;
        - no two entries have the same key.
      - The valid copy with the higher sequence is current.
      - A sequence of `UINT32_MAX - 1` or more refuses the bind, as
        `bootstat` refuses a saturated boot counter (`bootstat.c:84-86`).
    - **Binding.** The store binds with `bootstat`, on the same device and
      partition, under the same conditions (`bootstat.c:63-87`):
      - not a test-request boot;
      - a durable device;
      - a CiukiOS volume, proven by the black-box descriptor.

      When `bootstat` is not bound, neither is this store, and the
      `asd=unavailable` path of KM9 step 14 applies.
    - **Recovery path for a damaged record (owner requirement).**
      - **Both copies all zero** (a fresh image, or Setup's formatter): the
        store is adopted as an empty record.
      - **One copy valid:** that copy is used, and
        `[kmod] attempt_store repaired copy=<n>` is logged. The next write,
        which always goes to the non-current copy, overwrites the damaged
        one.
      - **Both copies damaged, or a foreign non-zero pattern** (on a volume
        the black-box descriptor proves):
        - the record is rebuilt at once, as an empty record with `recovered`
          set and `recovered_boot` = this boot, written to both copies;
        - `[kmod] attempt_store recovered
          reason=<magic|version|crc|field|duplicate>` is logged;
        - the driver catalogue shows the reason (KM13).
      - **While `recovered` is set**, a key with no entry is evaluated as
        DM8 evaluates a malformed record: one failure with its exemption
        used, phase armed (`attempt.c:263`). A driver that hung before the
        damage therefore keeps one more try, not two, and is held if it
        hangs again.
      - **When `recovered` clears.** The first completed boot after the
        rebuild clears it (`bootstat` completion). By then every present
        device has been attempted.
      - **The rule.** A damaged record never blocks a module by itself, and
        never authorizes one either: it is repaired, or rebuilt toward the
        limit.
    - **Capacity.** Fourteen entries cover one sound card and both NICs a
      machine can bind (`NETIF_MAX` is 2, `net.h:10`), with room for removed
      hardware. When a new key needs a slot:
      1. the oldest entry that is neither open nor held is dropped;
      2. otherwise, the oldest held entry whose device is absent this boot;
      3. otherwise (every entry is open, or held for a present device),
         BEGIN fails with `attempt_store_full`. The load is then refused
         like any failed BEGIN (`attempt_marker`).
    - **Protection.**
      - The sectors are outside the file system, so the file security
        policy (`security_policy.c` `boot_input`) does not apply. They are
        protected as sector 9 is.
      - No system call writes raw sectors of the system volume. DOS VMs use
        private disk images (`vm/dosvm_disk.c`).
      - The kernel store is the only writer at run time, and Setup's
        formatter zeroes the range.
  - **No double count.** While a keyed attempt is open, its class's
    `bootstat` bracket is not active: `bootstat_end` runs before BEGIN, and
    `bootstat_begin` runs again after CLEAR when built-in work of the class
    follows. A failure inside module code is therefore counted once, on its
    key, as `BOOTSTAT_KEYED_CLASSES` already does for display. Built-in
    drivers of the class keep the class bracket.
  - **Durability.**
    - Display's BEGIN is a committed file write (`marker_write`,
      `attempt.c:49-60`). The audio and NIC BEGIN is a flushed raw write.
      Either is followed by the black-box checkpoint of KM9 step 14.
    - On a boot that has a writable store, a failed BEGIN means the module
      is not loaded (`attempt_marker`). DM8 refuses activation the same way
      on `marker_unavailable` today: "Errors never authorize hardware"
      (`display_driver.h:250-251`).
    - Boots without the store by design are the exception of KM9 step 14.
  - **Cost.**
    - Each change is one sector write plus one flush. Each loaded audio or
      NIC module adds a BEGIN and a CLEAR.
    - When loads follow each other at boot, the CLEAR of one key and the
      BEGIN of the next go into one write, so N modules cost N+1 writes.
    - A raw write skips the FAT, the directory and the `vfs_commit` of a
      file. The flush barrier remains: the worst one recorded is 703 ms
      (the comment at `fbdev.c:68`).
    - Display adds nothing new. Machines whose sound and NIC drivers stay
      built in pay nothing.
- **Hang diagnostics start before the first module (review finding 8).**
  Today `hangdiag_start()` and `hungtask_start()` run after audio, network,
  USB and the platform devices (`init.c:364-367`). Module `init` at boot
  would run without the NMI watchdog and without the hung-task scan. K1
  does one of two things, and records which:
  - moves both calls ahead of `audio_init`, after `files_bootstrap`; or
  - if K1's research finds that they depend on the USB handoff or on the SMI
    attribution (`init.c:358-360`), runs the audio and network module loads
    in a pass after both have started.

  Either way, no module code runs before both have started.

### KM12 Boot log, black box and fault attribution

**Records.** Records go through `klog`, which feeds `BOOT.LOG` and the black
box (`output.c:74`). The tags follow Windows 98's Bootlog.txt where it has an
equivalent:

| Record | Windows 98 equivalent |
| --- | --- |
| `[kmod] manifest modules=<n> providers=<n> ids=<n> exports=<n> exports_version=<hex8> layout_version=<hex8> band=<phys>-<phys>` | — |
| `[kmod] load name=<NAME.CKM> class=<display\|audio\|net> provider=<id> device=pci:<vvvv>:<dddd> bdf=<bb:dd.f> [asd=unavailable]` | "Dynamic load device" |
| `[kmod] loaded name= sha256=<16 hex> ro=<va>+<bytes> rw=<va>+<bytes> relocs=<n> imports=<n> ms=<n>` | "Dynamic load success" |
| `[kmod] init name= device=` | "Dynamic init device" |
| `[kmod] init_done name=` | "DynamicInitSuccess" |
| `[kmod] failed name= step=<n> reason=<KM9 value> error=<errno> [symbol=<name>] [field=<name>]` | "LoadFailed" |
| `[kmod] bound name= provider= device=` / `[kmod] rejected name= provider= reason=` | — |
| `[kmod] released name= reason=not_bound` | — |
| `[kmod] query name= device= result=ok\|refused [reason=]` | `CONFIG_TEST` |
| `[kmod] unbind name= device= trigger=<disable\|remove\|override\|policy\|owner>` | `CONFIG_REMOVE` |
| `[kmod] handback name= result=<n> mode=<n> state=<normal\|safe\|text\|blocked>` | — |
| `[kmod] exit name=` | `SYS_DYNAMIC_DEVICE_EXIT` |
| `[kmod] unloaded name= trigger= ms=<n>` | — |
| `[kmod] unload_refused name= device= step=<query\|drain\|stop\|handback\|scan\|entries> reason= [kind= count=]` (10.8) | the VxD refusing the unload (carry set) |
| `[kmod] defunct name= reason=retained kind= count=` | — |
| `[kmod] state=disabled reason=safe_mode\|class_skipped` | — |
| `[kmod] rearm_refused name= timer=<va>` (once per timer, 10.4 step 4) | — |
| `[kmod] retained_on_free name= kind=<irq\|timer\|task\|reporter> count=` (10.4 step 4) | — |
| `[kmod] attempt_store bound\|repaired copy=<n>\|recovered reason=<…>\|full` (KM11) | — |
| `[kmod] request id= action= target= status= result= reason=` (KM13) | — |

A `[kmod] init` with no matching `init_done` or `failed` names the module
that hung or crashed. This is Windows 98's "DynamicInitDevice without
DynamicInitSuccess" (`wrkc05_4.htm` l. 681).

**Durability (review finding 8).** `klog` only queues records in RAM
(`blackbox_capture`, `blackbox.c:100-111`). The loader therefore runs
`blackbox_checkpoint()`, which is bounded (`blackbox.c:143-170`), at two
points:

- before module code runs at load (KM9 step 14);
- at unload, before the first irreversible call into module code (KM10.4
  step 4) and before `exit` (KM10.5 step 9).

The device-keyed BEGIN of KM11 is the durable record that the ASD step
reads. The checkpoint makes the black box show the same name. `BOOT.LOG`
receives the records through its existing drain.

**Module records, safe for NMI readers (review finding 9).** The registry
is a fixed array of 24 slots in `.bss`, holding no pointer into module
memory:

```c
struct kmod_record {
    uint32_t seq;               /* odd while a slot is rewritten */
    uint32_t state;             /* FREE, LIVE, UNLOADING, UNLOADED, DEFUNCT */
    char name[13];
    uint32_t ro_base, ro_bytes, text_bytes, rw_base, rw_bytes;
    uint8_t sha256[8];
    uint32_t loads;
};
```

- **Writers and readers.** Writers hold `kmod_lock` and run in one task.
  The readers are the fault paths, `panic_frame`, the hangdiag NMI and
  Device Manager.
- **Publication.** The writer fills every field of a FREE slot, issues a
  compiler barrier, then makes one aligned 32-bit store: `state = LIVE`.
- **Withdrawal.** One store, `state = UNLOADING`, comes before any PTE or
  page changes. After the run is retired, a second store sets
  `state = UNLOADED`, and the name and ranges stay for attribution.
- **Reuse.** A slot is reused (the oldest UNLOADED slot first) only through
  the seqlock: `seq` becomes odd, the fields are rewritten, then `seq`
  becomes even.
- **Readers** copy a slot with the seqlock protocol: read `seq`, copy the
  slot, read `seq` again, and discard the copy if `seq` changed or is odd.
  They never dereference module memory, because the name and ranges are
  the slot's own bytes.
- **Why this is enough.** On the uniprocessor kernel an NMI runs to
  completion before the interrupted writer continues, so an aligned single
  store is atomic for it, and the seqlock covers the copy of several
  fields. The hang reporter slot follows the same rule:
  `hangdiag_display_reporter(NULL)` is one store, and the NMI handler reads
  the pointer once (`hangdiag.c:495`).

This replaces round 1's "append-only array edited with interrupts
disabled": masking interrupts does not exclude an NMI.

**Faults.**

- `panic_frame` (`output.c:322-415`) gains a `group=modules` record, written
  before `group=stack`. It has one line per LIVE or DEFUNCT slot,
  `name ro=<va>+<bytes> rw=<va>+<bytes> sha256=<16 hex> state=`, and the
  last unloaded module as `last_unloaded=<NAME>`.
- Every address in `PANIC eip=` and in `calls=` that falls inside a slot's
  RO range is also printed as `<NAME>+0x<offset>`, relative to the RO run,
  whose text comes first. Inside an UNLOADED slot's range it is printed as
  `<NAME>+0x<offset> unloaded`. Retired runs hold `INT3` (KM6), so a stale
  call traps at once. Linux's oops prints "[last unloaded: …]" for the same
  purpose (`main.c` 3385–3404).
- The hang-diagnostic stack records (`hangdiag.c:481-495`) do the same.

**Host symbolization.** The kernel still holds no symbol names. The build
keeps each module's unstripped relocatable as
`build/f0/modules/<NAME>.dbg` and adds module entries to
`symbol-map.json.gz` (`scripts/symbol_map.py`), so `<NAME>+off` resolves to
a function and line on the host.

### KM13 Device Manager and policy (lead decision 6: a versioned ABI extension)

**Device records.** For a module-bound device, the existing device record
(`devices.c`; `struct ciuki_device_record`, `abi.h:1644-1672`) keeps its
shape:

- `driver`: the provider ID;
- `reason`: the last refusal, as `module <NAME>: <reason>`, in the existing
  `reason[80]`;
- the bound state.

**Driver catalogue: a new versioned record (review finding 12).** The
sixteen `drivers[]` rows of `struct ciuki_devices_info` (`abi.h:1612`,
1673–1679, 1706) are filled by a fixed list in `devices.c:371-427`. That
list replaces older unbound rows when it overflows. It cannot list the
built-in drivers and every module. It stays as it is, at version 3 with
unchanged offsets, for existing callers. A new record lists everything:

```c
#define CIUKI_DRIVER_CATALOG_VERSION 1u
#define CIUKI_DRIVER_CATALOG_MAX 96u
#define CIUKI_DRIVER_KIND_BUILTIN 0u
#define CIUKI_DRIVER_KIND_MODULE 1u
#define CIUKI_DRIVER_LIVE 0u        /* built in, or a module loaded and bound */
#define CIUKI_DRIVER_AVAILABLE 1u   /* a module in the manifest, not loaded */
#define CIUKI_DRIVER_LOADED 2u      /* a module loaded with no binding (transient) */
#define CIUKI_DRIVER_FAILED 3u      /* the last load or unload was refused: see reason */
#define CIUKI_DRIVER_SKIPPED 4u     /* its device-keyed ASD record holds it off */
#define CIUKI_DRIVER_DEFUNCT 5u     /* KM10.8 */
#define CIUKI_DRIVER_CATALOG_TRUNCATED 1u
struct ciuki_driver_entry {
    char name[32];        /* provider ID or built-in name */
    char build[32];       /* kernel build ID; a module adds its SHA-256 prefix */
    char policy[64];
    char file[16];        /* "SAVAGE.CKM"; empty for a built-in driver */
    char reason[48];      /* last refusal, e.g. "hash" or "busy_stream" */
    uint32_t kind;
    uint32_t class_id;    /* CIUKI_DEVICE_* */
    uint32_t state;
    uint32_t bound_devices;
    uint32_t loads;       /* this boot */
    uint32_t unloads;     /* this boot */
    uint32_t ro_bytes;
    uint32_t rw_bytes;
};
struct ciuki_driver_catalog {
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint32_t flags;
    uint32_t generation;
    uint32_t reserved[3];
    struct ciuki_driver_entry entries[96];
};
```

The final names and widths belong to K1's directive. When it lands:

- `abi.h` gets one field per line;
- `tests/host/abi_layout_test.c` gets one row per field and constant;
- `scripts/gen_api_reference.py` regenerates the API reference;
- the record is versioned by its header (`version`, `size`). A later
  version appends fields only.

**Reading.** The catalogue is a new size-dispatched query of call 76
(`CIUKI_SYS_DEVICES`). `devices_query` (`devices.c:700-760`) already
dispatches by buffer size: resource status, hardware, firmware page and
devices. Reading needs no new call number.

**Control: kernel-owned requests (review 2, finding 8).** The owner's
explicit unload, and the run-time Disable, Enable and driver override, are
privileged requests. A request belongs to the kernel from submission to
completion. The caller only submits it and observes it.

```c
#define CIUKI_DRIVER_CONTROL_VERSION 1u
#define CIUKI_DRIVER_UNLOAD_MODULE   1u
#define CIUKI_DRIVER_LOAD_MODULE     2u
#define CIUKI_DRIVER_UNBIND_DEVICE   3u
#define CIUKI_DRIVER_BIND_DEVICE     4u
#define CIUKI_DRIVER_QUERY_REQUEST   5u   /* read a request by id */
#define CIUKI_DRIVER_CANCEL_REQUEST  6u   /* only while QUEUED */
#define CIUKI_DRIVER_REQ_QUEUED      1u
#define CIUKI_DRIVER_REQ_RUNNING     2u
#define CIUKI_DRIVER_REQ_DONE        3u   /* result, step and reason are final */
#define CIUKI_DRIVER_REQ_CANCELLED   4u
#define CIUKI_DRIVER_REQ_EXPIRED     5u   /* the id is no longer held */
#define CIUKI_DRIVER_WAIT_MAX_MS 10000u
struct ciuki_driver_control {
    uint32_t version;
    uint32_t size;
    uint32_t action;
    uint32_t device_id;    /* the Device Manager id, for the device actions */
    char name[16];         /* NAME.CKM for the module actions */
    uint32_t wait_ms;      /* in: 0..CIUKI_DRIVER_WAIT_MAX_MS */
    uint32_t request_id;   /* in: QUERY and CANCEL; out: the request's id */
    uint32_t status;       /* out: CIUKI_DRIVER_REQ_* */
    int32_t result;        /* out: final when status is DONE */
    uint32_t step;         /* out: the KM10 step reached */
    char reason[48];       /* out: the KM10.8 reason */
};
```

- **Storage.** Requests live in a fixed kernel table in `.bss`
  (`KMOD_REQUESTS_MAX`, 8). The call copies its inputs into the table and
  keeps no pointer into the caller.
- **Request IDs.** An ID is a non-zero 32-bit counter that is never reused
  during a boot, as reclaim tickets are never reused (`reclaim.c:149`).
- **Submission.** The order is fixed:
  1. the call validates the request and the caller's privilege;
  2. it applies coalescing and checks capacity;
  3. it writes the persisted setting (Disable, driver override; KM10.2);
  4. it assigns the ID and queues the request to the `kmod` worker;
  5. it waits up to `wait_ms`.
- **Coalescing.** A retry after a timeout never acts twice.
  - A request whose target (a device or a module) already has a `QUEUED` or
    `RUNNING` request with the same action is not queued again. The call
    returns the existing ID.
  - A conflicting action on the same target, such as Bind while Unbind
    runs, is refused with `-EBUSY`. The running request's ID is returned.
- **When the wait ends first.** The call returns `-EINPROGRESS` (`abi.h:570`)
  with status `QUEUED` or `RUNNING` and the ID.
  - This is not a refusal. The request continues and its effect still
    happens.
  - The caller learns the outcome with `QUERY_REQUEST`. Device Manager also
    sees the catalogue's `generation` change when the request completes.
- **Caller exit.** A request is not tied to the caller's process or thread.
  A caller that exits, or is killed, while it waits leaves the request to
  run to completion.
- **Cancellation boundary.**
  - `CANCEL_REQUEST` succeeds only while the request is `QUEUED`. The
    request becomes `CANCELLED` and nothing is done to the device. A
    persisted setting that was already written stays and applies at the next
    start, and Device Manager says so.
  - Once the request is `RUNNING`, cancel returns `-EALREADY` (`abi.h:568`).
    The request completes with its own result, decided by the reversible
    steps of KM10.4.
  - Linux `cancel_work_sync` draws the same line: pending work is
    cancelled, and running work is waited for.
- **Completion.**
  - The status becomes `DONE`, with `result`, `step` and `reason`.
  - Every completion also logs `[kmod] request id= action= target= result=
    reason=` and advances the catalogue's `generation`, so the outcome
    outlives its slot.
  - A `DONE` or `CANCELLED` slot is reused only when a new request needs it,
    oldest first. A query for an ID whose slot was reused returns
    `EXPIRED`.
- **A full table.** When all eight slots hold `QUEUED` or `RUNNING`
  requests, submission is refused with `-EAGAIN`. Nothing is persisted.
- **Bounds.** The worker's own bounds are independent of the caller's wait:
  2 s for the entry drain, 5 s for the display admission, and the stop
  bounds.
- **Who may call.** Administrators and SYSTEM, like the machine settings of
  call 99 (`abi.h:4339-4356`). `QUERY_REQUEST` follows the same rule.
- **Call number: 106** (owner decision R2-6, "if still free").
  - On 2026-11-25 `main` (`003c2ed23`) ends at 101 (`CIUKI_SYS_SECURITY`).
  - The integration head `wt/beta-img53L` (`7d6880dfc`, 16:21) ends at 105
    (`CIUKI_SYS_MAILSLOT`).
  - No local branch defines 106–109.
  - K1 re-checks before it lands. No message number is needed.

**Driver file display.** Properties > Driver shows
`C:\CiukiOS\System\Modules\<NAME>.CKM`, taken from `file`.

### KM14 Canonical build

There is still one canonical build per source state, with no variants
(`test-architecture.md`). `scripts/build_kernel.py` changes in seven steps.

1. **Compile** every object as today.
2. **Generate the exports** (KM4): the type graph, then `kmod_exports.c`,
   `kmod_schemas.c` and `exports.tsv`.
3. **Link each module.** A `MODULES` list names each module, its class, and
   its existing recipe or object list:
   - the recipes at `build_kernel.py:416-653`;
   - the `drivers/video` lists at 661-683;
   - `stage_radeon_kms`, which becomes the RADEON recipe, retiring
     `RADEON_KMS_LINK`.

   For each module the build then:
   1. links it with `ld.lld -m elf_i386 -r`;
   2. drops `.modinfo`, debug, `.comment`, `.note*` and `.llvm_addrsig`;
   3. keeps only `ckm_module` global;
   4. adds `.ckm.versions` and, when needed, `.ckm.versions_ext` from
      `exports.tsv` (`llvm-objcopy --add-section`);
   5. writes `build/f0/modules/<NAME>.CKM` and the unstripped
      `<NAME>.dbg`.
4. **Check each module.** Any failure stops the build:
   - the KM2 section and flag rules, with no `W|X`;
   - relocation types in {0, 1, 2, 4};
   - undefined symbols ⊆ exports, with matching versions. This also proves
     that a private shared layer names no other family (KM1);
   - exactly one global, and no `SHN_COMMON`;
   - the FPU/SIMD audit (`audit_disassembly`, as `stage_radeon_kms` does);
   - no probe sections;
   - every `CKM_EXPORT_RETAINS` registration the module imports is paired
     with its release import, and every `RETAINS` table has a scanner
     (KM10.7);
   - the `.ckm.meta` providers, device IDs and companions are well formed,
     and no two providers of the display table, built in or module, declare
     the same PCI ID unless the table order resolves them (KM8 nomination);
   - no reference from built-in code to a module symbol:
     - the kernel link with `--no-undefined` proves this for strong
       references;
     - in addition, every weak undefined symbol in `VMM.ELF` is compared
       with every module's globals before localization. This catches the
       measured `radeon_kms_backend*` weak references and Savage's
       `render3d_qualification_report`, which must become provider
       operations first.
5. **Generate the manifest.** Read `.ckm.meta`, compute the sizes, page
   counts and SHA-256, and generate `kmod_manifest.c`, whose data lands in
   the separate `.kmod_manifest` output section (KM7).
6. **Link `VMM.ELF`** from the remaining objects, the loader and the three
   generated units. The boot-map guard is unchanged: `BOOT_MAP_LIMIT`,
   `BOOT_MIN_HEADROOM` and the table and DMA budgets. Then check the
   manifest section as KM7 states: exactly one `.kmod_manifest` output
   section, `PROGBITS`, flags `A`, inside `[__text_start, __rodata_end)` and
   the read-only `PT_LOAD`, its bounds equal to the boundary symbols, its
   bytes equal to the generated manifest. Read it back with
   `llvm-objcopy --dump-section` so the extraction path of KM16 is the one
   the build has proven.
7. **Report.** Run the band guard (KM6) and print each module's
   size, pages and imports, and the manifest size.

`SOURCE_DATE_EPOCH` and a fixed object order keep the module bytes
reproducible.

### KM15 Image packaging and static checks

`scripts/build_image.py`:

- **Copies** `build/f0/modules/*.CKM` to `/CiukiOS/System/Modules`.
- **Records the modules in `build-manifest.json`:**
  - `payload_records` (1020-1023) gets `{path, sha256, size, attributes}`
    for each module file;
  - a new `modules` section holds `{name, class, sha256, ro_pages,
    rw_pages, ids}`.
- **Adds `/system/modules/` to `SFC_INCLUDE`** (31-39), so module files
  belong to the update identity and to System File Checker. The same change
  adds it to `make_update.py`'s `INCLUDE`, which must stay equal to
  `SFC_INCLUDE` (KM16).
- **Adds T1 checks:**
  - every manifest record compiled into `VMM.ELF` matches its file in the
    image, by size and SHA-256;
  - the folder holds no unlisted `.CKM`;
  - the Setup image and ISO carry the same files at the same paths.
- **Keeps `.dbg` sidecars out of the image**, like `symbol-map.json.gz`
  (1799-1817).

Test behaviour is still chosen at run time (fw_cfg). There is no
module-less build variant.

### KM16 Update packages and rollback

- **Package lines.** CUP packages carry module files as `file
  replace|add|remove <size> <sha256> /System/Modules/<NAME>.CKM` lines
  (`ciukios-update.md:534-574`).
- **Kernel and modules travel together (lead decision 5).** The manifest is
  compiled into `VMM.ELF`, so changing any module changes the kernel. Every
  package that touches a module therefore also replaces `VMM.ELF`. The SFC
  identity already covers both.
- **Inclusion lists (review finding 11).** `scripts/make_update.py` keeps its
  own lists:
  - `INCLUDE`, which is "exactly scripts/build_image.py SFC_INCLUDE"
    (l. 79-86);
  - `UPDATE_INCLUDE`, which is `INCLUDE` plus `UPDATE_ONLY`.

  `/system/modules/` enters `INCLUDE` in the same change that adds it to
  `SFC_INCLUDE` (KM15), so `UPDATE_INCLUDE` inherits it. A host test
  asserts that `INCLUDE` equals `SFC_INCLUDE`. `/system/modules/` is **not**
  added to `DEFERRABLE` (l. 109-114): module files are code that the kernel
  of the same package verifies.
- **Closure check on every target.**
  - It runs after `--defer`, `--max-part-bytes` and automatic splitting,
    and before anything is signed.
  - The builder checks the resulting target identity of every package: each
    intermediate one and the last.
  - It reads the manifest of that target's `VMM.ELF` from its own output
    section, with `llvm-objcopy --dump-section .kmod_manifest=<file>`
    (KM7, review 2 finding 9). Before using the bytes it checks the section
    as KM14 step 6 does: one `PROGBITS` section with flags `A`, inside the
    read-only `PT_LOAD`, its bounds equal to `__kmod_manifest_start`/`_end`,
    and the manifest magic.
  - A target kernel without the section predates K1. It has no modules, so
    the target identity must hold no `.CKM`.
  - It requires each listed module at `/System/Modules/<NAME>.CKM` in the
    same identity, with the recorded size and SHA-256, and no unlisted
    `.CKM`.
  - The splitter treats `/system/vmm.elf` and `/system/modules/` as one
    unit, so a split can never separate a kernel from its modules.
  - A failure stops the build before signing.
- **Restart-only.** `.ckm` joins the restart-only driver suffixes in
  `update_restart_path` (`update_manifest.c:218-230`, `driver_suffix` at
  226).
- **Writable by updates.** `/System/Modules` is not in the forbidden list.
- **Apply and rollback are unchanged.** Replaced files go to
  `/System/Rollback` (`update.c:716`, 869).
- **Previous-version boot.** The loader starts
  `/System/Rollback/System/VMM.ELF`. That kernel looks for each module first
  in `/System/Rollback/System/Modules/` and then in `/System/Modules/`. It
  accepts only the file whose size and SHA-256 equal its own embedded
  record. This is hash-addressed, so two generations never mix. A missing
  module leaves its device on the fallback, and the system still boots.
- **Reload in the same boot (KM10.9).** The apply runs at the start of a
  boot, before any module loads (`update_boot_service`, `init.c:326`), and
  then restarts the machine. A running kernel therefore never meets modules
  of another generation, and a reload still finds its own file by hash.

### KM17 Size and memory, before and after (projection)

**Method.** The recommended module set is removed from the measured section
totals:

- every GPU family;
- `linuxdrm` and AGP;
- the six Linux audio ports, without the ISA PnP enumerator;
- `netlinux`.

Then the loader and the generated tables are added as estimates: 16 KiB of
text, 4 KiB of rodata, a 600-entry export table of 21.6 KB, a 16 KiB
manifest, and 512 bytes of data plus 4 KiB of bss. The `linker.ld` page
alignment of each section is reapplied. The real figures come from the
lead's canonical build.

| Kernel image | Before (measured) | After (projected) |
| --- | ---: | ---: |
| Bytes leaving the image | — | 3,893,540 |
| `.text` | 8,669,238 | ≈ 5,252,800 |
| `.rodata` | 1,620,472 | ≈ 1,367,500 |
| `.data` / `.bss` | 66,536 / 2,899,968 | ≈ 28,800 / 2,776,700 |
| `__kernel_end` (physical) | `0x00da6000` | ≈ `0x009ff000` |
| Boot-map headroom (required 2,097,152) | 1,380,352 (fails) | ≈ 5,210,112 (+3.83 MB) |

Families not yet linked (radeon KMS, nouveau's 230 units, i915, more DDX)
add nothing to the image any more. They enlarge only their own module.

**Resident module memory per machine.** These are page-rounded RO+RW runs
computed from the measured groups. Today every machine holds all ≈ 3.9 MB of
these drivers resident.

| Machine (`hardware-baseline.md:54-65`) | Modules | Resident |
| --- | --- | ---: |
| ThinkPad T23 (Savage, ICH3-M AC'97) | `SAVAGE` (with AGP), `AC97ICH` | 528,384 |
| Armada E500 (Rage Mobility) | `MACH64` | 307,200 |
| 2002 desktop (GeForce, VIA audio and NIC native) | `NVIDIA` (nv2d part measured) | 204,800 |
| 1998 desktop twin (Cirrus GD5446) | `CIRRUS` | 16,384 |
| Worst measured set | `SIS`, `EMU10K1`, `R8169` | 843,776 |
| VMware SVGA (QEMU/VMware) | `VMSVGA` with private `linuxdrm` | 520,192 |

The temporary file buffer is the module's file size: at most 830,496 bytes
today, for SIS. It is freed before `init`.

**Unloading returns memory.** With KM10, the resident set follows the
bindings during a session as well as at boot. A module whose devices are
disabled gives back its RW run at once and its RO run when the retired list
is trimmed (KM6). The worst case above is therefore also the worst case at
run time.

**Boot-map prerequisite (review finding 13).** K1 alone cannot pass the
guard on the measured baseline:

- K1 moves only `CIRRUS.CKM` (11,591 bytes read-only) out of the image.
- It adds the loader, the unloader, the export and schema tables and the
  manifest, about 64 KiB together (estimate).
- The measured headroom is 1,380,352 bytes, 716,800 short of the required
  2,097,152.

fx-bootmap2 (worktree `CiukiOS-wt-bootmap2`, in progress) moves resident
buffers out of image BSS. Its computed BSS reduction is 1,739,668 bytes
(`build/codex/bootmap2-measure.log` in that worktree; the full-link
measurement belongs to the lead). That would leave about 3.12 MB of
headroom.

K1 therefore merges only after two things: fx-bootmap2 is merged, and a
canonical build records a headroom of at least 2 MiB + 64 KiB. If that
build records less, K1 and K2 merge as one phase, in which all GPU families
leave the image (−2.9 MB).

### KM18 Security model

- **Integrity, not isolation.** Modules run in ring 0 with full privilege,
  like VxDs and Linux modules. Integrity comes from one chain: only a file
  whose size and SHA-256 are compiled into the running kernel is loaded.
- **The kernel is trusted as loaded.** The 1998–2004 BIOS baseline has no
  secure boot.
- **Writes.** `/System/Modules` is SEALED: only Setup and the update apply
  write there.
- **No third-party kernel modules.** Vendor NDIS drivers keep running in the
  user host. Kernel-mode entry is refused (`ndis/ntimage.c:144-152`,
  `ndis-loader-boundary.md`).
- **No module signatures.** The embedded hash fully determines the file, and
  the update package itself is ECDSA-signed (`fs/update_sign.c`). Windows 98
  checked driver signatures only at install time (RK ch. 27).
- **Unload safety.** Module memory is freed only after four things (KM10):
  - its bindings have ended, each after its own entries drained and before
    any of its device resources were destroyed;
  - no entry can remain, because entries exist only on bindings;
  - its `exit` has run;
  - the retained-reference scan has found nothing.

  Otherwise the memory is kept (`DEFUNCT`). Freed text is retired as `INT3`
  (KM6) and goes back to the PMM only writable. Records never point into
  module memory (KM12), and built-in code keeps no module string (10.7.1). The control
  request that unloads a module is limited to administrators and SYSTEM
  (KM13).

## 5. Implementation phases (for later directives)

Each phase merges only with green host suites and a canonical build whose
boot-map figures are recorded.

0. **K0: prerequisite (review finding 13).** fx-bootmap2 is merged, and a
   canonical build records a boot-map headroom of at least 2 MiB + 64 KiB
   (KM17). If it records less, K1 and K2 merge as one phase.
1. **K1: loader, unloader and the shared services.**
   - `kmod.h`, the loader, the `kmod` worker, the binding handshake, and the
     unload path with its scan (KM10).
   - The export, schema and type-graph generator (KM4), and the manifest
     generator with the `.kmod_manifest` section (KM7).
   - The band in `vmm.c`/`pmm.c`, `vmm_kernel_protect`, retired runs and
     `MM_MODULE`.
   - NMI-safe module records, and the boot log, black box and panic records
     (KM12).
   - `keyed_attempt.c` generalized out of DM8, the class bracket handover,
     and the earlier start of `hangdiag`/`hungtask` (KM11).
   - The Device Manager catalogue and control request (KM13).
   - The build, image and update steps (KM14–KM16).
   - One module, `CIRRUS.CKM`, including its display hand-back (KM10.6).
     It is the smallest module, and the `qemu-desktop-1998` twin has a
     GD5446, so the lead can check both the load and the unload path
     wherever QEMU is allowed.
   - What the second review adds to K1 (section 10):
     - `kmod_run_unprotect`/`kmod_run_return`, the `pmm_free` check for
       read-only band frames, and the reclaim step in `reclaim_slice`
       (KM6);
     - the separate `.kmod_manifest` output section and its build check
       (KM7, KM14);
     - the binding table with `{index, generation}` handles and
       `kmod_enter`/`kmod_leave` (KM10.3);
     - `ktimer_shutdown_sync`, `ktimer_reset`, the `rearm_refused` count,
       `kwork_cancel_matching` and `kwork_flush_matching`, and the checked
       frees (KM10.4, KM10.7);
     - the shared-service rows of 10.7.1: copied registry claim owners,
       takeover owners, IRQ member owners and lock-order names;
     - the split of `recover_mode` into admission and ladder, and the four
       hand-back outcomes (KM10.6);
     - the display rows of the 10.7.1 inventory: built-in copies of every
       retained diagnostic string, and the slot checks. Display is the
       class that `CIRRUS.CKM` exercises in K1;
     - the request table of the control call (KM13);
     - `keyed_attempt.c`, with the raw `CKA1` store in sectors 10–11 and its
       recovery path (KM11, R2-2).
2. **K2: all GPU families.**
   - The display table becomes stubs, with manifest companions and the
     manifest walk of `display_attempt_file()`.
   - Savage's `render3d_qualification_report` and radeon2d's weak
     `radeon_kms_backend*` references become provider operations.
   - Savage's hang reporter is unregistered on unbind.
   - `RADEON.CKM` absorbs the staged KMS object.
3. **K3: Linux audio ports.**
   - The audio priority table, `audio_backend_driver` with `remove`, and
     the stream fence.
   - The audio rows of the 10.7.1 inventory.
   - The ISA PnP bus service, with its workspace allocated at scan time.
4. **K4: Linux NIC ports.**
   - The netlinux conversion of KM1: the port in the driver record,
     per-port `idle`, the firmware volume through an export, and the
     removal of `nlc_native_firmware_bind` from `init.c`.
   - `netif_driver.remove`, and the `net_drivers[]` stubs.
   - The native wrappers move into their modules.
   - The network rows of the 10.7.1 inventory.

## 6. Host tests required of the implementation

- **`tests/host/kmod_loader_test.c`.** The loader runs hosted over crafted
  ELF fixtures, under ASan/UBSan:
  - a valid module;
  - every refusal of KM2, KM5 and KM9: bad ident, class, machine or type,
    RELA, `W|X`, TLS, a group section, COMMON, an unknown relocation type,
    a missing import, a version or layout mismatch, two globals, a size or
    hash mismatch;
  - **checked bounds** (review finding 3): `r_offset = 0xfffffffe` and
    `0xfffffffc`, `e_shoff + e_shnum × 40` overflowing,
    `sh_offset + sh_size` overflowing, a symbol value outside its section,
    `provider_count` of 9 and of `0xffffffff`, `providers` and `ops`
    outside the RO run or misaligned, a code pointer into the RW run or
    into a data section, an unterminated string, `init` without `exit`,
    run sizes that differ from the manifest;
  - **meta agreement:** provider IDs, attempt files or matches that differ
    from the manifest, and a `companion()` that disagrees with the manifest;
  - **a bounded mutation loop** over the valid fixture (fixed seeds,
    byte flips and truncations). Every case is refused or loaded, with no
    sanitizer report;
  - **temporary resources** (review finding 10): the VFS handle and table
    are closed on every path, success included; the file buffer and its
    commitment return to zero; `exit` runs after a successful `init` when
    every provider rejects its binding.
- **Unload (`tests/host/kmod_unload_test.c`), with fake subsystems:**
  - binding commit, reject and end; release only at zero bindings; no
    release while a binding is pending (review finding 2);
  - a query refusal leaves every state and count unchanged;
  - a drain timeout, a stop that cannot be proven idle, and entries that do
    not drain each give their KM10.8 state;
  - the scan finds an IRQ chain member, an armed timer, a task with a stack
    frame in the module, a hang reporter, or a claim owner string. The dry
    run keeps the module `LIVE`, and the same leak after `exit` makes it
    `DEFUNCT`;
  - a successful unload returns pages and commitments to zero, pairs the
    protect and unprotect calls, fills the retired RO run with `0xCC`, and
    frees it at the watermark;
  - a reload re-reads and re-verifies the file;
  - `kmod_get` fails from `GOING` onwards.
- **Display hand-back**, through the host display harness and a fake
  provider:
  - the firmware desktop succeeds;
  - the firmware fails, `display_reset` runs and the retry succeeds;
  - the safe mode, then text;
  - every step fails, BLOCKED, and the unload is refused with the binding
    kept;
  - after a successful hand-back, every retained display pointer of KM8 is
    clear.
- **NMI-safe records** (review finding 9): a reader callback injected
  between every store of publish, withdraw and slot reuse never returns a
  torn record.
- **Keyed ASD** (review finding 1):
  - the DM8 tests run again on `keyed_attempt.c`;
  - a module key left BEGUN counts once, on its key and not on its class;
  - two failures hold the key and the load is refused with `asd_skipped`;
  - a user retry clears the key;
  - the display BEGIN precedes the load.
- **Type-graph versions** (review finding 5):
  - a callback that gains an argument, an enum value that changes, a member
    type that changes at the same size, and a schema-root change all change
    the version;
  - renaming a parameter or a typedef does not;
  - `kmod_exports[]` is sorted and every name is unique.
- **Policy and topology** (review findings 6 and 7):
  - a two-provider module under a profile choosing one provider loads for
    that provider only;
  - `driver=-` and `disabled=1` keep the module unloaded;
  - a Voodoo5 fixture with a subordinate function counts one display before
    the load;
  - `display_attempt_file()` matches a stub provider's declared files.
- **Update closure** (review finding 11):
  - `INCLUDE` equals `SFC_INCLUDE`;
  - a split fixture that would separate `vmm.elf` from `/system/modules/`
    keeps them together;
  - an intermediate target whose modules mismatch its kernel's manifest
    stops the build before signing.
- **Build checks:**
  - the section whitelist;
  - no weak kernel references to module symbols;
  - a NIC module that names another port's symbol fails (review finding 4);
  - an unpaired `RETAINS` import fails;
  - the band guard.
- **Device Manager ABI** (review finding 12):
  - `abi_layout_test.c` rows for every new field and constant;
  - the version-3 `ciuki_devices_info` stays byte-identical;
  - the catalogue lists more than 16 drivers.
- **`ledger_test.c` and `kernel_pde_test.c` extensions:**
  - the band is mapped with 4 KiB pages;
  - general NORMAL allocations are served "band last";
  - protect and unprotect work;
  - retired runs are returned under pressure.
- **Match coverage.** Each provider predicate accepts only the IDs in its
  module's `.ckm.meta`. The test runs each declared ID and its neighbouring
  device IDs.

**Tests for the second review (`build/codex/review-kmod-2.md`) and for the
owner's R2-2 record:**

- **Run protection (finding 1)**, in `kmod_unload_test.c` with a fake PTE
  table and a fake PMM. Every path is driven:
  - a rollback before step 12, in steps 12–14 and in step 15;
  - unload and retirement;
  - reuse of a retired run;
  - the trim above 256 pages;
  - the reclaim hook.

  The test asserts that no frame reaches `pmm_free` while its PTE is
  read-only, and that no copy writes a read-only frame. A pmm host case
  proves that `pmm_free` panics on a read-only band frame.
- **Retained pointers (finding 2)**, through the fbdev host harness:
  - a fake display provider returns `recover_why` and `software_reason`
    strings from a buffer that stands for its rodata;
  - recovery runs, then unbind and unload, and the buffer is poisoned;
  - the self-test and evidence readers then return the copied text,
    unchanged, and never read the poisoned buffer.

  For every slot in the 10.7.1 tables, a fixture plants a pointer into the
  fake module's range, and the slot check reports it. Further cases:
  - **Registry owners.** A released claim and a quarantined claim whose
    original owner buffer is poisoned are read safely by
    `registry_check_leaks`, the `devices.c` inventory and the `com.c` scan,
    because each reads the slot's copy.
  - **`kwork`.** `kwork_cancel_matching` removes the queued entries of a
    fake module, and `kwork_flush_matching` waits for one that is running.
  - **Audio.** After the binding end, the audio device record holds no
    module pointer. That covers `ops`, the codec, voice and capture
    callbacks, `sleep_dma` and the auxiliary `saved` copy.
  - **Network.** After the binding end, the netif record holds no `driver`
    and no `driver_context`, `net_shutdown` skips it, and `netif_attach`
    accepts it again.
  - **Reload at the same address.** A reload into the same retired run is
    not taken for the old driver by the video registry's record cache
    (rule 3).
- **Per-binding drain (finding 3)**, with two bindings on one module:
  - an unlocked entry on binding A yields inside the fake provider;
  - unbinding A waits in step 2 and destroys nothing until that entry
    leaves;
  - on timeout, A is `BOUND` again and its device state is unchanged;
  - binding B stays `BOUND`, and its `kmod_enter` succeeds throughout;
  - a stale handle is refused by its generation.
- **Load order (finding 4).** The fixture module's callbacks record a trace
  of loader events. Protect, publish and checkpoint must all come before
  the first module callback. A companion mismatch refuses the load with
  `meta field=companion` and runs no `exit`.
- **Timer shutdown and checked frees (finding 5)**, in `kernel_sync_test.c`:
  - after `ktimer_shutdown_sync`, `ktimer_arm` arms nothing and counts
    `rearm_refused`;
  - a callback that re-arms itself during the shutdown is refused;
  - queued work that arms the timer after the shutdown is refused;
  - `ktimer_reset` makes the timer usable again.

  A checked free of a range that holds an armed timer, an IRQ chain member
  or a task keeps the memory and fails the step.
- **Reversible phase (finding 6).** For each class fake, a refusal at step
  1, 2 or 3 leaves the subsystem state byte-identical to a snapshot taken
  before the request. For network that includes `administratively_down`,
  `link`, `stopping` and `ready`. A failure at step 4 leaves the binding
  `QUARANTINED`, never `BOUND`.
- **Hand-back outcomes (finding 7)**, in `display_fallback_text_test.c` and
  the display harness:
  - NORMAL, SAFE, TEXT and BLOCKED;
  - in TEXT, the binding ends, fbdev holds no adapter and no mapping, the
    desktop does not resume, and the record carries `state=text`;
  - a refused admission records no recovery state.
- **Control requests (finding 8):**
  - a wait that expires returns `-EINPROGRESS`, and the request later reads
    `DONE`;
  - a retry coalesces, so there is one unbind;
  - a conflicting action returns `-EBUSY`;
  - cancel while `QUEUED` gives `CANCELLED` and does nothing to the device;
  - cancel while `RUNNING` returns `-EALREADY`;
  - a caller that exits while waiting leaves the request to complete;
  - a reused slot gives `EXPIRED`;
  - a full table returns `-EAGAIN` and persists nothing.
- **Manifest section (finding 9).**
  - A fixture links one object with a `.kmod_manifest` input section under
    the `linker.ld` rule.
  - `llvm-objcopy --dump-section .kmod_manifest=<file>` returns exactly the
    generated bytes, and the section ends at `__rodata_end`.
  - The KM16 closure reads that section.
  - A target without the section that carries a `.CKM` fails closure.
- **Raw attempt store (R2-2)**, a new `tests/host/kmod_attempt_store_test.c`:
  - encode and decode, the CRC, A/B selection and the alternation of
    writes;
  - a write cut at every byte of the non-current copy leaves the previous
    state;
  - one damaged copy is repaired;
  - two damaged copies are rebuilt, and an absent key then evaluates as a
    malformed DM8 record (failures 1, exempt 1, armed);
  - `recovered` clears at the first completed boot;
  - all-zero sectors are adopted only with the black-box descriptor, and a
    foreign pattern without it leaves the store unbound;
  - duplicate keys make a copy invalid;
  - the eviction order, and `attempt_store_full`;
  - a saturated sequence refuses the bind;
  - one write carries a CLEAR and the next BEGIN;
  - the DM8 policy vectors of `display_attempt_asd_test.c` run unchanged on
    both stores, through `keyed_attempt.c`.

## 7. Decisions

### 7.1 Recorded

Lead decisions of 2026-11-25 14:18 on round 1's section 7:

1. The module manifest is compiled into `VMM.ELF` (KM7).
2. The 16 KiB built-in rule is accepted, and USB stays built in for this
   version (KM1).
3. The 16–24 MiB module band is accepted, with W^X kept and no writable
   alias through the direct map (KM6).
4. ~~No unload after binding, for this version.~~ Replaced by the owner's
   decision of 14:35: modules unload as Windows 98 dynamic VxDs (KM10).
5. The kernel and its modules always update together (KM16).
6. The Device Manager ABI is extended so that it lists built-in drivers and
   modules, as a versioned record with `abi_layout` rows and
   `gen_api_reference` (KM13).
7. The folder is `Y/Modules` (ID 90), with 8.3 names (KM7).

### 7.2 Owner decisions on round 2 (2026-11-25 15:10), recorded

- **R2-1.** As the lane proposed:
  - Safe Mode at restart, plus the run-time class switches;
  - a Device Manager driver change applies at once, with an unload and a
    reload;
  - a CiukiOS update applies at restart;
  - a device in use refuses the unload and asks for a restart, as in
    Windows 98.

  Recorded in KM10.2.
- **R2-2.** The lighter raw attempt record in reserved sectors 10–31 for
  audio and NIC modules. The new format gets its own host tests and a
  recovery path for a damaged record. KM11 specifies it as `CKA1` in
  sectors 10–11, with 12–31 kept reserved; section 6 lists its tests.
- **R2-3.** A display module loads whenever its provider is nominated, as
  drivers bind today (KM8).
- **R2-4.** Windows 98 behaviour: a busy device refuses the unload (KM10.4,
  KM10.8).
- **R2-5.** `DEFUNCT` keeps its memory until restart and blocks a reload in
  the same boot (KM10.8).
- **R2-6.** Call 106 if it is still free on the integration head. It is, as
  KM13 records.
- **R2-7.** K1 waits for fx-bootmap2, or K1 and K2 merge together (KM17,
  section 5).

### 7.3 Round 3: nothing left open for the owner

Every finding of the second review is closed in the contract (section 10),
within the owner's decisions above. Round 3 made the following technical
choices. Each one follows from a review finding and is listed for the
lead's review, not as an open decision:

1. **TEXT ends the binding.** A hand-back that reaches only VGA text ends
   the binding, keeps the recovery's TEXT state with graphics withdrawn,
   and releases the module (KM10.6 step 8). The reviewer allowed either
   this or refusing the unload. Keeping the module loaded would gain
   nothing, because its `display_reset` has already run.
2. **The network has no reversible transmit drain.** Its unbind is
   Windows 98's orderly shutdown. The administrative down and the address
   withdrawal sit after the point of no return, and `stop` fails the
   in-flight frames (KM10.4 steps 3–4).
3. **The raw record takes sectors 10–11.** Sectors 12–31 stay reserved. The
   record holds 14 entries and has a defined eviction order (KM11).
4. **Request rules.** Eight kernel request slots, cancellation only while
   `QUEUED`, coalescing per target and action, and `-EINPROGRESS` when the
   wait ends first (KM13).
5. **A checked free keeps the memory.** It does not warn and reuse, as
   Linux debugobjects does (KM10.4).

## 8. Unchanged by this contract

- The boot-map guard constants.
- The test architecture.
- The NDIS loader boundary.
- Safe Mode semantics: no module loads, and only the display gains the VESA
  mode path that Safe Mode implies (KM11).
- The device order within each class.
- The fallback of each class when no driver binds.

Changed since round 1: the user ABI gains the driver catalogue record and
the driver control request (KM13), and unloading is supported (KM10).

Changed in round 3:

- The on-disk layout gains the `CKA1` record in partition sectors 10–11 of
  the system volume (KM11, R2-2). Sectors 12–31 stay reserved and zero.
- `sync.c` gains `ktimer_shutdown_sync` and `ktimer_reset` (KM10.4).
- `linker.ld` gains a separate `.kmod_manifest` output section, and
  `__rodata_end` moves after it (KM7).
- `pmm_free` refuses a read-only band frame (KM6).
- `kwork` gains `kwork_cancel_matching` and `kwork_flush_matching` (KM10.4).
- Kernel-internal records keep copies of module strings, not pointers
  (KM10.7 rule 1). This applies to the registry claim owners, the fbdev
  recovery evidence, hangdiag events, the display step names, the audio
  reason and the lock-order names. No user ABI record changes for this.

## 9. Closure of the design-conformance review (`build/codex/review-kmod-1.md`)

| # | Finding | Closure |
| --- | --- | --- |
| 1 | P1 — Display load/init escapes Automatic Skip Driver | KM11: every module attempt is device-keyed and durable before module code. Display uses the DM8 key with BEGIN before the load (KM8); audio and network use the generalized keyed record, with the class bracket handed over so nothing counts twice. KM9 step 2. |
| 2 | P1 — Release before activation frees a retained provider | KM8 binding handshake: commit when a pointer is retained (display: at `bound`, before `eligible`); explicit reject; release only at zero bindings. Round 1's "release when not activated" is withdrawn. KM10 ends bindings explicitly. |
| 3 | P1 — Descriptor validation stops before relocated pointers | KM5 checked bounds and overflow-safe arithmetic on every file value; KM9 step 11 validates the relocated descriptor, providers, schemas, code pointers and strings, and their agreement with the manifest, before publication or any call. |
| 4 | P2 — The per-NIC boundary keeps cross-family imports | KM1: the netlinux core takes its port from the driver record, `idle` per port, the firmware volume through an export, and no `nlc_native_firmware_bind` call from `init.c`. The KM14 import check enforces it. K4. |
| 5 | P2 — The version fingerprint misses ABI changes at the same layout | KM4: complete canonical type graph (member types, callback signatures, enum values, qualifiers), schema roots for the provider `ops`, and `ckm_layout`, Linux's `module_layout` analogue. |
| 6 | P2 — Pre-load policy lacks the provider identity | KM7 provider table, with each device ID tied to a provider; KM8 runs class and device policy with the stub's provider ID before the file is read. |
| 7 | P2 — Display nomination loses companion handling | KM7 companion records; KM8 topology from declarative data before any load; KM9 step 15 checks `companion()` against them (moved from step 11 by review 2, finding 4). |
| 8 | P2 — `klog()` is not durable; early init lacks hang diagnostics | KM9 step 14 and KM12: `blackbox_checkpoint()` before module code at load and unload, with a defined refusal; the keyed BEGIN is durable; KM11 starts `hangdiag`/`hungtask` before the first module. |
| 9 | P2 — CLI does not protect the registry from NMI readers | KM12: fixed slots with record-owned names and ranges, publication and withdrawal by single aligned stores, a seqlock for reuse, an `UNLOADED` state instead of "append-only". |
| 10 | P2 — Incomplete cleanup of reads and of successful init on rejection | KM9 step 4 closes the handle and table on every path; KM9 "Temporary resources"; KM3 makes `exit` mandatory with `init`, and it runs on rejection too. |
| 11 | P2 — Update identity and splitting need module-set closure | KM15/KM16: `INCLUDE` and `SFC_INCLUDE` change together (with a test); not deferrable; the kernel and modules are one split unit; closure is checked from each target's `.kmod_manifest` before signing. |
| 12 | P2 — The contract contradicts the accepted Device Manager ABI decision | KM13: the versioned `ciuki_driver_catalog` record on call 76, the control request with a named call number, `abi_layout` rows and `gen_api_reference`; sections 7.1 and 8 updated. |
| 13 | P2 — K1 cannot pass the canonical-build gate | KM17 and section 5 K0: fx-bootmap2 (computed −1,739,668 bytes of BSS) merges first, with a recorded headroom ≥ 2 MiB + 64 KiB; otherwise K1 and K2 merge together. |

## 10. Closure of the second design-conformance review (`build/codex/review-kmod-2.md`)

| # | Finding | Closure |
| --- | --- | --- |
| 1 | P1 — Retired text can return to the PMM with read-only mappings | KM6 states the invariant that a band frame is writable whenever the PMM holds it or a copy writes it. `kmod_run_unprotect` and `kmod_run_return` are the only protection changes, used by every path: rollback, unload, reuse, the 256-page trim and the reclaim step in `reclaim_slice`, never `reclaim_wake`. `pmm_free` panics on a read-only band frame. Section 6 adds the fake-PTE test. |
| 2 | P1 — The display-reference inventory misses retained strings | KM10.7.1 holds the audited inventory for display, audio, network and the shared services, with file and line for each slot. Every retained diagnostic string, `evidence.recover_why` included, is copied into built-in storage when it is stored. Every remaining pointer slot is cleared at unbind and checked by the slot scan. KM8 points to 10.7.1. |
| 3 | P1 — Unlocked entries drain after device resources are destroyed | KM10.3: kernel-owned bindings with `{index, generation}` handles, and `kmod_enter`/`kmod_leave` per binding (Linux `drm_dev_enter`/`exit`). KM10.4 step 2 fences the binding and drains its entries before any destructive step, even while another device keeps the module loaded. KM10.5 step 8 asserts that no entries remain. |
| 4 | P2 — `companion()` runs before protection, publication and the breadcrumb | KM9 step 11 runs no module code. The companion agreement moves to step 15, after steps 12–14. KM6 and KM9 define the rollback after module code has run. |
| 5 | P2 — Timer cancellation lacks the no-rearm guarantee | KM10.4 step 4.2: `ktimer_shutdown_sync` with a sticky flag that `ktimer_arm` honours (Linux `timer_shutdown_sync`, `timer.c:1726-1762`). Timers are shut down before tasks and work stop. Checked frees refuse memory that still holds a live registration (Linux `debug_check_no_obj_freed`). |
| 6 | P2 — Drain-timeout refusal cannot guarantee an unchanged device | KM10.4 separates reversible steps 1–3, each with its undo, from the point of no return at step 4. Display's reversible boundary is `change_admit` up to a settled stop. Network has no reversible stop: the administrative down sits after the point of no return. A failure after step 4 quarantines and never returns to `BOUND`. KM10.1 maps the Configuration Manager rules onto this, and KM10.8 lists each row. |
| 7 | P2 — VGA-text success follows the framebuffer path | KM10.6 step 8: four outcomes. TEXT keeps the recovery's text state with graphics withdrawn, the desktop does not resume, and the binding ends. BLOCKED keeps the binding `QUARANTINED`. |
| 8 | P2 — The control ABI lacks timeout ownership and completion | KM13: kernel-owned request slots with IDs, coalescing, `-EINPROGRESS` when the wait ends first (not a refusal), cancellation only while `QUEUED`, independence from caller exit, `QUERY_REQUEST` and `EXPIRED`. |
| 9 | P2 — Update closure requests an ELF section that KM7 merges away | KM7: a separate `.kmod_manifest` output section inside the read-only range, with `__rodata_end` after it. KM14 step 6 checks it and reads it back. KM16 extracts it by name and handles kernels from before K1. |
| R1-8 | Partial — an earlier callback bypassed the checkpoint | Closed by finding 4: no module code runs before KM9 steps 12–14. |
| R1-11 | Partial — manifest extraction conflicted with KM7 | Closed by finding 9. |

The reviewer's closing remark, that the Configuration Manager refusal rules
of section 2.5 conflicted with the drain and refusal behaviour, is answered
by KM10.1's mapping: "continue as before" applies only to the reversible
steps, and `CONFIG_REMOVE` to the point of no return.

The owner's decisions of 15:10 are recorded in section 7.2.

## 11. Amendment: `CIRRUS.CKM` is the X.Org Cirrus DDX (fx-xddxinteg round 4, 2026-11-25)

The lead's round-4 directive applies KM1 ("the 2D driver, DDX port, 3D owner
... one module per family") and KM17 (DDX ports grow their module, not the
image) to the family K1 moved first. Round 1 of fx-xddxinteg had replaced the
native `cirrus/engine.c` with the xf86-video-cirrus 1.5.3 DDX on the shared
xddx server (`docs/design/cirrus-ddx-port.md`). `CIRRUS.CKM` is therefore that
DDX. No decision of sections 4-10 changes; the points below are what the
DDX inside the module needed. Validation: `docs/validation/fx-xddxinteg.md`,
"Round 4".

- **Build (KM14).** A module record may name DDX port `recipes`
  (`scripts/build_kernel.py` `MODULES`, `MODULE_RECIPES`,
  `module_port_object`). Each recipe is compiled exactly as the kernel loop
  compiles a built-in family's port: the kernel `CFLAGS`, the recipe's flags
  at the 4 KiB frame limit, its includes, and the xddx combine that keeps
  only `<family>_port_*` global. The combined object joins the module's
  `ld -r` link, whose objcopy then localizes every global but `ckm_module`
  (KM2). The kernel's DDX recipe loop skips a module recipe, so the port, its
  private xddx server and soft-float runtime leave `VMM.ELF`. `CIRRUS.CKM` =
  `cirrus/driver.c` + `cirrus/ddx.c` + `cirrus/module.c` + `cirrus_ddxport.o`.
  Every KM2/KM14 check applies unchanged and passes: the section whitelist,
  `R_386_32`/`PC32` only, every import exported and versioned, the FPU/SIMD
  audit, the descriptor and the band guard.
- **A display PCI record's own framebuffer BAR (KM3, KM7, KM8, KM9).** The
  DDX provider answers `framebuffer_bar_for`: upstream `lg_driver.c` 492-499
  decodes the frame of the Laguna GD5462, GD5464 and GD5464BD in BAR 1 and of
  the GD5465 in BAR 0, and the Alpine chips use BAR 0. A stub has no code, so
  KM8's `owns()` before the load needs it as data. `struct ckm_meta_device`
  and `struct kmod_manifest_device` name the first of their reserved bytes
  `framebuffer_bar`: `CKM_FB_BAR_PROVIDER` (0) keeps the provider's BAR, and
  `CKM_FB_BAR(n)` (n + 1) names BAR n. `CKM_PCI_ID_BAR` declares it. Record
  sizes, offsets and the manifest version are unchanged, and a zero byte
  means what the reserved byte meant before. The build accepts it on display
  PCI records only, at most `CKM_FB_BAR(5)`. The registry's stub resolves
  each match's BAR from its record (`stub_bars`, first matching record as
  `match()`). The display class `verify` (KM9 step 15.1, the first module
  code of a load) compares the loaded driver's `framebuffer_bar_for` (or
  `framebuffer_bar`) for the bound function with that record, so nomination
  before the load and selection after it read the same BAR. A disagreement
  refuses the load with `meta field=framebuffer_bar`. This is the Linux
  `pci_device_id.driver_data` role (KM3) for this one display field.
- **Exports (KM4).** The module imports 53 symbols: 17 the native provider
  did not import, and none of its 3 `crit_*`. The new `CKM_EXPORT` markers are
  `pci_count`, `pci_get` (`registry.h`), `udelay` (`sync.h`),
  `kpreempt_point` (`task.h`, through `hw_delay.h`), `vmm_reserve_mmio`,
  `vmm_replace_mmio`, `vmm_replace_framebuffer`, `vmm_revoke_mmio`,
  `vmm_cache_alias_ok`, the new `vmm_release_mmio` (`mm.h`),
  `dos_video_hardware_mode` and `dos_video_firmware_mode`
  (`dos_video_modes.h`, defined by `core/display.c`). `memcmp`, `memmove`,
  `strlen` and `__divdi3` were already in the libc set. `g_boot` is mutable
  data and joins the reviewed list (`kmod_exports.py` `REVIEWED_DATA`): the
  glue reads the kernel image range, the E820 map and the VRAM size, as the
  built-in registry's `owns()` does, and never writes it. No kernel accessor
  exists for these fields.
- **Unload returns the MMIO windows (KM10.5).** The DDX provider reserves
  three kernel MMIO windows once per load (frame buffer, registers, VGA
  window) and reuses them across starts. `vmm_reserve_mmio` was a bump
  allocator, so every reload of the module would have consumed about 4.1 MiB
  of the 120 MiB MMIO region. `vmm_release_mmio(window, capacity)` revokes
  the window's pages and gives it back: the window at the top returns to the
  bump pointer, others go to a 32-entry table that a later reservation of the
  same span reuses (a full table keeps the window reserved, the behaviour
  before). Invalid and repeated releases are ignored. `CIRRUS.CKM`'s `exit`
  (`cirrus_module_exit`, no `init`, which KM3 allows) releases its windows
  when no alias is live; the provider's settled stop has already revoked the
  aliases and released the claims and the pool. A stop that did not settle
  keeps the binding `QUARANTINED` (KM10.4), so `exit` never runs with a live
  alias.
- **Hand-back (KM10.6) and the provider contract (KM10.4 step 3).** The
  ladder sets desktop modes only through the video BIOS (`display.c`
  `apply`); the DDX's mode provider serves DOS full screens, which the query
  refuses as `busy_fullscreen`. The DDX `stop` ends with upstream LeaveVT,
  which restores the saved firmware state, then revokes its aliases and
  releases its claims. It returns 0, `-EIO` or `-ETIMEDOUT` and never a
  transient code (`tests/host/cirrus_driver_test.c` `hang`). The DDX has no
  `display_reset`, like the native provider, so an unsafe stop ends the
  hand-back `BLOCKED` as KM10.6 step 4 states.
- **Sizes (KM17).** `CIRRUS.CKM` on this source state: 324,800 bytes, RO run
  252,056 bytes (62 pages), RW run 7,808 bytes (2 pages), 53 imports, 6,103
  relocations, band guard 62 of 1,024 pages. The native module was 3 + 1
  pages. The 1998 desktop twin's resident module memory becomes 262,144
  bytes instead of 16,384; the DDX's 2 MiB NORMAL pool is reserved at start
  and returned at stop, as when it was built in. The kernel image loses the
  Cirrus port, its private xddx server and soft-float copy.

## 12. Amendment: the boot record accessor and the shared X server objects (fx-xddxinteg round 5, 2026-11-25)

The lead accepted section 11's contract additions (the per-device
framebuffer BAR, `vmm_release_mmio`) and ruled on `g_boot`: KM4 prefers a
read-only accessor to a mutable data export.

- **`bootinfo_get` (KM4).** `kernel.h` declares
  `CKM_EXPORT const struct ciuki_boot_info *bootinfo_get(void);`, defined in
  `core/main.c` beside `g_boot`. `g_boot` loses its `CKM_EXPORT` marker and
  leaves `kmod_exports.py` `REVIEWED_DATA`, which is back to the four names
  of the first list. `cirrus/driver.c` reads the kernel image range, the
  E820 map and the VRAM size through the accessor. `CIRRUS.CKM` still has 53
  imports: `bootinfo_get` replaces `g_boot`.
- **The DDX port links the shared server objects (KM1, "Shared layers").**
  The kernel now links one X server for its native DDX ports
  ([xddx.md](xddx.md), "One X server for every native port"). A module does
  not import it: the contract has no module-to-module imports, the server's
  names are not kernel exports (they are declared in the pristine X headers,
  which cannot carry `CKM_EXPORT`, and the soft-float names must stay
  private), and KM1 links a shared layer privately into each module that
  uses it. `module_port_object` links the same server objects the kernel
  uses (compiled once per output directory) with the Cirrus port through
  `xddx/build.py` `link_ports`: only `cirrus_port_*` stays global, the
  sections no export reaches are dropped (`-r --gc-sections` rooted at the
  exports), and the rest is merged into `.text`, `.rodata`, `.data` and
  `.bss`, far inside `KMOD_ELF_SECTIONS_MAX` (256).
- **Sizes (KM17), this source state.** `CIRRUS.CKM` 244,508 bytes (was
  324,800); RO run 183,364 bytes, 45 pages (was 62); RW run 7,513 bytes,
  2 pages; 53 imports; 4,913 relocations (was 6,103); band guard 45 of
  1,024 pages.
- **Importing the kernel's server instead** would save the private copy in
  every display module once more families become modules. It needs a KM4
  extension: an exported X server ABI versioned over the pristine headers'
  type graph, and the soft-float runtime visible to modules. It is a
  decision for the lead, not part of this contract.

## 13. Amendment: implementation K2, every graphics family a module (fx-kmod K2, 2026-11-26)

Directive section "Implementation K2" (2026-11-25 22:58). This section records
what K2 decided where the contract left a choice, and the one place where it
departs from section 12. The implementation record, with the host evidence and
the sizes, is `docs/validation/fx-kmod-k2.md`.

### 13.1 The module boundary (KM1)

One module per family; each provider is the family's existing
`struct display_driver`, and its `module.c` declares it (KM3):

| Module | Providers (display ID) | Family objects besides its C files |
| --- | --- | --- |
| `CIRRUS.CKM` | `cirrus` | the Cirrus DDX port |
| `TRIDENT.CKM` | `trident` | the Trident DDX port |
| `CHIPSHQV.CKM` | `chipshiqv` | — |
| `NEOMAGIC.CKM` | `neomagic` | — |
| `RIVA128.CKM` | `riva128` | the riva128 DDX port |
| `S3.CKM` | `s3trio64`, `s3virge` | the ViRGE DDX port |
| `SAVAGE.CKM` | `s3savage` | its firmware-profile DDX port (its own server view) |
| `MATROX.CKM` | `matrox` | the mga DDX port |
| `MACH64.CKM` | `mach64` | the mach64 DDX port, the DRI1 `mach64_dri1.o` |
| `RAGE128.CKM` | `rage128` | the r128 DDX port |
| `RADEON.CKM` | `radeon2d` | the DRI1 `radeon_dri1.o`, the R300/R4xx KMS staged object; since fx-r300 continuation 18 the ATI 6.14.6 KMS DDX port (`radeon2d/build.py`, text 959,272 / data 37,432 / bss 1,884 bytes, its libdrm transport resolved inside the module; no size budget, lead decision 2026-11-28) |
| `NVIDIA.CKM` | `nv2d` | the nouveau v3.3 `nouveau_drm.o`; the 6.1.100 port only with `NOUVEAU61_LINK` |
| `SIS.CKM` | `sis300`, `sis315` | the SiS DDX port |
| `UNICHROM.CKM` | `unichrome` | — |
| `TDFX.CKM` | `tdfx` | the tdfx DDX port, the Linux `tdfx_linux.o` |
| `INTEL.CKM` | `i740`, `i810`, `intel2d` (gen2), `intel2d` (gen3) | the i915 staged object (`I915_LINK`) |
| `VMSVGA.CKM` | `vmwaresvga` | the VMware DDX port, the vmwgfx whole module |

- **The display table is all stubs.** `registry.c` keeps only the stable IDs
  in the old nomination order; no built-in code names a family driver, and
  DM12 ("generic code never names a driver") is now enforced by the link.
  An ID names every provider with that ID, in manifest order.
- **One module may repeat a display ID.** `INTEL.CKM`'s gen2 and gen3
  providers are both `intel2d`, as they were before K2, so logs, attempt keys
  and `driver=` overrides keep their meaning. Bindings and catalogue rows are
  per provider index, so the loader never looks a provider up by ID. The two
  providers may not claim one device; across modules an ID stays unique
  (`kmod_build.py parse_meta`, `check_cross_module`).
- **`RADEON_KMS_LINK` is retired** (KM14 step 3). The R300/R4xx KMS staged
  object is always in `RADEON.CKM`; on R300/R4xx boards the KMS path is
  present for the first time. `I915_LINK` (True) and `NOUVEAU61_LINK`
  (False) now say whether `INTEL.CKM` and `NVIDIA.CKM` carry their staged
  object; neither is ever in `VMM.ELF`.
- **An optional part is reached through one operations pointer.** A module
  may not carry a weak undefined reference (KM2), so nv2d's weak references
  to the nouveau 6.1.100 port became one `const struct
  nv2d_nv61_operations *const nv2d_nv61_port`: `nouveau61_platform.c`
  defines it when the port is linked, `nv61_absent.c` defines it as NULL
  otherwise, as a Linux driver reaches an optional part through an ops
  pointer that is NULL when it is not built. radeon2d's `radeon_kms_backend*`
  references became the same kind of provider operation (section 5 K2).
- **Declared attempt leaves are up to 35 characters**
  (`CKM_ATTEMPT_FILE_BYTES` 36, was 32). The DM8 keyed-leaf grammar
  `accel-<id, 1-15>-<vvvv>-<dddd>.cfg` reaches 35 characters, and three 3D
  owners write keys longer than 31 (`accel-3d-vmwaresvga-15ad-%04x.cfg` is
  33). Renaming the keys would orphan markers already on disk. The meta
  provider record stays 192 bytes (its three reserved words became leaf
  bytes); the manifest provider record grows from 180 to 192 bytes.
- **The registry's stub tables are sized for the manifest, checked by the
  build.** `DISPLAY_STUB_MAX` 32 providers and `DISPLAY_STUB_MATCH_MAX` 1,024
  PCI records (K2: 22 and 509); `build_kernel.py
  check_display_stub_capacity` refuses a manifest that does not fit, and an
  overflow at run time is logged instead of silently dropping a family.

### 13.2 The shared layers are exported once (replaces section 12's private copy)

The directive asks for the shared X server and the Linux DRM layer to be
exported to modules once, extending the export contract instead of linking a
copy into each module. Section 12's last bullet named the two things that
needed: an exported ABI of names declared in pristine upstream headers, and
the soft-float runtime visible to modules.

- **Library exports (KM4 extension).** The kernel links each layer once: the
  X server through `xddx/build.py link_server`, the Linux DRM layer as
  `linuxdrm.o`. A *library export* is a name that a module imports, that the
  library object defines and that no marked kernel header exports. The
  kernel's own marked export always wins a name (the libc names stay the
  kernel's), and the first library that defines a name takes it.
  `link_server` keeps global exactly the module imports plus the server names
  the kernel's own objects reference (the unload scan's `xddx_references`),
  and `--gc-sections` drops what nothing reaches.
- **Versioning by interface content.** The pristine X and Linux headers
  cannot carry `CKM_EXPORT`, and the per-symbol type graph of KM4 does not
  scale to them: the clang JSON AST of one Linux DRM layer unit
  (`drm_gem.c`) is 53 MB, and one scan unit over the headers the four whole
  modules include would exceed the canonical build's 3 GiB memory cap when
  parsed. Each library therefore has an *interface basis*: the SHA-256 of its
  name, its compile flags and every header (relative path and bytes) under
  its include directories. A library export's version is a hash of the
  library name, the basis, its kind, its mutability and its name. Any change
  of a library header or flag re-versions every name of that library, so a
  module built against other headers is refused (`import_version`). This is
  never weaker than the type graph, only coarser.
- **Mutable data by upstream design, reviewed by name** (KM4).
  `kmod_exports.py LIBRARY_REVIEWED_DATA`: the X server's per-process
  globals a DDX reads and writes directly (`xf86Screens`, `screenInfo`,
  `serverGeneration`, `miEmptyBox`, `miEmptyData`, `noPanoramiXExtension`,
  `xf86CrtcConfigPrivateIndex`, `xf86ScreenKey`, `ConfiguredMonitor`,
  `inputInfo`; since fx-intelops round 6, for xf86-video-intel UXA and its
  fb/mi layer in INTEL.CKM, `WindowTable`, `clientErrorValue`,
  `miZeroLineScreenKey` and `xf86configptr`) and the server's current run
  `xddx_current`; the Linux
  layer's `EXPORT_SYMBOL` data (`system_wq`, `system_highpri_wq`,
  `system_unbound_wq`, `__drm_debug`, `reservation_ww_class`, `ttm_glob`,
  `agp_find_bridge`). Anything else mutable fails the build.
- **The soft-float runtime** (`__adddf3`, `__fixdfsi`, ...) is exported from
  the server library. These are integer-only compiler-rt routines without
  state; the FPU/SIMD audit is unchanged.
- **Retained pointers (KM10.7, the K2 rows of 10.7.1).** The services now
  shared by every display module keep pointers into the module that
  registered with them. Each registration is a RETAINS export, so a module
  that imports it must import its release (KM14 step 4), and each table has
  a scanner that the display class's slot scan calls:

  | Registration | Table | Release | Scanner |
  | --- | --- | --- | --- |
  | `render3d_init` (`render3d.h`) | `render3d` | `none`: the display unbind closes the service (`w32_render3d_unbind`) | `render3d_references` (`core/render3d_transport.c`) |
  | `dri1_kernel_bind` (`drm/dri1_irq_kernel.h`) | `dri1` | `dri1_kernel_bind(slot, NULL)` | `dri1_references` (K1) |
  | `dri1_irq_install` (`drm/dri1_irq.h`) | `irq_chain` | `dri1_irq_uninstall` | `irq_chain_references` (K1) |
  | `linuxdrm_ciuki_register` (`linuxdrm/adapter.h`) | `linuxdrm` | `linuxdrm_ciuki_unregister` | `linuxdrm_references` (`linuxdrm/adapter.c`), plus the route records' `linuxdrm_kernel_references` and `linuxdrm_kernel_irq_references` |
  | `xddx_open` (library `xserver`, `xddx_port.h`; `kmod_exports.py LIBRARY_RETAINS`) | `xddx` | `xddx_destroy` | `xddx_references` (`xddx/xserver.c`) |
  | `hangdiag_display_reporter` (K1) | `hangdiag` | the same call with NULL | `hangdiag_references` (K1) |
  | `ciuki_agp_i81x_handover_begin` (`agp/i81x_owner.h`, fx-intelops round 11) | `ciuki_agp_i81x` | `ciuki_agp_i81x_handover_end` | `ciuki_agp_i81x_references` (`agp/linux_port.c`: the owner's context and its `access`/`quiesce` callbacks while the handover is held) |

  fx-intelops round 11 also exports, as plain code exports, the calls the
  i810/i815 DDX owner in `INTEL.CKM` (`intelddx/owner.c`,
  `i810/i8103d_owner.c`) makes and that retain nothing: fbdev's change
  transaction, `fbdev_change_begin`, `fbdev_change_commit` and
  `fbdev_change_end` (`ciuki/fbdev.h`, the interface the in-kernel display
  families already use), and `i810_gtt_region` (`i810/driver.h`). The export
  scanner reads every marked header under `src/kernel`, `agp/` and
  `video/i810/` included.

  The X server's ScrnInfo private slots that a module allocated are dropped
  at release (`xddx_forget`, beside `ksync_order_forget`), and Savage's
  `render3d_qualification_report` became the provider operation
  `qualification_report` (the last member of `struct display_driver`,
  bounded copies, called inside a binding entry).
- **Firmware-profile ports stay private.** The VESA DDX (DM6, the universal
  mode setter) is built in with its own server view, and Savage's
  firmware-profile port links its own view inside `SAVAGE.CKM`.

### 13.3 Accessors instead of 64-bit data exports (KM4)

`g_ticks`, `g_tsc_per_ms` and `g_cpu_tsc` left `REVIEWED_DATA`: a module that
reads a 64-bit word as two loads can see it torn across a tick. Modules call
`ktime_ticks()`, `ktime_tsc_per_ms()` and `cpu_tsc_available()`
(`kernel.h`, `timing.h`). Hosted builds keep reading the data inline, so host
tests still define `g_ticks`.

### 13.4 Disable and driver override on every bus (KM10.2, KM13)

The control request (call 106) accepted only PCI functions in K1. Windows 98
offers "Disable in this hardware profile" for every device listed under its
hardware type (Resource Kit `wrkc24_3.htm`, "To enable or disable hardware
in a hardware profile": "click the plus sign next to the hardware type, and
then double-click the hardware ... If you see a message prompting you to
restart your computer, click Yes"), and `CM_Disable_DevNode` acts on any
devnode whatever enumerator created it. K2 therefore accepts any device the
Device Manager query lists:

- **The rule is the boot admission's own** (`devices.c profile_governed`):
  every record of every bus (PCI, legacy ports, USB devices, the SB16, ATAPI
  units, the loader's accelerator record), except the system and disk-class
  records and the loader's firmware display, timer, keyboard and mouse
  (`0x30000`-`0x30003`), which stay with their boot-critical built-in
  drivers and are refused with `-EACCES`. An unlisted ID is `-ENODEV`.
- **Persist first** (KM10.2): the `HWPROF.CFG` line is written before the
  request queues, as for PCI.
- **What happens at once.** A device a module holds is unbound (and, for a
  Bind, selected again) at once. `CIUKI_DEVICE_ACCELERATOR_ID` stands for
  every display binding (KM10.2, "a policy that excludes a class or device"):
  Disable ends each of them (trigger `policy`), Enable or a class-wide
  override ends them (trigger `override`) and runs the selection again; the
  first refusal stops the walk and is reported (KM10.8). Any other device has
  a built-in driver: the request completes `DONE` with `result=-ENODEV`,
  `reason=not_bound`, and the setting applies at the next start (Device
  Manager asks for a restart). No class code runs for it.
- **ISA PnP devices** get the same path when the ISA PnP bus service and its
  audio modules arrive (K3).

## 14. Amendment: integration after K2

The final integration section of `fx-kmod.md` supersedes the earlier
boot-critical Device Manager exclusion and admits the i740 glue and the
narrow historical ViRGE verifier to their modules. Research and decisions
are in `docs/validation/fx-kmod-integration.md`.

- `VOODOO.CKM` contains the Voodoo Graphics/Voodoo2 hardware owner, verifier
  and binding. Add-in boards use the kernel-private `CKM_ADDIN` class:
  they do not nominate a desktop display provider. The add-in table holds
  stable provider IDs and private protocol tokens only. The generated
  schema validates every callback and the same manifest identity/PCI
  metadata as desktop display providers before any callback runs.
- A matching PCI function loads the family through `kmod_bind`, with the
  normal policy, Safe Mode, protected relocation, checkpoint and durable
  CKA1 keyed attempt. The family keeps its existing single-board selection
  (Voodoo2 preferred), rejects other candidates, and allocates its owner at
  module init. Commit pins the descriptor; successful binding clears the
  attempt. The selected board's bring-up still happens at the first query
  or program session, as before this integration.
- All routes and lifecycle broadcasts use `kmod_enter/leave`. Query refuses
  an open session or a busy request, without changing state. After the core
  fences and drains entries, the reversible class fence rechecks the session
  (an older entry could have opened it after query). Stop returns the relay
  to the primary display, proves shutdown, releases both mapping windows and
  the registry claim, then clears the descriptor; exit frees owner storage.
  A failed stop retains the binding in quarantine. No display VBE mode is
  changed: this board never owns the primary desktop. The accelerator's
  class-wide policy applies to both desktop and add-in bindings.
- `INTEL.CKM` includes the i740 DDX recipe, `ddx.c`, `platform.c` and the
  replacement `owner.c`. The donor `driver.c` remains host-test/historical
  source, excluded from production. Its module exit frees the owner's
  retained windows and allocation after a settled stop. `S3.CKM` includes
  `historical/s3v_verify.c`; historical client admission remains governed by
  its separate D5 contract.
- Every listed device, including boot-critical ones, accepts Disable/driver
  override requests. The existing Windows 98 confirmation and restart
  path apply to built-in drivers. Safe Mode remains profile-free recovery.
- The module-band estimate includes the largest add-in module alongside
  the largest display, audio and two NIC modules. Export versions remain
  based on the complete interface content as accepted by the lead. The
  new class changes generated versions and schemas; the public SDK ABI
  has no new record or constant.
- `f6-kmod` registers the existing `f6:kmod-cycle` probe on the GD5446
  profile, with separate unload/reload predicates. Guest evidence belongs
  to the lead. `host_kmod_tests.sh --skip-h1` explicitly reports omitted
  sandbox-incompatible upstream adapter gates; its default remains full.

The post-K2 Codex review is also closed by this integration:

- Native 3D prepare/pending/init/refresh acquire a display binding entry
  before looking up the provider, and release it on every return. A fenced
  binding is answered without reading the old provider.
- `linuxdrm_references` includes the shared layer's timers (including a
  delayed work item's hidden work callback), regular/IRQ/kthread work, RCU,
  nested active callbacks, shrinkers, interval notifiers and initialized
  devices retained until final put, with their release/devres callbacks.
  Synchronous cancellation waits for active completion; final timer
  shutdown prevents rearming. An unsuccessful device teardown keeps the
  device quarantined if callbacks or a platform IRQ remain. A scan never
  calls optional code. The layer's normal service serialization and UP
  interrupt exclusion still apply. Unpublished, failed probes stay in the
  retained owner/module list too, and prevent a replacement bind.
- Class-wide Disable/rebind preflights every member, including add-ins.
  Pending, stopping and quarantined states refuse the request before any
  other member is ended or any class rebind clears its blocked state.
- Voodoo's sleeping mutex imports retain live lock/wait storage. The
  `ksync_references` scanner covers held locks, waiting predicates and
  arguments, owned queue callbacks and dependency objects. Historical
  lock-order records remain copies forgotten at module release.

### NVIDIA DDX integration (fx-ddxnouveau Round 4)

NVIDIA.CKM now includes `nv2d/ddx/build.py` when `NOUVEAU61_LINK=True`,
alongside the staged nouveau 6.1.100 and existing v3.3 service. The DDX's
private libdrm instance exports only `nouveau_ddx_*`; the module imports
the kernel's one X server and Linux DRM layer. `module_port_object` honors
each recipe's explicit additional import allowlist; the final module must
still resolve those imports through its family objects or reviewed exports.
The host `nvidia_family_object` gate uses the production packaging routine
for both DRM generations and the DDX, including duplicate-symbol checks
before localization, loader metadata/layout rules and the common band guard.

The `xddx` retained root covers the DDX descriptor, service table, DRM ops
and context, event registrations and DRI2 callbacks/records until checked
destruction. `xddx_references` also checks DRM ops/context independently
when a kernel-owned service record references module-owned transport.
Normal display stop withdraws fbdev's borrowed BO before destroying this
root and unbinding the device. A refused close/unmap/fence keeps it, so
the existing unbind scanner blocks unloading. No new RETAINS table or
user/SDK ABI is introduced; the added `fbdev_accel_scanout` export borrows
a mapping, restores the original framebuffer on NULL, and retains no
callback or pointer to module code.

The new `AddCallback`, `RegisterBlockAndWakeupHandlers`, `DRI2ScreenInit`
and `xf86XVScreenInit` imports carry RETAINS annotations for that same
`xddx` table and `xddx_destroy` release. `FlushCallback` and `serverClient`
are reviewed by name as upstream server globals: the former holds the
DDX flush registration until NVCloseScreen/generation cleanup removes it;
the latter is the server-owned DRI2 client identity. The callback manager
and per-run registrations are reset before the root disappears.

## 15. NV04-NV2x sub-owner stop proof (fx-nvvieux Round 9)

NVIDIA.CKM includes nv2d's ROM borrower, v3.3 owner/platform and the
55-unit nouveau/TTM/DRM combined object. The optional 6.1.100 port still
uses its existing operations table; NOUVEAU61_LINK is unchanged.
The provider declares its `accel-3d-nvvieux-10de-%04x.cfg` 3D attempt.

The kernel-private display schema gains `unbind_ready`, an
optional operation in worker context outside the presenter. It may retire
bounded deferred session persistence after proved teardown; it starts no
hardware work. KM10.4 calls it after task joining and
render3d/X client teardown, before clearing provider slots. The bound
provider supplies the operation even when 2D acceleration was withdrawn;
task joining and X teardown use that same descriptor. A nonzero
result follows the existing failed-stop quarantine path. A void exit
cannot express this refusal. The NV04-NV2x sub-owner refuses pending,
failed and retained ROM/AGP/backing/session state, even if every external
client has closed. The generated layout/version changes with the schema.
Clean exit alone unbinds AGP and releases the MMIO cookie and 2D windows.

`linuxdrm_kernel_agp_bind` is a RETAINS export paired with
`linuxdrm_kernel_agp_unbind`. The retained holder is scanned by
`linuxdrm_kernel_agp_references` through `linuxdrm_kernel_references`.
Failed/live acquisitions cannot be unbound or reset. `pci_bar_flags` is
an exported read-only resource query used by the family ROM borrower.
These are kernel-private interfaces; no public SDK or syscall ABI changes.
The source rationale and evidence are in `../validation/fx-nvvieux.md`.

## 16. Amendment: historical family packaging (fx-gpuhist round 13)

The family boundary in 13.1 also covers recovered historical DRI code:
S3.CKM carries the whole original ViRGE DRI DDX/DMA adapters and narrow
verifier; TRIDENT.CKM carries the whole original Trident DRI DDX adapter,
colour verifier and submission adapter. The original historical DRI server
(`dri.c`, `xf86dri.c`, `drimodule.c`), its frontend/backend and common
`dri1_dma.c`/`dri1_server.c` services join the kernel's one X server library.
`historical/module_build.py` builds these with canonical kernel flags, no
section GC of historical units, and explicit nm collision checks. The family
objects import the shared services through K2 versions; the library interface
hash also covers the generated historical and private DRM headers. Queue wait
services resolve to the existing kernel DRI1 IRQ core, never another copy.
RIVA128.CKM, INTEL.CKM (i740) and SIS.CKM retain their available DDX ports;
no unavailable NV03 or i740/315/330 renderer is represented as recovered.

The host historical gate packages the actual S3/TRIDENT CKMs and runs the
production C ELF/manifest loader over them, including malformed metadata.
This is host module-format evidence, not an image or GPU qualification.
Packaging does not change provider capabilities: physical owner/full D5,
SAREA synchronization and native/PE/WGL transport still gate historical 3D.
