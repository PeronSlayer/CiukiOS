# Fullscreen DOS VGA ownership and palette monitor

Research checked on 2026-11-04 after `date`. This implements the lead's
14:50 amendment to `docs/directives/fx-dosvga.md`. Exact host commands and
results are in `build/codex/fx-dosvga-report.md`; no image qualification is
claimed here.

## Primary sources and decisions

- [Intel SDM volume 1, 19.4–19.5.2](https://cdrdv2-public.intel.com/671436/253665-sdm-vol-1.pdf):
  IOPB zero permits access, and word/dword operations test every byte's
  permission. Keep the sentinel and all unrelated ports denied. REP uses
  the address-size counter and honors DF.
- [Intel 80386 manual, REP](https://www.ardent-tool.com/CPU/docs/Intel/386/manuals/prref386/REP.htm):
  an interrupted repeat retains the next element, remaining count and the
  string instruction address. Batch with the existing scalar element's
  validation and fault semantics, stopping at IRQ/debug/reschedule/tick
  boundaries, and after a finite slice. OUTSW addresses consecutive port
  bytes; it is not two byte writes to 3C9h.
- [Windows 95 DDK, VDD_Register_Virtual_Port](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S282A.HTM):
  the main/mini VDD arbitrate indexed extensions and separate acceleration
  ports. A fullscreen lease does not grant the native provider's engine.
  This is the Windows 9x DOS VM model, not Windows NT NTVDM.
- [Microsoft KB Q75008](https://jeffpar.github.io/kbarchive/kb/075/Q75008/):
  VDD state combines readback with trapped writes where readback is
  insufficient. This older Windows 3.x article supplements the 95 DDK;
  it is not evidence of a specific Windows 98 implementation.
- The Windows 98 Resource Kit's **Understanding Device Drivers** and
  **Windows 98 System Components**, local read-only `wrkc28_3.htm` and
  `wrkc28_8.htm` under `/home/peronslayer/Desktop/CiukiOS/build/rskt`:
  VxDs track per-application state and restore the required mode; universal
  drivers leave adapter-specific operations to minidrivers. These files
  do not specify a universally readable VGA transaction cursor.
- [S3 Savage4 register reference RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  pp. 5–6, 31, 36–39, 75–76: AC writes toggle a hidden phase, status reads
  reset it; 3C7h reports DAC direction but not RGB phase; the third DAC
  write commits the RGB latch. CR38/CR39 and SR08 unlock extensions.
  Feature/misc read aliases 3CAh/3CCh have no write-side standard VGA state.
  This is a shared-register reference, not mobile SuperSavage cursor
  readback qualification. The Bitsavers copy returned 403, so the vendor
  manual's VGA Museum mirror was read. IBM's [PS/2 Video Subsystems
  reference](https://bitsavers.trailing-edge.com/pdf/ibm/pc/ps2/42G2193_PS2_Hardware_Interface_Technical_Reference_Video_Subsystems_Sep92.pdf)
  was also researched; the full fetch timed out in this continuation.
  The vendor DAC index separation and commit-on-blue rule are cross-checked
  against [QEMU 9.2 VGA port handlers](https://github.com/qemu/qemu/blob/v9.2.0/hw/display/vga.c):
  3C8h readback stays the write index while reads advance their own index.
- Local `assets/drivers/pack/S3VBEFIX/README.TXT` describes aperture, FIFO,
  DAC-width and attribute phase corrections. No relevant vendor PDF is
  present in this clone's `third_party/` or driver pack.

## Ownership and state

Review follow-up: the local Windows 98 Resource Kit `wrkc30_4.htm`
(Overview of Power Management) assigns device context save/restore to the
device driver across the entire low-power transition. Microsoft's
[Windows 95 application power-management account](https://techshelps.github.io/MSDN/BACKGRND/html/pnpapp.htm)
permits normal operation again after query failure or resume. Applied to
this implementation, an immediate fullscreen return is insufficient:
`apm_platform.c:request_standby` yields after device suspend while waiting
for firmware. Inhibit fullscreen entry before preparation and keep it
inhibited until reversible rollback/resume finishes. Both quiesce paths
stop devices until reboot, so retain their inhibition even after refusal.
Record restoration errors independently of the VM owner; clearing an owner,
retrying preparation, or calling end without a live display lease cannot
prove recovery. Only a successful later restoration of an actual lease
clears the error. This is a CiukiOS coordinator decision based on the
sources, not a claim about Windows 98's internal synchronization.

Only the fullscreen VGA owner's read-only 3CAh/3CCh aliases are untrapped.
AC/status, DAC, indexed registers, reserved ports and extensions remain
trapped. The exact bitmap is tested over all 65,536 ports and its sentinel.
Task switches cannot regrant a revoked, returning, held or stopping owner.
Alt+Enter, Alt+Tab, secure attention, API return, mode changes and stop/crash
revoke before the display worker's capture/restore transaction can yield.

For VGA fullscreen, standard register cycles update the guest shadow and
hardware together, with wide indexed accesses indivisible across a display
return. Raw indexed selections are retained without wrapping an
extension index into a standard register; unsupported extension data and
unlock writes are ignored, and unsupported reads return FFh. AC transactions
resynchronize hardware from the shadow before forwarding a valid write.
Inactive mono/colour aliases cannot change the active index. SoundSentry
also restores AC phase from the shadow after its register effect.

The private `cvga_state` carries AC phase, sequencer/GC/CRTC selections,
DAC direction, active read/write index, independent 3C8h write-index readback,
component and the pending RGB write latch. The CLUT
changes only on blue. DOS capture reads recoverable standard registers but
retains the authoritative trapped cursor, CLUT and pending latch; a partial
DAC prefix cannot be reconstructed from CLUT readback. Transport restore
replays that prefix without committing a new RGB entry. Native provider
snapshots keep their existing unshadowed readback API.

The VBE path always traps every VGA port: guest timing/memory/extension
writes never reach native scanout. Its qualified eight-bit DAC receives
expanded six-bit components, `(c << 2) | (c >> 4)`; six-bit providers receive
unchanged components. A short IRQ-protected transaction updates the guest
shadow, native DAC and transport cache. If a worker palette load disturbed
the physical cursor, the next component replays its pending entry prefix.
Worker loads serialize only one RGB entry at a time, with no long IRQ-off
palette loop. Committed palette changes retain first-frame watchdog credit.

Screen saver and monitor policy are already inhibited by fullscreen display
ownership (`display.c`). Display mode changes refuse while the fullscreen
provider is active. Power's reversible suspend, critical quiesce and terminal
barrier now call the same bounded fullscreen return before touching devices;
a busy or failed return refuses the transition. Inhibition begins even when
there is no current owner, blocks direct/API/hotkey entry and scheduler
grants, and remains through device callbacks and the firmware wait. Reverse
rollback/resume releases it after device restoration; both terminal device
stop paths retain it until reboot. A sticky desktop-restoration error
survives owner removal and reversible power rollback. A later successful
restoration of a real fullscreen lease clears it; no-op leaves and safe
entry refusals do not. Forced reset still terminates
the machine; no software state continuity is promised across reset.

The review regressions include the production power coordinator and
fullscreen state machine in one harness. They try direct entry, the public
fullscreen call and Alt+Enter in every device suspend/resume callback and
in a scheduled firmware-wait interval, with and without an initial owner.
They cover reverse rollback at all four device boundaries, failed resume,
terminal success/refusal, admission already in flight, and failed power,
hotkey, API and entry-rollback restorations followed by retries. Pre-review
source fails P1; restoring its no-owner-success branch with P1 repaired
fails P2. Exact controls and results are in the report.

An additional independent register/DAC bus follows S3 RE046-B sections
2.5/2.6, without calling `cvga_read_port` or `cvga_write_port`. It exercises
24 real VGA leave/reentry lifecycles at both AC phases, both DAC directions,
every component boundary and FFh wrap; a reset bus forces actual replay.
Indexed data continuation is checked after reentry. Six native VBE
lifecycles check the physical eight-bit CLUT at every pending RGB boundary
for both qualified DAC widths, including commit on blue and pending-prefix
replay after the provider reloads its palette. This bus proves port/cursor
behavior; physical aperture and provider qualification remain separate.

## Adapter boundaries

| Adapter family/path | Arbitration |
| --- | --- |
| SuperSavage 5333:8c2e native provider | Native packed-pixel scanout, CRTC/PLL/streams/extensions and engine stay the provider's. Qualified DAC width conversion is preserved. |
| Other Savage, S3 Trio64/ViRGE | Standard VGA cycles only in VGA fullscreen; CR38/CR39, SR08 and other indexed extensions stay filtered. No additional accelerator grants. |
| ATI Mach64/Rage128/Radeon, NVIDIA Riva128/NV, Intel i740/i810/gen2/gen3 | Firmware fullscreen fallback does not qualify extension ownership. The same conservative standard VGA filter applies; VBE register traffic remains modeled. |
| Cirrus, Trident, C&T HiQV, Matrox, SiS300/315, NeoMagic, UniChrome, 3dfx | Same firmware boundary and filter; no adapter-specific extension or MMIO grants. |
| QEMU std VGA | AC phase is shadowed regardless of its phase-dependent 3C0h readback. Toggling retrace detection retains the existing VM-clock status workaround; physical adapters retain their hardware status bits. |

## Monitor work and evidence boundary

REP OUTSB/OUTSW palette traffic (3C8h or 3C9h) reuses the scalar emulator's
segment, DF, address-size and fault checks in one bounded monitor exit.
The slice contains at most 1024 additional elements and ends at a host tick,
deliverable IRQ, reschedule, TF, watchpoint or IF shadow/return boundary.
Modeled status polling also enters the bounded decoder (including TEST
accumulator immediate forms), covering the other dominant Warcraft port.
The existing recognized resident byte palette loop is also enabled in VBE
fullscreen; the opcode bytes and source operand are checked live. The
component path avoids geometry/remap work and per-component clock pairs;
outer exit timing still accounts the full cost.

`group=vm_perf_vga` supplies actual interval exit count/time and snapshotted
fullscreen/VBE labels. Existing per-port rankings and remap/DAC counters
allow matched before/after comparisons. Per-register DAC interior clocks
are intentionally removed; their zero time is not zero total handler cost.

Warcraft's supplied generation 85183 uses VBE 101h. Windows n=4–13 contain
67,097 VGA exits and 3,830,511 us in the raw log (the prior rounded report
said 3,831,000 us). Palette bursts were already active: fewer scalar exits
alone cannot predict the remaining handler time. The report models removed
primitive work and states its assumptions; no host result is a measured
T23 speedup. Required acceptance commands and next-trial serial records
are in the report.

The ten supplied VBE windows all record `dac_counted=0`; the old policy
disabled this shortcut in native VBE. Those aggregate records cannot
establish the enabled recognizer's hit rate or component fraction. The
favorable cost model remains conditional until matched runtime records
provide those measurements; its sensitivity scenarios include a slowdown.
