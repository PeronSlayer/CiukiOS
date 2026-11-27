# fx-t30-dosvga: the full-screen DOS VM owns the VGA directly

Research and host evidence from 2026-11-07 (worktree `wt/fx-t30-dosvga`
from `wt/beta-img30`, `d0f866e1d`). Host evidence only: the T23 figures
below are the lead's trial logs, read in place; the next trial decides.

## 1. Evidence (T23 img30, hardware image `18cc885e`)

Duke Nukem 3D enters a VGA full screen through the video BIOS:
`[display] fullscreen=1 mode=19 desktop_mode=280 provider=firmware-video`
(the native SuperSavage provider refuses the panel: `refusal=active-lcd`).
In that full screen the VM still exits on every VGA port cycle. Window
`n=176` (5 s), `vm_perf` records of `gen=8802`:

| Record | Figure | Reading |
| --- | --- | --- |
| `vm_perf_vga fullscreen=1 vbe=0 exits=125096 us=971009` | 125k exits, 0.97 s | one fifth of the window in VGA exits |
| `vm_perf_port rank=1 port=03c4 exits=117176 us=908952` | 7.8 us each | `OUT DX,AX` to the sequencer index (SR02 map mask, one plane per column of the planar renderer) |
| `vm_perf_port rank=2 port=03ce exits=7128 us=53378` | 7.5 us each | graphics controller index/data words |
| `vm_perf_phase cause=vga_io exits=15296/307/44 ns=1000/2531/2047/63/2638` | entry route | one exit in eight sampled: 15296 on the trap-entry route, 307 lean, 44 ordinary; 8.3 us entry+dispatch+handler+tail+return |
| `vm_perf_share guest_permille=495 monitor_permille=314 off_cpu_us=949890` | | the guest has half the window |
| `vm_perf_exits gp=139978 pf=0` | | no aperture faults: A000h is already mapped to the adapter |

Every other cause is two orders of magnitude smaller (`pm_flags` 2532,
`io` 6140 at 21 us for the OPL ports, `timer` 4275). The 3C4h exit is
already on the cheapest route the monitor has; its 8 us is the Pentium
III's `#GP` round trip (ring transition, trap entry, IRQ-off handler with
two `outb`, VME return), not the handler. Only an access that does not
exit removes it.

### Why the earlier fixes did not hold

