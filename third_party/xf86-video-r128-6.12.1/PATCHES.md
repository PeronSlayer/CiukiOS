# xf86-video-r128 6.12.1: CiukiOS compilation views

No upstream file is modified. The complete release, its exact archive and
notices are retained. SHA256SUMS and UPSTREAM.json cover every pristine file.
`python3 ciuki/generate.py --check` verifies the views without writing them.
All eight unconditional units of upstream/src/Makefile.am are linked.
XAA is selected, EXA is the alternative configure-time backend. R128DRI (the
X DRI server extension) is absent: the existing Mesa/DRM CCE owner remains.

| File | Change | Reason |
| --- | --- | --- |
| ciuki/config.h | i386/server 1.7.7 configuration, WITH_VGAHW, HAVE_XAA_H; libc allocation names map to the xddx allocation ledger | Freestanding server services; no hardware algorithm replacement. |
| r128_probe.c and r128_driver.c views | Check private-entity, driver-record, entity-info and CRTC-config allocations before dereference | Bound setup failure instead of introducing a NULL access. |
| r128_probe.c view | Allocate the private entity for each xddx screen configuration, rather than only when the process-global index is first allocated | Configurations have independent lifetimes and may be evicted. |
| r128_driver.c view, R128PreInitDDC | Successful ddc/i2c module loading remains success when the VBE module is absent | Native GPIO DDC2 does not require a real-mode VBE transport. |
| r128_driver.c view, R128PreInit | Propagate a failed R128LegacyMS instead of continuing | Upstream ignores failures in controller/PLL/BIOS setup. |
| r128_driver.c view, R128GetPLLParameters | Reject invalid/zero PLL parameters and latched BIOS faults | Prevent divisions by zero and corrupt table values from reaching clock arithmetic. |
| r128_driver.c and r128_output.c views | Include ciuki/bios.h after r128.h; its BIOS macros call a checked little-endian reader | Bound table pointers and sentinel walks to the 64 KiB ROM allocation. An invalid read latches a fault and returns zero to terminate walks. |
| r128_output.c view, R128GetConnectorInfoFromBIOS | Return after selecting the existing no-BIOS VGA fallback | Upstream otherwise dereferences its NULL VBIOS. |
| r128_driver.c view, ScreenInit | Copy SavedReg to ModeReg when retaining firmware scanout | Later upstream DPMS/cursor updates preserve the firmware control fields; keep_controllers retains the saved CRTC enable mask, so DPMS cannot start an initially disabled secondary CRTC. |
| r128_driver.c view, R128SaveScreen | Skip ScreenInit's initial blank while attaching a retained firmware frame | Native activation must not blank/reprogram the owner's desktop. Later blank/DPMS calls run normally. |
| r128_driver.c view, R128PreInit displayWidth | Use the validated platform pitch in 8-pixel units instead of rounding it to 64 pixels | Preserve firmware and legacy 800-pixel strides; all upstream pitch calculations stay in place. |
| r128_driver.c view, MemBox | Limit the XAA offscreen manager to the frame | The existing private Mesa heap is separately leased. X pixmap/Xv allocation cannot borrow it. |
| r128_cursor.c view | Select an area inside the separately leased 16 KiB VRAM tail | The original cursor offset calculation, upload and programming remain upstream; no overlap with Mesa. |

The port descriptor, mode limits, firmware scanout validation, cursor tail
placement, generation cleanup and wrappers live in ciuki/r128_port.c
(fx-xddxinteg round 2 adds `r128_port_wait_vblank`, a call of the upstream
`R128WaitForVerticalSync`).
Hardware programming remains in the upstream units. xddx supplies CRTC/output
callback ordering, pristine server I2C, DDC/E-EDID, EDID interpretation and EDID mode/CVT/GTF
modules, XAA, VGA and cursor services. Bounded MMIO polling includes indirect
PLL reads: index writes preserve the shared wait budget. A fault suppresses
hardware writes. The port object exports only r128_port_*; X server globals
and soft-float entry points are local, checked with nm and a multi-port link.
