# Shared X server compilation adaptations

All sources under `upstream/` are unmodified **xorg-server 1.7.7** release
files. The canonical VESA lane supplied the VBE headers, version record and
VBE module; Savage adds the common, VGA, int10, DDC, mode, cursor and DRI
interfaces needed by subsequent drivers. No second server version is used.

| Source | Used by | Adaptation |
| --- | --- | --- |
| `hw/xfree86/vbe/vbe.h`, `vbeModes.h` | VESA/VBE module, common VBE records | I1: generated views comment includes; shared xserver.h supplies dependencies |
| `hw/xfree86/vgahw/vgaHW.c` | shared `vga_mode.c` | select complete vgaHWInit/vgaHWHBlankKGA/vgaHWVBlankKGA functions, internal linkage; unchanged arithmetic |
| `hw/xfree86/vgahw/vgaHW.h` | shared VGA services | generate original VGA_SR/VGA_NUM constants; common records contain used fields |
| `common/xf86str.h`, `xf86.h`, `int10/xf86int10.h`, `ddc/xf86DDC.h`, `modes/xf86Modes.h`, `ramdac/xf86Cursor.h`, `dri/dri.h` | shared interface vocabulary | preserve upstream names and fields used by ports in one shared header; no X module-loader ABI |
| `modes/xf86cvt.c` | shared monitor service reference | integer CVT normal blanking/60 Hz in services.c; no kernel floating point |

The common mode and monitor fields that are floating point upstream use
resolved integer units. Hardware descriptor widths remain DWORD on LP64
host models. Canonical struct xddx_services retains its VESA prefix and adds
checked MMIO/map/unmap/VGA/scratch/FB callbacks. Its int10 record additionally
holds the upstream server bookkeeping fields. Common ScreenRec/ScrnInfoRec,
PCI and mode records are extended with Savage's required fields; the VESA
initializers use designated members so the shared extension is explicit.

Standard VGA save/restore/font transport is implemented once over CiukiOS's
existing vga_hardware.c. It honors original MODE=1/FONTS=2/CMAP=4 semantics
and retains font lifetime privately. It is a server service, not a Savage
register program. DRI1 hooks retain the existing authenticated kernel owner
instead of exposing raw X client maps.

The VBE module's semantic adaptations are listed separately in
`third_party/xorg-server-1.7.7-vbe/PATCHES.md`; driver-specific adaptations
belong in each driver's own patch list.
