# Setup CD payload reduction and SF3

Implementation research, 2026-11-25. The owner decisions are in
`docs/directives/fx-cdfit.md`. Completed-image evidence belongs to the lead.

## Primary sources and implementation decisions

- [FluidSynth SF3 format](https://www.fluidsynth.org/wiki/SoundFont3Format/)
  and [its sample loader](https://github.com/FluidSynth/fluidsynth/blob/v2.4.6/src/sfloader/fluid_defsfont.c):
  SF3 major version 3, sample type bit 0x10, independently compressed samples,
  byte start/end offsets, and sample-relative loop offsets. Preserve pitch,
  links, presets and instruments. Reject unsupported encodings, ROM samples,
  invalid ranges and truncated streams. The desktop validator previously
  admitted only SF2 and TinySoundFont borrowed its S16 data. Normalize SF3 at
  bank load into an owned SF2-shaped S16 buffer, then use that same renderer.
  Include input, expanded samples, metadata and headroom in admission; retain
  the existing limits and reduced-bank automatic default.
- [MuseScore converter manual](https://github.com/musescore/sftools/blob/master/sf3convert.1):
  quality 0.6 follows its caution about lower-quality artifacts; a fixed
  Ogg serial is necessary for reproducibility. The small offline Ciuki encoder
  uses quality 0.6, unity amplitude and fixed serial, with pinned libvorbisenc
  1.3.7/libogg 1.3.6. It preserves metadata rather than rewriting instrument
  routing. Its source hash, input and output hashes are part of the inventory.
- [Xiph libvorbisenc API](https://xiph.org/vorbis/doc/vorbisenc/overview.html)
  defines mono VBR encoding and the quality range.
  [Ogg framing](https://xiph.org/ogg/doc/framing.html) defines page lengths,
  serial/sequence numbers, checksum and EOS granule position. Validate page
  bounds, sequencing and frame counts before allocating the bank; validate
  checksums before decoding each stream. Use the existing
  [stb_vorbis](https://github.com/nothings/stb/blob/master/stb_vorbis.c)
  decoder (repository version 1.22), with private symbol names. Decode only at
  load, never in the audio callback or kernel MIDI event service.
- [Python tarfile](https://docs.python.org/3/library/tarfile.html) and
  [lzma](https://docs.python.org/3/library/lzma.html) provide streaming tar and
  XZ preset 9 with PRESET_EXTREME. Normalize ownership, modes, timestamps and
  ordering. Keep exact file-content/mode comparison with the built Git commit
  and upstream SHA-256 checks in the release dry run. CIUKIOS.TXZ and
  UNIDOS.TXZ replace CiukiOS repacks; original upstream archives remain intact.

The Q3 demo installer, shortcuts and optional-component rows are removed from
the image/CD inputs. The historical archive verification helper is retained;
it is no longer called by the image builder. No public ABI or SDK changes are
needed. No panic paths, image builds, QEMU, commits or diary edits are involved.

Host commands, measured bank hashes, projected capacity and remaining lead
checks are recorded in `build/codex/cdfit-report.md`.

## Host evidence and integration notes

The actual FluidR3 comparison covers 1,418 samples and 74,032,828 frames.
Sample lengths, loops, sample rates, pitch/correction, links and all eight
instrument/preset tables are preserved. Whole-bank PCM SNR is 31.320 dB;
worst per-sample RMS error is 1,054.507 S16 units. The acceptance bound is
20 dB overall, RMS below 2,048 per sample and error energy below 25% of
signal energy plus a 64-unit RMS floor. These are lossy-codec checks, not a
listening qualification. The reduced bank remains byte-identical.

stb_vorbis 1.22 exposes final-block transform padding for some samples;
[Vorbis I, appendix A.2](https://xiph.org/vorbis/doc/Vorbis_I_spec.html)
requires trimming to the final granule. The loader copies exactly that many
frames. A failed replacement preserves the existing renderer and bank.
The existing 192 MiB bank cap and 16 MiB headroom are unchanged. Admission
charges the input, expanded bank and loader metadata; the worker now uses
the pre-read free-memory measurement without adding the input twice.

The strict release-inventory test exposed an already integrated, unclassified
`third_party/linux-net-6.12` MII header. Its actual consumer is
`src/kernel/drivers/netlinux/linux.h`. Add that source to CIUKIOS.TXZ, classify
it as shipped, and install its README, GPL and syscall exception. The
[original Linux v6.12 header](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/mii.h)
declares GPL-2.0 WITH Linux-syscall-note. This closes the source-completeness
gap without weakening any release check.

All 12 selected host suites pass (138 tests; one expected missing-canonical-
manifest skip). Sanitized runs use the owner's sandbox exception
`ASAN_OPTIONS=detect_leaks=0`; leak checking outside the sandbox remains due.
The decoder has 20 prefixed external entry points and no duplicate external
definition against the original stb_vorbis object (`nm` and a relocatable
link both pass). No public ABI/SDK header changed.

The measured source snapshot compresses from 45,148,379 bytes (previous
ZIP/deflate-9 method) to 24,999,396 bytes (CIUKIOS.TXZ), over identical file
contents. UNIDOS.TXZ is 3,550,024 bytes. The model estimates a 329,011,200-byte
boot extent and approximately 599.5 MB total ISO, with approximately 137.7 MB
margin. A conservative SF3-only estimate is 663,701,504 bytes, with 73,578,496
bytes of margin. Neither estimate is final-image evidence. The 5% reserve,
geometry and 360,000-sector capacity gate remain unchanged.
