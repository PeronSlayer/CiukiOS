# VIA Unichrome 3D: verified PCI backend and boot qualification

Research date: 2026-10-26 (`date -Is`, before writing). Directive:
[f7-30](../directives/f7-30-via-unichrome.md); binding requirements:
[family model, sections A–G](f7-3d-acceleration-contract.md#f7-20-amendment-per-family-backend-model-and-family-plan-2026-10-26).

**Review round 1:** Lead amendment 1 / D-F2 authorizes exclusive ownership
and restoration by a shadowed HC baseline. The family now nominates
`R3D_UNQUALIFIED` with `uc3d_backend`. No capabilities are exposed without a
successful Q1–Q4 probe in the current boot and mode. Fake-engine evidence
below is not physical qualification.

**Review round 2 (2026-10-29):** the family is on integration 10's unified
family harness, qualification runs on the f7-13 background budgeted worker,
attachments stay GPU-resident (f7-15 `download`/`reserve`/`prepare`), the
texture pool and the runtime budgets are derived per mode, and raster
evidence survives mode generations. See
[Review round 2](#review-round-2--background-qualification-resident-attachments-and-budgets);
it supersedes the round-1 statements on the record hook, the two-MiB pool,
the fixed work bound and per-job readback below.

## Sources and reproducibility

### Lead amendment 1: containment and pacing review

Research checked on 2026-10-29 (`date -Is` before writing). This amendment
applies contract B.1/B.3/B.4 from `wt/integ10` (restored f7-20 amendment).
Linux v6.1 `via_dri1.c:1109–1155,3144–3164,3269–3281` retains verified
CPU-fed PCI submission and the positive queue-empty/both-engines-idle proof.
OpenChrome 0.6.0 `via_exa.c:478–509` agrees with that idle order; neither
source authorizes concurrent engine programming. Mesa 7.11.2
`via_context.c:556–563` still bounds the existing two-unit implementation.
The exact source hashes and primary URLs are recorded below. The local
read-only sources were rechecked because the pinned upstream URL fetches
were unavailable. Resource Kit `wrkc28_8.htm:84–94` and
`wrkc26_5.htm:12–29` continue to support family separation and fallback.

The resulting implementation rule is to transfer only disjoint claimed
linear UMA outside ownership, checking the earliest total/phase/revalidation
deadline between chunks. Engine submission and restoration retain exclusive
ownership, an absolute execution deadline and an independent bounded restore
allowance. Guard corruption quarantines at detection, invalidates raster
evidence and retains claims and the attempt marker. Reserve a 64 MiB virtual
window (the existing UMA decoder's maximum), mapping only the active claim,
so a smaller scanout can grow the heap without losing admission. Probe entry
retries presenter contention through budgeted checkpoints. The shared
whole-context latch synchronizes stale attachments with an aggregate call
budget across presenter retries, preserving progress and returning `-EAGAIN`
until all shadows are current before releasing hardware ownership.
The latch slice is 20 ms across all presenter retries and attachments in
one submission attempt. It checks the deadline before entering each
download; an already entered backend download remains indivisible and
retains that backend's existing transfer bound. No new backend hook or
wire ABI is introduced. A 256-attachment fixture with 15 ms downloads and
busy presenter retries limits each call to 35 ms, keeps each synchronized
shadow fresh on `-EAGAIN`, and releases the heap exactly once after the last
attachment finishes.

Coordination check: `render3d.c` on `wt/f7-bgqual` matched this branch before
these edits. Only this worktree's shared latch is changed; the background
qualification branch's files are not edited. The lead must carry this shared
change when integrating the two branches.

The following source files were read, not inferred from the family name.
Research downloads are untracked under `build/downloads/f7-sources/`. Mesa is
the existing read-only lead download; the other files were fetched through
the GitHub read API because shell networking cannot resolve hosts here.
The NetBSD OpenChrome snapshot is the **same pinned mirror already audited
by the 2D import**, not a newly substituted donor. Review round 1 also audits the primary X.Org 0.6.0 release supplied by the
lead. Its idle rules and original-engine PCI path agree with the existing
2D donor. The archival libdrm cross-check remains unavailable; no
register depends solely on that unaudited archive.

| Source | SHA-256 (exact file/archive bytes) |
| --- | --- |
| [MesaLib-7.11.2.tar.bz2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2) | `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357` |
| Mesa 7.11.2 `unichrome/via_context.c` | `e27ed0512fa9fc94c8e623fa806a02a8f1077c7dca64be04d70c09d12a16d4d9` |
| Mesa 7.11.2 `unichrome/via_tex.c` | `aee039b70bd224a6291f76f07a2803ab214a58c208010861c0a56a3f631c2f83` |
| [Linux v6.1 via_dri1.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/via/via_dri1.c) | `a771a2993492494c09bf611a286711efd4df5111d9b1d1096202f4f7f78271c1` |
| [Linux v6.1 via_3d_reg.h](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/via/via_3d_reg.h) | `3a15988e861069e1052abd4ab4dde428d7ed5efb257da316715ab6db04bf2c64` |
| [Linux v6.12 accel.c](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/via/accel.c) | `30b1253f933a8820305db71d02d402e328c32acbf25337656fa75c0d1f4108c1` |
| [OpenChrome via_3d.c, NetBSD pin](https://github.com/NetBSD/xsrc/blob/947c2727683984b334ebe249fd981dad3e7a2f44/external/mit/xf86-video-openchrome/dist/src/via_3d.c) | `391ba3e986c031447580d7d4f70e15c02a9ecdef461f451274a04274ae59ed46` |
| [OpenChrome via_exa.c, same pin](https://github.com/NetBSD/xsrc/blob/947c2727683984b334ebe249fd981dad3e7a2f44/external/mit/xf86-video-openchrome/dist/src/via_exa.c) | `c67a146c670fcd7b2f1fef8ea06e161ba56438004c0f2841fb072b37ad6d838b` |
| [OpenChrome via_ums.c, same pin](https://github.com/NetBSD/xsrc/blob/947c2727683984b334ebe249fd981dad3e7a2f44/external/mit/xf86-video-openchrome/dist/src/via_ums.c) | `d21eb9ac3dc9776daff5a48dfea2fc89bea74b852633e0282fa61f845114ecab` |
| [OpenChrome via_dri.c, same pin](https://github.com/NetBSD/xsrc/blob/947c2727683984b334ebe249fd981dad3e7a2f44/external/mit/xf86-video-openchrome/dist/src/via_dri.c) | `184d507bf4b91d03d8a8d3617cd3f9dfab0217b1827a63bc71e8e934512632d5` |

Paths below with prefix `Mesa:` are relative to
`Mesa-7.11.2/src/mesa/drivers/dri/unichrome/`. `DRM:` denotes the pinned
Linux v6.1 `via_dri1.c`, which contains the verifier and PCI parser together
(there is no separate `via_verifier.c` at that tag).
`libdrm-2.4.15.tar.gz` is specified by the directive as
`6aa54bacb581f3d4fda6d9a0153446a61f238f5b57b3f9714f1346916bdb373d`;
that value is **not a locally verified download hash**.

The read-only vendor pack contains VIA display INF material (`cleviagr.inf`)
but no identifiable Unichrome register programming manual in the inspected
documentation. No vendor material was copied. Windows 98 Resource Kit
`wrkc28_8.htm:84–94` describes the generic/minidriver split and problems
caused by assuming unsupported acceleration; `wrkc26_5.htm:12–29` documents
disabling acceleration. These support preserving software fallback, not
inventing hardware restore semantics.

## Matched silicon and potential features

The existing `unichrome/driver.c` table is authoritative. Mesa's chip tags
are `Mesa:via_context.h:48–53`, in the following order. Mapping to those
names follows the existing Linux-backed 2D match table; it does not add PCI
IDs or qualify revisions.

| PCI ID | 2D chip name | Mesa chip class |
| --- | --- | --- |
| 1106:3122 | CLE266 | VIA_CLE266 |
| 1106:7205 | KM400 | VIA_KM400 |
| 1106:3108 | K8M800 | VIA_K8M800 |
| 1106:3118 | PM800/CN400 | VIA_PM800 |

Triangle setup consumes float X/Y/Z/[W], packed diffuse/[specular] colour,
and [S/T] for one or two units. Mesa declares the vertex attribute order in
`via_tris.c:747–800`, triangle primitive/shading/cycle in `:930–969`;
`via_3d_reg.h:177–232` defines the A/B masks. Lighting, transforms and
clipping remain CPU work. Potential state includes Gouraud/flat, depth
comparison and write mask, additive blend with source/destination factors,
alpha test, vertex fog and multitexture. The blend equation fallback is
explicit in `via_state.c:537–557`; the state emission is `:84–188` and
texture state emission `:191–500`. Fog tables and texture palettes are
rejected by DRM (`:1065–1089`) and are not planned here.

Potential texture formats include ARGB8888, RGB565, ARGB4444, L8, A8;
Mesa maps them in `via_tex.c:444–478`. Canonical resource shadows are
ARGB8888; the initial pure layout uses that format exclusively. D16 is the
initial planned depth format. Mesa emits 16/24/32 depth and stencil state
in `via_state.c:96–139`, but no D24S8/D32 feature is implemented or claimed.

**512 maximum, two potential units:** `via_context.c:556–563` sets ten
levels by default, eleven with `excess_mipmap`. Crucially,
`via_tex.c:501–506` says the engine supports only **ten** levels and drops
higher levels under that option. Thus 1024 is not evidence of an eleven-level
hardware chain. Do not advertise it without an explicit, qualified
resource/LOD policy. Width/height exponent fields alone are insufficient.

## Register and packet audit

The immutable command array is verified completely before PCI dispatch.
Values outside the implemented subset are refused.

| Encoding | Source |
| --- | --- |
| H2 `0xf210f110`; selector NotTex=1, Tex=2, CmdVdata=0; subtype in bits 24–31 | `Mesa:via_3d_reg.h:30–50,1617`; `DRM:1024–1058` |
| HEnable subaddress 00, depth enable/write, texture enable, alpha write (always on in the fixture) | `Mesa:via_3d_reg.h:236–258`; `via_state.c:90–93,1234–1246` |
| D16 base low/high/type, compare 10/11/12/15 | `Mesa:via_3d_reg.h:262–310`; `via_state.c:119–139` |
| Destination base low/high/format 40/41/42, ARGB8888 and local pitch | `Mesa:via_3d_reg.h:611–635`; `via_ioctl.c:771–775` |
| Clip TB/LR 70/71 and zero XY offset 7c | `Mesa:via_3d_reg.h:137–174`; `via_ioctl.c:757–775` |
| Colour write mask and ROP 43/44 | `Mesa:via_3d_reg.h:614–650`; `via_state.c:92–93` |
| Texture level low bases 00–09, packed high bytes 20–23, pitch exponents 2b–34, dimensions 4b/4c/51/52, level range 77, local ARGB8888 format 7b | `Mesa:via_3d_reg.h:691–813,884–895,972–1010`; `via_tex.c:543–607` |
| Texture general 00, unit-count bit 3 | `Mesa:via_3d_reg.h:763`; `via_state.c:191–205`; `DRM:908–910` |
| Triangle B `ec007400`, A `ee021000`, end/fire `ee121300`; four words/vertex X/Y/Z/diffuse, seven with W/S/T | A/B fields `Mesa:via_3d_reg.h:177–232`; emission `via_tris.c:747–809,930–969`; `DRM:915–1010` |

The helper's untextured triangle uses B=`ec007400` (X/Y/Z/diffuse,
**four** words per vertex); a textured packet adds W/S/T. Integer-to-IEEE
conversion rounds ties to even without kernel floating point. The independent
float fake engine decodes normalized D16 and reciprocal-W coordinates and
compares them with the production scalar renderer.

## Verifier rules and stricter local rules

All verification is side-effect free and starts from empty state on **each
stream**. It never trusts state inherited from a prior job. Results are
published only on complete success. Parsing consumes a bounded number of
words (at most the upstream 60000-byte PCI buffer limit, `DRM:89`).

| Rule | Upstream basis | Local restriction |
| --- | --- | --- |
| H2 state machine, selector-specific whitelists | `DRM:511–624,1019–1120,1355–1430` | Only H2; reject H1/video/Auto/palettes/AGP regulator, unknown selectors and empty groups |
| Nontexture subaddresses | `DRM:511–559` | Only the documented fixture state; reject every other subaddress even when upstream allows it |
| Split colour/depth address and memory location | `DRM:784–815` | Require low/high/format together, exact owner surface offset/pitch, full extent inside the claimed heap; D16/local only |
| Texture low bases, packed high bytes, pitches, dimensions, levels, location | `DRM:817–903` | Require each active level in local ARGB8888, exponent pitch >=32, POT <=512, all rows inside its exact owner resource; no AGP/system/palettes |
| Unit count | `DRM:908–910` | Two at most, explicit general selector required for textured vertices |
| Primitive B/A, vertex width, terminal fire | `DRM:915–1010` | Independent triangles only, exactly three finite bounded vertices; no lists/strips, missing/doubled fire or ambiguous vertex/header words |
| Verify all bytes before dispatch | `DRM:3144–3164` | The complete copied kernel command array is verified before any MMIO write |

Upstream only checks AGP texture bounds in `finish_current_sequence`
(`DRM:681–736`); it does **not** prove local VRAM ownership. Porting that
routine unchanged would permit writes to scanout. The local verifier must
match colour/depth/texture **resource extents**, including tails, pitch,
clip and nonoverlap, in addition to a disjoint heap. No per-client physical
address is part of the native API.

## Shared owner, heap, transport and state restoration

The 2D driver measures UMA from the northbridge and intersects it with boot
VRAM. The owner snapshots the registry and excludes scanout, the 2D
scratch lease, the upper cursor/firmware reserve, and every live MMIO page.
The pure planner takes these already measured inputs and returns a disjoint
page-aligned heap candidate; the owner must claim and activate it separately. Guard pages
surround every allocation, texture pool >=256 KiB. Surface pitches are
aligned to 32 bytes; canonical texture pitch is power-of-two, minimum 32
bytes (`Mesa:via_tex.c:674–690`); each mip is independent and guard-free
padding is zeroed before upload. LRU eviction and canonical shadows use the existing service.

PCI dispatch writes the verified selector to 043c and data to
0440+(burst&63), without bus mastering (`DRM:1123–1163,3144–3164`).
It is not a host ring, and copied command RAM must not be handed to DMA.
Before and after submission both engines must drain. OpenChrome
`via_exa.c:478–509` waits for positive queue-empty then busy mask 83 to clear,
as the current 2D owner does. Any implementation must add elapsed-time and
read-count bounds, dead-MMIO detection and the worker watchdog. CPU-fed
PCI performance and silicon precision remain unmeasured. The shared
generation/sequence/ordinal receipts, not a hardware tag alone, are fences.

### Write-only state handoff (D-F2)

Mesa `via_3d_reg.h:34–63` and Linux `via_dri1.c:1109–1163` expose writes,
not arbitrary HC state readback. The existing 2D owner never writes the HC
3D selectors: its VQ-disable selector is `00fe0000`, distinct from the
3D NotTex/Tex/CmdVdata banks. Under D-F2 the sole 3D writer therefore
re-emits its shadowed, validated, non-drawing baseline on every touched path,
then checks the offscreen 2D fill/readback/restore path. Address bindings in
the baseline always refer to the current owner's guarded resources; disabled
HC features cannot access them until a future complete state image and fire.
No arbitrary HC readback, reset or firmware-state preservation is invented.

After an uncertain timeout or fault a new idle proof is mandatory before
restoration writes. Persistent non-idle/dead/revoked MMIO forbids further
writes, quarantines both domains and retains the marker, claim and mapping.
A clean CPU-work timeout restores the baseline and 2D check, clears the fresh
marker and refuses admission without quarantining healthy 2D.

## Qualification, precision and admission

(Round 1 text; the record hook now only schedules the background worker,
see Review round 2.) Only the exact `3d=probe` token arms qualification. Prerequisites are a matched
existing PCI owner, active healthy 2D, exact 32-bit framebuffer, measured UMA,
registry-derived disjoint heap, mapping and fresh durable `3d-unichrome` plus
vendor/device marker. A retained marker refuses before engine or VRAM writes.
The owner records the revision without broadening the 2D match table.

Each scene independently enters/leaves the presenter, emits through the real
backend, restores the baseline, self-checks 2D and checks every resident guard.
Reference rendering, allocation and pixel comparisons happen outside the lock.
There is a five-second total budget, a 20-ms engine window and one-ms CPU transfer chunks, a 65536
read cap on waits, and yield callbacks between scalar slices/scenes. The
record hook has no asynchronous worker in this base; the lead must move this
hook to f7-13's background orchestration on integration with that work.

* Q1: <=64x64 colour+D16, clear, Gouraud, local textured triangle, owned
  linear copy, every colour/depth/copy pixel and every page guard checked.
* Q2: current mode-sized clear/textured/projective/copy scenes with independent
  restoration between scenes. Qualification cannot transfer to another mode
  or generation. The 2D self-check never touches scanout.
* Q3: 23 additional scene classes covering all five filters, both stages,
  combiners, flat colour, depth/alpha comparisons, valid blend-factor classes,
  REPEAT, negative/large UV and varying W. Nominal scalar error limits remain
  +/-2 channel and +/-1 D16. A failing textured pixel may match a conservative
  finite search within 1/16 base texel, using one common UV offset per stage
  for **all** RGBA channels and the depth/alpha outcome. Channel intervals or
  a wider byte tolerance cannot pass. The joint witness includes LOD within +/-1/16 octave. The finite search
  can conservatively refuse a conforming chip; it cannot accept independent
  per-channel or per-mip coordinates. Copy pixels must equal colour pixels
  exactly. Every pixel is checked, including clear/coverage regions.
* Q4: all three qualification flags, exact mode/generation, work bound
  `4*mode_width*mode_height`, two-MiB claimed texture pool and capabilities
  become active only after Q1–Q3 and restoration pass. Clearing the marker
  must succeed before an external consumer attaches.

The ordinary validator repeats the native encoder's f7-11 integer sample/LOD
admission bound: all emitted vertices use the 1/16-pixel screen grid; varying W additionally
requires W>=1/2, max/min<=4 and textures <=256; mip gradients satisfy the conservative existing scalar/encoder
bound. Validation is side-effect free apart from private command staging and
never reads a device or client pointer. A state refusal now latches the entire
service context to software. Completed hardware jobs have canonical readback
before this latch; no draw is partially emitted or replayed. opengl32 and
native GL consume the same per-generation capability snapshot and receipts.

Quake III's H1 state set (256 textures, D16 LESS/LEQUAL, REPEAT,
perspective/mips, two stages, alpha, additive/alpha/DST_COLOR blending) is
exercised through the production GL/GDI/copied-wire/renderer/fake-PCI path.
Detailed GPU/CPU counts and sanitizer limitations are recorded in the report.

## Risks and owner hardware procedure

Risks are UMA ownership/reserves, per-revision precision,
MMIO throughput, local-address validation and mip truncation. No VIA silicon
is available here and QEMU emulates none. After code review and host verification, the lead builds one canonical image
and records its SHA-256.
On a matching board, capture PCI ID/revision, measured UMA, mode/format,
registry heap/reservations and serial logs; confirm no retained marker; request
the explicit `3d=probe` path. Preserve phase time/error/guard records, verify
marker clearing after restore, and only then record admission. Reboot and
confirm qualification is repeated, test retained-marker refusal, mode
revocation and watchdog/fault recovery without touching scanout. No real VIA board is available here. None of these host results qualifies
silicon or authorizes admitting a chip without its own successful boot probe.

## Review round 1 — lead amendment 1

Research resumed 2026-10-26 (`date -Is` before writing). D-F2 resolves the
write-only HC handoff: the existing 2D driver writes only the VQ selector
`00fe0000` and the 2D register bank, never the HC NotTex/Tex/CmdVdata state.
The 3D owner is the only HC writer. Restore therefore re-emits a complete,
validated, non-drawing shadow baseline, including every state word the current operation touches. It then drains both engines and performs an offscreen 2D
fill/readback/restore self-check in the claimed heap. No HC readback is
invented. A failed restore, idle proof or self-check quarantines both engines
and retains the marker and claims (contract B.4 as amended by D-F2).

The implementation uses the existing render3d allocator, immutable canonical
texture shadows, fenced uploads and LRU eviction. Colour is linear ARGB8888,
depth D16, texture levels use the audited independent POT pitches. All
resources have two page guards. The owner claims a registry-derived UMA run
above scanout/2D scratch and below the last 64 KiB (cursor/firmware reserve),
intersected with the measured northbridge UMA and the boot VRAM size. No
memory-controller or GTT writes are needed for this family.

Transport ports the PCI H2 dispatch of Linux `via_dri1.c:1109–1163`:
selector to `043c`, group words to `0440+(burst&63)`. Before any emission the
entire immutable command array passes the restricted verifier. Uploads,
readback and commands share the 2D owner/presenter lock; waits have both a
read cap and an elapsed-time bound, including stopped clocks and dead MMIO.
No AGP regulator, host command ring, DMA or bus-master enable is emitted.

State encodings additionally use Mesa `via_state.c:807–945` (filter/wrap),
`:953–1218` (additive blend factors and alpha compare), `via_texcombine.c:44–76,
95–267,290–419` (texture combine expression), and `via_3d_reg.h:387–610,
906–970,1047–1430` (their bit fields). The source header is preserved verbatim
with its permissive copyright notice. The verifier further restricts these
registers to the finite state images emitted by the encoder; it never uses
the upstream register whitelist as permission for arbitrary values.

Clear/copy and the 2D self-check use the existing original-engine 2D format
(`engine.c:119–164`, Linux `accel.c` hw_bitblt_1): save/restore the 2D bank,
32-byte aligned pitches, bases in units of eight bytes, command last, drain
before any CPU read. Probe and rendering destinations are always resource
payloads within the heap, never scanout. The normal 2D self-check is a fill
into an owned offscreen word, not the activation probe which touches scanout.

Qualification uses the existing explicit `3d=probe` record-hook integration
(f7-13 is not present in this base). Each scene separately enters/leaves the
presenter, validates, executes, restores and checks guards. Reference rendering
and allocations happen outside the lock. Q1 covers <=64x64 clear/Gouraud,
depth, texture and copy; Q2 repeats at the current mode; Q3 exercises each
advertised precision/state class against the scalar reference; Q4 publishes
only those feature masks that passed. Deadline refusal after proven restore
keeps healthy 2D available. Physical qualification is per boot/generation;
host results do not authorize admission on real hardware.

Claims are deliberately conservative: no RGB565 framebuffer attachment,
D24S8/D32, stencil, fog, palette, border texture, L8/A8 special combine,
1024 textures or undocumented state. The ten-level 512 limit is unchanged;
`excess_mipmap` cannot establish an eleven-level chain. States outside the
implemented and measured precision envelope latch the entire context to
software before command submission. Native GL and opengl32 share the same
capability snapshot and the generation/sequence/ordinal fence service.

Exact source-file hashes follow; final commands, results and limitations are
in `build/codex/f7-30-report.md`.

## Exact source bytes audited in Review round 1

Mesa files below come from the [7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2).
Linux files come from the [pinned v6.1 tree](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/via),
with the existing [v6.12 2D donor](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/via/accel.c).
The primary [OpenChrome 0.6.0 release](https://www.x.org/releases/individual/driver/xf86-video-openchrome-0.6.0.tar.bz2)
is read from the lead's local archive. No source was downloaded from a secondary package provider.

| Exact file | SHA-256 |
| --- | --- |
| `Mesa:via_3d_reg.h` | `2259a766a80ec354489d127a9a486e9f8cf54c7963a8833f7d7c720c0680b8e1` |
| `Mesa:via_context.c` | `e27ed0512fa9fc94c8e623fa806a02a8f1077c7dca64be04d70c09d12a16d4d9` |
| `Mesa:via_context.h` | `e0a11ad6898be40fe6d0a0e39fa6164da20cd1fe9ac3d336c28b0e56546735eb` |
| `Mesa:via_state.c` | `ecfd2a8251d27bb846bba881f5f543505db7593e5efa8138a83a4976a4e1b2cb` |
| `Mesa:via_tris.c` | `b5011192e1978bc95a83cca6cc395954b62c08370c0833de128a089ebfb749ed` |
| `Mesa:via_tex.c` | `aee039b70bd224a6291f76f07a2803ab214a58c208010861c0a56a3f631c2f83` |
| `Mesa:via_texcombine.c` | `5898ec58e61ceb813861e5e1feec07b6441f679d0addfa90d83b2e0f1456d7af` |
| `Mesa:via_ioctl.c` | `bc2b45d626a4250668fee6574765aefc89848084f5c0135abe561128208bef2a` |
| `Linux v6.1:via_dri1.c` | `a771a2993492494c09bf611a286711efd4df5111d9b1d1096202f4f7f78271c1` |
| `Linux v6.1:via_3d_reg.h` | `3a15988e861069e1052abd4ab4dde428d7ed5efb257da316715ab6db04bf2c64` |
| `Linux v6.12:accel.c` | `30b1253f933a8820305db71d02d402e328c32acbf25337656fa75c0d1f4108c1` |
| `xf86-video-openchrome-0.6.0.tar.bz2` | `da2975c6379358de52c1257710c67eb59139a7f0a1cd28d00cc64cc3e1c02f75` |
| `OpenChrome 0.6.0:via_3d.c` | `391ba3e986c031447580d7d4f70e15c02a9ecdef461f451274a04274ae59ed46` |
| `OpenChrome 0.6.0:via_exa.c` | `c67a146c670fcd7b2f1fef8ea06e161ba56438004c0f2841fb072b37ad6d838b` |
| `OpenChrome 0.6.0:via_ums.c` | `ff812b3ee8add1d48663d1b9530b8489623aa7b963e42ada82afdf77a913b05a` |
| `Resource Kit:wrkc28_8.htm` | `b2d6f278399bf6bf06ba3a9a91915735133fa428d5c232fcc2c25c0f4694b7d3` |
| `Resource Kit:wrkc26_5.htm` | `4e115ceba3762aeceefe86bd40b6a242f3be0d52e35f11c44020197244f04a64` |

The Resource Kit files were read in place, never copied; they support only
universal-driver/family separation and software fallback. The older source
hashes above remain the original audit record. OpenChrome 0.6.0 `via_ums.c`
differs from the pinned NetBSD snapshot; no new access setup was imported
from it. PCI idle/submission uses `via_exa.c:475–509`, `via_3d.c:400–544`
and Linux/Mesa, without altering the existing 2D activation recipe.

The inherited marker/layout verifier additionally rejects incomplete shader
images, mixed vertex strides, all unlisted subaddresses, nonlocal memory,
foreign addresses even if later overwritten, overlapping resources, missing
page guards, excessive counts, invalid floats and unbounded work. Exact
aliasing of a texture bound to both units is allowed; aliases never provide
an additional allocation.

## Shared-service integration details

The native service now has an internal `whole_context_fallback` backend
option. VIA enables it: after a supported API request is refused by the
hardware predicate, completed canonical shadows remain authoritative and the
whole context retires its VRAM slots before software resumes. The existing
Savage's separately tested per-job transition policy remains unchanged.
This is an internal kernel interface, not a syscall or SDK record.

The display driver's retained-attempt declaration now includes its exact
`accel-3d-unichrome-1106-%04x.cfg` path alongside both older 2D marker paths.
The internal declaration capacity grows from two to three; no public SDK
header or wire record changes. Administrative retry can therefore clear the
retained 3D attempt through the existing keyed retry procedure.

### Precision oracle refinement

High-frequency checkerboards exposed the ordinary scalar renderer's Q16
barycentric-weight truncation as a separate error source. Qualification uses
the scalar sampler/combiner with rational half-pixel edge weights, as the
existing Savage precision oracle does. The rational coordinates use the X/Y/Z/W and texture attributes emitted by
`Mesa:via_tris.c:747–809` and the existing per-family precision contract.
This does not change ordinary software rendering. A private, read-only scalar
probe-pixel helper evaluates a single cleared triangle with one common
UV/LOD offset per stage. Every witness stays inside 1/16 base texel and
1/16 octave; all RGBA channels and the depth/alpha outcome must match that
same witness within the unchanged byte/D16 tolerances. Independent channel
intervals cannot pass. Projective textures are limited to 256, consistent
with the existing native GL recovery contract; the affine path retains 512.

The 2D bridge saves/restores only the eight state registers it writes:
`04,08,0c,10,18,30,34,38` (Linux v6.12 `accel.c:39–156`). It never echoes
reserved register holes. Status is the dead-MMIO sentinel; a legitimate
`ffffffff` foreground colour is preserved as data. CPU transfers check
one-ms row/512-byte chunks independently of the engine's 20-ms deadline.
Before each engine wait and each CPU row, the owner heap lease remains
part of the generation/registry validity proof.

The high-frequency qualification includes observable per-level mip colours,
independent red/green filter ramps (at least 32 distinct levels per stage),
projective checkerboards, and alpha tests with independently visible depth
outcomes. Negative engines that replace filtering with nearest, force level
zero or ignore reciprocal W must refuse qualification while retaining
healthy 2D after a proven restore.

## f7-unify2 integration audit

*Historical: this audit describes the partial branch (58b959903) that
integration 10 merged. Review round 2 below supersedes its status.*

Rechecked Linux v6.1 `via_dri1.c:1017-1089,1431-1465,3136-3175` and
Mesa 7.11.2 `via_context.c:556-563` / `via_tex.c:501-506` against the
read-only lead copies. The stream is verified before PCI dispatch; the
hardware chain is truncated to ten mip levels. The integration retains
NOT_IMPLEMENTED, no backend factory and zero hardware caps, places the
status row and contract section between SiS and VMware in directive order,
and keeps both the 2D and pure 3D host tests in the kernel runner. There is
no raster backend/H1 implementation to nominate in the GL family table.
No register sequence, public ABI or qualification claim is added.

The lead's D-F2 decision in the [f7-32 amendment](../directives/f7-32-s3-virge.md)
now permits re-emitting a driver's shadowed baseline when it proves exclusive
ownership of write-only 3D state, followed by a mandatory 2D self-check on
every probe path. This supplies the policy route requested in the earlier
restore-blocker discussion; proving that ownership and implementing the
baseline, interlock and self-check remain future work. It does not qualify
the present RAM-only helpers or change NOT_IMPLEMENTED.

## Review round 2 — background qualification, resident attachments and budgets

Date: 2026-10-29 (`date -Iseconds` before writing). Directive:
[f7-30-r2](../directives/f7-30-r2.md). Base: round 1 (`4da262988`) merged
with integration 10 (f7-unify2, the Intel/Rage 128/Voodoo/SiS/ViRGE
families, f7-13, f7-15 and f7-27 from main). No register encoding is added
or changed: every engine access is still the round-1 audited Mesa 7.11.2 /
Linux v6.1 / OpenChrome 0.6.0 programming. The new code is CPU access to
the already claimed linear UMA heap, owner orchestration and policy.

### Base and family harness (finding 1)

Integration 10's shared code is kept: the f7-27 whole-context fallback in
`render3d.c`, the `render3d.h` fields and `DISPLAY_ATTEMPT_FILES` 3. Two
additions are generic and inert for every other family:

* before a whole-context latch retires a context whose backend has
  `download`, the service synchronizes each stale device-resident
  attachment (`sync_owned`); a passing presenter conflict returns `-EAGAIN`
  for the whole submission. Without this the latch would discard pixels
  that only the device holds. The last hardware context retired by the
  latch also calls `unreserve`, as `collect()` does on destruction;
* `render3d_scalar_probe_pixel` (read-only qualification oracle) now
  refuses RGB565, D24/S8 and stencil requests; it models ARGB8888/D16
  only and keeps its round-1 arithmetic on the refactored helpers.

VIA registers on the harness exactly like the other integration-10
families: `KERNEL_FAMILIES['unichrome']` (`GL_KERNEL_FAMILY_UNICHROME`)
selects `kernel_unichrome.c` through `kernel_engine.c` and the shared
`quake3.c` H1 replay; the status table lists VIA as `R3D_UNQUALIFIED`;
the implemented feature mask is `UC3D_FEATURES` (no stencil, so the later
shared stencil flags select software).

The Q1–Q4 probe no longer runs in `record()`. The record hook only
schedules (contract B.1, f7-13 model, as `savage3d_owner.c` does): an
idle-priority `unichrome-3d-probe` task waits for the first desktop frame of
the generation (`desktop_presented`), then runs the gates with a 5 s total,
1.5 s per gate and 1 s per marker operation. `probe_checkpoint` yields the
CPU between reference slices, comparisons and scenes, and enforces the
budgets with a frozen-clock work bound. After Lead amendment 1, only engine
work takes ownership: uploads, complete guard checks and downloads use
disjoint claimed linear UMA in 128-access checkpointed chunks outside it.
Allocation is checked before and after each request; initialization and
shadow copies use 4 KiB chunks, texture generation uses 128-pixel chunks.
The non-yielding owner check clamps every chunk to the earliest total,
phase or 250 ms recheck deadline, including after a checkpoint resumes.
An initial short entered idle proof precedes the first UMA transfer; each
scene restores and leaves before readback. Presenter entry retries through
up to 4096 budgeted checkpoints. Allocation, scalar rendering and comparison stay outside ownership, and
qualification scratch is page-backed and charged to the render3d RAM
ceiling (the small kernel heap refuses requests above 2040 bytes). The
`3d=probe` token, durable `3d-unichrome` marker and retained-marker refusal
are unchanged. A budget overrun with a restored, idle engine is a clean
refusal: the marker is cleared (its CLEAR has its own bound) and 2D keeps
running; only an uncertain writer, guard damage or a failed restore
retains the marker and quarantines.

### GPU-resident attachments (finding 2)

`execute` no longer reads colour, depth or the copy target back. The
service marks them stale and the `download` hook copies one attachment only
when the CPU needs it (READ, the latch above, a CPU presentation). Uploads
are skipped when the job's first engine operation overwrites the whole
attachment (full colour/depth clear, the copy into the linear target), so a
frame that starts with a clear is GPU-only. Runtime transfers run in
128-access windows: each proves the owner mapping, checks one absolute
transfer deadline and yields only the presenter mutex
(`fbdev_render3d_yield`, the f2-92 slice rule); the drawing claim stays
held. Runtime jobs sample each guard page every 256 bytes; uploads,
downloads and every qualification scene check the complete guard pages.
`reserve`/`unreserve`: the heap is claimed and mapped for qualification and
then for the first..last hardware context only, at the same addresses
(`-EAGAIN` otherwise); `prepare` runs the cached revalidation at lease
publication. H1 evidence: a complete or multipass frame performs at most
two on-demand downloads (colour and depth, opengl32's frame-end sync)
instead of three attachment readbacks after every job.

### Texture pool (finding 3)

The pool is the whole free UMA run left after the mode's attachments:
`texture_bytes = heap - (2 x (colour + 8 KiB) + depth + 8 KiB + 24 KiB)`,
page aligned, with a 256 KiB minimum; the 24 KiB is one extra 64-square
target (native minimum/self-test). During qualification the pool is the
two-MiB probe area holding both probe mip chains. `uc3d_heap_candidate`
already returns the whole largest free run, so this matches
`savage3d_owner.c`.

### Work bound (finding 4)

`validate` measures work exactly as `render3d.c` and opengl32's admission
do: the sum of `ceil(span X) x ceil(span Y)` (`uc3d_request_work`). Work
above the bound returns `-EAGAIN` (split request), never `-EOPNOTSUPP`, so a
batch packed exactly to `max_pixel_work` stays hardware and an oversized
one cannot latch the context.

### Mode independence (finding 5)

Aligned with the f7-15 Savage model. Raster evidence is keyed by PCI
vendor/device/revision, framebuffer base, measured UMA and boot VRAM. Q1
(minimum) and Q3 (23 precision scenes) run at 64x64 and Q3 is mode
independent. Q2 runs once per layout for the current mode, then 640x480,
1024x768 and 800x600 (each an optional gate; a size whose attachments and
the probe pool do not fit the heap is refused without a write). After a
mode switch the record hook or the lease's `prepare` nominates a bounded
revalidation: a fresh Q1 within 250 ms in the new generation, then Q4 for
that mode from its cached Q2. A mode without a qualified Q2 size runs in
software, and 3D returns when a measured mode is selected again; it is not
off for the rest of the boot. The contract's "current mode only" for Q2
admission still holds per mode: no admission uses another size's
measurement.
The virtual reservation covers the existing northbridge decoder's 64 MiB
maximum; only the current heap claim is physically mapped. With 16 MiB UMA,
one page of 2D scratch directly above scanout and a 64 KiB upper reserve,
the 1024x768 and 640x480 heaps are respectively 13,561,856 and 15,478,784
bytes. The round trip between those modes retains admission and the same
virtual window, with fresh Q1 rechecks and balanced claim releases.

### Budgets (finding 6)

Q2 measures the engine time of each mode-sized scene (clears, draw and
copy, in the service pixel measure) and the CPU time per VRAM access of its
readback. The slowest rate per size is kept. Q4 derives for the selected
mode: `max_pixel_work = min(4 x frame, 16 ms / fill_ns)`, then capped so
`fill_ns x (work + 3 x frame) x 4 <= 250 ms`; a chip that cannot admit 4096
pixels under that cap refuses Q4 cleanly. One absolute execution deadline
covers clears, depth clear, all triangle dispatches, copy and their drains:
`fill_ns x (work + 3 x frame) x 4 + 1 ms`, never below the original 20 ms
window. Each individual hardware wait also keeps its independent 20 ms
limit and frozen-clock read cap. Restoration has one separate 20 ms
allowance shared by 2D register recovery, HC baseline, self-check and
runtime guard checks; it does not restart the execution allowance.
A CPU transfer deadline is
`transfer_ns x accesses x 4 + 20 ms` (presenter-yield slack), at most 2 s;
before Q2 has measured it, the probe's 1.5 s gate bound applies. Every wait
also keeps the 65536-read cap. Guard CPU windows retain the independent
1 ms bound, excluding scheduling time. A job past its deadline whose engine then
proves idle restores the baseline and the 2D self-check and fails only its
context (`-ETIMEDOUT`), without quarantine.

### Tests (finding 7)

* The latch test draws on hardware, leaves colour/depth/copy device-resident,
  submits a refused state and checks that the latch downloads all three,
  then compares the software result with an independent oracle built on
  the hardware-rendered pixels.
* The VIA H1 family run adds a `refusal` scope: opengl32 refuses fogged
  models (`refused_fog=600`), replays its unsubmitted journal in software
  and keeps the context software (`context_software` 798, then 2400).
* New runtime tests: work bound (fractional batch packed to the bound, +1
  pixel, 20000 random batches against the service formula), resident
  attachments (upload skips, sampled guards, one download per READ) and
  Q2-derived budgets with a slow fake engine and a late job that fails its
  context cleanly. The owner test drives the background worker, the
  revocable heap, the mode-sized pool and cached evidence across
  64x64, 640x480, an unmeasured 720x400 (software) and 1024x768.
* Lead amendment 1 regressions inject guard corruption during an optional
  Q2 download after the post-execute guard proof, check immediate quarantine,
  cached-evidence invalidation and marker/claim retention, run the realistic
  1024x768 -> 640x480 -> 1024x768 round trip, present desktop frames through
  the shared exclusion fixture during slow transfers, exercise gradual
  phase/total/recheck overruns, retry seven busy entries and bound permanent
  contention. A clear/depth-clear/copy-only job tests the cumulative execution
  deadline and successful restoration. The shared service tests all 256
  stale attachments across paced latch retries and checks release ordering.

### Remaining risks

Q3 re-uploads both probe mip chains per scene (round-1 design); on slow UMA
the 1.5 s gate bound can refuse a working chip, which is a clean refusal
recorded with its phase times. No scanout hook is implemented: a GL frame
is presented by a CPU read of the linear copy. Physical qualification on
VIA silicon is still required; host fake-engine results do not qualify a
chip.


## f7-bgqual scheduling audit (2026-10-29)

VIA already follows the f7-13 idle worker lifecycle, uses page-backed scratch,
and keeps device/layout raster evidence with a short Q1 mode recheck. This
directive preserves that implementation; its existing host suite remains
required regression evidence.

See [the common audit](../validation/f7-bgqual.md).

## Complete Linux DRM module (fx-viadrm, 2026-11-25)

The 3D path described above is the PCI register-pair transport. The
renewed beta scope (owner decisions of 2026-11-25) requires the complete
Linux v6.1.100 VIA module beside the Mesa 7.11.2 driver. Its AGP command
ring, interrupt/vblank/event, PCI DMA blit and XvMC futex paths are now
compiled whole in `src/kernel/drivers/video/unichrome/via_drm/` with host
evidence; the contract is [via-drm-complete.md](via-drm-complete.md) and
the record [fx-viadrm](../validation/fx-viadrm.md). Rules that bind this
family's owner when it admits the module:

- The owner is the DRM master and performs the OpenChrome 0.6.0 master
  sequence (AGP, FB heap, maps, IRQ, ring) behind `display3d.cfg` switches;
  the PCI transport here stays the fallback and the PCICMD path.
- Every engine entry of this owner (3D `enter`, 2D native operations,
  self-checks, mode change, DOS handoff) first takes `uc_via_engine_claim`,
  which quiesces the ring within the 500 ms budget, and restores the HC/2D
  baseline before `uc_via_engine_release`.
- Client ring streams carry the client's register image as a prologue and
  pass the same footprint checks as PCICMD before any ring write.
- The ring is 2 MiB (a power of two of at least 1 MiB is required by the
  upstream ring code); `reg_pause_addr` is 0x418 for the four admitted IDs.
## fx-gpugates: functional admission supersedes evidence holds

The owner's driver rule 1 and fx-gpugates supersede historical requirements in
this record to wait for a board, tester, qualified profile or pixel-reference
result. Implemented paths attempt bring-up on the running machine. Successful
command completion and safe ownership/restoration authorize use; bounded hangs,
bus faults and memory-containment failures quarantine the affected path for this
boot and keep unproved writers' resources retained. Attempts and fallback causes
are recorded. Comparisons and field reports remain diagnostics.

This amendment does not complete an absent port or invent a hardware capability.
Upstream chip tables describe programming differences, not tested-board lists;
explicit user settings and live resource/protocol checks still apply. See the
[source/decision record](../validation/fx-gpugates.md) and the family ledger in
`config/hardware-support.json` (implementation tiers are independent of report
status).

The existing 2D/Mesa owner already admits through live engine and guard checks, bounded execution and restoration. Precision comparisons are diagnostics. Upstream chip/format limits and actual UMA ownership checks remain functional prerequisites.

## fx-viadrm Round 2 owner integration

The Round 2 amendment in [via-drm-complete.md](via-drm-complete.md) supersedes
the switch/admission proposals in the earlier complete-module section.
UNICHROM.CKM now includes the complete Linux VIA module and OpenChrome's
DRI1 master, using the existing display owner. AGP defaults on, the existing
explicit off setting keeps PCI, and routed interrupts are installed without
a new key. Native/PIO handover, shared SAREA mapping and unlocked Mesa
vblank waits have host coverage. Physical-board evidence remains separate;
no board-list or evidence hold is added to runtime admission.

## fx-gpuhist round 26: conversion inside the family's copy

UniChrome has no conversion path because no 5:5:5 desktop reaches it: the client renders R5G6B5 only (Mesa 7.11.2
`via_screen.c viaFillInModes`, `HC_HDBFM_RGB565`), `uc3d_framebuffer_format` qualifies 16 bpp only as R5G6B5 and
`qualified()` re-checks the engine's own screen on every present. openchrome 0.6.0 drives a depth-15 screen only as the
DDX's 2D screen (`via_driver.c` palette `case 15`, `DRM_FORMAT_XRGB1555`), with no 3D visual. The 2D copy (`VIA_GEM_16bpp`)
cannot convert, so `unichrome3d_backend.c layout_held` refuses a 5:5:5 screen before any access (`-EACCES`); the round 25
refusal is not lifted and a test pins it. Record: `docs/validation/fx-gpuhist-r26-A2-convert.md`.
