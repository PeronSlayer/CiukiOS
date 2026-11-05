# fx-t24-savage-sweep: bounded failed-minimum diagnostics

Research checked on 2026-11-05 after `date -Is`. Read the complete 336-line
`AGENTS.md`, the complete 13-line `fx-t23-img23.md` (no additional amendments
or lead notes), and the lead's `build/lead-scratch/launch-codex.sh`.

## Primary sources and implementation decision

- [S3 RE046-B register manual](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  printed pp. 140, 149–150, 188–189, 204–206: use only documented mask,
  draw-update, alpha, scissor and destination fields. The 3D destination has
  no linear/tiled switch and only RGB565/XRGB8888 formats. Never try the
  reserved destination bit 7 or invent an ARGB format. Compare linear and
  tiled physical observations and BCI bitmap descriptors instead.
- [Mesa 7.7](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  retained `savage_3d_reg.h:254–316,560–581`,
  `savagestate.c:827–856,1429–1511,1628–1647`: Savage4 uses draw-update
  bit 26 for the color mask, ONE/ZERO blending, destination bit 31, and
  tile-based destination offsets. Test draw-update controls, binary final
  alpha, DP off and XY offset on separately; keep alpha testing disabled.
- [Linux v6.1 Savage DRM state](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_state.c)
  and [BCI](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c):
  mask D7, inline PBD clear/copy and WAIT/event completion. Retain the
  existing transport, idle proof and shared-register restoration.
- [X.Org Savage 2.3.9](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  retained `savage_bci.h:17–22,104–109`, `savage_accel.c:1055–1095` and
  `savage_xaa.c:459–521`: SuperSavage uses destination tile selector 1
  and aperture offset shift 6. Selector 0 is linear. Savage4 destination
  selectors 2/3 are not established for this chip and will not be tried.
  Archive/raw web retrieval failed; retained versioned upstream files in
  the integration checkout's `build/downloads/f7-sources/` were read.
- Owner-supplied S3 `UIU/A1/ssicdnt.dl_`, expanded locally for inspection
  only: 754176 bytes, SHA-256
  `e4e1de7c85eb784c451721842f7869c7992427b04a3533d9c5cc59cfda0ccc6a`.
  `objdump -d -Mintel` at VA `6957f2a3–6957f2ec` confirms the two
  destination formats. VA `6957f477–6957f524` encodes the base as
  `(base >> 3) & 003fff00`, identical to Mesa's `(base >> 11) << 8`
  for our owned aligned addresses. Test both expressions, never an address
  outside the reserved attachment. Display driver `s3ssav.dll` VA
  `152a0–152db` confirms destination PBD/source SBD command `4bcc0d40`.
  No vendor code or binary is imported into tracked files.
- Windows 98 Resource Kit `wrkc26_5.htm:12–28` and
  `wrkc28_8.htm:75–88`, read at the supplied read-only path: retain
  independently gated accelerator support and software fallback.

The img23 capture has nonzero post-draw colors and zeros after copy, as in
img20. Final zero pixels alone cannot establish a rasterizer write failure.
Collect pre/post-copy physical tiled, physical linear and aperture readings,
plus depth, for each alternative. The sweep is diagnostic only: no candidate
can qualify hardware after the original minimum failed.

Run the fixed small trial list once per boot, after a restored minimum pixel
mismatch, while the durable operation marker and owned scratch allocations
remain held. Each trial changes one documented feature relative to the
specified baseline. Include Z/color order controls and a CPU-seeded
destination blended by the 3D engine with a known source, so a no-op cannot
pass the CPU/GPU sanity test. Preserve original minimum evidence and failure
values. Stop on any transfer, guard, restoration, completion or budget error.
Use existing per-phase and total deadlines, reserve the marker-clear budget,
and buffer detailed output until marker and containment decisions finish.

## Fixed trial matrix

All targets are the existing guarded 64x64 scratch allocations. The first
three trials use the original two-color texture; the remaining trials use
constant vertex color with texture units and their loop disabled. Every
trial starts from freshly CPU-cleared payloads and known complete state;
the CPU destination-read trial retains its deliberately nonzero seed.

| Index | Name | Difference from the relevant baseline |
| --- | --- | --- |
| 0 | `textured32` | Original textured color+Z, tiled TF=1, 32-bit |
| 1 | `linear_bitmap32` | TF=0 for clear/copy; inspect physical linear and tiled addresses independently |
| 2 | `rgb565` | Matching 16-bit destination width, clear, aperture, samples and copy |
| 3 | `vertex32` | Vertex color; alpha test off, ONE/ZERO, no texture stages |
| 4 | `vertex_alpha0` | Diffuse alpha zero instead of 255 |
| 5 | `binary_alpha` | DrawLocalCtrl binary-final-alpha bit set |
| 6 | `rgb_plane_mask` | D7 mask `00ffffff` |
| 7 | `dp_off` | DrawCtrl0 performance accelerator off |
| 8 | `xy_offset_on` | DrawCtrl1 XY-offset enable on |
| 9 | `z_then_color` | Z-only pass, then color-only with ALWAYS depth |
| 10 | `color_then_z` | Color-only pass, then Z-only pass |
| 11 | `no_z` | Color draw with Z testing/writing disabled |
| 12 | `base_icd_qword` | Emit ICD base expression and report it beside the equivalent Mesa expression |
| 13 | `cpu_dest_blend` | CPU seed `00102030` + source `ff304050`, ONE/ONE blend: require RGB `406080` inside, unchanged `102030` outside |
| 14 | `mask_zero_control` | Zero D7; records whether the color engine observes the 2D plane mask; excluded from winners |
| 15 | `draw_off_control` | Draw-update disabled, Z still enabled; excluded from winners |

Sample (16,16), (48,12) and outside (63,63) before and after the copy.
Record physical tiled/linear, aperture alias, linear copy and canonical
D16 values. Comparison failure bits are 1=draw RGB, 2=source changed during
copy, 4=copy mismatch, 8=aperture/physical mismatch, 16=depth or outside-Z
mismatch. RGB is exact (native packed RGB565 for that trial); D16 retains
the existing ±1 bound. Alpha stays in raw evidence but is not an RGB test.

The summary names the first complete `working` trial and separately names
`draw_working` and `copy_working`, so an aperture defect or destructive
copy does not conceal a successful color draw. All matching trials remain
available individually. This is a finite experiment, not a guarantee that
one of the source-supported configurations will work on the real chip.
There is no automatic adoption of any result or tolerance relaxation.

## Bounds and containment

The owner invokes the sweep once per boot only after a contained minimum
pixel failure, before releasing scratch, claims or its durable marker.
An already expired minimum diagnostic skips the sweep. Every trial uses
the existing 500 ms phase limit, total 5 s worker budget with 1 s reserved
for marker clear, frozen-clock work bound and 20 ms command window.
CPU seed writes use at most 128 words per ownership window (1 ms bound,
200 ms absolute transfer deadline); guards use the existing full-page
checks. All engine commands retain the shared WAIT/event/idle transport.
No new register bank, clock delay, reset or reserved-bit experiment exists.

Restore PBD, SBD, plane mask, aperture descriptor and power after every
trial. A restored expiry stops the sweep and preserves the original
contained refusal and its expected/actual values. An observed overrun,
failed restore or lost idle proof takes the existing fault path and keeps
the marker. Detailed evidence is buffered in private device storage;
all 210 maximum detail lines are emitted after deadline, marker and
cleanup decisions, outside presenter ownership. Each fits the log buffer.

## Next physical trial

Use the normal `3d=probe` boot and marker policy after lead integration.
Retain the original minimum, its four stage samples and existing solid
diagnostics. After a contained failed minimum, require:

```text
[3d] probe phase=color_sweep index=0 state=begin ...
[3d] probe phase=color_sweep index=15 state=end ... error=0
[3d] probe result=refused reason=engine_probe error=-5 hardware=0 ... marker=clear contained=1 accel2d=1 ...
[3d] probe phase=sweep_limits trials=16 tf=0:linear,1:destination ... admission=refused
[3d] probe phase=sweep_trial index=... name=... error=0 match=... control=... failures=... restored=1 ...
[3d] probe phase=sweep_layout index=... bitmap=... tf=... mask=... tile=... base_qword=... base_2k=...
[3d] probe phase=sweep_state index=... first=... count=... values=...
[3d] probe phase=sweep_pixel index=... stage=before_copy xy=... tiled=... linear=... alias=... copy=... z=...
[3d] probe phase=sweep_pixel index=... stage=after_copy xy=... tiled=... linear=... alias=... copy=... z=...
[3d] probe phase=sweep_result trials=16 matches=... working=... draw_working=... copy_working=... error=0 admission=refused
```

If a bound expires, fewer trials and `error=-110` are valid diagnostic
evidence; require the contained refusal and clear marker after restoration.
If completion/restoration fails, require the ordinary failed result,
`contained=0`, `accel2d=0` and retained marker. A passing original minimum
must produce no `color_sweep` or `sweep_*` records. No hardware or image
qualification is claimed by the host engine model.

Exact host commands, old-code regression evidence, results and outstanding
lead checks are in `build/codex/fx-t24-savage-sweep-report.md`.
