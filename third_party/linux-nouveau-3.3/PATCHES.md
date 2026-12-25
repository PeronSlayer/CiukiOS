# Linux v3.3 nouveau adaptations

`SHA256SUMS` pins the original release bytes. `mesa/build.py` applies these
unified diffs with `patch --batch --fuzz=0 --no-backup-if-mismatch` to copies
under `build/external/linux-nouveau-3.3-ciuki/`. Host and production builds
use the same recipe. A source-plus-patch digest invalidates each cached copy.
The `.c` files in this directory remain byte-identical to the release.

| Original unit | Patch in `src/kernel/drivers/video/nv2d/mesa/patches/` | Adaptation |
| --- | --- | --- |
| drm_auth.c | drm_auth.c.patch | Propagate failed magic-entry allocation before publishing a magic; keep failure retryable. The complete original authentication unit builds once. |
| drm_crtc.c | drm_crtc_display.c.patch (after drm_crtc.c.patch) | Check the SETCRTC temporary-mode allocation and destroy that temporary on every return; the helper copies mode state and takes no ownership. Matches the lifetime fixed in the pinned v6.1.100 CRTC core. |
| nouveau_state.c | nouveau_bridge.c.patch (after nouveau_state.c.patch) | Return the actual bound PCI function from GETPARAM_PCI_DEVICE. Private drm_device.pci_device may hold the separately verified GPU programming identity of a bridge alias; pci_dev and all requester/config services retain the real identity. |
| nouveau_drv.c | nouveau_drv.c.patch | Retained native PCI PM: propagate eviction, GPU-object save, PCI, engine, AGP, pin/map, display and IRQ errors; insert quiescent BO/alias/IRQ/AGP ownership hooks around original save/restore; support platform sleep without a PM capability after checked decode disable. Correct VRAM SKIPS indexing from outer register index to inner skip-list index. Original POST and IRQ-postinstall calls are renamed only in this unit for exclusive POST/fresh heap and routed IRQ reattachment. |
| nouveau_pm.c | nouveau_pm.c.patch | Performance-file failure unwinds only its files, preserving the PM subsystem; failed hwmon publication removes earlier groups. Make the two publication initializers private-link callable for whole-production allocation fixtures. |
| nouveau_state.c | nouveau_state.c.patch | Refuse all three register/callback waits before timer access and on each iteration when D3 or a configuration fault prohibits GPU access. Original timeout semantics remain on accessible devices. Prevent inaccessible PTIMER from causing an endless wait. |
| drm_encoder_slave.c | drm_encoder_slave.c.patch | Clear slave/client pointers after failed initialization before client removal. |
| drm_crtc.c | drm_crtc.c.patch | Return IDR errors, release failed mode/blob IDs and refuse EDID-blob allocation failure; retain errors of void object constructors in the private device; check standard, DVI, TV, scaling, dithering and dirty-property allocations and enum insertions; free a property when its ID allocation fails. The containing failed KMS initialization destroys the whole property list. |
| nouveau_display.c | nouveau_display.c.patch | Check standard/scaling/DVI and mandatory underscan properties and enum insertions; unwind polling and mode objects when display/vblank construction fails; debug traces bracket KMS initialization. On failed flip submission, unreserve both BOs and unpin the new BO, preserving the old active scanout pin. |
| drm_crtc_helper.c | drm_crtc_helper.c.patch | Refuse failed adjusted-mode duplication before encoder/CRTC helpers dereference it. |
| nv04_display.c | nv04_display.c.patch | Propagate failed CRTC construction and output allocation errors; restore VGA fonts without restoring unsaved head state on failure. |
| nv04_crtc.c | nv04_crtc.c.patch | Refuse failed mode ID, gamma allocation, cursor BO/pin/map; destroy the partial CRTC. |
| nv04_tv.c | nv04_tv.c.patch | Propagate slave resource creation refusal and destroy the slave client before the encoder. |
| nv17_tv.c | nv17_tv.c.patch | Check TV-property creation and destroy the encoder when resource creation fails. |
| i2c/ch7006_drv.c | ch7006_drv.c.patch | Check TV/scale-property allocation and mode duplication; propagate failures and allow teardown without a scale property. |
| nouveau_channel.c | nouveau_channel.c.patch | fx-gpunv render minor: add `DRM_RENDER_ALLOW` to the `nouveau_ioctls[]` entries that carry it in Linux v6.1.100 `nouveau_drm.c` `nouveau_ioctls[]` (lines 1183-1198): every entry except SETPARAM. The v3.3 flags stay, so the primary client keeps its v3.3 checks; `mesa/device.c` `run_ioctl` applies v6.1.100 `drm_ioctl.c` `drm_ioctl_permit` (531-553) to a file of the render minor (`DRM_MINOR_RENDER`, v3.3 `drmP.h` 936). Render nodes postdate v3.3, so this is the table's only change. |

