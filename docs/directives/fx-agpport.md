# fx-agpport — AGP GART (Linux agpgart port) for Mesa Savage textures and DMA, plus upstream frame overlap

Owner 2026-11-17 21:59 asked to start now the two follow-ups of fx-savage16 (report:
/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/reports/fx-savage16-report.md). Branch wt/agpport from the
integration branch wt/beta-img53L. AGENTS.md driver rules apply: rule 3 (port complete upstream drivers, never reinvent;
list every change to upstream code) and rule 2 (copy working sequences, record source file and version).

## Part A — AGP GART, ported from Linux
CiukiOS has no agpgart: Mesa Savage cannot place textures in AGP memory (Linux savage DRM `SAVAGE_*` AGP texture heap,
`savage_bci` DMA), so 1024x768x32 keeps ~2.75 MiB of textures and all command/vertex traffic goes through PIO.
- Port the Linux `drivers/char/agp/` core (backend.c, generic.c, the GATT/aperture management and the DRM-facing AGP API
  used by drm_agpsupport) as a whole, at a pinned Linux version you record, plus the chipset backends for the hardware
  baseline (`docs/design/hardware-baseline.md`): intel-agp/intel-gtt for the trial laptop's Intel 830MP host bridge and the
  i440BX / i815 / i845 desktops, and via-agp for VIA KT266-class; add amd-k7/sis/ali only if the baseline lists them.
  Kernel glue only: PCI config access, physical page allocation for the GATT and bound pages, cache flushing (wbinvd/clflush
  as upstream), mapping the aperture; integrate with CiukiOS driver ownership, leases and quarantine (a failed GART bring-up
  disables AGP and falls back to the current local-memory path; never a hang).
- Enable the AGP paths of the already-ported Mesa savage driver and Linux savage DRM exactly as upstream uses them (AGP
  texture heap, AGP command/vertex DMA where upstream does it). `mesa_drm.c` currently refuses AGP texture offsets: lift
  that only through the ported code path. Record per-mode texture heaps (local + AGP) in `[3d] mesa open`.
- Logs: `[agp] bridge vendor= device= aperture= gatt= mode=` at bring-up, `[agp] bind/unbind` counters, errors.

## Part B — frame overlap like upstream
`savage3d_mesa_present` drains the whole queue before copying the front buffer, so CPU and GPU never overlap across frames,
while upstream Mesa savage allows one frame of lag (swap throttle). Make the present follow the upstream sequence (wait only
for the previous frame's event as upstream does), keeping the lease/quarantine safety (fault detection, timeouts). Measure
with the new `[3d] gpu`/`[3d] control` records in the host timed model and report the expected gain.

## Tests and limits
Host tests: GART table build/bind/unbind/flush on a modelled 830MP/440BX/VIA bridge, fallback when the bridge is unknown or
bring-up fails, Mesa heap with AGP present/absent, present overlap correctness (no tearing of a frame still in flight, event
order) in the timed model. Keep test_render3d, test_mesa_savage, test_savage_owner, test_q3perf3 and the kernel core
suites green, i686 kernel compile included. Heavy suites under systemd-run --user --scope -p MemoryMax=3G
-p MemorySwapMax=1G and nice -n 15; never in /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L.
No QEMU, no image builds, no git commits. Report build/codex/fx-agpport-report.md with the hardware records the lead must
check on the trial machine (bridge detection, aperture, binds, texture heap per mode, fps per mode) and the risks.
