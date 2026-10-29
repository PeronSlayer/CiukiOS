# S3 ViRGE S3d candidate backend (f7-32, Review round 1)

This supersedes the source-acquisition audit. Lead amendment 1 supplies the
primary-source bytes and D-F1/D-F6/D-F7. The code is a **restricted candidate**,
not a qualification of silicon. Native attachment stays unavailable in this
checkout: the real typed RGB565 attachment owner is not integrated, and no
real ViRGE has passed Q1–Q4. The shared ABI now has typed RGB565 resources;
that alone does not supply this family's owner or open its attach gate. No image may infer a
qualification from the fake engine. There is no new public ABI.

## Sources and decisions

Primary URLs: [S3 August 1996 databook](https://vgamuseum.info/images/doc/s3/virge.pdf),
[preliminary manual](https://vgamuseum.info/images/doc/s3/old/86c325_virge_manual_preliminary.pdf),
[Mesa 6.5.3](https://archive.mesa3d.org/older-versions/6.x/MesaLib-6.5.3.tar.gz),
[X.Org 1.11.1](https://www.x.org/releases/individual/driver/xf86-video-s3virge-1.11.1.tar.xz).
Downloads are the lead's read-only copies; only relevant Mesa/X.Org source
members and PDF text extractions are under this worktree's ignored
`build/downloads/f7-sources/virge/`. No upstream implementation is vendored.
SHA-256 pins, including every cited source file, are listed below.

The original databook §19.4, pp.19-30–32, defines destination 001 as
**ZRGB1555**, not RGB565; Mesa `s3v_regs.h:283–291` agrees. Therefore 001 must
never be treated as RGB565. The candidate uses destination 010, packed RGB888
in a guarded offscreen staging surface, converts completed pixels to RGB565
by truncation and bit replication, and keeps opaque canonical ARGB8888 RAM
shadows. Each submitted triangle is a separate conversion boundary, including
before the next blend. This implements the D-F1 arithmetic, without changing
scanout, STREAMS or the existing RGB565 2D mode. Typed RGB565 resource nomination
and native/GL attachment advertisement must wait for the real owner; existing untyped
ARGB resources must never be silently relabelled RGB565. DST_ALPHA and its
inverse refuse. There is no widened expanded-eight-bit tolerance: comparisons
use at most one 5/6/5 unit and one D16 unit.

Contrary to the original directive's transport summary, the pinned Mesa
`s3v_macros.h:43–106` and `s3v_tritmp.h:764–775` use DMA buffers. None of that
transport is reused. MMIO execution is specified by S3 §15.1, §15.4.5.2,
§19.4 and Appendix B.4. The FIFO reservation is one word per status observation,
using X.Org `s3v_accel.c:976–989`; idle is the existing 2D signature
`(status & 0x3f00)==0x3000` (`regs3v.h:263–271`). Waits have both a deadline
and a read cap; no DMA, reset, clocks, memory-controller or PCI writes occur.

The Windows 98 Resource Kit Display Driver Overview,
`wrkc24_3.htm:202–212`, describes DIB fallback for unaccelerated operations.
It is architectural context, never a register source. The driver pack under
`third_party/drivers/` contains no filename matching ViRGE/S3v/86c325; no
proprietary bytes are copied. The preliminary manual's p.20-32 agrees on
the texture-size exponent 9; its incomplete PDF text extraction is not used
as the authority for destination encodings.

## Device and feature scope

The 2D match table remains authoritative: 5333:5631 (ViRGE), 883d (VX), 8a01
(DX/GX), 8a10 (GX2), 8c01 (MX), 8c03 (MX+). Only **5631** has a complete
3D register source in this source set. Later revisions remain software-only:
X.Org identifies them (`s3v_driver.c:162–181`) and their 2D FIFO differences,
but does not establish their 3D interpolation equivalence. No later-chip
texture limit is advertised. The original-chip manual p.19-31 specifies
512x512, contrary to the initial directive's 256 maximum; this implementation
voluntarily caps textures at 256, one unit, one level. Mesa
`s3v_context.c:92–94` has FIXME limits, so is not used to increase them.

Implemented candidate states: flat/Gouraud, all eight constant-Z D16 tests,
depth write, opaque output or untextured SRC_ALPHA/ONE_MINUS_SRC_ALPHA
(S3 §15.4.8.5, p.15-30; lower alpha increases destination contribution),
one opaque RGB565 texture converted to documented ARGB8888 texels, nearest
sampling, REPLACE, and constant in-range U/V. Constant U/V makes reciprocal-W
variation irrelevant to the rational texture coordinate. Variable coordinates,
bilinear, mipmaps, two stages, non-REPLACE combine, alpha test, other blend
pairs, fog and repeat refuse before emission. Alpha testing has no register
in this original-chip command set (Mesa `s3v_state.c:54–70` is a FIXME).
The fog source alpha conflicts with source-alpha blend (S3 p.19-31).
No claim is inferred from that FIXME or from the hardware feature list.

The current integer encoder admits one triangle per request, with a vertical
left edge and horizontal top edge, integral positive coordinates in cyclic top-left/bottom-left/top-right
order, and width
exactly twice height, at most 64x32. This avoids ambiguous on-edge pixel samples while
qualifying the bottom-to-top scan converter. Constant Z avoids undocumented
accumulator rounding at equality. Gouraud gradients use documented S8.7;
other geometry is software pending a larger sample/coverage proof. The
candidate is deliberately demo-class. Quake III's world geometry, lightmap
second stage, mipmaps, alpha test and typical blend pairs fall back for the
whole GL context. H1 counts must be measured with the actual provider;
synthetic eligible triangles do not establish a game acceleration rate.

## Register audit (all MMIO dwords, read/write)

Each emitted register is read before the first write; documented writable
fields are restored. Undefined reserved read bits are masked to zero on
writes and excluded from restoration comparisons (S3 register-description
rule: reserved bits may only be written zero). Address
encodings are corroborated by Mesa `s3v_regs.h:180–271`. S3 §19.4 pages:

| Register(s) | S3 page | Purpose / restrictions |
| --- | --- | --- |
| 8504 (read only) | §22 pp.22-1–2 | Shared FIFO / idle, dead MMIO refuses |
| B4D4, B4D8 | 19-24 | D16 / RGB888 base, quadword aligned, below 4 MiB |
| B4DC, B4E0 | 19-25 | Inclusive clipping, target bounds |
| B4E4, B4E8 | 19-26 | Destination/source pitch, Z pitch, 12-bit multiples of 8 |
| B4EC | 19-27 | ARGB8888 texture base, quadword aligned, below 4 MiB |
| B500 | 19-30–32 | Command, clip, 24-bit destination, nearest/unlit texture, D16 compare/update, source-alpha blend; AE stays zero |
| B504, B508 | 19-38 | Base V/U zero |
| B50C–B538 | 19-39–45 | Texture deltas/start; all deltas and W/D zero, constant affine U/V S12.19 |
| B53C–B550 | 19-45–48 | GB/AR X/Y deltas and starts, S8.7 |
| B554–B55C | 19-48–49 | Z deltas zero, constant S16.15 start |
| B560–B574 | 19-50–52 | Minor/major X slopes/starts, S11.20 |
| B578, B57C | 19-53–54 | Starting Y and two scan counts / left-to-right bit |

No texture-border/fog/palette/line/2D register is touched by the candidate.
The command write is the only trigger (AE=0); NOP disables autoexecute before
restoring parameter words. An incoming start register with a forbidden sign bit refuses before writes.
Reserved command opcodes/field encodings also refuse; AE=1 alone is not
a restoration proof. An incoming command with AE=0 and a non-NOP opcode
refuses **before any write**, because restoring it would itself launch a draw.
An AE=1 image is restored last after the trigger register, so cannot execute.
Unlike the write-only D-F2 case, these registers are documented readable;
readback failure, restore mismatch or unproved idle quarantines and retains
ownership. Never emit a saved executable command to recover a timeout.
The owner must prove the 2D path again before any positive boot admission.

## Ownership, qualification and unresolved integration

Service resources reserve a page guard on each side of padded data; offsets
are relative to an externally claimed heap and never client-supplied device
addresses. Validate checks all extents, kinds, dimensions, canonical byte
counts and pairwise disjointness before CPU or MMIO writes. No whole-VRAM
mapping is a reservation. Texture upload is from canonical RAM only; existing
service pinning/LRU owns eviction. The candidate uploads the selected texture
on every execution, so offset reuse cannot retain stale texels. CPU uploads,
clears, readback and copy are inside the proved extent. Guard checks precede
and follow drawing. A fault retains the allocation and closes qualification.

Fences remain service generation/sequence/ordinal receipts. Execute proves
idle and restoration before publishing RAM shadows. There is no hardware tag
that can authenticate a client receipt. Qualification bits are per-device,
per-generation and reset on loss. No family name is added to generic code.

Q1–Q4 cannot be asserted by this checkout's native owner. Its attach hook
refuses and publishes zero capabilities. Before enabling it the lead must
connect the existing typed RGB565 contract and provide the owner with: a registry-produced
4-MiB-bounded disjoint heap, generation-pinned presenter entry/exit, durable
`3d-s3virge` marker, budgeted f7-13 scheduling (or adapted record hook), and
an independent 2D self-check. These are explicit remaining integration tasks,
not assumed callback guarantees or host-model hardware evidence.

`virge3d_probe.c` implements the candidate qualifier, with owner-only claim,
marker, allocator, clock and 2D-self-check callbacks. It preflights mode-sized
fit with a guarded 256x256 texture before arming the exact marker key and PCI
identity. Q1 runs <=64x64 clear, Gouraud, constant texture, D16 and copy;
Q2 runs full-mode guarded surfaces and conversion, including the far corner;
Q3 runs 23 reduced-family phases (eight depth functions, flat, blend,
texture/constant-projective coordinates and explicit refusals for the other
states) through the same encoder and independent scalar reference. CPU oracle
work and yields run after releasing the owner. A total budget and bounded
scalar-slice count prevent a stuck clock from causing an unbounded job.
Insufficient full-size space refuses before any engine write; healthy budget
refusal restores and clears the marker after the 2D self-check; hardware,
guard, restore or 2D-self-check faults retain it. Marker-clear failure refuses.
Q4 sets only private candidate flags after all these checks. Native attach and
application snapshots remain closed until the typed format/real-owner
integration and silicon evidence exist. CPU-only scratch is always freed;
no DMA references it, and the caller retains every VRAM claim on failure.
These host callback proofs are not a replacement for the real-chip gate.
No timeout can mark a phase passed.

Integration with f7-unify2 uses main's existing opt-in whole-context fallback
hook for this candidate. The generic native service and the Savage fallback
tests remain identical to main: no unconditional second latch is imported.
The independent ViRGE family fixture selects the actual unqualified provider
through the shared GL family table and copied-wire transport. Complete and
multipass H1 frames remain entirely software, with zero engine/memory writes;
no fake positive qualification or Savage-only scanout proof is substituted.

The integration replay checks zero provider caps and actual GPU/CPU/write
counters, rather than treating `PFD_GENERIC_FORMAT` as a per-context hardware
qualification bit. Main's `gdi32/pixelformat.c:41-47` keeps its format-template
flags when the acceleration mask is zero. Microsoft's
[PIXELFORMATDESCRIPTOR documentation](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-pixelformatdescriptor)
defines that flag in terms of the GDI generic implementation versus a device
driver implementation; it does not prove this provider's current-boot gate.
The shared pixel-format code and ranking remain unchanged.

Hardware procedure after these remaining integrations: run host checks, have
the lead build the canonical image, record SHA-256, PCI revision, RGB565 mode
and measured reservation inventory. With a writable durable store and no
retained marker, request `3d=probe`. Preserve serial and disk logs; require
separate Q1/Q2/Q3/Q4, guard/restore and 2D self-check passes in that boot.
Interrupted probes keep the marker and must not retry automatically. An owner
must review a retained marker before clearing it. No QEMU ViRGE evidence is
possible. No hardware FPS claim is made.

## SHA-256 source pins

| Source file | SHA-256 |
| --- | --- |
| `virge.pdf` | `9178eb4f908b709c34e7245c048c99413741ab42a8605cc03b92d4ad0318d34f` |
| `86c325_virge_manual_preliminary.pdf` | `25575d34926c1622b0d8c7f896aa9a7a3e161eeb2e5a6aa9d8e3c9e1e1550576` |
| `MesaLib-6.5.3.tar.gz` | `4818e4bad10155dcf0507c5290aec38e21aa029a260fd272754baddf23a06caf` |
| `xf86-video-s3virge-1.11.1.tar.xz` | `ced03d9075d6bdbbc38d1d4742bfdf21e0e06fba19a2dfb159cd5d9a0766eee3` |
| `s3v_regs.h` | `31eea60599b8a6b8ac24db47f91cbab559a5bdeccf7a952f72051c075e9440c8` |
| `s3v_macros.h` | `a2ab3f1822fad7419131c2d138a50c7b9847b3f2781926e7a9ea1a9ab1c3fda5` |
| `s3v_context.c` | `eca17334c5d7f486ac301e8abab3997f0dd5a0d62860d0a89fb3bd09e6920164` |
| `s3v_tritmp.h` | `e78a8e0d5ace7f8b5de3f44df99be0b30ff1123eb2f60fcac0cd3dc2a0042f8c` |
| `s3v_state.c` | `81610a45b8b9d374ec866dc86af1b89ece40c5f17f8ea5c3a1ec9b4b071cca32` |
| `regs3v.h` | `83a04179c07cbc769de6c1dd9a83d70e24cb51bcd894557054a7b46362c27894` |
| `s3v_accel.c` | `0caaa61fe20892a15d1688250d91f7965c7cab02129164a88af578109097b7e4` |
| `s3v_driver.c` | `e3c720395d1aebf7ce4f1236eb54cab52e8d1143c39ec6fb88c1edfba26322c4` |
| `wrkc24_3.htm` | `d4a5b4b5e4f72b906575879331b7fbae7c0a9e2ebb1c9d2e6cb7cd91abb5bf1d` |


## f7-bgqual scheduling audit (2026-10-29)

ViRGE has a host-testable backend/probe, but the production record hook only
reports `rgb565_attachment_owner_pending`. It does not run that probe or touch
3D registers, claim a 3D heap or create a marker. Wiring a new typed-attachment
owner is outside this scheduling change. There is no production qualification
or mode cache to move/recheck.

See [the common audit](../validation/f7-bgqual.md).