The existing per-unit definition renames remain: the BIOS entry, TTM range
initialization and CRTC cleanup/no-event flip handling. `nouveau_mem.c` also
renames its VRAM finalizer so the adapter releases owner reservations and
the original VGA BO before TTM teardown, including failed-load paths that
omit those releases upstream. A lost instance retains the entire manager
and backing instead of entering unproved TTM teardown. All renames are explicit in `mesa/build.py`;
their implementations are in `port.c`, `device.c` and `kms.c`.

The existing original fence and TTM AGP `.c` wrappers remain included once.
The newly imported encoder files do not include a `.c` file. Production
module checks compare external definitions within NVIDIA.CKM and against
shared linuxdrm.o with `nm`.

The BIOS wrapper now records the original NV04-NV2x posted predicate before
calling original initialization. No original source or predicate is changed.
KMS saves its inherited graph after BIOS initialization, so an unposted or
force-POSTed boot requests mediated firmware console restoration following
clean teardown. A post-POST saved graph does not prove the pre-POST console.
The shared ordinary-render console transaction and DOS provider route are
owner adapters. Native console sleep now retains the device through the
original PCI PM callbacks; `mesa/pm.c` stages bounded BO backups, retires
all CPU/BAR1 aliases and requester AGP bindings, and restores fresh heap
authority, backing and maps around exclusive original POST and engine
restore. IRQ detach is synchronous; reattachment follows engine restore.
Native fbdev retirement/publication supplies fresh grants and generations.
Preflight allocation failure can republish; late failure quarantines and
retains the device/backing. No Linux fbcon instance is created; the existing
native console owns that lifetime.

`bios_access.h` is forced after drmP.h/nouveau_drv.h for original nouveau
units only. ROM16/ROM32/ROM64 use memcpy loads for the original byte-packed
little-endian fields, avoiding the original C alignment assumptions on
valid DCB3.0 records. This does not change bytes or field offsets and does
not disable sanitizer alignment checks. Production BAR0 access uses packed
volatile words for the original analog detector's unaligned readl at
0x6013da; full-width bounds still apply.

`scanout.c` owns native framebuffer/BO references, mappings and all pins
acquired by its original mode/flip helpers. The v3.3 disable helper clears
the CRTC framebuffer without unpinning it, and full mode commits may add a
pin. Only after a proved fence drain, original restore and scanout-address
readback does the adapter retire those resources. It forces the saved
managed timing after a failed replacement: set_config's restored software
graph alone does not prove hardware restoration. Failed drain/restore or
address readback retains both old and candidate backing and stops DMA.
The NV04 CRE_HEB[6] address-bit-24 quirk follows nv_set_crtc_base.

The native continuation adds checked CPU-map detach/reacquire around
fbdev publication. Set/flip/restore and destroy refuse while those maps
are detached, retaining the pinned framebuffers. The existing renamed
BIOS wrapper optionally acquires the owner's configured heap after
successful original BIOS initialization and whole-aperture return, before
original PM/VRAM/TTM device initialization. These are changes to the
CiukiOS adapters, with no additional upstream patch or vendor-byte change.
The built native display provider, quiesced BAR0 grant and atomic registry
partition live outside the Linux combined object. Its advertisement still
requires a shared native console/GL lifetime; see the family design.

The I2C glue implements matching/probing and client/adapter lifetimes from
v3.3 i2c-core.c against private v3.3 records. The linked encoder module entry
points register and remove the actual original drivers around nouveau's
device lifetime. `request_module` resolves those built-in drivers by name;
the five original monitoring drivers now resolve through their I2C ID-table
aliases as well. This is synchronous under the owner's serialization, not an
asynchronous Linux module loader. Their original detectors run before a
candidate's probe; `nouveau_temp.c` itself remains unchanged. The private
glue rematches the detected type within that driver's original ID table,
as i2c_detect_address does, so a candidate LM99 alias can bind an actual
LM90 with its own original conversion rather than the LM99 correction.
The private
I2C services implement BYTE/WORD transfers, swapped word helpers and PEC,
preserving short/negative-transfer errors. No new `.c` inclusion was added.

