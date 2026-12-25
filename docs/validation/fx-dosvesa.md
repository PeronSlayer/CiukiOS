# DOS VBE compatibility

Directive: fx-dosvesa (`docs/directives/fx-dosvesa.md`, in git history).

## Sources and implementation decisions

- [VESA VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2012/readings/hardware/vbe3.pdf),
  functions 00h–0Ah, especially pp. 48–58: scanline units, page bounds,
  retrace variants, DAC reset on every mode set, BGR0 palette records and
  relocatable protected-mode code. Implement these semantics in VM-owned
  memory. Expose VBE 3.0, implement refresh CRTC blocks and pixel-clock
  queries, and retain the relocatable 32-bit Function 0Ah interface. The
  separate 16-bit PMID interface is optional (specification p. 21).
- [DPMI 1.0, 0800h/0801h](https://open-watcom.github.io/open-watcom-1.9/devel/dpmi10.pdf),
  pp. 128–130: a physical device mapping can return an existing virtualized
  region. The guest physical LFB token must resolve only to the calling VM's
  retained buffer, including after Alt+Enter, never to arbitrary host BARs.
- Windows 98 Resource Kit, chapter 28, `wrkc28_3.htm`, “The Virtualization
  Driver”, read from the owner's read-only `build/rskt`: VDD maintains each
  application's device state and restores the correct mode when it resumes.
  This is the Windows 9x V86 model, independent of Windows NT NTVDM.
- Existing [display inventory contract](../design/boot-memory.md),
  [DOS properties](../design/dos-program-properties.md), and
  [firmware recovery investigation](fx-q3vbe.md): preserve panel admission,
  provider ownership, firmware containment and desktop restoration.

## Initial inventory

The ROM is synthesized by `dosvm_vga_vbe.c`; it is shared by real-mode and
DPMI-reflected INT 10h. The initial controller identifies VBE 2.0, with four
legacy modes (101h/103h indexed, 111h/114h RGB565), private low-resolution
120h–133h tuples, and panel-admitted detected 140h–1FFh tuples at
8/15/16/32 bpp. Equivalent tuples are deduplicated. VM-only formats are
window-renderable; fullscreen admission independently requires an exact
native or firmware provider. No invented 1024x768 firmware mode is added.

| Function | Initial behavior, window and fullscreen |
| --- | --- |
| 4F00 | 256/512-byte probe, immutable VM ROM mode list, private memory size |
| 4F01 | Banked/LFB info and masks; zero additional pages; no linear extension fields |
| 4F02/03 | Set/query; preserve-memory flag; retained fullscreen lease; rejects custom refresh |
| 4F04 | Unsupported |
| 4F05 | A0000h 64 KiB window, bank set/get, direct-call ROM entry; rejects linear-mode banking |
| 4F06 | Get fixed pitch/visible height only |
| 4F07 | Get zero; accepts only immediate set of zero |
| 4F08 | Six-bit set/query only |
| 4F09 | Six-bit primary palette set/get only |
| 4F0A | Window thunk and DAC code; display-start entry was a no-op |
| DPMI 0800/0801 | Private token at its exact base, one mapping per nested client |

`dosvm_fullscreen.c` already spans VGA↔VBE mode changes and Alt+Enter.
The SuperSavage provider natively programs four legacy packed tuples;
detected tuples with exact firmware counterparts use the firmware path.
Other BIOS adapters use the contained firmware mode-switch path. Banked
guests use retained RAM and a copy to the real linear framebuffer. Linear
guests can borrow verified visible LFB pages; revocation copies them back
before desktop restoration. These are existing paths, not new hardware
evidence.

## Scope of scanout

In a window, custom scanlines and display starts select a bounded viewport
in retained VM RAM; presentation and capture use the same pitch and origin.
The native-provider fallback revokes borrowed visible pages before copying
that viewport. In physical BIOS full screen, RAM and device offsets stay
identical: scanlines and display starts are programmed through the BIOS,
including offscreen pages, and no viewport copy substitutes for a page flip.
Window retrace requests use the VM refresh clock and bounded scheduler sleeps.
The lead requires physical BIOS passthrough in full screen: use the existing
serialized firmware VM, retained VGA leases and desktop snapshot for VBE
mode sets, scanline, display-start, DAC and palette operations. Copy only
validated kernel buffers to firmware scratch; never forward guest pointers.
Keep offscreen storage at matching hardware offsets, then let BIOS 4F07h
perform the real retrace wait. Hardware triple-buffer/stereo attributes come
from the physical mode's BIOS record, never from the virtual refresh timer.
VBE 2.x BIOSes reject CRTC requests; VBE 3.0 BIOSes receive the validated
59-byte block and perform their own PLL/CRTC programming. Monitor range
checks still apply. No physical tear-free or hardware result is claimed by
host tests.

## Implemented interface

| Service | Window | Physical BIOS full screen |
| --- | --- | --- |
| 00h controller | VBE 3.0, VM-local pointers/token and measured bounded video memory | BIOS version/capabilities; exact, monitor-admitted tuple list; memory clipped to owned aperture |
| 01h mode | Banked + linear layouts, masks, 64 KiB-rounded page counts and linear extension | Same VM ABI; physical double-scan/interlace/triple/stereo flags and maximum pixel clock; pages/flags clipped to BIOS linear page limits and owned memory |
| 02h/03h mode | Clear/preserve; optional validated 59-byte CRTC and virtual cadence | Exact BIOS ID, physical CRTC when BIOS 3.0 supports it; same desktop snapshot across mode switches; rejected sets retain the old image; only reported pages clear |
| 04h state | Opaque bounded state, ES:BX, 64-byte units, requested mask; excludes pixels | Withdraw borrowed pages, restore retained state, reprogram BIOS and replay scanout |
| 05h bank | 64 KiB window A, direct far-call thunk and PM entry | Same guest bank window; dirty pages copy to matching physical LFB offsets |
| 06h scanline | Pixels/bytes set/get/maximum, rounded pitch and full-view bounds | BIOS rounding/results, clipped to VM/device extent; invalid extent rolls back pitch |
| 07h display start | Immediate/wait/scheduled flip and completion query; bounded view | Flush offscreen writes before BIOS flip; actual BIOS retrace and completion query; stereo only with the BIOS capability |
| 08h DAC | Six/eight bits, queried actual width, reset to six at mode set | BIOS width/status and retained shadow agree |
| 09h palette | BGR0 six/eight-bit set/get and virtual retrace wait | BIOS set/wait with private scratch; virtual shadow handles reads, including optional VBE 3.0 readback; absent secondary palette returns 024Fh |
| 0Ah PM | Relocatable near-return thunks; selector-checked palette; dword/fine-pan display-start addressing | Same thunks use the retained BIOS lease, including real palette/display-start retrace |
| 0Bh pixel clock | Virtual clock accepts the requested normalized Hz | BIOS rounds the request for the translated physical mode; BIOS 2.x rejects |
| DPMI 0800h/0801h | Bounded token subregions, repeated-map references, nested-client cleanup | Same stable linear address and retained memory through Alt+Enter; only verified visible pages are borrowed |

Only kernel-private headers changed. The public ABI and SDK are unchanged.
The optional VBE 3.0 16-bit PMID entry is not advertised; the required real-mode
services and the existing 32-bit Function 0Ah table remain available.

## Memory and ownership

The VM keeps the existing 16 MiB video ceiling and pool admission/failure
rules. Its lazy backing covers the larger of the admitted frame inventory
and the BIOS-reported VRAM (bounded by that ceiling). This permits real
multi-page games without inventing installed video memory or raising a
system memory limit. Physical transport retains the stopped desktop's
exact framebuffer base and resource generation, rejects usable E820 RAM,
and separately claims the additional VRAM extent. A claim conflict leaves
only the already-owned framebuffer extent available; controller memory,
page counts and viewport checks use that reduced extent. Every alias is
revoked before the additional claim is released and the desktop is restored.
A VBE probe during native full-screen VGA transfers ownership to the BIOS
provider and reloads the same guest image before returning, so startup-logo
enumeration does not fail against native provider ownership.
Register services pin the fullscreen continuation across firmware sleeps;
the worker, mode switch and Alt+Enter cannot restore another mode mid-call.

## DOS title battery

[dos-vesa.json](../../tests/suites/dos-vesa.json) adds three complete Duke
Nukem 3D recipes: 640x480x8, 800x600x8 and 1024x768x8, on `qemu-t23`.
The fixture validates the existing pins before changing only ScreenMode,
ScreenWidth and ScreenHeight in its private staged DUKE3D.CFG. Sound/input
settings, original packages and canonical images remain untouched. The
screen-key contract comes from 3D Realms' released
[CONFIG.C](https://github.com/videogamepreservation/dukenukem3d/blob/master/source/CONFIG.C).
Each recipe retains sound, gameplay and natural-exit gates and additionally
requires the exact physical VBE scanout dimensions. Existing reviewed
checkpoints still apply: a different SVGA frame cannot silently become a
pass. Runtime execution and any needed checkpoint qualification belong to
the lead. The recipes are not added to `acc-t23` before that qualification.

Host results and exact commands are recorded in
`build/codex/fx-dosvesa-report.md`. No QEMU, hardware, image or release result
is inferred from these tests.

## Cross-review corrections (fx-rfix-vesa)

Research before implementation confirms these decisions:

- [VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2012/readings/hardware/vbe3.pdf),
  pp. 7–8, 15, 40–45, 48 and 54: validate guest state before applying it;
  use the same monitor, BIOS version, timing flag and clock admission for
  retained CRTC replay as for a direct mode request. Verify the actual
  rollback pitch. If it differs or firmware fails, hold the guest for the
  existing ordered desktop return. Restore the DAC mask only on VGA-compatible
  modes; on NonVGA modes reproduce its effect through the firmware palette.
- [SeaBIOS VBE palette service](https://github.com/coreboot/seabios/blob/master/vgasrc/vbe.c)
  calls `stdvga_dac_write` for each entry. Its
  [register helpers](https://github.com/coreboot/seabios/blob/master/vgasrc/stdvgaio.c)
  move the physical DAC cursor. Firmware transactions and worker palette
  replay must invalidate the direct-port cursor cache, including failed calls.
- Windows 98 Resource Kit, chapter 28, `wrkc28_3.htm`, “The Virtualization
  Driver” (owner's read-only `build/rskt`): preserve each application's
  device state and restore its mode when it resumes. Recovery retains VM RAM
  and withdraws physical access before restoring the desktop.

Regression coverage and verification commands belong to
`build/codex/fx-rfix-vesa-report.md`. Host seams model BIOS DAC cursor
mutation, mode-set mask reset, and failed or differently rounded pitch
rollback; they provide no physical timing or hardware evidence.

## Full-screen VESA speed and flicker (2026-11-17)

Trial report: Duke Nukem 3D in VESA 800x600x8 lags and flickers on the S3
SuperSavage/IX trial machine (1024x768 panel, 14.8 MiB usable VRAM). The
evidence is the private trial log of that session (storage lines removed);
the records below are quoted from it.

### Sources

- Duke Nukem 3D's engine source as released by 3D Realms/Ken Silverman,
  [VES2.H](https://github.com/fabiensanglard/vanilla_duke3D/blob/master/SRC/VES2.H)
  and [ENGINE.C](https://github.com/fabiensanglard/vanilla_duke3D/blob/master/SRC/ENGINE.C):
  `setvesa` maps a 4 MiB LFB with DPMI 0800h, `numpages=min(maxpages,8)`
  with `maxpages=NumberOfImagePages+1`, `nextpage` draws page n and calls
  `setvisualpage(n)`. In a VGA-compatible mode (ModeAttributes D5 clear)
  `setvisualpage` runs `qlimitrate` (`in al,3DAh; test al,1; jnz`) and then
  the VBE 2.0 protected-mode display start (4F07h BL=00h, start in dwords);
  `VBE_setPalette` writes 3C8h/3C9h and waits for a horizontal blank
  (`while (inp(0x3da)&1); while (!(inp(0x3da)&1));`) every two entries.
- [VESA VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2012/readings/hardware/vbe3.pdf),
  function 07h: BL=00h sets the start immediately, 80h during vertical
  retrace, 02h/82h schedule an alternate start; 04h reports a scheduled flip.
- Intel SDM Vol. 3A (`docs/design/framebuffer-write-combining.md`) 12.11.3
  (aligned power-of-two variable ranges), 12.11.2.1 (default type),
  Table 12-7 (MTRR/PAT combination); Linux `early_init_intel` PAT erratum
  for the P6 family; Linux Savage DRM `savage_driver_firstopen` (several WC
  MTRRs, `third_party/linux-savage-drm`, v6.1.100); vesafb's power-of-two
  MTRR search (Linux v4.0).
- Windows 9x full-screen VM model (not NT NTVDM): the VDD does not trap the
  display ports of the VM that owns the display and reads the state back when
  that VM loses it (Microsoft Q75008; Windows 95 DDK
  `Enable_Local_Trapping`/`Disable_Local_Trapping`), already the basis of the
  direct VGA profile (`src/kernel/arch/vga_io.h`). A full-screen VM addresses
  the real video memory.
- IBM VGA DAC registers (FreeVGA mirror,
  [colorreg.htm](https://www.cs.jhu.edu/~huang/cs318/fall19/project/specs/freevga/vga/colorreg.htm)):
  3C8h is read/write (write index), the red/green/blue position inside a
  triplet is not readable.

### Cause per symptom

1. **Lag: the guest's LFB was uncached.** `[display] mtrr wc base=e8000000
   size=15532032 result=unsafe-range ranges=0` at every DOS VBE mode set:
   `display.c fullscreen_map` maps the BIOS VRAM extent (0xED0000 bytes) and
   `mtrr.c` accepted at most two power-of-two pairs, so the window stayed UC.
   Every guest store to VRAM and every kernel copy was an uncached bus write.
2. **Lag and flicker: only page 0 was the adapter's.** `dosvm_vbe_direct_enter`
   borrowed `pitch*height` (118 pages at 800x600); BUILD's pages 1-7 lived in
   VM RAM and `dosvm_vbe_flush` copied each dirty page into the UC aperture
   inside every 4F07h, between the game's `qlimitrate` test and the BIOS's
   CRTC write. One frame in eight was drawn straight into UC VRAM, the
   other seven into RAM plus a ~480 KB uncached copy at the flip: uneven
   frame times, and display-start writes that land at an arbitrary point of
   the frame (a start split across the vertical sync shows a wrong page for
   one refresh). `vm_perf_video ... frames=0 flips=0` did not show any of
   this because VBE display starts were not counted.
3. **The VGA port cost.** `perf_port port=03da exits=302 us=216393` and
   `port=03c9 exits=137 us=102103` are not a per-access trap cost: the
   sampled phases `vm_perf_phase cause=vga_io ns=2290/685089/2047/34998/6227`
   put 2.3 us in exit entry and 2 us in the handler, and 685 us after the
   handler, where `dosvm_port_bursts`/`dosvm_vga_dac_burst` retire BUILD's own
   HBLANK and `qlimitrate` polling loops in the monitor's decoder. The handler
   is already the in-kernel one (`dosvm_vga_port`); `path=int vector=fe` in
   `perf_cost` names the window's top-ranked vector, not the I/O path. Still,
   every first IN/OUT of a loop paid a #GP exit and the palette load ran in
   the decoder, in bounded slices, instead of natively.

### Decisions and implementation

- `src/kernel/core/mtrr.c`: up to eight aligned pairs per window (detail in
  the design amendment), a UC-default-only partial prefix when pairs run out,
  `covered=` in the record.
- `src/kernel/vm/dosvm_vga_vbe.c`: a firmware-provider (BIOS) full screen
  borrows the whole VBE extent the guest can address (`vbe_hw_bytes`, at most
  its RAM backing and the provider's mapping, 16 MiB ceiling), so every page
  of a multi-page game is the adapter's and 4F07h programs only the CRTC
  through the BIOS, with no copy in between. The native provider keeps the
  visible-frame lease. Revocation copies the extent back with dword reads.
  Every accepted display start (4F07h 00h/80h/02h/82h, 03h/83h, the PM
  entry, the window's virtual flips) increments `video_starts`, which
  `vm_perf_video flips=` reports.
- `src/kernel/arch/vga_io.h`, `src/kernel/vm/dosvm_fullscreen.c`,
  `src/kernel/vm/dosvm_vga.c`: a third port profile, `linear`, for the owner
  of a VGA-compatible VBE full screen behind the firmware provider: Input
  Status 1 (3BAh/3DAh) and, in 8-bpp modes whose guest and adapter DAC widths
  agree, the DAC (3C6h-3C9h) are the owner's ports. The display worker opens
  it after the first frame once the adapter's DAC equals the model (it
  replays the model's DAC cursor first); it is closed with the DAC read back
  into the model (256 entries, mask, write index; a half-written triplet
  restarts at its index) before any INT 10h service other than 4F07h, the PM
  palette entry, a mode change and the switch away; firmware VBE calls run
  with the ports denied and reopen them at their end. While the owner holds
  the DAC the worker never loads the model into the adapter. A monitor-retired
  access to a granted port goes to the adapter byte for byte. After 32
  read-backs in one session the DAC stays trapped (status only). Records:
  `[dosvm] fullscreen_ports vm= generation= policy=linear status=hardware
  dac=hardware|shadow` at the first grant, and at the return
  `[dosvm] fullscreen_ports ... policy=linear grants= reclaims= dac_readback=`.
- 4F07h with BL=80h/82h keeps the BIOS's own retrace wait; BL=00h stays
  immediate (VBE 3.0) and the guest's own retrace test now precedes the CRTC
  write by a firmware call only. No retrace is synthesised by the kernel.
- No change to the Savage DDX glue or to `display.c`. If the trial still
  shows `result=no-free-range`, the next step is to bound the WC request by
  the PCI BAR in `display.c fullscreen_map` (owned by fx-q3lease): one 16 MiB
  pair would then cover the window.

### Host evidence

`tests/host/mtrr_test.c` (`odd_aperture_tests`: the trial geometry needs six
pairs, the padded BAR case, a UC-default partial prefix, refusal with a WB
default or a BIOS pair inside the frame, the runtime replan and slot
restoration; it fails on the previous planner) and
`tests/host/dosvm_dosvesa_test.inc` (`vesa_linear_lease`: 800x600x8 BUILD page
cycle over the whole borrowed extent with no copy inside 4F07h, seven flips
counted through INT 10h and the PM gateway, the linear bitmap, a guest DAC
write the worker keeps, monitor pass-through, read-back before INT 10h
1015h, regrant, read-back at the switch away and reload at re-entry; it fails
on the previous lease at its first check). Commands and figures:
`build/codex/fx-dosvesa-report.md`. No QEMU, image or hardware result is
claimed.

## Lead checkpoint qualification (2026-12-23)

The first runtime execution of `dos-vesa` on image `3d1e65c7` (source
`a4446a3dd`) reached gameplay in all three modes. The game frames were
correct: E1L1 start, full status bar, `vbe_scanout` at the requested size.
Each case still failed at `gameplay`, because the runner compared the SVGA
frame with the mode 13h checkpoint of `calibration.single`. That region,
`[32, 352, 416, 46]`, covers the status bar of a 640x400 mode 13h frame. In
the SVGA frames it lands on the 3D view.

Each SVGA recipe now has its own reviewed checkpoint, stored in
`calibration.svga` in `tests/dos-titles/games20.json` and keyed by mode.
`dos_games.gameplay_checkpoint` picks it, and a case whose mode has no
checkpoint is not run (`gameplay_calibration_pending: duke3d/svga-WxH`).
Every region covers the status bar at level start: health 100, armour 0,
pistol 48/200 with the weapon list, and ammunition 48. Those values do not
change before the first input. The lead reviewed each captured frame:

| Mode | Run | Region | SHA-256 of region |
| --- | --- | --- | --- |
| 640x480 | `350abccc` | `[32, 408, 416, 64]` | `dbfa5f2a024a0ec5b5f1c467b46199a5a3162f89f1e4e48953c818dd9933fb17` |
| 800x600 | `138cc176` | `[40, 510, 520, 80]` | `053c89c835f7b005a99491dd24bb58343c0b7c999b9db13308681be243af7bc0` |
| 1024x768 | `add03bce` | `[52, 652, 666, 102]` | `f09469bbb17a60105f1d44568806c15b8e75cb8bd03bbe22a450562220de6dc6` |

The hashes use the runner's `read_ppm` and `screen_hash`. The
`delivered-audio` and `dpmi-host` checks of these runs had nothing to measure,
because `play`, `quit` and `cleanup` never ran after the checkpoint step
failed. They are qualified by the next complete run.
