# Savage 3D engine architecture (SuperSavage IX/C reference)

- **Written:** 2026-11-08. Research only; no code changed.
- **Chip:** S3 SuperSavage IX/C, PCI `5333:8c2e` rev 5 (IBM ThinkPad T23).
- **Purpose:** the hardware facts the CiukiOS 3D path depends on, taken from
  primary S3 documents where they exist and from the open-source drivers
  where they do not. The last section compares CiukiOS against them.

## Sources

Primary S3 documents (all for the **Savage4** family; none exists publicly
for Savage/IX, Savage/MX or SuperSavage):

| Key | Document | Where |
| --- | --- | --- |
| RE046 | S3, *Savage4 Registers*, RE046-B, April 1999. Page numbers below are the printed ones (PDF page minus 4). | [bitsavers](http://bitsavers.informatik.uni-stuttgart.de/components/s3/Savage4/RE046-B_Savage4_Registers_199904.pdf), [vgamuseum](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf) (same document) |
| SI052 | S3, *Savage4 E Step Information*, SI052-A, July 1999 (errata) | [bitsavers](http://bitsavers.informatik.uni-stuttgart.de/components/s3/Savage4/SI052-A_Savage4_E_Step_Information_19907.pdf) |
| HWREF | S3, *Savage4 Hardware Reference*, April 1999: pins, electrical and memory wiring only, no programming content | [bitsavers](http://bitsavers.informatik.uni-stuttgart.de/components/s3/Savage4/Savage4_Hardware_Reference_199904.pdf) |

The bitsavers S3 directory holds no other Savage document, and vgamuseum's
`savage3d.pdf` is a marketing sheet. Searches for a SuperSavage, Savage/IX
or Savage/MX data book (part numbers 86C290/86C294, "Savage/IX data book",
the dri-devel, VOGONS and Beyond3D archives) found none. RE046 documents
neither the BCI command formats for 3D nor any rasterisation rule.

Driver sources. Local copies are under `build/downloads/`; line numbers
refer to them.

| Key | Source | Local copy |
| --- | --- | --- |
| XORG | xf86-video-savage 2.3.9 ([gitlab](https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage), history read from the git log) | `f7-sources/xf86-video-savage/xf86-video-savage-2.3.9/src/` |
| DRM | Linux v6.1 `drivers/gpu/drm/savage` ([github](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/savage)) | `f7-sources/linux-6.1-savage/` |
| MESA | Mesa 7.7 `src/mesa/drivers/dri/savage` ([archive](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2), history from the GitLab API) | `f7-sources/mesa-7.7/Mesa-7.7/src/mesa/drivers/dri/savage/` |
| FB | Linux `drivers/video/fbdev/savage/savagefb_driver.c` ([github](https://github.com/torvalds/linux/blob/master/drivers/video/fbdev/savage/savagefb_driver.c)) | `savage/savagefb_driver.c` |

Secondary sources:

- [DRI wiki, S3Savage](https://dri.freedesktop.org/wiki/S3Savage/): "vertex
  DMA caused immediate lockups" on SuperSavages.
- [ThinkWiki, S3 SuperSavage IX/C](https://www.thinkwiki.org/wiki/S3_SuperSavage_IX/C):
  5333:8c2e, 16 MB SDRAM, DRI 3D works under Xorg 7, "glxgears runs fine but
  playing games will hardlock".

Hardware evidence. T23 image `18cc885e`,
`legacy/local/physical/18cc885e/LOGS/BOOT.LOG`, read in place:

- line 299: identity record;
- lines 373–375: register, power and sequence records;
- lines 386–429: the minimum job, with its state words, vertices and pixels;
- lines 343, 359 and 370–372: the full-size refusals and the hang.

## 1. Engine blocks and address map

- **Register windows** (RE046 p. 2, Rev. B mapping), all offsets in BAR0:
  - image transfer 0x0000–0x7FFF;
  - 2D 0x8000–0x86E4;
  - **BCI command data 0x10000–0x2FFFF**;
  - **3D registers 0x48500–0x488FF**;
  - motion compensation 0x48900;
  - MEU 0x48A00;
  - **configuration/status 0x48C00–0x48CFF**.
- **Access with the BCI active** (RE046 p. 2): "When registers are being
  directly accessed via MMIO (not using the BCI), the BCI function should be
  idle" for every range marked "No".
  - The 3D registers are "No".
  - Configuration/status is "Yes (except 8C20-8C24)". MM48C20 (vertex buffer
    address) and MM48C24 (BCI power management) need an idle BCI.
  - BAR0 must not be write-combining. The frame buffer and the apertures
    should be.
- **SuperSavage BAR layout.**
  - DRM (`savage_bci.c` 620–625): BAR0 is MMIO, BAR1 the frame buffer,
    BAR2 the tiled aperture.
  - T23 (BOOT.LOG 299): `bar0=c0100000 bar1=e8000008 bar2=e4000008`.
- **BCI** (RE046 §1.3, p. 4):
  - Enabled by MM48C18 bit 3.
  - Commands are written to any address in the 128 KB BCI window. They fill
    a **32-entry on-chip FIFO**.
  - An optional command overflow buffer (COB) in VRAM is set by MM48C14 and
    enabled by MM48C18 bit 2.
  - The used count is reported in status word 0.
  - On SuperSavage the GBD carries no BCI-enable bit: `BCI_ENABLE_TWISTER`
    is 0 (XORG `savage_bci.h` 26–28, `SavageSetGBD_PM` 910ff).
- **3D register file.**
  - Registers are normally loaded through the BCI. "Global" registers "should
    be reprogrammed only when the command queue is empty and the 3D engine is
    idle"; "Local" ones may change per triangle (RE046 §10, p. 187).
  - The Savage4-family BCI selectors 0x1E–0x39 are listed in DRM
    `savage_drv.h` 281–301 and MESA `savage_3d_reg.h` 603–623.
  - The Savage3D/MX/IX set uses 0x18–0x38 with a different layout
    (DRM `savage_drv.h` 303–317).
  - The SuperSavage uses the **Savage4 set**:
    - DRM tests `S3_SAVAGE3D_SERIES` = 3D/MX/IX only (`savage_state.c`
      218, 331);
    - MESA uses `chipset >= S3_SAVAGE4` (`savagestate.c` 1620);
    - the T23 minimum ran on this set (BOOT.LOG 424–425).
  - The vertex registers sit at selectors 00h–17h, eight per vertex: the
    vertex Z registers are BCI 02h, 0Ah and 12h (RE046 p. 187).
- **Clock blocks.** MM48C24 gates the 3D, 2D, motion-compensation and
  mastered-transfer engines (RE046 p. 228; see §5).

## 2. BCI command formats used for 3D

RE046 does not document these. All entries come from DRM `savage_drv.h`
414–486, the same in XORG `savage_bci.h` and MESA `savage_bci.h`.

| Command | Word 0 | Data |
| --- | --- | --- |
| SET_REGISTER | `0x96000000 \| (n & 0xff) << 16 \| first` | n register values; DRM splits at 255 (`savage_state.c` 264–276) |
| WAIT | `0xC0000000 \| 0x00010000 (3D) \| 0x00020000 (2D)` | none |
| UPDATE_EVENT_TAG | `0x98000000 \| tag16` | none |
| DRAW_PRIM | `0x80000000 \| type << 25 \| n << 16 \| skip` | n vertices; type 0 list, 1 strip, 2 fan; `0x01000000` = continue the previous primitive |
| DRAW_INDEXED_PRIM (S4) | `0x88000000 \| type << 25 \| n << 16 \| skip` | 16-bit indices, two per word; needs a vertex buffer (MM48C20/BCI 3Eh) |
| DMA | `0xA8000000 \| (n/2 - 1)` | command DMA (not usable on SuperSavage, §8) |

- **Savage4 vertex.** The order is X, Y, Z, W, Cdiffuse (BGRA),
  Cspecular/fog, U0, V0, U1, V1: 10 dwords, IEEE floats except the colours.
  - Skip bits: 01 Z, 02 W, 04 Cd, 08 Cs, 10 U0, 20 V0, 40 U1, 80 V1
    (DRM `savage_drv.h` 428–438; MESA `savagetris.c` 1000–1060).
  - X and Y are window coordinates; W is 1/w (rhw).
  - DRM limits one header to 255 vertices or indices and continues with the
    `DRAW_CONT` flag (`savage_state.c` 401–421, 676–681).
- **Fencing.** DRM fences with `WAIT[2D|3D]` then `UPDATE_EVENT_TAG`
  (`savage_bci.c` 172–209).
  - It never emits tag 0: "The BIOS resets the event tag to 0 on mode
    changes", and a 0 read is treated as done (`savage_bci.c` 117–128).
  - Global state goes out after `WAIT|WAIT_3D` (`savage_state.c` 257–263);
    scissor updates the same way (61–84).
  - S3D-only bug: a `WAIT_3D` some time before an indexed draw locks the
    engine; the workaround is 63 NOP WAITs (`savage_state.c` 367–377, 619–629). Not
    applicable to the Savage4 set.

## 3. Status and idle semantics

| Family | Register | Idle / empty | FIFO used | Source |
| --- | --- | --- | --- | --- |
| Savage3D/MX/IX | MM48C00 | `(s & 0x0008ffff) == 0x00080000` | bits 15:0 (DRM 16:0) | XORG 553, 602; DRM `savage_drv.h` 245 |
| Savage4, ProSavage, Twister, **SuperSavage** | MM48C60 | `(s & 0x00e1ffff) == 0x00e00000` (X.Org "S3"); `0x00a1ffff/0x00a00000` (X.Org "tim", commented out) | bits 20:0 | XORG `WaitIdleEmpty4` 558–571, `WaitIdle4` 607–620, `WaitQueue4` 514; DRM `savage_drv.h` 246 |
| Savage2000 | MM48C60 | `(s & 0x009fffff) == 0` (busy sense) | | XORG 584, 633 |

- **X.Org itself is unsure.** It writes "which is right?" above both
  Savage4 masks (`savage_driver.c` 566–569, 616–618).
- **SavageGEReset tests only `0x0081ffff/0x00800000`** (`savage_driver.c`
  4424): bit 23 and the FIFO.
- **RE046 contradicts itself:**
  - The MM48C60 Rev. B page (p. 231) repeats the Rev. A layout: BI 17,
    3DI 18, 2DI 19, MCI 20, bit 21 reserved, MEI 22, PF 23.
  - The MM48C00 Rev. B page (p. 224) shows a 21-bit count with BI 25,
    3DI 26, 2DI 27, MCI 28 and MEI 30 in its text, and a diagram that
    disagrees with that text.
  - Neither matches the drivers.
- **T23 observations:**
  - idle: `07e00000`;
  - during a 2D clear: `07400000`;
  - after a half-fed triangle and a CR66 pulse: `07c00000`;
  - a 3D unit drawing: `07800000`.
  - These records are in fx-t29 and fx-t30: BOOT.LOG 292, 371 and the
    fx-t29 record.
  - They fit the Rev. A layout moved up four bits with the 21-bit count:
    **bit 21 BCI/parser idle, 22 3D idle, 23 2D idle**, 24 MC idle, 26 MEI.
  - The vendor `S3SSAV.DLL` tests bits 21, 22 and 23 separately
    (fx-t29-3d.md).
  - This is an inference from observations, not a documented fact.
- **Event tag.**
  - RE046 p. 224: status word 1 (MM48C04), bits 15:0 hold the tag at the
    last UpdateShadowStatus.
  - RE046 p. 231: MM48C64 "provides the same information as MM48C04";
    bits 31:16 hold the texture-surface counter.
  - DRM reads MM48C04 (`savage_bci.c` 152–169). CiukiOS reads MM48C64, and
    the T23 tags increment there (BOOT.LOG 290–291, 376–385).
- **Queue space.**
  - Without a COB the queue holds at most 32 entries: `maxUsed = cob_size +
    32 - n` (DRM `savage_bci.c` 97–115).
  - X.Org uses `bciThresholdHi = 32` without a COB (`savage_driver.c`
    1924–1927).
  - On Rev. B MM48C00 the LSB of the count is a threshold flag (RE046
    p. 224). MM48C60 does not have this quirk.
- **Timeouts upstream.** DRM uses 1 s for FIFO waits and 5 s for events
  (`savage_bci.c` 40–41). X.Org polls `MAXLOOP` = 0xffffff reads
  (`savage_regs.h` 210).

## 4. Reset procedure

- **CR66 bit 1 ("SW RST") is the 2D engine reset.**
  - RE046 p. 89: "1 = Software reset of the 2D Graphics Engine. Setting this
    bit has the same effect as MM8504_15-14 (write) = 10b".
  - MM8504 bit 15 is "GE SR - 2D Graphics Engine Software Reset (ORed with
    CR66_1)" (RE046 p. 133).
  - CR66 bit 0 enables the 2D/3D engines. It "must only be programmed during
    screen off (SR1_5 = 1) or during the vertical retrace period" (p. 89).
- **CR3F is the multi-unit software reset** (RE046 p. 77):
  - bit 0 MIU, 1 PCI master, 2 AGP master;
  - **bit 3 "3D Engine Software Reset"**;
  - bit 4 master engine, 5 MC/LPB.
- **CR6F bit 0 ("SR - Software Reset Enable") gates CR3F** (RE046 p. 93):
  - "This bit controls the resets in CR3F. It should be set only if CR3F is
    to be programmed, and should be immediately cleared to 0 after
    programming CR3F".
  - Power-on value FEh, so the bit starts at 0. CR6F also holds SGRAM
    timing (TRRD, CAS latency) and needs the CR39 = A5h unlock.
  - The change history records the rule (p. ii, "CR6F_0").
- **X.Org `SavageGEReset`** (`savage_driver.c` 4369–4456):
  - When not called from a timeout, it runs `WaitIdleEmpty` first.
  - It then makes up to nine attempts: CR66 | 02h, 10 ms, CR66 & ~02h,
    10 ms; `WaitIdleEmpty`, rewrite `DEST_SRC_STR`, test
    `0x0081ffff == 0x00800000`.
  - It restores `SRC_BASE`, `DEST_BASE`, the clip, the mono pattern and the
    GBD.
  - On non-mobile chips it saves and restores the FIFO, MIU and timeout
    registers.
  - It never touches CR3F or the BCI.
- **Linux savagefb `savage_init_hw`** (`savagefb_driver.c` 1809, 1891–1913):
  - runs at probe and resume for every chip, SuperSavage 8c2e included
    (`savagefb.h` 50);
  - pulses CR66 bit 1, then **CR3F bit 3** ("reset … 3D engine"), each
    10 ms set and 10 ms clear;
  - does not set CR6F bit 0 first.
- **BCI restart.** X.Org `ResetBCI2K` (`savage_driver.c` 408–428) clears
  MM48C18 bit 3 when the BCI is busy, waits 10 ms and sets it again. This is
  the Savage2000 lockup path.
- **No driver** resets the 3D unit at run time. DRM has no reset at all; it
  returns `-EBUSY` after its timeouts.

## 5. 3D power and clock

- **MM48C24, BCI power management** (RE046 p. 228; BCI index 5Fh, MESA
  `savage_bci.h` `CRI_BCI_Power`):
  - bits 0–3 are A3D, A2D, AMC, AMT: automatic clock management, which stops
    the clock while the block is idle;
  - **bit 8 "3D": 0 = clock enabled, 1 = disabled**;
  - bits 9–11 (2D, MC, MT) are documented the opposite way round
    (1 = enabled);
  - bits 4–7 and 12–31 are reserved;
  - default 0.
- **No open-source driver writes MM48C24.** XORG, DRM, MESA and FB contain
  no access to it (grep of the local trees).
- **T23 values:**
  - firmware value `3F00` (bit 8 set: 3D clock off by RE046);
  - the vendor `S3SSAV.DLL` writes `1F17` (A3D, A2D, AMC and bits 8–12),
    which reads back as `3F17`: bit 13 sticks (BOOT.LOG 373–374);
  - the minimum job drew correctly under `1F17` (BOOT.LOG 419).
- **MMIO access rule.** MM48C24 is in the "except 8C20–8C24" range: an MMIO
  write needs an idle BCI (RE046 p. 2).
- **Reads of the 3D registers.** MM48584 and MM485D4 read `FFFFFFFF` on the
  T23 (BOOT.LOG 373). The reads ran under the firmware value, with the 3D
  clock off per bit 8, and the 3D range is "No" for MMIO access in any case.
  No driver reads them back; DRM keeps a software copy.

## 6. Memory layout constraints

- **Tiles.**
  - A tile is 2 KB: 64x16 pixels at 16 bpp, 32x16 at 32 bpp (RE046
    pp. 203–204, 229).
  - Width in tiles is `((w+63)&~63)>>6` at 16 bpp and `((w+31)&~31)>>5` at
    32 bpp.
  - X.Org sizes a tiled buffer as `ceil(w/64 or 32) * ceil(h/16) * 2048`
    (`savage_driver.c` 3126–3131).
- **The 3D destination and Z buffer are always tiled.**
  - DestCtrl and ZBufOffset carry only a width in tiles (RE046 pp. 203–204).
  - X.Org "Require tiled mode for 3D" (git `54a78b4`, 2004).
  - DRI is refused without tiling and without the COB (`savage_driver.c`
    3277–3284).
- **DestCtrl, MM485DC / BCI 34h** (RE046 p. 204):
  - bits 6:0 width in tiles;
  - bit 7 reserved, but MESA initialises it to 1 (`savagestate.c` 1429);
  - bits 21:8 offset >> 11 (2 KB aligned);
  - bits 30:29 antialiasing;
  - bit 31 0 = RGB565, 1 = XRGB8888.
- **ZBufOffset, MM485D8 / BCI 33h** (RE046 p. 203):
  - bits 13:0 offset >> 11;
  - bits 30:25 width in tiles;
  - bit 31 0 = 16-bit Z, 1 = 24-bit Z with 8-bit stencil in the top byte.
- **ZBufCtrl, MM485D4 / BCI 32h** (RE046 p. 202):
  - bits 2:0 compare;
  - bit 5 enable;
  - bits 14:7 Z exponent offset;
  - bits 23:16 stencil reference;
  - bits 24/25 auto clear and frame ID;
  - bit 30 float Z;
  - Rev. B bit 31: 1 = Z buffer, 0 = W buffer.
  - The adjusted Z "is then inverted and stored". MESA reverses the depth
    range and the compare (`savagestate.c` 498–541, 699–710).
  - T23: Z input 0.75 stored as `4000h` (BOOT.LOG 419), so the value is
    inverted with bit 31 set.
- **Tiled surface apertures, MM48C40–50** (RE046 p. 229):
  - bits 19:0 offset;
  - bits 25:20 width in tiles;
  - bits 28:26 S3TC width;
  - bit 29 Y range;
  - bits 31:30 bpp.
  - The offset is in 32-byte units on Savage4 but **>> 6 on SuperSavage**
    (XORG git `640c41b` and `4c47495`, 2004; `savage_dri.c` 1059–1065).
  - These registers define CPU apertures only. The aperture pitch is 0x1000
    at 16 bpp and 0x2000 at 32 bpp (`savage_accel.c` 62–78).
- **Bitmap descriptors for 2D blits of 3D buffers.** The tile field is
  2 or 3 on Savage4/MX/IX and **1 (TILE_DEST) on SuperSavage**. Block write
  is disabled with bit 28 (DRM `savage_bci.c` 801–833; XORG `SavageSetGBD_PM`
  910ff).
- **Textures.**
  - The address register (MM48594/98, BCI 22h/23h, p. 192) is QWord
    aligned. Bit 0 selects AGP; **bit 1 must be 1** when the texture is used.
    In frame-buffer memory only bits 24:3 are valid. DRM rejects
    `(addr & 6) != 2` (`savage_state.c` 91–94).
  - Sizes are powers of two up to 2^11 (p. 197).
  - Formats (TexDescr bits 11:8 and 23:20, p. 197): 3 ARGB8888, 4 ARGB1555,
    5 ARGB4444, 6 RGB565, palette and S3TC formats, L8, A4L4, I8, A8.
- **Texture tiling is chip-specific.**
  - MESA "pro" layout for chips after Savage4, SuperSavage included: 32 bpp
    tile 32x16 of 8x8 subtiles, 16 bpp tile 64x16 of 8x8 subtiles.
  - Savage3D/Savage4 use 4x8 subtiles (`savagetex.c` 70–91, 922–925).
  - The 4x4, 2x2 and 1x1 levels share the last 8x8 subtile in quadrants
    "4 2 / x 1", each image repeated to fill 4x4 (`savagetex.c` 61–69,
    330–343).
  - Level sizes are in `savageTexImageSize` (`savagetex.c` 360–381).
- **Texture cache.**
  - Re-emit the texture address whenever the image changes, even if the
    address does not, to flush the cache (MESA git `746df567`).
  - Wait for 3D idle before overwriting a texture in use (MESA git
    `bd5bba84`).
- **FIFO watermarks and flush rules** (RE046 pp. 188, 206; SI052 #42):
  - Flush pending destination writes (MM48584 bit 30) requires the
    destination write low watermark = 0 and **MM485EC bits 31:30 = 01b**.
    Without them, ECLK > MCLK can hang the chip.
  - Flush pending Z writes (bit 31) requires the Z write low watermark = 0.
  - MESA's Savage4/SuperSavage values are `zWatermarks` rLow/rHigh 24/24 and
    wLow/wHigh 0/0, and `destTexWatermarks` texRead 15 and destFlush 1
    (`savagestate.c` 50–61, 1449–1467).
- **Stencil** (RE046 p. 201): "alpha testing must be disabled (MM485E4_31 =
  0) and a 24-bit Z-Buffer must be defined and enabled".

## 7. Rasterisation rules

- **No fill convention or sample point is documented** in RE046, SI052 or
  HWREF.
- **Sub-pixel offset.** MESA adds `SUBPIXEL_X -0.5` and `SUBPIXEL_Y -0.375`
  to window coordinates (`savagecontext.h` 318–319, `savagestate.c`
  689–698). This is an empirical tie-breaker.
  - The T23 drew pixel (15,0) on an exact hypotenuse tie (fx-t30-3d.md (a)).
- **Scissors** are inclusive (DrawCtrl0/1, p. 204–205): X is 11 bits,
  Y 12 bits.
- **Draw controls** (DrawCtrl1, p. 205):
  - backface cull bits 27:26 (01 = none);
  - dither bit 24 (power-on default on);
  - non-normalised UV bit 25.
- **Flat shading** uses vertex 2's colours (DrawLocalCtrl bit 28, p. 188).
- **Alpha test reference.** "Only the 5 MSBs are used" (DrawCtrl0 31:24,
  p. 204).
- **Z writes and alpha test.** Bit 25 of MM48584 moves Z writes after the
  alpha test (p. 188).
- **Draw update needs Z enabled.** MESA keeps Z enabled with compare
  "always" whenever draw update is off (`savagestate.c` 535, 588).
- **Stencil op encodings disagree** inside RE046 p. 201:
  - The pass/Z-fail table lists 101 = increment, 110 = decrement,
    111 = invert.
  - The fail and pass/Z-pass tables list 101 = invert, 110 = increment,
    111 = decrement.
  - MESA uses the second encoding for all three fields (`savage_bci.h`
    434–444).

## 8. Errata and SuperSavage-specific workarounds

- **SI052 #42 Destination Flush.** The chip can hang if ECLK > MCLK; program
  MM485EC bits 31:30 = 01b (above).
- **SI052 #40.** Repeated 2D data through command DMA needs a dummy
  SetRegister.
- **SI052 #30.** Negative X misdraws in the 2D engine.
- **SI052 #21.** Dropped pixels with a 32-bit memory interface before
  Rev. E.
- **SuperSavage command DMA and vertex DMA lock up the engine.**
  - X.Org git `4629f97` (2005-04-14) disables both.
  - MESA git `66b48d6d` (2005-02-05) disables vertex DMA.
  - The DRI wiki says the same.
- **Tiled scanout is broken on SuperSavage.** X.Org git `de61497`
  (2016-04-27) disables tiling by default: "Xserver cannot be started with
  Tiling enabled", openSUSE bug 805380. Because DRI needs tiling, **current
  X.Org runs no 3D on SuperSavage by default**. The last upstream exercise of
  this chip's 3D dates from about 2005–2015.
- **Users reported unexplained game hardlocks** on SuperSavage IX/C with
  DRI, while glxgears ran (ThinkWiki). No root cause was published.
- **Savage3D-only quirks** do not apply to SuperSavage:
  - the 63-NOP workaround (DRM `savage_state.c` 367–377, 619–629);
  - the 32 bpp incomplete-tile stride (MESA git `0872b85b`).
- **X.Org reset loop.** "MoveBuffers needs to wait for 3D idle" (X.Org git
  `0de5e0b`): 2D blits over 3D buffers need a 3D-idle fence first.

## 9. CiukiOS comparison

Worktree `wt/fx-t30-3d`; paths are relative to
`src/kernel/drivers/video/s3savage/`.

**Confirmed against the sources and the T23 hardware.**
- Savage4 selectors 1Eh–38h (`savage3d.c` 210–211).
- 7- and 9-dword vertices with skip C8h and 08h (`savage3d.c` 33, 515).
- `WAIT 2D|3D` plus a non-zero tag, polled on MM48C64 (`savage2d.c` 535–565,
  681–745).
- Idle mask `00e1ffff/00e00000` (`savage2d.c` 168–191).
- At most 32 FIFO entries without a COB (`savage2d.c` 605–660).
- No DMA. Since fx-savagecob the upstream COB is enabled and the PIO credit
  is `cob_size + 32` entries (Linux `savage_bci_wait_fifo_s4`).
- Watermarks `1818h`/`4F000000h` with both flush bits (`savage3d.c` 874,
  894).
- Texture address bit 1 set (`savage3d.c` 883–884).
- Pro 8x8 texture tiling and small-mip packing (`savage3d.c` 65–84,
  764–789).
- TILE_DEST=1 source descriptor (`savage3d.c` 800–806).
- MM48C40 >> 6 (`savage3d.c` 676–681).
- No MM850C write.
- Linear scanout, so the broken tiled scanout is avoided.
- Every SetRegister packet fenced to idle, a stricter rule than RE046's
  "Global" rule.
  (fx-glperf2 amendment: runtime native jobs with `present_overlap=1` use
  the retained ring instead; see
  [savage-async-submission.md](savage-async-submission.md#native-render3d-jobs-and-the-one-copy-presentation-fx-glperf2-2026-11-20).)
- MESA's sub-pixel bias (`savage3d.c` 160).
- Reversed depth with a reversed compare (`savage3d.c` 845).
- The minimum job reproduces all of this on hardware (BOOT.LOG 386–429).

**Differences and gaps, by risk of making 3D fail on the T23:**

1. **High: the hang path has no 3D-engine reset.**
   - **Where:** `reset_engine` (`savage2d.c` 389–411), called from
     `render3d_hang` (`savage2d.c` 506–533).
   - **What the code does:** it pulses only CR66 bit 1.
   - **What the documents say:** CR66 bit 1 is the **2D** reset (RE046
     p. 89 and p. 133). The 3D reset is CR3F bit 3, gated by CR6F bit 0
     (RE046 pp. 77, 93), and Linux savagefb pulses CR3F bit 3 on this very
     chip (`savagefb_driver.c` 1902–1913).
   - **Contradiction:** fx-t29-3d.md says "Nothing in X.Org, Linux or Mesa
     resets the 3D setup unit separately". That is not correct.
   - **The T23 evidence does not show a 3D reset:**
     - img30's `reset=ok` (BOOT.LOG 371) is explained by a legitimate draw
       of about 25 ms ending during the 20 ms pulse plus the idle check
       (`engine_us=45858`);
     - img29's `07c00000` after the pulse, with bit 21 clear, is a parser
       still waiting for the rest of a half-written DRAW_PRIM, which a 2D
       reset does not flush.
   - **Effect:** a real 3D lockup or a partial command cannot be recovered.
     The engine stays busy, 2D is quarantined, and 3D stays off for the
     boot.
   - **To examine before relying on containment:**
     - CR39=A5h, then CR6F |= 1, CR3F bit 3 pulse, CR6F &= ~1, preserving
       CR6F's SGRAM timing bits. The SuperSavage CR6F layout is unverified.
     - The MM48C18 bit 3 BCI off/on toggle (X.Org `ResetBCI2K`).
     - A check of `S3SSAV.DLL` for CR6F/CR3F writes.
     - Proof on hardware with a deliberately half-fed triangle.

2. **Medium-high: the status bit meanings are undocumented, and the 3D-only
   containment accepts a 2D-only test.**
   - `ge_reset_idle` (`savage2d.c` 272–277) uses X.Org's GEReset test,
     `0x0081ffff == 0x00800000`. That test is bit 23 (2D idle) plus the FIFO.
   - It cannot prove that the 3D unit (bit 22) or the parser (bit 21)
     stopped.
   - RE046 pp. 224 and 231 disagree with each other and with every driver.
     X.Org's own comment is "which is right?".
   - The 21–23 = BCI/3D/2D reading rests on T23 observations only (§3).
   - Effect: after a real 3D hang the driver may hand 2D back while the 3D
     unit still runs. The offscreen target check (`hang_target_offscreen`)
     limits the damage.

3. **Medium: the fill convention is undocumented** (§7).
   - The qualification compares against a top-left, pixel-centre reference
     (`render3d_scalar.c`). The hardware's convention is only empirical
     (MESA's −0.5/−0.375).
   - fx-t30 moved the full-size fixture off exact ties. The 23 precision
     phases and the D24S8/RGB565 attachment gates have **never run on the
     T23**, so further edge or rounding refusals are possible.
   - A refusal there leaves Quake III on software rendering.

4. **Medium: MM48C24 handling.**
   - `power_on` (`savage3d.c` 305–323, called at 1131) writes S3's
     undocumented `1F17` through MMIO. The comment at `savage3d.c` 285–287
     treats MM48C24 as an ordinary readable register.
   - RE046 p. 2 requires an idle BCI for MMIO access to 8C20–8C24.
   - Idle holds only because every earlier packet was waited synchronously:
     there is no explicit `sync_engine` before the write.
   - `1F17` turns on automatic gating of the 3D, 2D and MC clocks, and sets
     reserved bits 4 and 12.
   - No open-source driver touches the register. The documented fallback is
     A3D=0 with bit 8 = 0, which forces the 3D clock on.
   - The minimum works with `1F17`, so this is low risk for the first frame
     but worth a sweep case.
   - The `FFFFFFFF` reads of MM48584/485D4 (`evidence_before`, `savage3d.c`
     453–462) happen before `power_on`, with the 3D clock off. They are
     expected, not a fault.

5. **Medium-low: stencil together with alpha test is not refused.**
   - `validate` (`savage3d.c` 567–635) and `render3d_validate_state`
     (`render3d.c` 321ff) accept both at once.
   - `state()` programs both (`savage3d.c` 874–880, 893–894).
   - RE046 p. 201 forbids the combination.
   - Quake III enables stencil only with `cg_shadows 2`.

6. **Low-medium: the stencil op encoding is ambiguous** (§7).
   - CiukiOS uses one encoding for all three fields (`savage3d.c` 879–880,
     `abi.h` 4530–4535), as MESA does.
   - Increment/decrement with Z fail is unproven, and the D24S8 gate has not
     run on hardware.

7. **Low: DestCtrl bit 7.**
   - CiukiOS writes 0 (`savage3d.c` 889–892).
   - MESA (`savagestate.c` 1429) and the S3 ICD write 1; RE046 calls the bit
     reserved.
   - The minimum and the full-size indexes 1–3 passed without it. The bit
     remains a sweep case (`SWEEP_DEST_BIT7`).

8. **Low: alpha reference precision.**
   - The hardware compares only the top 5 bits of the reference (RE046
     p. 204). CiukiOS passes the 8-bit reference unchanged (`savage3d.c`
     893).
   - Quake III's GT0, LT128 and GE128 are exact. Other references can differ
     from the scalar oracle by up to 7/255.

9. **Low: dither is always off.**
   - `savage3d.c` 893 clears bit 24, whose power-on default is on.
   - The result is banding on RGB565 targets only; it is not a failure.

10. **Low, performance only: one DRAW_PRIM header per triangle.**
    - `savage3d.c` 515 writes one header per triangle. DRM batches up to 255
      vertices per header with `DRAW_CONT`.
    - Each packet is also fenced synchronously, so CPU time per frame is
      higher than upstream. This is not a correctness risk.

11. **Residual upstream risk.**
    - Upstream never qualified SuperSavage 3D beyond about 2005–2015 DRI.
      Unexplained game hardlocks were reported on this exact chip, and
      DMA-based submission locks it (§8).
    - CiukiOS avoids DMA and tiled scanout, the two known causes. No
      document covers anything beyond them.

## 10. fx-t34 update (img34, 2026-11-10)

Evidence: the img34 real-hardware session log, four qualification attempts
and one complete run (`docs/validation/fx-t34-3d.md`). This section
records what the T23 measured against §6, §7 and §9.

- **MAX D LEVEL for non-mipmapped samplers.**
  - RE046-B p. 190–191: TexCtrl bit 2 EML "0 = Treat texture as a single
    map level (if MIPmapped, use level 0 only)"; bits 15–12 MAX D LEVEL
    "Maximum D level"; bits 11–3 MIPMAP LEVEL BIAS "(S4.4)".
  - Mesa 7.7 programs `dMax = lastLevel − firstLevel` for each unit
    (`savagetex.c` 1388, 1575); `driCalculateTextureFirstLastLevel` sets
    both to the base level for GL_NEAREST and GL_LINEAR (`dri/common/
    texmem.c` 1267–1271), so a non-mipmapped texture runs with dMax 0.
  - CiukiOS wrote dMax 15 with EML 0 (`savage3d.c` `state()`).
  - **The SuperSavage does not honour EML 0 alone.** The img34 profiles
    read the stage-0 ramp from level 2 (64 texels; the level-2 texel
    values 4, 8, 12, … at 1024x768) wherever its coordinates left [0,1],
    and level 0 when magnified. This is the precision phase-1 refusal at
    72:0, 227:0 and 286:0, and the img31c "sample position" deviations.
  - Now: dMax 0 for every non-mipmapped sampler, as Mesa. To be confirmed
    by the next `kind=affine` profile (level-0 ramp 5, 6, 7, 8 at x=0..3 at
    1024x768).
- **LOD bias and level selection (round 2).** Mesa 7.7 and CiukiOS write
  the same TexCtrl for each GL min filter (Mesa `savage4_set_filter_mode`,
  `savagetex.c` 1120–1152: NEAREST point, LINEAR bilinear, *_MIPMAP_NEAREST
  point/bilinear with EML, *_MIPMAP_LINEAR trilinear with EML; dBias =
  LodBias·32 + 10 at 1371–1380; dMax = levels − 1): only dMax for
  non-mipmapped filters differed (fixed above). RE046-B p. 190–191 gives
  the bias as S4.4, so 10 is +0.625 level (Mesa's comment assumes ×32,
  0.3125, `savagetex.c` 52–55). `kind=mip` (TRILINEAR, level-coded
  texture) read level 3 at all 16 points of 640x480, 800x600 and
  1024x768, where the GL LOD is 3.09, 2.77 and 2.42: the chip selects
  floor(LOD + 0.625) and does not blend (GL+0.625 blended would read
  67/62/57). RE046-B documents the bias, not the level rounding or a blend
  fraction; the measurement decides those. The gate's reference accepts a
  pixel under GL's rule or, as a whole model, under this one
  (`SAVAGE3D_MIP_LOD_BIAS_Q8`, `precision_mip_rule`); the fixture chip
  models it with `savage_mip`. `mip_persp`/`mip_nearest` check it along a falling LOD on
  the next boot; BILINEAR_MIP is assumed to use the same level rule.
- **Sample point and D24 (round 2).** CiukiOS sends Mesa's SUBPIXEL_X
  −0.5 and SUBPIXEL_Y −0.375 (`savagecontext.h` 318–319, `savageCalcViewport`
  `savagestate.c` 696–698), so the chip evaluates attributes 1/8 pixel
  above the reference's centre. RE046-B documents no sample point. The
  D24S8 phase-5 refusal is exactly that (15527 against 124407/8 = 15551).
  The D24 comparison now also accepts the reference word moved to that
  sample point, per triangle plane (`depth24_shift`).
- **Position allowance retired (lead decision, round 2).** The fx-t31
  one-pixel sample-position search is gone: its only evidence was the
  level-2 read. The gate checks the exact pixel centre, with the per-pixel
  step guard (2^24). A refusal now costs about 11 k oracle steps (≈66 ms
  on the T23) instead of ~1 M.
§9 differences, updated:

- Item 3 (fill convention, precision phases never run on the T23): the
  first precision phase ran on img34 and refused because of dMax, not of
  a convention.
- New, high: dMax 15 for non-mipmapped samplers (fixed above).
- New, medium: the LOD bias unit and trilinear blending (modelled from
  RE046-B and the img34 profile; confirmed by `mip_persp`/`mip_nearest`).
- New, low: the D24 comparison ignored the programmed 1/8-pixel Y bias
  (modelled).

## 11. fx-savagefam (2026-11-25): the other chip classes

The Savage3D/MX/IX and the Savage4 family (Savage4, ProSavage, Twister,
ProSavage DDR) now run the upstream Mesa 7.11.2 / Linux 6.1.100 stack as the
X.Org DDX admits them, without this document's SuperSavage probe. Contract,
sources and per-class table: [savage-family-3d.md](savage-family-3d.md). The
facts this document lists for the SuperSavage that differ on those classes:

- **Status and event registers.** The Savage3D series reads STATUS_WORD0
  MM48C00 (`(s & 0x0008ffff) == 0x00080000` idle) and the event tag from
  STATUS_WORD1 MM48C04 (Linux `savage_bci_wait_event_reg`); RE046-B's MM48C64
  "same information" is a Savage4-family register (§3). The Savage4 family keeps
  MM48C60/MM48C64 as the SuperSavage.
- **3D register set and vertex.** Savage3D/MX/IX use the S3D set 0x18-0x38 and
  an 8-dword vertex (no U1/V1); the Savage4 family uses the S4 set as the
  SuperSavage (§1).
- **Bitmap descriptors of the 3D buffers.** TILE_16BPP/TILE_32BPP (2/3) through
  the Savage4, TILE_DEST (1) on ProSavage, Twister, ProSavage DDR and SuperSavage
  (Linux `savage_do_init_bci`; §6 named only the SuperSavage value).
- **Tiled CPU aperture.** MM48C40 offset `>> 5` on the Savage4 family, stride
  field and unshifted offset on the Savage3D series (§6 named `>> 6` for the
  SuperSavage); aperture at the framebuffer BAR + 32 MiB, pitch 0x2000 on the
  Savage3D series.
- **MM48C24 (§5)** stays untouched on every class but the SuperSavage, as in
  every upstream driver.
- **DMA (§8).** Upstream's default is command DMA on the Savage4 family and
  vertex DMA on the Savage3D series; CiukiOS runs the upstream `DmaMode "None"`
  (faked DMA through the PIO owner) on every class (savage-family-3d.md §5, D1).