| Change | What it did | Why Duke still lagged |
| --- | --- | --- |
| fx-dosvga (img19) | VGA register shadow with exact AC flip-flop and DAC cursors; only the read-only aliases 3CAh/3CCh untrapped | every other port exited; the shadow was designed for exactness, not for the owner's hot path |
| fx-claude-dosperf (img24) | 3C5h/3CFh data ports direct while the shadow index is standard (DOOM's `OUT DX,AL`) | Duke writes `OUT DX,AX` to 3C4h: the index byte's bitmap bit is set, so the whole word traps (Intel SDM Vol. 1 19.5.2 checks every byte) |
| fx-25-duke3c4 (img25) | the standard word write retired on the trap-entry route through the same physical handler | still an exit; the modelled saving was 0.34 us of 8 us per exit, and img30 shows it on that route at 7.8 us |
| fx-claude-exitcost, fx-t26 `dos` (img26/img27) | the lean/entry routes were refused by a lost INT 16h observer (`reason=idle`); fixed | the routes are taken now (`15296/307/44`), the exit itself remains |
| f3-32 native SuperSavage provider | native mode switch without the BIOS | refused on this panel (`active-lcd`), so every trial ran the firmware path, whose return is a BIOS mode set |

None of them changed the number of exits in a full screen; they made each
exit cheaper, with a floor the hardware sets. The Windows 98 answer is
different in kind: the VM that owns the display is not trapped at all.

## 2. Sources

- [Microsoft Q75008, Virtual Display Device I/O Trapping](https://jeffpar.github.io/kbarchive/kb/075/Q75008/):
  the VDD "must maintain a data structure" of the register values for the
  VMs that do not own the display, "do not trap the I/O ports when the VM
  that owns the display is running", "turn on trapping and disable access
  to memory when the VM that owns the display loses control", and
  "restore the entire state and disable trapping when the VM touches I/O
  ports or memory". The state is read back from the adapter where it can
  be, with the few exceptions that cannot be read (the article names the
  simulated VRTC bit). Windows 3.x/9x enhanced-mode VDD lineage, not NT's
  NTVDM.
- [Windows 95 DDK, Install_IO_Handler](https://dos-help.soulsphere.org/vdag31qh.hlp/Install_IO_Handler.html)
  and [Enable_Global_Trapping](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S31F3.HTM),
  [Disable_Global_Trapping](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S31F1.HTM),
  with `Enable_Local_Trapping`/`Disable_Local_Trapping` (VM handle in EBX,
  port in EDX): "the VMM sets the appropriate bit in the I/O permission
  map (IOPM) and registers the procedure"; "a virtual machine can disable
  trapping of a port for every or for specific virtual machines by using
  the Disable_Global_Trapping and Disable_Local_Trapping services". That
  is the per-VM I/O permission bitmap this change drives.
- [Windows 95 DDK, VDD_Get_ModTime](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2830.HTM)
  and [About Virtual Display Device](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2812.HTM):
  the Main VDD "contains all virtual device functionality for standard VGA
  compatible devices"; a mini-VDD adds what the chipset needs. The
  modification time is video activity evidence, not an ownership service;
  nothing in it changes the trapping model above.
- Intel SDM Vol. 1 19.5.2 and Vol. 3A 20.2.7 (the editions the repository
  already cites, [253669 Vol. 3B](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf)):
  in virtual-8086 mode every IN/OUT/INS/OUTS consults the TSS I/O
  permission bit map whatever IOPL says; a word or doubleword access is
  permitted only when the bits of all its bytes are clear. Hence a word
  write to an index port passes only with the index and the data bits
  both clear, and the bitmap is the one instrument of ownership.
- [S3 Savage4 register reference RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  sections 2.2-2.6: the sequencer/GC index/data pairs, SR08h unlock,
  SR09h-SR1Fh and CR38h/CR39h extensions, the AC flip-flop reset by a
  status read, the DAC's write index readback. Shared-register reference
  for the audit table; the mobile SuperSavage's extension restore is the
  native provider's concern, which keeps the filtered profile.
- [Windows 95 DDK, ENABLE_TRAPS (Function 13) / DISABLE_TRAPS](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S28AF.HTM)
  and [PRE_HIRES_SAVE_RESTORE (Function 39)](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S28BD.HTM):
  "The Main VDD only traps these ports when a 4 plane VGA application is
  running" (the chipset's BLTer and extended ports, during a mode change
  too); the S3 example mini-VDD dispatches the save/restore hook "to the
  exact same routine as PRE_HIRES_TO_VGA"; "Save everything that you
  use." The mini-VDD, not the Main VDD, owns the chipset's extension
  state across a switch: the SR guard above is that role.
- [X.Org xf86-video-savage `savage_driver.c`](https://ftp.kaist.ac.kr/NetBSD/NetBSD-release-10/xsrc/external/mit/xf86-video-savage/dist/src/savage_driver.c)
  (NetBSD mirror; the freedesktop host refuses automated fetches):
  `SavageSave` unlocks with `VGAOUT8(0x3c4, 0x08); ... VGAOUT8(0x3c5, 0x06)`
  and saves SR08h, SR0Eh, SR0Fh, SR10h, SR11h, SR12h, SR13h, SR15h, SR18h,
  SR1Bh, SR29h, SR30h and SR54h-SR5Bh (mobile); `SavageWriteMode` restores
  them and the CRTC keys `CR38h=48h`, `CR39h=A0h`. The guard's row list.
- `src/kernel/drivers/video/s3savage/savage2d.c` (init: `saved38`,
  `saved39`, `saved_sr08`, `saved40` read back from the adapter) and
  `supersavage_mode.c` (`sr_regs`: SR58h-SR5Ah status, SR5Bh bit 0): the
  real return path adopts the keys it finds.
- VBE 2.0 function 04h (save/restore state, CX bits 0-3: hardware, BIOS
  data, DAC, register state): img30's entry calls `4F04h DL=00h/01h`
  (lines 765-779) and the return `4F04h DL=02h` (line 1445).
- IBM VGA Technical Reference (register addresses 3B4h-3DAh), as the
  repository's `vga_hardware.c` already applies it: the internal palette
  reads back only with the Palette Address Source clear; 3C0h returns the
  attribute address in both flip-flop states and hides the state.
- Local: `docs/validation/fx-dosvga.md`, `fx-25-duke3c4.md`,
  `fx-war2ret.md`, `fx-egablank.md`, `build/codex/fx-claude-exitcost.md`,
  `build/codex/fx-t26-dos.md` (the earlier attempts above).

## 3. What the code did (checked against the sources)

- `arch/vga_io.h`: `arch_vga_bitmap(bitmap,true)` opened only 3C5h, 3CAh,
  3CCh, 3CFh; `arch_vga_extension_bitmap` re-denied the data ports when
  the shadow index was an extension; `arch_vga_status_bitmap` re-denied
  3BAh/3DAh (fx-war2ret). The index ports 3C4h/3CEh were always denied.
- `dosvm_fullscreen.c`: `dosvm_fullscreen_switch` applied that policy at
  every task switch; every trapped cycle went through
  `dosvm_fullscreen_port`, which updated the shadow and forwarded the
  standard cycle to the adapter; the switch away captured the planes only
  (`vga_hardware_capture_shadow`), the registers being assumed equal to
  the shadow. The aperture A0000h-BFFFFh was already mapped to the
  adapter while the VM owned it (`map_aperture`, PTE D bits for the
  dirty pages).
- `vga_hardware.c` already had the non-shadow capture
  (`vga_hardware_capture_pages`, `read_registers(shadow=false)`): indexes
  from 3C4h/3CEh/3D4h, the attribute address and flip-flop through
  `vga_attr_address`, the DAC write index from 3C8h and the 256 entries
  through 3C7h/3C9h, misc from 3CCh. Native providers used it; the DOS
  owner did not.

## 4. Decision and implementation

Two profiles, chosen per lease and recorded (`[dosvm] fullscreen_ports`):

- **direct** (the firmware-video provider, the T23 panel's only path): the
  owner holds the hot VGA registers and the aperture; nothing is shadowed
  while it runs; the switch away reads the adapter back with
  `vga_hardware_capture_pages` (registers, DAC, the written planes);
  `dosvm_fullscreen_model_begin` (a guest INT 10h served by the synthetic
  VGA BIOS) reads the registers back the same way before the service
  runs (`vga_hardware_capture_owner`, the 256 DAC entries only for
  AX=1015h/1017h/101Bh, which return or derive from them; a setting
  service writes only what it changed). The CRTC pair 3B4h/3B5h/3D4h/3D5h
  stays trapped through the shadow in this profile too (review 2, lead
  decision): the img30 per-port totals (3C4h 214499, 3CEh 7128, 3DAh 103,
  3C9h 48, the CRTC never ranked) make that free, and it keeps S3's
  CR38h/CR39h unlocks and the CR extension space (CR31h, CR3Ah, CR40h,
  CR58h, CR66h-CR6Bh) out of the guest's reach. The sequencer space is
  direct because 3C4h is the hot port; the S3 extensions a guest could
  unlock there (SR08h=06h) are guarded: see "Return path" below.
- **filtered** (a native provider's lease): the policy before this change,
  unchanged, including the exact shadow cursors and
  `vga_hardware_capture_shadow`. The native provider's restore list covers
  a specific register set (`cr31 cr3a cr58 cr66 cr67 cr69 panel sr12 sr13
  sr29 sr15 sr1b sr54 sr56 sr59 sr5b`), not every extension a guest could
  unlock, so the index ports keep their filter there. Making it direct is
  a decision for a native-provider trial, not for this lane.

The port table (`arch/vga_io.h`, `arch_vga_port_table`, 48 rows,
3B0h-3DFh) is the audit the directive asked for:

| Port | Class | Direct profile | Filtered profile | Capture (direct) |
| --- | --- | --- | --- | --- |
| 3B0h-3B3h, 3B6h-3B9h, 3BBh, 3CBh, 3CDh, 3D0h-3D3h, 3D6h-3D9h, 3DBh-3DFh | none | denied (the model answers FFh / ignores, as before) | denied | - |
| 3BCh-3BFh | parallel port | denied, never granted | denied | - |
| 3C4h, 3CEh | index | direct | trapped (shadow index) | read back (3C4h, 3CEh) |
| 3B4h/3D4h | CRTC index | trapped (shadow index; S3 CR38h/CR39h never written) | trapped | index read back |
| 3B5h/3D5h | CRTC data | trapped (standard CR00h-CR18h forwarded, extensions dropped) | trapped | 25 registers read back |
| 3C5h, 3CFh | data | direct | direct while the shadow index is standard | 5 + 9 registers read back |
| 3C0h, 3C1h | attribute controller | direct | trapped (shadow flip-flop) | address from 3C0h; palette 00h-0Fh with the source clear; the flip-flop phase only where the adapter shows it (QEMU: 3C0h reads 00h in the data state); IBM-class VGA hides it and the capture takes the index state |
| 3C2h | misc output write / status 0 read | direct | trapped | 3CCh |
| 3C3h | subsystem enable | trapped, the shadow forwards it (no game register; 0 kills the display) | trapped | 3C3h where `readable_enable` |
| 3C6h-3C9h | DAC mask, read index/state, write index, data | direct | trapped (shadow RGB latch) | mask, write index from 3C8h, 256 entries through 3C7h/3C9h; a partial triplet pending at the switch cannot be read and starts over at its index (Windows 98 does the same) |
| 3CAh, 3CCh | feature / misc read | direct | direct | 3CAh, 3CCh |
| 3BAh/3DAh | input status 1 / feature control | direct, except `status_virtual` (fx-war2ret: an adapter whose VR bit flips on every read keeps them trapped and the VM's retrace clock answers) | trapped | - |

Ownership transitions (every one revokes before any worker can yield, as
before): Alt+Enter, Alt+Tab, Ctrl+Alt+Del in the input path; the API
return, the stop, power preparation and the watchdog (first-frame /
progress / owner-lost) through `dosvm_fullscreen_leave`, whose first act
is `arch_vga_io(false)`; `dosvm_fullscreen_switch` re-evaluates the grant
at every task switch and denies the whole table for any task but the live
owner's. A windowed or background VM never holds a port: its cycles go to
its own model.

**The hold window (review 1).** Between the key (or the return request)
and the worker's capture the owner runs trapped for up to `FS_PARK_MS`,
and its shadow (indexes, attribute flip-flop, DAC cursor) was not
maintained while it ran direct. `dosvm_fullscreen_port` therefore passes
a direct owner's trapped cycle on a port the direct profile grants
straight to the adapter, byte for byte in the owner's order (no status
read, no shadow resync, no index assumption); the CRTC pair, 3C3h and the
undecoded addresses keep the shadow path, and a status read's VR/DE bits
are still replaced by `dosvm_fullscreen_status` on a toggling adapter.
The capture that follows reads the adapter. (The earlier text here said
such cycles were "forwarded through the monitor" as if the shadow were
current: it was not.)

**Return path and the S3 sequencer guard (review 2).** The firmware
provider's return is not a full reprogramming of the adapter: img30
BOOT.LOG lines 1444-1466 show VBE `4F04h DL=02h` (restore the state saved
by `4F04h DL=01h` before entry, CX=000Fh), `4F02h` for the desktop mode
(4118h), `4F01h`, then the 2D driver's re-initialisation, which reads
CR38h/CR39h/SR08h/CR40h back from the adapter and adopts them as the
firmware's keys (`savage2d.c` init). The CR space is closed by the trapped
CRTC pair; the SR space is open, so `dosvm_fullscreen.c` snapshots at the
grant (after the guest's mode load) and restores at the revocation
(before the provider's 4F04h) the registers X.Org's
xf86-video-savage `SavageSave`/`SavageWriteMode` treat as mode state:
SR0Eh, SR0Fh, SR12h, SR13h, SR29h ("save seq extended regs for DCLK PLL
programming"), SR10h/SR11h (MCLK), SR15h, SR18h, SR1Bh, SR30h, and
SR54h-SR57h plus SR5Bh bit 0 ("flat panel expansion registers", mobile
series; SR58h-SR5Ah are computed status in the native provider's own
list), with SR08h=06h as the unlock ("unlock extended seq regs") and the
lock value itself restored last. The record is
`[dosvm] fullscreen_sr_restore vm= generation= guard=s3 diff=N rows=XXXX
lock=AA->BB` (bit n of `rows` = row n of `fs_sr_guard`). The guard runs
only with the `s3savage` driver bound (`display_fullscreen_driver_id`):
unlocking SR08h is S3 programming and another chipset's sequencer is not
touched; `fullscreen_ports ... sr_guard=none` says so. The Windows 95 DDK
describes the same division of labour: the Main VDD traps the chipset's
"BLTer and extended ports" only while "a 4 plane VGA application is
running" or during a mode change, and the mini-VDD's
ENABLE_TRAPS/DISABLE_TRAPS (Function 13) and PRE_HIRES_SAVE_RESTORE
(Function 39, "Save everything that you use") hook the switches; the
page for SAVE_REGISTERS/RESTORE_REGISTERS itself was not found on the
mirror, so no claim is made about its contents.

**Amendment fx-dosblack (2026-11-23).** Rows 16-22 add the panel and
output-device registers the list above missed: SR0Dh, SR31h (bit 4 "FP
enable"), SR39h, SR61h, SR66h, SR69h, SR6Eh (`rows` bits 16-22; bits 0-15
keep their meaning). While a direct owner runs, SR08h holds 00h (S3
extensions locked) instead of the BIOS's value; the BIOS's value comes back
at every revocation. `lock=AA->BB` therefore reads `00->06` on the trial
machine for a game that never unlocked the extensions, and a lock other
than 00h counts in `diff`. The active flat panel is switched on at every
grant, mode set, revocation and return, with a `fullscreen_panel` record;
see `docs/validation/fx-dosblack.md`.

**Park timeout (review 4).** When the park times out, the ports and the
aperture are already revoked, so a direct owner's registers and DAC are
read back (`vga_hardware_read_registers`, `capture=registers` in
`fullscreen_return`); the planes keep the park's bound as before.

**Attribute flip-flop (review 5).** Neither RE046-B's register list nor
X.Org's savage driver (which uses the generic `vgaHW` attribute handling)
exposes the attribute controller's index/data flip-flop state on S3; the
documented acceptance stands (the address survives, the capture takes the
index state on an adapter that hides the phase).

Accepted differences from the shadow (Windows 98 has the same): a DAC
triplet or an attribute data byte pending at the exact switch instant is
lost (the index survives); SoundSentry's flip-flop restore uses the
adapter's own readback (`vga_sentry_begin/restore`) instead of the shadow.

Records for the next T23 trial: `[dosvm] fullscreen_ports vm=1
generation=G policy=direct provider=firmware-video status=adapter
capture=hardware crtc=shadow sr_guard=s3` right after `fullscreen=1`;
`[dosvm] fullscreen_sr_restore ... diff=` at every switch away (diff=0 for
a game that touched no extension); `vm_perf_vga ...
fullscreen=1 ... exits=` and `vm_perf_cost ... cause=vga_io` near zero and
no `vm_perf_port ... port=03c4` row in a full-screen window;
`fullscreen_return ... capture=complete ... registers=hardware` at the
switch away and the window showing the game's screen afterwards.

## 5. Windowed path (img29 `de346273`, Duke in its window)

Window `n=5` of `gen=8578`: `vga_io exits=91913 us=741421`, `port=03c4
exits=85716 us=669499` (7.8 us each), `vm_perf_phase cause=vga_io
exits=11439/6/34 ns=948/2904/2313/71/2470` (the entry route again),
`vm_perf_remap remaps=90594 remap_us=186747`: one 16-PTE plane-window
exchange per map-mask change, 2 us of the 7.8. Windows 98 traps the ports
of a windowed VM too (Virtual Device Adaptation Guide 18.1.3, as
`dosvm_vga.c` cites); the exit is the window's price and its remaining
cost is the trap round trip, which this lane cannot cut without a design
change (a lazily switched plane window would remove the remap but changes
the window model's correctness proof, fx-doomwin). No windowed change is
made here; the figure is recorded for a separate directive.

## 6. Regressions (`tests/host/dosvm_t30dosvga_test.inc`, group `--dosvm-dosvga`, env `CIUKI_VM_T30DOSVGA=1` alone)

1. `audit`: the 48-row table, both profiles and `status_virtual` over all
   65536 ports against an explicit, independently written expectation,
   the parallel port and the sentinel, revocation after a grant.
2. `replay`: the img30 mix under the live bitmap (117176 `OUT DX,AX` to
   3C4h, 7128 to 3CEh, 500 status reads, 70 page flips, a border, a
   768-byte palette load, the mask, the aliases: 125722 cycles): exits=0
   (the directive's bound is under 1 % of 125096); the adapter holds every
   value; Alt+Tab closes the ports at the key; the model holds the
   adapter's state after the switch.
3. `round trip` on the independent S3 register oracle: misc, CRTC,
   sequencer, GC, AC (flip-flop left in the data state), DAC (committed
   entry, partial triplet, mask) written directly; the capture's values;
   re-entry on a reset adapter restores them, cursors included; the guest's
   next transactions continue. The QEMU readback variant captures the
   flip-flop phase too.
4. `planes`: direct aperture stores and the map mask reach the model on
   the hotkey return (PTE dirty bits name the pages).
5. `paths`: hotkey, Alt+Tab, Ctrl+Alt+Del, API return, stop, power
   preparation, owner-lost: the ports close at once (or at the watchdog's
   poll for owner-lost) and the direct write is captured.
6. `background`: a second VM, the caller and a held owner get no port; the
   owner's grant follows its own task.
7. `exceptions`: a toggling retrace bit keeps 3BAh/3DAh trapped under
   direct ownership; a native provider keeps the filtered policy, the
   trapped word route and the S3 unlock filter.
8. `hold window` (review 1): after Alt+Tab a pending attribute data byte,
   a DAC cursor read, a DAC triplet and sequencer data after a directly
   selected index reach the adapter exactly; the model has them after the
   poll.
9. `CRTC lock` (review 2): 3B4h/3B5h/3D4h/3D5h trapped under direct
   ownership; the X.Org unlock words and CR40h/CR31h never written;
   standard CRTC forwarded and captured.
10. `SR guard` (review 2): an unlocked guest's SR12h/SR13h/SR54h/SR5Bh
    writes restored at the revocation with `diff=5 rows=8830
    lock=06->00`; `diff=0` when untouched; no cycle and `sr_guard=none`
    with another driver bound.
11. `service DAC` (review 3): no 768-read capture on AH=0Fh and the
    AH=10h setting services, one on AX=1015h, one at the switch away.
12. `park timeout` (review 4): registers and DAC read back after the
    park's bound (`capture=registers`).

The older ownership tests that encode the filtered policy
(`test_dosvga_indexed`, `test_dosvga_bus`, `test_dosvga_direct`,
`test_duke3c4_*`) now run under `fs_native=true`; the bitmap assertions of
`test_dosvga`, `test_fullscreen_transport`, `test_general_speed.py` and
`ndis/userhost_test.c` state the direct profile.

Negative control: the pre-change `dosvm_fullscreen.c` (from
`wt/beta-img30`) with the old bitmap policy restored in the seams, built
against the same tests; its results are in
`build/codex/fx-t30-dosvga.md`.
