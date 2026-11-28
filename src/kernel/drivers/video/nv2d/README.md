# NVIDIA TNT through GeForce6 native 2D port

Registry id: `nv2d`; display name: `NVIDIA TNT-GeForce6`.
NV30/NV40/G7x use the complete nouveau 1.0.1 DDX on the unified server,
with KMS and EXA on NVIDIA.CKM's Linux 6.1.100 device. fbdev borrows the
pinned KMS front buffer until owner stop withdraws it and restores the
retained firmware view. DOS/mode transactions stop that owner and use the
existing firmware provider; the next desktop activation binds fresh objects.
See [the production contract](../../../../../docs/design/nouveau-ddx-port.md#round-4-production-integration).

NV04-NV2x also has the native v3.3 KMS present-lease provider described
below; other modes retain VBE. NV4–NV2x PIO activation is enabled under f2-104 amendment 1;
DM9 must pass before operations are published. NV30/FX and NV40/GeForce6
use the separate local-VRAM pushbuffer in `engine.c` and `dma_hw.c`.
f2-105 amendment 1 approves this transport: `ring_transport_reviewed=true`
enables production eligibility behind DM9. Host fixtures exercise PIO, NV30,
NV40 and bridge activation, DM9 pass/mismatch quarantine and independent
refusals. Software fallback still requires a separate idle proof.
See the [transport contracts](../../../../../docs/design/video-driver-families.md).

FILL, overlapping COPY, SYNC, 8x8 PATTERN, scratch-row WRITE and the legacy
32x32 cursor are provided through part A. Part C commands have no hook/ABI allocation on this branch. The semantic
contract in the lead checkout remains input to that later integration. These 2D transport units add no public packet interface. The NV04-NV2x
nouveau platform separately supplies native modes, DMA, AGP and routed IRQs.
Its private PCI backend now supplies bound configuration, bounded capability
traversal, header/control save and verified restore, decode/master management
and D0/D3hot services. Peer reads support original nForce detection; peer
writes refuse. Failed configuration and D3 prohibit subsequent MMIO/VRAM
access and work dispatch. Retained-device nouveau suspend/resume now
coordinates BO/scanout preservation, CPU-map retirement, requester AGP,
drained IRQ and exclusive resume POST before fresh framebuffer publication.
The complete original external monitoring
drivers now have device-bound I2C/sysfs/hwmon lifetimes and a private bounded
read-only attribute seam. Power-source and backlight snapshots reuse the
kernel's existing cached services through versioned exports, with original
v3.3 PM notifications serialized under the retained device's reservation.
Unknown/error states are preserved; no native NV40/NV50 backlight is used.
The original LVDS detection reads the kernel's cached ACPI LCD `_DDC` copy
and lid fact (`mesa/acpi.c`); the original MXM unit is built whole.

Exact donor chipset IDs nominate candidates. Explicit 00f bridge aliases
require read-only BAR0+1800 identification; Mac-only and GeForce7 IDs refuse.
Integrated/UMA devices, unsupported formats (including packed 24 bpp), active
firmware DMA, ambiguous heads and nonzero scanout starts refuse before engine
setup. Donor pitch alignment and geometry limits remain. The 2D window is
the smallest of the chip's VRAM (clamped at 256 MiB, as the donor's
nv_setup.c), the registry's BAR1 size and the firmware's VRAM figure
(fx-nv30 round 9, design f7-family-nvidia-nv30.md 21.1). A 512 MiB board
behind a 256 MiB BAR1 lays its 2D out in the BAR's window. The NV40
instance storage at the physical end of VRAM is written only through BAR0's
PRAMIN window.

The reservation sits at the top of the window. It contains disjoint scratch,
ring and cursor areas; when the window is the whole VRAM, it also covers the
NV40 top 512 KiB of instance memory. The ring has a 0x7fff byte limit and
32-byte fetches; its eight-NOP prefix and jump/PUT ordering implement the X
nv wrap workaround. No NV40 PIO credit register is read. GET and PUT are
validated, and every poll has both a 20 ms deadline and an iteration cap.

`nv2d_compare` compares native FILL, both COPY directions, PATTERN and WRITE
against swdib on a saved 16x16 block, then checks cursor controls. Pixels are
restored only after idle. NV40 cursor show/hide includes the donor's position
rewrite workaround. The H-page test also disables software replay.

Quarantine permanently rejects submissions. Software rendering requires a
separate transport-idle and cursor-disable proof. Lost PUT and interrupted
wrap publication retain the rejecting guard; no reset establishes CPU safety.
Register and complete VRAM reservations stay pinned and can be reused only
at their exact extents after stop. Durable attempt markers remain PCI-keyed.

## 3D admission (f7-26, fx-mesanv stage 2)

