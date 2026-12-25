# FluidR3 GM banks

Frank Wen's Fluid (R3), copyright 2000–2002, 2008, MIT. Preserve
`LICENSE-FluidR3.txt` and `AUTHORS-FluidR3.txt` with both banks.

The pinned source archive is
[fluid-soundfont_3.1.orig.tar.gz](https://deb.debian.org/debian/pool/main/f/fluid-soundfont/fluid-soundfont_3.1.orig.tar.gz),
134,835,922 bytes, SHA-256
`2621acaa1c78e4abdb24bdd163230cc577e61276936d6aa6e3180582142f0343`.
The hash is independently recorded in the
[Buildroot package introduction](https://lists.buildroot.org/pipermail/buildroot/2019-December/258213.html).
The original full GM bank is 148,398,306 bytes, SHA-256
`74594e8f4250680adf590507a306655a299935343583256f3b722c48a1bc1cb0`,
recorded by the [archive mirror's LFS object](https://github.com/Jacalz/fluid-soundfont/blob/master/original-files/FluidR3_GM.sf2).
The mirror retains [Wen's licence and authors](https://github.com/Jacalz/fluid-soundfont/tree/master/original-files).

Stage the archive in `build/downloads/`, then run:

```sh
nice -n 19 python3 assets/audio/soundfonts/prepare.py --archive build/downloads/fluid-soundfont_3.1.orig.tar.gz
```

The offline tool verifies both source hashes, retains all 128 GM programs
and the percussion bank, and produces `FluidR3_Ciuki.sf2` plus an exact
inventory. The reduced derivative box-filters and decimates S16 samples by
eight, scaling sample rates, loops and fine address generators. Nonzero
coarse offsets fail explicitly. This lowers the bandwidth to roughly an
eighth of the original; listening qualification is required. It is not a
claim of perceptual equivalence to the full bank.

**Initial implementation evidence:** the archive and binary banks were unavailable in the
original implementation sandbox; there was no fabricated reduced-bank digest or
claim of a completed FluidR3 coverage/listening check. `inventory.json`
is written only after generating and validating the actual bytes. The image
installer fails closed when the inventory or a bank is missing/mismatched.
The source archive belongs in the download cache, not in this directory.
The host `tests.host.audio.test_cdfit` oracle reads the same cached archive,
verifies both existing hashes and writes the original SF2 only to its temporary
test directory. A missing archive fails with its path and the `curl` invocation that provides it;
no loose `assets/audio/soundfonts/FluidR3_GM.sf2` is required.

## Distribution (fx-sfoptional)

The canonical 512 MiB disk installs only `FluidR3_Ciuki.sf2` (18,726,708
bytes in the current inventory), the source-bank inventory and both notices.
This reduced bank is the automatic default on every RAM profile. The full
`FluidR3_GM.sf3` is optional; installing it does not change an explicit bank
selection, the automatic default or the MIDI channel map. The inventory lists
the prepared source banks, not proof that both are installed.

The disk's Setup catalogue contains the full bank's pinned size/hash, but its
bytes live only in `COMPONEN` on the Setup CD. Open Control Panel > Hardware
and Sound > Sounds and Audio Devices > SoundFonts and choose **Install the full
General MIDI bank from CD**. An administrator and the matching Setup CD are
required. **Add SoundFont...** continues to accept any valid `.sf2` or `.sf3` file for
the current user, or for all users when authorized. Select a bank and choose
**Set as default** to use it. Memory admission still applies when loading.

For separate delivery through the update agent, build an explicitly requested
signed payload (no full bank enters normal OS updates):

```sh
nice -n 19 python3 scripts/make_update.py soundfont --base <installed-build-manifest.json> --base-image <installed-ciukios.img> --out build/f0/update/FluidR3-GM.cup --free-bytes <available-bytes>
```

Use the normal private signing key or pass `--key` and `--pub`. The builder
validates the prepared full bank and checks the installed agent's streaming
capability and staging space. Stage the CUP with `ciuki-update stage`, restart
and confirm as for an OS update. This optional package preserves SFC identity;
verify its installation in the SoundFonts catalogue instead of relying on the
OS deployment tool's identity shortcut. The full bank is not included in SFC
or normal update removal diffs, so previously installed copies stay in place.

## Full bank SF3 recipe (fx-cdfit)

The optional full bank is `FluidR3_GM.sf3`, retaining every sample, preset,
instrument, sample rate, loop and pitch record from the pinned SF2. Samples
use Ogg Vorbis quality **0.6**, unity gain and fixed stream serial 1128879435.
`prepare.py` builds `sf3encode.c` with `cc -O2 -fno-fast-math -ffp-contract=off`
and requires **libogg 1.3.6, libvorbis/libvorbisenc 1.3.7** (pkg-config pins).
The converter version/source SHA-256, original archive and full SF2 SHA-256,
quality and output SHA-256 are recorded in `inventory.json`. Generation fails
if output differs from its pin. No timestamp, random seed or host path enters
the bank. Run the same offline preparation command above to reproduce it.
The full SF3 is 26,966,862 bytes, SHA-256
`8ccb4592436ce88e20a5f8eca7cd3db5a96300eab454ca63ce76442d6284668e`.
The reduced bank remains byte-identical (SHA-256
`36459ae827ac5b6af2991f6c23c315dc2c8dbbd1fd3f8338ba51a49f002f3bf8`).

The desktop decodes SF3 once at bank load into S16 sample memory; the audio
callback uses the existing SF2 renderer. The memory check includes the expanded
bank, its metadata, the compressed input and loader headroom. SF3 reduces media
size; it does not reduce the full bank's decoded memory requirement. Preserved
SF2 banks, including earlier full-bank installations, remain supported.
See [format research and validation](../../../docs/validation/fx-cdfit-sf3.md).
