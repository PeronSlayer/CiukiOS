# DOS VBE page flips through the 4F0Ah protected-mode table

Directive: fx-dosvesa2 (`docs/directives/fx-dosvesa2.md`, in git history). Follows
[fx-dosvesa](fx-dosvesa.md).

## Evidence

The record is the real-hardware session of image 47aafe067: Duke Nukem 3D at
800x600x8, VESA, with fx-dosvesa merged. Only targeted greps were run on it.

- Mode set: `4F02h BX=4103h` (linear framebuffer), then `4F03h` and `4F01h`
  through the firmware. `vbe_scanout ... 800x600 bpp=8 bytes=4194304`, and
  `vbe_map ... bytes=4194303`, the `GetPtrToLFB` limit `(4096*1024)-1`.
  `fullscreen_ports ... policy=linear status=hardware dac=hardware`.
- `vm_perf_video ... flips=0` in every window. No `fullscreen_exec fn=4f07`
  appears, and no `4F0Ah` call reaches the firmware: it is answered by the
  VM's ROM.
- In every play window, `vm_perf_vector` has
  `path=pm vector=10 ax=c14f calls=N` and `path=bios vector=10 ax=c14f
  calls=N` with the same N, about 150-215 per 5 s, which is the frame rate.
  It also has `path=pm vector=31 ax=0302` with N plus the other reflections.
  The fx-dosvesa PM display-start entry (`MOV AX,C14Fh; INT 10h`) therefore
  ran once per frame. Its protected-mode INT 10h was reflected to the
  real-mode BIOS by the client, DOS/4GW, through DPMI 0302h. There the
  private AX=C14Fh is an unknown function. The host's default PM INT 10h
  handler, `dpmi_dos_int10`, the only place that knew C14Fh, never ran.
- With 11 play windows, n=12..22:
  - 21,273 #GP exits per window.
  - The monitor spends about 1.1 s in each 5 s window.
  - `vga_io`: 347 exits per window, 172 ms (03C9h about 700 us per exit,
    03DAh about 370 us per exit).
  - `io`: 7,356 exits, 286 ms. These are the OPL3 ports 220h-223h.
  - `timer`: 3,843 exits, 269 ms.
  - `pm_flags`, the client's CLI/STI: 3,886 exits, 34 ms.
  - `switch`: 1,777. `pm_int`: 1,322. `rm_int`: 899.
  - INT 33h AX=0003h: about 980 calls per window, served by the fast path.

## The game's own sequence