NV04-NV2x hardware 3D is the complete Linux v3.3 nouveau DRM port in
`mesa/` (pinned release units with documented derived-copy patches,
`docs/validation/fx-nvvieux.md`), DRM
driver 10 in `mesa_owner.c` and its platform in `mesa_platform.c`: while a
client is open this owner is stopped and nouveau owns PFIFO, PGRAPH and
instance memory; afterwards setup and DM9 run again. A mode change while a
client is open (DOS full screen, a Win32 lease) runs the port's owner stop
(fx-nv30 round 6, `docs/design/f7-family-nvidia-nv30.md` 18.1): the client
is closed, the port unloaded, the engines given back and proven stopped;
3D needs a fresh qualification in the new mode. The port's VRAM heap claim
lives from its load to its unload (18.2). The descriptor's
backend is DRM-only: OPEN is provisional until its original channel/fence
bring-up and disposable Mesa triangle pass. A self-test probe is diagnostic
and is never an admission prerequisite.

`mesa_native.h` exposes the native present-lease provider in `nv2d_driver`.
It performs POST after revoking the previous framebuffer and before heap/TTM
ownership. One KMS device/server survives borrowed GL clients, each with
fresh DRI2 buffers/client file and rendered admission evidence. The pinned
front is named only by the server; release drains before dropping handles.
Synchronous presenter sync/stop covers native CPU drawing, routed IRQs and
console return, including identical-layout leases. Native creation defers
unused GL drawable allocations. Ordinary rendering adopts a native console
before OPEN, outside the presenter: any old metadata service drains after
framebuffer revocation, and the new framebuffer generation requires fresh
grants. An unsupported adoption cannot load under live BAR1 claims. Packed
DOS tuples use the original KMS timing/mode/write/LFB/restore path. Console
sleep closes GL borrowers and retains the original device and BOs through
the original PCI PM callbacks. All BAR1 aliases/claims retire before POST;
fresh heap authority, restored backing/IRQ and verified mode precede a fresh
framebuffer generation. Early refusal republishes with fresh grants; late
failure disables DMA and retains backing. Sensor/backlight/power-source
publication is bound to this same device and refuses access while asleep.
A boot that required POST uses mediated firmware restoration on return,
because upstream saved its display graph after POST. See docs/validation/fx-nvvieux.md.

NV30-NV4x/G7x boards go to the Linux v6.1.100 nouveau module in
`nouveau61/` (`docs/design/f7-family-nvidia-nv30.md`), probed by
`nouveau61_platform.c`. The canonical build stages it
(`scripts/build_kernel.py` `stage_nouveau61`) and links it into NVIDIA.CKM only
with `NOUVEAU61_LINK` (fx-nv30 round 7, design 19.4); without the switch,
GL on these boards stays on the software provider (with it, the module's
render3d backend and `ciukigl-nv30.dll`, round 8, design 20.4-20.5). Since
round 9 (design 21.10) the module includes nouveau's NV04-class display
(dispnv04). The rendering-only path described here uses the layer's OBJECTS policy: while bound it creates and
probes CRTCs, encoders and connectors from the VBIOS's DCB and never commits
a mode; nv2d keeps the scanout. Upstream's own unbind writes back the
firmware's VGA head owner (CR44, nvkm devinit/nv04.c) that nv2d's take-back
checks. Since round 10 (design 22.1) the module is bound once per mode, as
Linux binds nouveau at boot: `start` reports the device binding
(`nv2d_nv61_detected`), the bind runs after the desktop's first frame
(`desktop_presented`) under an Automatic Skip Driver session marker on the
store `attempt_begin` names, and GL programs only open and close files on
it. While it is bound PFIFO/PGRAPH stay lent to it, so the desktop draws on
the CPU with a software cursor (the summary names it "lent_to_3d_port");
the 2D owner's stop (a mode change, DOS) unbinds it. VRAM above BAR1 is
given to the module for the GPU only (design 22.2); nv2d's window is
unchanged.


The historical software-only policy is superseded. The NV04-NV2x provider
uses original nouveau channels/PGRAPH contexts and automatic functional
admission; a board or tester is not an approval prerequisite. Existing 2D
qualification stays independent. See the
[current implementation and remaining work](../../../../../docs/design/f7-family-nvidia-nv04-nv20.md).

## Provenance and credits