`mesa/monitor.c` implements device-bound file/group/hwmon lifetimes and a
bounded read-only attribute-copy seam. It removes optional files on failed
probe/unbind/device removal and snapshots the five drivers' mutable caches
around reads: bus failure refuses the value and restores the previous cache.
The original sensor units and VID helpers are unchanged. The CPU-based VRM
inference in hwmon-vid uses its original unknown-VRM branch for a GPU I2C
sensor (`monitor_cpu.h`); no CPU MSR access is authorized by a GPU sensor.
`monitor_pm.h` enables the original PM ACPI/power-supply notification block
only in `nouveau_pm.c`. Notifications use cached existing platform services,
polled and delivered under the device reservation. Other original units keep
the owner-mediated ROM/EDID configuration. Original hardware hwmon support
is compiled; NV04-NV2x has external sensors rather than NV40/NV50 native
backlight/temperature register backends. Attribute access refuses asleep,
removed or quarantined devices. Native diagnostics read the original sensor
and platform values once at bind, outside the frame hot path.

The bound configuration continuation adds `mesa/pci.c` and the private
`mesa_pci.h` backend. These implement the v3.3 conventional PCI services:
enumerated peer reads for original nForce detection, bound-function writes,
bounded capability traversal, header/PCIe/PCI-X save/restore, decode/master
disable/enable and native D0/D3hot transitions. Header restoration skips
read-only/W1C fields and restores BARs before command; PCIe/PCI-X controls
are restored before command/decode to keep DMA disabled throughout replay.
AGP negotiation remains with the existing requester-bound agpgart owner.
Failed config access/write/readback quarantines without MMIO and retains
saved authority/backing. D3 blocks register/VRAM I/O, work and IRQ dispatch;
entering D3 requires a saved header, disabled decode/master and detached
routed IRQ. The retained-device transaction uses these services through the
checked original callbacks in the derived `nouveau_drv.c` above. No original
vendor bytes or public SDK headers were changed. There are twelve derived
source patches: nine KMS patches, inaccessible waits, PM publication unwind,
and retained PCI PM.

`nv04_timer.c` additionally renames its read definition to
`ciuki_nv_linux_timer_read`. The port's wrapper always uses that original
reader on accessible devices. After I/O revocation it supplies monotonic
cancellation ticks to the original DMA/display loops that call timer.read
directly, allowing their deadlines to expire without GPU access. Those
ticks are never hardware-time/qualification evidence. Original fence waits
refuse immediately while I/O is revoked. This closes the same fault class
as the explicit wait-cancellation patch; no new upstream byte change.

The fx-nvops production continuation adds platform glue only, with no new
original unit or derived-source patch. `mesa/display.c` reads the original
v3.3 CRTC/framebuffer graph (`drm_crtc.c`, `nouveau_display.c`,
`nv04_display.c`) to lend the DDX front to GL. Its checked persistent TTM
views retain GEM references/pins while CPU mappings are detached for native
front publication or the existing original PCI PM callbacks
(`nouveau_drv.c:169-380`), and verify identical addresses before resuming
the DDX. `mesa_platform.c` supplies the existing full nouveau 1.0.1 DDX with
this transport and synchronous native services. `adapter.c` delegates the
new fbdev front using a registry view rather than overlapping resource
claims. Borrowed fronts prevent mode/framebuffer/master withdrawal until
the borrower drains. Admission observes the exact permanent channel set.
DOS return closes DDX files/views before original saved-display restoration.
All programming remains in the pinned original drivers; the new service
records are private to NVIDIA.CKM, not SDK or syscall ABI.

Native movable-view continuation: original `drm_gem.c:695-701` retains mmap
by reference, not a placement pin. `mesa/display.c` now owns a native VA
reservation and GEM reference per mapping, refreshing its page aliases from
original TTM placement at serialized return. `mesa/port.c` supplies actual
arbitrary-page vmap/vunmap; temporary original TTM maps reserve the BO.
`mesa_cpu_views.h` validates the owner's live pinned RAM/heap mapping and
cache type before the kernel-private VMM rebind. Original KMS/channel pins,
placement, copies, fences and PM stay upstream. Native views revoke/rebind
at the same VA for publication/PM, with no immutable physical-offset claim.
No original unit, source patch or donor byte changes in this continuation.
