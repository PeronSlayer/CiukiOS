# img52 kernel host fixture reconciliation

Checked on 2026-11-15 for [fx-img52-kfix](../directives/fx-img52-kfix.md).

The three reported failures are stale fixture expectations after the merged
Mesa and capability-query changes. Production admission is preserved.

## Sources and comparison

- [Linux 6.1 wait queues](https://docs.kernel.org/6.1/driver-api/basics.html#wait-queues-and-wake-events)
  require publishing a changed wait condition before notification and describe
  explicit timeout results. This supports retaining the existing worker queue
  and bounded OPEN wait; it does not require starting qualification on QUERY.
- [OpenGL 1.1](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf),
  chapter 6, defines state retrieval separately from rendering commands. It
  does not define CiukiOS's qualification policy. That policy is explicitly
  recorded in [the private capability query contract](../design/wine9-direct3d-port.md#private-capability-query):
  neither DRM nor legacy metadata queries call `native_prepare`.
- [Worker contract amendment 1](../design/render3d-hardware-integration.md#lead-amendment-1-probe-latency-resident-budget-and-uv-shape)
  requires cached positive/negative capabilities without scheduling or
  allocation and refresh on the worker. `core/render3d_transport.c` follows
  this contract. Its test now checks both snapshots with pending timeout/busy
  preparation, retains OPEN refusal, and explicitly polls the worker before
  expecting a newly qualified backend to appear. Unleased DRM metadata reaches
  the worker but grants no capabilities without a nominated DRM backend;
  unleased DRM OPEN remains refused before preparation or allocation.
- [Mesa family integration](../design/mesa-drm-port.md#adding-a-family) and
  `sdk/mesa/drivers.c` register Savage, MGA, SiS, i810, UniChrome and r128.
  Each kernel family descriptor nominates a backend with `R3D_UNQUALIFIED`.
  The registry test now checks status and the correct backend together for all
  six, including r128, while retaining the SiS 315 software-only exception.
  [Mesa 8.0's upstream removal list](https://docs.mesa3d.org/relnotes/8.0.html#changes)
  confirms these six classic DRI1 family names; [7.11.2's release notes](https://docs.mesa3d.org/relnotes/7.11.2.html)
  caution that API support depends on the driver. These sources identify
  upstream provenance, not qualification on CiukiOS. The older universal
  family matrix still describes r128's pre-Mesa `NOT_IMPLEMENTED` state;
  current registry expectations follow the merged Mesa framework and actual
  kernel descriptors rather than restoring that obsolete nomination.

## Savage owner records

Variant 23 opens and retires a real Mesa DRM client after qualification.
`savage3d_owner.c:mesa_open` emits `[3d] mesa open`; `mesa_close` emits
`[3d] mesa close_refused` when idle/guard proof fails and `[3d] mesa close`
after successful retirement. These are legitimate records from the existing
teardown scenario. Admit their explicit prefixes and preserve the whitelist
for other messages; print an unexpected record before asserting so subsequent
regressions identify the record and variant directly.

The implementation report and exact host commands/results are in
`build/codex/fx-img52-kfix-report.md`. Host fixtures do not establish image or
hardware qualification.
