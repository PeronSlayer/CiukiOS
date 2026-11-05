# Duke Nukem 3D indexed VGA word exits (fx-img25-a, duke3c4)

## Sources and implementation decision

Research checked on 2026-11-05 after running `date`.

- [Intel SDM Vol. 1, section 19.5.2](https://cdrdv2-public.intel.com/671436/253665-sdm-vol-1.pdf):
  the I/O bitmap checks every addressed byte. Keeping 3C4h/3CEh denied
  necessarily traps their word writes even when the data port is granted.
- [S3 Savage4 register manual RE046-B, sections 2.2 and 2.4](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf):
  the sequencer supports an index/data word transaction at 3C4h; the GC
  likewise has adjacent index/data addresses at 3CEh/3CFh. This is evidence
  for standard VGA access, not a SuperSavage extension replay contract.
- [Microsoft Q75008, Virtual Display Device I/O Trapping](https://jeffpar.github.io/kbarchive/kb/075/Q75008/):
  the VDD keeps virtual display state and revokes access when ownership is
  lost. This is the enhanced-mode Windows VDD lineage, not NT NTVDM.
- [Windows 95 DDK, VDD_Register_Virtual_Port](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S282A.HTM):
  adapter-specific drawing ports require separate virtualization; granting
  standard VGA access does not establish an extension save/restore policy.
- Windows 98 Resource Kit, Chapter 25, `wrkc25_3.htm`, “Running Games”
  (local read-only text, lines 330–332): Windows manages video port
  monitoring and provides full-screen DOS game execution through Screen
  properties and Alt+Enter.

Repository check: `dosvm_trap_fast` already decodes EF/66 EF and enforces
the existing entry/return obligations, but `dosvm_vga_select_ok` rejects
every full-screen access. `dosvm_fullscreen_port` already serializes both
bytes under IRQ exclusion, keeps the complete shadow index, forwards only
standard indexes/data and updates data-port permissions immediately.

Decision: admit only standard indexed **word writes** by the current task
of a live VGA display lease to the existing trap-entry select route.
Dispatch them through `dosvm_fullscreen_port`, retaining its exact shadow
and permission semantics. SR00h–SR04h and GR00h–GR08h are the accepted
index ranges; test the full low byte without masking. Extension indexes,
byte accesses and wider/prefixed instructions outside the existing decoder
continue through the existing routes. Keep the existing fast-finish tail
for IRQs, scheduling and invalid successors, without repeating the OUT.
No I/O bitmap policy, capture/restore, public ABI or memory limit changes.

The exact host commands, regressions and model on the img23 Duke windows
are recorded in `build/codex/fx-25-duke3c4-report.md`. Hardware performance
and image qualification remain the lead's validation work.

## Cost model on img23

The optimized host benchmark uses the same fake S3 bus for the existing
lean path and trap entry, in V86, PM16 and PM32, at both index ports.
Each case runs 20,000 exits: every standard word on the entry route is a
fast exit, with the same two physical byte writes. The inherited P-III
primitive model (`tests/host/dosvm_exit_bench.c`, `docs/validation/fx-exitcost.md`)
counts two fewer raw clocks, three fewer IRQ-save sections and five fewer
critical/accounting stamps (including the transport's omitted stamps):

`delta = (2*42 + 3*30 + 5*42) / 1130 = 0.339823 us/exit`.

This models only those primitives, keeping adapter latency, ring transitions
and all other instruction/cache/TLB costs constant. It does not predict the
full hardware gain or remove the word exits. The img23 counts and port times
below are taken from the lead's `build/codex/fx-claude-dosperf.md` (Duke gen
57754, image build 04876b555); its referenced raw log is not present at that
path in this checkout's main worktree.

| Duke window (5 s) | 3C4h exits | Recorded port time | Primitive saving | Wall share |
| --- | ---: | ---: | ---: | ---: |
| n=4 | 66,207 | 651 ms | 22.50 ms | 0.45% |
| n=5 | 53,161 | 522 ms | 18.06 ms | 0.36% |
| n=6 | 108,704 | 1,054 ms | 36.94 ms | 0.74% |
| Total (15 s) | 228,072 | 2,227 ms | 77.50 ms | 0.52% |

The host PM32 3C4h measurement was 144 ns lean versus 136 ns entry on this
workstation. Fake-bus host nanoseconds cannot be substituted for T23 I/O
latency. Any larger gain from removing generic dispatch/frame-copy work is
unquantified until the lead measures the image on hardware. Standard index
traffic alone qualifies; no saving is credited to filtered extensions,
VBE, DAC or status traffic.
