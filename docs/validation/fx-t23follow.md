# T23 follow-ups: audio capacity, Mesa attachments and Win32 UI evidence

## Sources and decisions

- [DOSBox-X DBOPL upstream source](https://dosbox-x.com/doxygen/html/dbopl_8cpp_source.html),
  `Chip::GenerateBlock3`, clears and advances two `int32` samples per frame.
  CiukiOS `opl3_generate` already documents and implements that contract.
  The VM MIDI scratch buffer holds `AUDIO_QUANTUM` stereo frames, whereas
  `fm_render` was called with 512 frames by the custom MIDI route fixture.
  Process MIDI synthesis in scratch-capacity chunks; keep the frame count,
  stereo stride and output timeline intact. Do not enlarge the fixed scratch
  allocation to match one test. Native MIDI resampling separately reserves
  `AUDIO_QUANTUM * 48000 / 44100 + 2` frames and bounds the input quantum.
- [Khronos glClear](https://raw.githubusercontent.com/KhronosGroup/OpenGL-Refpages/main/gl2.1/glClear.xml)
  requires clears to respect scissor and write masks, independent of depth
  testing. Retained Mesa 7.11.2 `main/context.c:_mesa_initialize_visual`
  derives `haveDepthBuffer` and `haveStencilBuffer` from attachment bit counts;
  `main/clear.c:_mesa_Clear` uses those flags. Apply that derivation to MGA
  and SiS, matching the other four adapters. The remaining presence
  flag, `haveAccumBuffer`, correctly stays zero: neither adapter requests
  accumulation storage. RGB/index, double-buffer and stereo mode are
  already explicit or zero.
  Inspect the retained complete `mga/mgaioctl.c:mgaClear`, Linux
  `mga/mga_state.c:mga_dma_dispatch_clear/swap`, and
  `sis/sis_clear.c:sisDDClear/sis_clear_color_buffer/sis_clear_z_stencil_buffer`.
  [Online Mesa MGA source](https://chromium.googlesource.com/chromium/deps/mesa/+/6da96107e2467063c72e1ec5804f0618a6ce83d3/src/mesa/drivers/dri/mga/mgaioctl.c)
  and [SiS source](https://chromium.googlesource.com/chromium/deps/mesa/+/6da96107e2467063c72e1ec5804f0618a6ce83d3/src/mesa/drivers/dri/sis/sis_clear.c)
  could not be retrieved by the web tool; the pinned local upstream files
  provide the implementation evidence. Changes to these paths, if required
  by packet regressions, are listed in the final report.
- Microsoft documents [MessageBox](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-messageboxa)
  as static text, caption and buttons with a returned button ID, and
  [DialogBoxIndirectParam](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dialogboxindirectparama)
  as template creation, WM_INITDIALOG, show and a modal loop returning
  EndDialog's result. [CreateDialogIndirectParam](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createdialogindirectparama)
  creates modeless dialogs and returns an HWND; a shown modeless dialog
  records completion on destroy. Capture the actual initialized window/control text,
  including Unicode paths after their existing conversion. Log a bounded
  snapshot at show with a pending result and a completion snapshot when
  the result becomes available. Ordinary window show/destroy records must
  carry their class as well as title. Kernel-owned process limits bound
  diagnostics even for an untrusted caller; sanitize control characters and
  quotes so each snapshot stays on one physical log line.

Host commands, results, exact changes and hardware follow-up are recorded in
`build/codex/fx-t23follow-report.md`.

## Complete source-change inventory

- `sdk/mesa/drivers/mga/mga.c`: derive depth/stencil presence; initialize
  drawable storage through upstream `driUpdateFramebufferSize` before any
  GL command; publish upstream `mgaEmitHwStateLocked` restore state for a
  clear or swap before the first vertex batch.
- `src/kernel/drivers/video/matrox/mesa_drm.c`: the staging engine's primary
  head remains at the start of the unsubmitted request. Reporting its moving
  tail made upstream `mga_do_dma_flush` calculate only 20 bytes of free space,
  then wrap and discard the combined ARGB8888/D16 clear. Keep the Linux DMA
  algorithms intact. The existing split by attachment pixel size stays in use.
- `sdk/mesa/drivers/sis/sis.c`: derive depth/stencil presence.
- Retained upstream `mga/mgaioctl.c:mgaClear`: intersect the S8 clear mask
  with the application's stencil write mask. MGA packs S8 in the low byte.
- Retained upstream `sis/sis_clear.c:sisDDClear`: packed Z24/S8 clears that
  update only one attachment use the existing masked 3D rectangle algorithm;
  a 2D fill would destroy the other attachment.
- Retained upstream `sis/sis_clear.c:sis_3D_Clear`: emit its computed depth/
  stencil write mask; enable both colour and alpha masking and explicitly
  emit the requested component mask; use exclusive geometry edges and
  inclusive hardware scissor edges, and reject empty clipped rectangles.
  The old inclusive/exclusive mix either missed an edge or sent 640/480
  past the kernel verifier's private drawable bounds. SiS packs S8 high.
  The full upstream clear routines, triangle generation and verifier remain
  the production path. Original source hashes and licenses are preserved
  as provenance, rather than replacing them with hashes of modified files.

The independent packet oracles check every pixel of 640 by 480 front, back
and Z planes over repeated frames, RGB565/D16, ARGB8888/D24S8 and MGA's
ARGB8888/D16 pairing. Tests cover scissor/empty rectangles, front/back
isolation, component masks, depth write-disable, stencil value/masks and
preservation between packed attachments. SiS masked rectangles check both
emitted triangles, addresses, inclusive scissor registers and write masks.
They establish command semantics, not silicon timing or rasterization.

UI transport adds a 208-byte typed payload inside the existing 240-byte
Win32 diagnostic record (kind 4); old record sizes stay fixed. The event's
high bit marks a completed result, retaining every signed 32-bit EndDialog
result. Titles are at most 32 bytes, static text/class at most 160 bytes.
Button masks encode IDs 0–30, with bit 31 for other IDs. Each process can
emit 128 dialog snapshots and 512 window identity records, plus one
suppression notice per category; USER also stops sending at those bounds.
Hidden dialogs consume no snapshot budget until shown or explicitly ended.
The snapshot reads USER-owned static text without calling application
procedures. It excludes edit control contents. Window identity records
include the window's actual stored title for every class, as requested.
The complete Win32 log sink preserves the whole bounded text and result;
the ordinary 256-byte log formatter would truncate these lines.

The SiS owner fixture now clears the closed context handle before a metadata
QUERY, as required by the existing dispatcher. It previously failed that
query independently of these rendering changes; production query authority
checks remain intact.

## Generator caller audit

`opl3_generate` and `opl3_generate_native` consume stereo frames and require
`2 * frames` writable `int32_t` elements in both OPL2 and OPL3 modes. The
VM source's direct FM output goes into its caller's stereo buffer; the two
MIDI chips now use chunks bounded by the scratch buffer's element-derived
frame capacity. The two production callers of `fm_render` operate on the
remaining part of an `AUDIO_QUANTUM` output; the host MIDI fixture also asks
for larger blocks. Its new regression compares both MIDI chips plus direct
FM against independent whole-block generation for exact and light modes at
0, 1, 255, 256, 257, 512 and 529 frames, with caller-buffer canaries.

Native `audio_midi_mix` rejects input above `AUDIO_QUANTUM`, supports 48000
and 44100 Hz and allocates `AUDIO_QUANTUM * 48000 / 44100 + 2` stereo frames
for interpolation, including its cached frame. At the worst 44100-Hz phase,
a 256-frame output consumes at most 279 source frames plus the lookahead,
which fits the 280-frame buffers. The second chip generates only the
uncached suffix. Host reference/adaptive/MIDI callers have stereo buffers
sized for their frame counts (including the 4096-frame silence probe).

The adjacent SoundFont paths were audited too: `wa_synth_render` requests
one interleaved stereo frame into `float[2]`; the Win32 mixer calls it with
an `int32_t[2]` accumulation buffer and one frame. Desktop `ms_render` bounds
requests by `MS_BLOCK`, and `midi_runtime.c` supplies `int16_t[MS_BLOCK*2]`.
No other production caller or buffer-unit mismatch was found.
