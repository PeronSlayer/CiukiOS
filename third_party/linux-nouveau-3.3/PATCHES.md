# Linux v3.3 nouveau adaptations

`SHA256SUMS` pins the original release bytes. `mesa/build.py` applies these
unified diffs with `patch --batch --fuzz=0 --no-backup-if-mismatch` to copies
under `build/external/linux-nouveau-3.3-ciuki/`. Host and production builds
use the same recipe. A source-plus-patch digest invalidates each cached copy.
The `.c` files in this directory remain byte-identical to the release.

| Original unit | Patch in `src/kernel/drivers/video/nv2d/mesa/patches/` | Adaptation |
| --- | --- | --- |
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
The shared ordinary-render console transaction, DOS provider route and cold
console sleep/recreate are owner adapters; original retained-device PM and
external hwmon/backlight/ACPI publication are still not exposed.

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
unlinked sensor drivers still return `-ENODEV`. This is synchronous under
the owner's serialization, not an asynchronous Linux module loader.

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
routed IRQ. These services do not expose original retained-device PM before
its BO/scanout/POST ownership transaction is complete. No upstream bytes, public SDK headers or original PM callbacks were changed.
The wait-cancellation patch above is the sole new source patch.

`nv04_timer.c` additionally renames its read definition to
`ciuki_nv_linux_timer_read`. The port's wrapper always uses that original
reader on accessible devices. After I/O revocation it supplies monotonic
cancellation ticks to the original DMA/display loops that call timer.read
directly, allowing their deadlines to expire without GPU access. Those
ticks are never hardware-time/qualification evidence. Original fence waits
refuse immediately while I/O is revoked. This closes the same fault class
as the explicit wait-cancellation patch; no new upstream byte change.
