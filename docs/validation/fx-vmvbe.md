# VirtualBox VBE loader admission

Research checked on 2026-12-17 before implementation. This record concerns
host instruction tests; the lead supplies VM boot and install evidence.

Primary sources:

- Oracle VirtualBox `VBox-7.2`, pinned at
  [`a6196b10ba0443c571be8333d08a077c3e665bb5`](https://github.com/VirtualBox/virtualbox/tree/a6196b10ba0443c571be8333d08a077c3e665bb5),
  whose `Version.kmk` says 7.2.25 (development after 7.2.24):
  [BIOS/vbe.c](https://github.com/VirtualBox/virtualbox/blob/a6196b10ba0443c571be8333d08a077c3e665bb5/src/VBox/Devices/Graphics/BIOS/vbe.c),
  [BIOS/vberom.asm](https://github.com/VirtualBox/virtualbox/blob/a6196b10ba0443c571be8333d08a077c3e665bb5/src/VBox/Devices/Graphics/BIOS/vberom.asm),
  [BIOS/vbetables-gen.c](https://github.com/VirtualBox/virtualbox/blob/a6196b10ba0443c571be8333d08a077c3e665bb5/src/VBox/Devices/Graphics/BIOS/vbetables-gen.c),
  [DevVGA.cpp](https://github.com/VirtualBox/virtualbox/blob/a6196b10ba0443c571be8333d08a077c3e665bb5/src/VBox/Devices/Graphics/DevVGA.cpp),
  [DevVGA-SVGA.cpp](https://github.com/VirtualBox/virtualbox/blob/a6196b10ba0443c571be8333d08a077c3e665bb5/src/VBox/Devices/Graphics/DevVGA-SVGA.cpp).
  `4F00h` reports VBE 2.0. The generator supplies 36 modes; three planar
  modes have four planes, the other 33 have one plane, attributes 009Bh,
  packed/direct memory models and normal VBE 2.0 pitch/masks. The device
  adjusts image-page counts for VRAM; 32 MiB admits all 36. Ciuki's packed
  DOS inventory exports 33, matching the reported capture count. The three
  planar refusals plus twelve failed desktop sets (three resolutions times
  four depths) explain the fifteen old `L:VBE_SKIP` lines. `4F01h` updates
  the LFB base from the PCI mapping. VMSVGA shares this VGA BIOS path.
  Crucially `vbe_biosfn_set_mode` masks BX to 01FFh before storing it in
  the BDA, and `vbe_biosfn_return_current_mode` returns that BDA word without
  reconstructing D14 from DISPI. Thus a successful linear set of 4144h
  reads back as 0144h. No mode-info field explains this refusal.
- [VESA VBE Core 3.0, September 16, 1998](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
  functions 01h/02h/03h: VBE 2.0 uses the original pitch and mask fields;
  the separate linear fields start in 3.0. Function 03h specifies D14 as
  the framebuffer model. VirtualBox's omission is a firmware deviation.
- Linux v6.12:
  [boot/video-vesa.c](https://github.com/torvalds/linux/blob/v6.12/arch/x86/boot/video-vesa.c),
  [vesafb.c](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/vesafb.c),
  [sysfb_simplefb.c](https://github.com/torvalds/linux/blob/v6.12/drivers/firmware/sysfb_simplefb.c).
  Boot admits supported colour graphics LFB modes, memory model 4/6,
  one plane; it requests D14 via 4F02h and checks AX without requiring a
  4F03h flag echo. The framebuffer consumers use the exported pitch, base
  and colour layout, rather than asking firmware to set a mode again.
- [SeaBIOS rel-1.16.3 vbe.c](https://github.com/coreboot/seabios/blob/rel-1.16.3/vgasrc/vbe.c)
  and [bochsvga.c](https://github.com/coreboot/seabios/blob/rel-1.16.3/vgasrc/bochsvga.c):
  mode information supplies both layouts, and 4F03h returns the saved VBE
  mode with its flags. This path does not need the VirtualBox exception.
- Owner's read-only Windows 98 Resource Kit, chapter 24
  (`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc24_4.htm`, display
  troubleshooting), and chapter 27 (`wrkc27_2.htm`, Configuration Manager
  services): Windows uses a display driver, can call the VESA BIOS through
  protected-mode services, and offers the standard VGA 640x480/16-colour
  driver for recovery. These sources do not publish a 4F01h field predicate
  or demonstrate a generic Windows 98 VBE boot driver; no such behaviour
  is inferred from them. Windows 98 protected-mode display recovery is
  distinct from NT's display/NTVDM architecture.
- The independent Windows 9x VESA display driver
  [VMDisp9x `vxd_vesa.c`, commit `4bf7e8a170efae9dd85d73287cf2b2b75b54265d`](https://github.com/JHRobotics/vmdisp9x/blob/4bf7e8a170efae9dd85d73287cf2b2b75b54265d/vxd_vesa.c),
  `VESA_init_hw` and its mode-set path: requires supported colour graphics
  LFB attributes, reads the VBE 2.0 pitch/base, requests D14 via 4F02h and
  accepts the AX success status without a 4F03h flag echo. It uses Windows
  9x VMM services (`Begin_Nest_V86_Exec`/`Exec_Int` or `Exec_VxD_Int`). This
  is an explicit Windows 98-compatible VBE implementation comparison,
  not a claim that Microsoft shipped this third-party driver in 1998.

Repository comparison and implementation decisions:

- Keep the required D14 readback on other firmware. Admit its omission only
  for the exact copied VirtualBox OEM signature, VBE 2.0 and OEM
  software revision 3. Require a successful linear 4F02h, matching mode ID,
  full layout revalidation and unchanged geometry/pitch/masks/base. Apply
  the same narrowly identified deviation in the kernel's VESA transaction.
- Preserve existing ranking and real-hardware layout/address/VRAM checks.
  Report the failed BIOS function or mode-info field and its actual value
  for every refused query/validation/set/readback/revalidation/palette call.
- `fbdev_init` intentionally succeeds without publishing a framebuffer on
  a text handoff. The subsequent `fbdev_windowed_start` previously ignored
  all linear inventory entries, so Setup's display open could fail with
  ENODEV even when the kernel could set an LFB. Extend this existing boot
  activation point to try validated linear modes through the serialized
  firmware driver and framebuffer transaction before Setup starts. Keep
  Safe Mode policy and the existing banked path.

Exact test commands, results, limitations and lead reruns are recorded in
`build/codex/vmvbe-report.md`.

## Serial records and fixed loader budget

`L:VBE_SKIP field=00004f03 value=00000144` means that 4F03h successfully
returned BX=0144h, which is the failing D14 check on a non-exempt BIOS.
The exception retains both AX success checks and exact mode identity.
Values are hexadecimal. `4F01h`/`4F02h`/`4F09h` values are the actual AX
status, saved before the palette helper restores its caller's registers.
Other field numbers below 100h are byte offsets in the ModeInfoBlock:

| Field | Meaning | Value |
| --- | --- | --- |
| 00 | ModeAttributes | Full word |
| 02, 04, 06, 08 | Window A attributes, granularity, size, segment | Byte or word as defined by VBE |
| 10, 32 | BytesPerScanLine, LinBytesPerScanLine | Word |
| 12, 14 | XResolution, YResolution | Word |
| 18, 19, 1B | NumberOfPlanes, BitsPerPixel, MemoryModel | Byte |
| 1F..25, 36..3C | RGB/reserved mask size/position pair | Low byte=size, high byte=position |
| 28 | PhysBasePtr | Dword |
| 1012 | Controller TotalMemory | Word, 64 KiB units |

A changed byte in the post-set layout reports its exact offset and new
byte value. UART writes retain the existing finite budget and timeout.
The host executor observes the real assembled UART output, not a C logger
substitute.

To retain the 48-sector image and its existing 512-byte minimum margin,
CPU/video scalars reuse `hw_line`: CPUID writes its values before the
hardware-profile parser runs; that parser is finished before video; every
video scalar is assigned before use. The CRC-32 wrapper delegates its
identical update loop to `rz_crc_step`, preserving SI/CX/EDX; the assembled
test checks the IEEE `123456789` vector. Ranking uses a geometry table with
the same numeric scores; Safe Mode reverses only 1024 and 640. Two removed
overflow branches followed multiplication of unsigned 16-bit pitch/height
(maximum product FFFE0001h, which fits in 32 bits). The RGB-width guard
already limits shifts to eight bits, so its unreachable 32-bit mask case
was removed. No address, geometry, VRAM or mask-overlap check was relaxed.
Current headroom is 551 bytes for the beta title and 519 for the longest
tested release title; the original size, capability/trailer and budget
assertions pass unchanged.

## Round 2 recovery corrections

The review of `0a82ed859` identified three kernel recovery defects. The
loader changes above remain intact. Rechecked the pinned Oracle set/current
mode implementations, generated mode fields and VRAM adjustment, Linux v6.12
boot/vesafb/sysfb consumers, SeaBIOS rel-1.16.3 VBE/Bochs paths, VMDisp9x and
the Resource Kit passages cited above.

[VBE Core 3.0, function 01h](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf)
defines pitch independently of visible width; the mapping must cover pitch
times height and the physical base offset. Linux's
[sysfb consumer](https://github.com/torvalds/linux/blob/v6.12/drivers/firmware/sysfb_simplefb.c)
checks that extent against reported VRAM. A full VRAM mapping is unnecessary.
Ciuki now shares the existing mode-change capacity calculation with late
recovery: the largest retained validated mode (plus any eligible cached native
capacity), rounded with an extra page for a nonaligned physical base. This
reserves virtual address space; commit still claims and maps only the live
validated frame. A recovery into 1024x768 therefore leaves room for a later
1600x1200 firmware mode without requiring native-driver growth.

Reserve that capacity before the first firmware mode-set attempt. Later
candidates, including smaller visible modes with larger padded pitches, do
not allocate a replacement window. Track actual set attempts separately from
broker preparation. All unsuccessful exits after an attempted set reach the
existing `biosvm_video_text` restoration transaction; allocation/preparation
failures before any attempt leave text untouched. Failed mapping/activation
claims retain Round 1's quarantine policy. The Resource Kit's VGA recovery
guidance supports retaining this fallback, rather than publishing an
unmapped graphical mode.

Retry the retained named mode before the default ranking. Parse the same
bounded `mode=0xHHHH` tokens as `ciukldr/menu.inc` (four case-insensitive hex
digits, value at most 3FFFh, space/CR/LF boundaries, last valid value wins).
The preferred mode must still be a supported linear format; 15 bpp remains
DOS-only. A failed named mode is tried once, followed by the unchanged
default ranking. Named resolutions outside the defaults are eligible. The
existing `fbdev_windowed_start` Safe Mode guard suppresses all late graphical
recovery, including named modes.

Host regressions exercise the later large-mode transaction on a firmware-only
adapter, padded-pitch retries with an allocator that rejects calls after a
set, all-candidate failure with text restoration, initial allocation failure,
named/default ordering, exact option boundaries and Safe Mode. Commands and
results are appended in the report's Round 2 section.