Primary donor: [X.Org xf86-video-nv](https://gitlab.freedesktop.org/xorg/driver/xf86-video-nv),
commit **0b6619fec39fada995646fb95bb25e72d3c9a491** (the contract's exact
source pin, read through the freedesktop-unofficial-mirror history).

- [nv_hw.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/0b6619fec39fada995646fb95bb25e72d3c9a491/src/nv_hw.c):
  PRAMIN/PGRAPH/PFIFO setup in `hardware.c` and `dma_hw.c`, and cursor controls.
- [nv_xaa.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/0b6619fec39fada995646fb95bb25e72d3c9a491/src/nv_xaa.c),
  [nv_dma.h](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/0b6619fec39fada995646fb95bb25e72d3c9a491/src/nv_dma.h):
  method numbers/packing, ROPs, patterns and scratch uploads in `engine.c`.
  `nv_local.h` supplies the DMA header and GET/PUT packing reference.
  The local-VRAM ring and bounded wrap adaptation apply only to NV30/NV40;
  TNT retains PIO and never uses the PCI-fetch exception.
- [nv_cursor.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/0b6619fec39fada995646fb95bb25e72d3c9a491/src/nv_cursor.c),
  [nv_dac.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/0b6619fec39fada995646fb95bb25e72d3c9a491/src/nv_dac.c),
  [nv_setup.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/0b6619fec39fada995646fb95bb25e72d3c9a491/src/nv_setup.c):
  cursor conversion/configuration, MMIO offsets and read-only VRAM sizing.
- [nv_driver.c](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-nv/blob/0b6619fec39fada995646fb95bb25e72d3c9a491/src/nv_driver.c):
  exact x86 TNT–GeForce6 chipset table in `matches.h`, and
  read-only bridge identification (no wildcard).

The X fragments retain their original MIT-style notices: NVIDIA Corporation
(1993–2003, 2003, 2007, 2010) and David J. McKay (1996–1997). Driver state and OS
glue are new CiukiOS code; unlicensed `nv_type.h` is not imported. No X server,
Linux driver host, DRM/GART setup or third-party allocator is linked.

Supporting PIO reference: Linux **v6.12**,
[riva_tbl.h](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/riva/riva_tbl.h)
(`nv4TablePFIFO`, identical `nv10TablePFIFO`) and
[riva_hw.c](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/riva/riva_hw.c)
(`nv4Busy`, `nv10Busy`). Only the PIO register table is adapted into
`pio_table.h`, with its complete original notice below and in the source.

## NVIDIA PIO table notice

```text
/***************************************************************************\
|*                                                                           *|
|*       Copyright 1993-1999 NVIDIA, Corporation.  All rights reserved.      *|
|*                                                                           *|
|*     NOTICE TO USER:   The source code  is copyrighted under  U.S. and     *|
|*     international laws.  Users and possessors of this source code are     *|
|*     hereby granted a nonexclusive,  royalty-free copyright license to     *|
|*     use this code in individual and commercial software.                  *|
|*                                                                           *|
|*     Any use of this source code must include,  in the user documenta-     *|
|*     tion and  internal comments to the code,  notices to the end user     *|
|*     as follows:                                                           *|
|*                                                                           *|
|*       Copyright 1993-1999 NVIDIA, Corporation.  All rights reserved.      *|
|*                                                                           *|
|*     NVIDIA, CORPORATION MAKES NO REPRESENTATION ABOUT THE SUITABILITY     *|
|*     OF  THIS SOURCE  CODE  FOR ANY PURPOSE.  IT IS  PROVIDED  "AS IS"     *|
|*     WITHOUT EXPRESS OR IMPLIED WARRANTY OF ANY KIND.  NVIDIA, CORPOR-     *|
|*     ATION DISCLAIMS ALL WARRANTIES  WITH REGARD  TO THIS SOURCE CODE,     *|
|*     INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY, NONINFRINGE-     *|
|*     MENT,  AND FITNESS  FOR A PARTICULAR PURPOSE.   IN NO EVENT SHALL     *|
|*     NVIDIA, CORPORATION  BE LIABLE FOR ANY SPECIAL,  INDIRECT,  INCI-     *|
|*     DENTAL, OR CONSEQUENTIAL DAMAGES,  OR ANY DAMAGES  WHATSOEVER RE-     *|
|*     SULTING FROM LOSS OF USE,  DATA OR PROFITS,  WHETHER IN AN ACTION     *|
|*     OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,  ARISING OUT OF     *|
|*     OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOURCE CODE.     *|
|*                                                                           *|
|*     U.S. Government  End  Users.   This source code  is a "commercial     *|
|*     item,"  as that  term is  defined at  48 C.F.R. 2.101 (OCT 1995),     *|
|*     consisting  of "commercial  computer  software"  and  "commercial     *|
|*     computer  software  documentation,"  as such  terms  are  used in     *|
|*     48 C.F.R. 12.212 (SEPT 1995)  and is provided to the U.S. Govern-     *|
|*     ment only as  a commercial end item.   Consistent with  48 C.F.R.     *|
|*     12.212 and  48 C.F.R. 227.7202-1 through  227.7202-4 (JUNE 1995),     *|
|*     all U.S. Government End Users  acquire the source code  with only     *|
|*     those rights set forth herein.                                        *|
|*                                                                           *|
 \***************************************************************************/

/*
 * GPL licensing note -- nVidia is allowing a liberal interpretation of
 * the documentation restriction above, to merely say that this nVidia's
 * copyright and disclaimer should be included with all code derived
 * from this source.  -- Jeff Garzik <jgarzik@pobox.com>, 01/Nov/99 
 */

/* $XFree86: xc/programs/Xserver/hw/xfree86/drivers/nv/riva_tbl.h,v 1.9 2002/01/30 01:35:03 mvojkovi Exp $ */


/*
 * RIVA Fixed Functionality Init Tables.
 */
```
