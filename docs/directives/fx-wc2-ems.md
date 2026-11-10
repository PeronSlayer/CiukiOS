# fx-wc2-ems: Warcraft II is slow with EMS: measure, then fix the whole class

- **Written:** 2026-11-10 14:55 by the lead.
- **Base:** `wt/beta-img34it` (worktree `../CiukiOS-wt-fx-wc2-ems`).
- **Owner report:** Warcraft II is slow with EMS on the T23. No measurements exist yet.

## What to do

1. Measure before changing anything, with the existing DOS VM perf counters (`[dosvm] perf*`,
   `perf_cost`, `ifs_fast`, clock):
   - where Warcraft II's time goes with EMS: EMM386/CIUKIEMM page-map calls (INT 67h AH=44h/50h),
     the V86 exits per mapping, TLB and page-table work, and copies;
   - a host replay of an EMS-heavy access pattern (INT 67h map/unmap storms), with the T23 cost model.
2. Compare with how Windows 98's EMM386 / VMM and DOSBox handle EMS mappings, and record the sources.
   Expected answer: map pages by page-table remapping, with no copy and no trap per access.
3. Fix the class:
   - every EMS map or unmap path becomes a page-table remap;
   - batch AH=50h;
   - avoid a V86 exit per mapping where the monitor can answer INT 67h inline, as the IFS fast path
     does for INT 21h.
   - Keep the EMS 4.0 semantics.
4. Host tests: an EMS 4.0 conformance subset, the mapping storm cost bound, the existing DOS VM suites
   green, and the DOS conformance battery's EMS cases.
5. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-wc2-ems.md` with the
   log lines the next T23 run of Warcraft II should print.