The source is [BUILD VES2.H and ENGINE.C, as released by Ken
Silverman](https://github.com/fabiensanglard/vanilla_duke3D/tree/master/SRC).
The same VES2.H is used by Duke Nukem 3D, Shadow Warrior and Blood.

- `setvesa()`:
  - Calls `4F01h`, then `4F02h` with the LFB bit when ModeAttributes bit 7 is
    set.
  - `vgacompatible` is the inverse of ModeAttributes bit 5.
  - Calls `4F0Ah BL=0` through DPMI 0300h. When it succeeds, it stores
    `setactiveentry`, `setvisualentry` and `setpaletteentry` as linear
    addresses in the ROM table (`ES*16+DI+offset`). These entries are called
    in place with a near `call dword ptr [...]`.
  - `maxpages=min(NumberOfImagePages+1,64)`. With more than one page,
    `buffermode=0`: the game draws straight into
    `activepagelookup[i]=LFB+i*bytesperline*yres`.
- ENGINE.C `setgamemode()` sets `numpages=min(maxpages,8)`. `nextpage()`
  calls `setvisualpage(activepage)`, then `activepage++` modulo `numpages`,
  then `setactivepage`.
- `setvisualpage()`, VGA-compatible case:
  - `qlimitrate()` polls 3DAh until bit 0 is clear (display active).
  - It then calls `vesasetvisual(0x4f07, 0, i>>2, i>>18)`, with
    `i=imageSize*page`. That is EAX=4F07h, EBX=0, ECX=start/4 and
    EDX=start>>18, on the PM entry.
  - On a non-VGA-compatible mode it passes BL=80h instead.
  - Only when `4F0Ah` fails does it issue `INT 10h 4F07h` with pixel
    coordinates through DPMI 0300h.
- `VBE_setPalette()`: on a VGA-compatible mode, VBE below 2.0 or `vidoption`
  other than 1, it writes 3C8h/3C9h directly. For every two entries it waits
  for 3DAh bit 0 to fall and rise. Otherwise it uses the PM palette entry or
  `4F09h`.

On this machine the entries were the PM path. The display start therefore
stayed at page 0 while the game cycled through 8 pages. The panel showed page
0 only, while the game was redrawing it once every 8 frames. Sprites, drawn
last, appeared and disappeared (the flicker), and the picture changed at
about 1/8 of the game's frame rate (the lag).

## Sources and decisions

1. **VBE PM entries must not re-enter INT 10h.**
   - Source: [VESA VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2012/readings/hardware/vbe3.pdf),
     Function 0Ah, pp. 56-58, and Function 07h, pp. 50-51.
   - The PM code "can either be copied into local 32-bit memory space or
     can be executed from ROM". It must be relocatable, must end with a near
     RET, and must be 32-bit code. It may destroy registers other than ESI,
     EBP, DS and SS.
   - Function 07h's 32-bit DX:CX is "the value that would be programmed
     into the standard VGA CRTC start address register", with the fine-pan
     bits in DX[15:14] for VBE 3.0.
   - A real ROM's entries program the adapter directly. They never depend
     on the caller's interrupt vectors.
2. **DOS/4GW hooks protected-mode INT 10h and does not translate VESA.**
   - Source: [Open Watcom Programmer's Guide](https://open-watcom.github.io/open-watcom-1.9/pguide.html),
     DOS/4GW, "6d. VESA support": "While DOS/4GW automatically handles most
     INT 10h functions so that you can issue them from protected mode, it
     does not translate the INT 10h VESA extensions."
   - The hardware record shows that it passes such calls to real mode
     (0302h).
   - [DPMI 0.9](https://www.phatcode.net/res/262/files/dpmi09.html),
     functions 0204h/0205h and 0300h-0302h: a client owns its PM vectors and
     its reflections, so no host-side INT 10h handling can be relied on.
3. **Decision: each PM entry far-calls a host stub.**
   - The entries are `PUSH EAX; CALL FAR 1FFFh:127h|128h|129h; POP EAX; RET`.
     They call the HLT stubs `DPMI_PM_VBE_WINDOW`, `DPMI_PM_VBE_START` and
     `DPMI_PM_VBE_PALETTE`, in the VM's host code segment.
   - This is the same unforgeable mechanism as the existing
     `DPMI_PM_MSDOS` and `DPMI_PM_SAVE` entries. The absolute far call
     keeps the code relocatable, whether run in place or copied.
   - The monitor pops the 32-bit far return. The ROM code is 32-bit
     whatever the client's default width.
   - The monitor then runs the same services as before:
     - `dosvm_vbe_pm_start` (VBE flush, then firmware `4F07h` with the
       game's BL, counted in `video_starts`/`flips=`);
     - `dosvm_vbe_pm_palette`;
     - for the window entry, the real-mode `4F05h` path.
   - The private AX=C14Fh/C24Fh INT 10h codes are removed. They are
     reachable only by clients that do not hook INT 10h, which is the
     defect's whole class.
   - The new entries cover the full screen on firmware, the full screen on
     a native provider and the window, because all of them use these
     services.
4. **The full-screen owner keeps its DAC and Input Status 1.**
   - Sources: Windows 98 VDD model as in fx-dosvesa. Microsoft
     [KB Q75008](https://techshelps.github.io/MSDN/KB/Source/win16ddk/q75008.htm):
     the VDD disables display port trapping once a VM's state is
     established, and a full-screen VM is given the hardware.
     [Windows 95 DDK, mini-VDD ENABLE_TRAPS/DISABLE_TRAPS](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S28AF.HTM).
   - `dosvm_vga_bios` took both ports back before every INT 10h but 4F07h.
     After 32 such reclaims, `FS_LINEAR_DAC_RECLAIMS`, the session kept
     03C9h/03DAh trapped. The reflected C14Fh caused one reclaim per frame,
     and so would any real-mode bank switch (`4F05h`) or mode query.
   - Decision: reclaim only before a service that reads or writes the DAC
     or sets a mode. These services keep the profile: `4F00h`, `4F01h`,
     `4F03h`, `4F05h`, `4F06h`, `4F07h`, `4F0Ah`, `4F0Bh`, `4F15h`, and
     AH=02h, 03h and 0Fh. Every other service, including palette, DAC,
     save/restore and mode set, still reads the DAC back first.
5. **No pixel oracle.** The tests check the display start, the flip count,
   the port profile and the DAC contents. They follow the driver method.

## Exit breakdown and what changes

| Source per play window (5 s) | Exits | Monitor time | After the fix |
| --- | --- | --- | --- |
| Reflected flip: PM INT 10h, DOS/4GW 0302h, RM INT FEh, return, 2 switches | about 150 x 5 | about 25-40 ms | 1 stub exit per flip, plus the firmware `4F07h` |
| Linear-profile reclaim per flip, then 03C9h/03DAh trapped | 347 `vga_io` | 172 ms | DAC and status direct; a burst no longer spins in the monitor |
| OPL3 220h-223h (FM music) | 7,356 | 286 ms | unchanged: the data writes carry the synthesis time |
| Timer | 3,843 | 269 ms | unchanged |
| PM CLI/STI (`pm_flags`, PVI refusals `if_on`/`recovery`) | 3,886 | 34 ms | unchanged: under 1 % CPU, a separate V86/DPMI change |
| INT 33h AX=0003h | about 980 calls | fast path | unchanged |

Not changed: Build's `GetPtrToLFB` asks DPMI 0009h for DPL 0 access rights
(`dpmi fail fn=0009 cx=8092`). The game ignores the result and addresses
the LFB through its flat DS, so the refusal is harmless.

## Tests

The regressions fail on the old code (verified by restoring the old
behaviour files):

- `tests/host/test_dosvesa_pm.py`: the ROM bytes contain no `CD 10`, and
  every entry is a far call to the host-code selector and stub offsets read
  from `dpmi_internal.h`. Old code:
  `AssertionError: a VBE PM entry still issues INT 10h`.
- `dosvm_vbe_window_test.inc`, on the CPU model with the production
  monitor. A 32-bit client hooks PM INT 10h (count and IRETD). BUILD's
  `setvisualpage` registers (EAX=4F07h, EBX=0, ECX=start>>2 with all 32
  bits, EDX=start>>18) and the window entry (EAX=4F05h) are called in place.
  The display start, the flip count and the bank must change, and the hook
  must not run. Old code: `FAIL 247`, the hook ran.
- `dosvm_dosvesa_test.inc` `vesa_linear_lease`, with the full-screen fake
  adapter. While the owner holds the linear profile, a PM display start,
  `4F03h`, `4F01h`, `4F05h`, `0Fh` and `03h` keep the profile, with no
  reclaim. `1015h` still reads the DAC back. Old code: `FAIL 279`.
