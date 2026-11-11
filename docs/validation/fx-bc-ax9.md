# fx-bc round 7, lane ax9: Imaging annotations and TIFF variants, ACM codecs and GM

Directive: `docs/directives/fx-bc-round7.md`, lane `ax9` (see also
`docs/directives/fx-bc.md`). Inventory rows AX-6 (Imaging) and AX-9 (Sound
Recorder, Media Player). Base: `a9ecc655b`. Earlier evidence:
[fx-bc-ax](fx-bc-ax.md), [fx-bc-axq](fx-bc-axq.md), [fx-bc-mm](fx-bc-mm.md).

Host evidence only. No QEMU, image build or hardware result is implied.

## Sources

### AX-6: Imaging

- Wang/eiStream annotation format (TIFF tag 32932). The original eiStream
  specification is not published online. The byte layout used here is the one
  that the ORPALIS [WangTagReading](https://github.com/Orpalis/WangTagReading)
  library (commit `6df5e26`, 2017) quotes from that specification in
  `WangAnnotationsReader.cs` and `WangAnnotationStructureReader.cs`. It was read
  as documentation only, and no code was copied:
  - the header: 4 reserved bytes, then the INT size (0 = 16-bit Intel,
    1 = 32-bit Intel);
  - the blocks: type 2 is a default named block, type 5 is the mark
    attributes (164 bytes), type 6 is a named block of the current mark;
  - a named block is an 8-byte name and a data size, followed by the data;
  - `OIAN_MARK_ATTRIBUTES` holds uType, lrBounds, rgbColor1/2, bHighlighting,
    bTransparent, uLineSize, LOGFONT, time, bVisible and dwReserved4 =
    0x0FF83F;
  - `AN_POINTS` holds points relative to the upper-left corner of lrBounds;
  - `OIAN_TEXTPRIVDATA` holds the orientation, 1000, 72000/dpi, the length
    and the text;
  - the hyperlink block (`HYPERLINK_NB`), the image blocks and the mark types
    1 to 15.
- [AWare Systems, TIFF tag 32932](https://awaresystems.be/imaging/tiff/tifftags/wangannotation.html)
  (read through the search index; the site refuses automated fetches):
  BYTE data, "Annotation data, as used in Imaging for Windows", and the list of
  mark kinds.
- [Accusoft ImageGear, Mark Objects](https://help.accusoft.com/ImageGear/v17.1/Windows/DLL/HTML/topic416.html):
  which attributes and blocks each mark type uses (Wang-derived ART model). It
  also gives the text-stamp 255-byte limit and the "64K" text limit.
- Imaging for Windows Developer's Guide (eiStream/OpenText, 4.0,
  [Alliance Group copy](https://www.alliancegroup.co.uk/downloads/imaging-for-windows-4-developers-guide.pdf)),
  chapter 3, "Annotations":
  - users add, move and delete annotations, and change their attributes and
    visibility;
  - "Select Annotations" selects marks to delete, modify, move or resize;
  - "Users can save annotations separately from the image data within TIFF
    image files only… To save annotations to any file type other than TIFF,
    the annotations must be burned-in";
  - "The Highlighter annotation is actually a Filled Rectangle annotation with
    its transparent property selected and its background color property set
    to yellow";
  - the tool palette lists the tools.
- [TIFF 6.0](https://www.itu.int/itudoc/itu-t/com16/tiff-fx/docs/tiff6.pdf):
  section 15 (tiles: TileWidth/TileLength/TileOffsets/TileByteCounts, padded
  edge tiles), section 14 (the predictor) and section 22 (old-style JPEG).
- [TIFF Technical Note 2](https://libtiff.gitlab.io/libtiff/specification/technote2.html)
  (Draft TIFF Technical Note #2, new-style JPEG, compression 7): an
  abbreviated table-specification stream in JPEGTables (tag 347), and an
  abbreviated image stream for each strip or tile.
- libtiff 4.7.1 [`tif_ojpeg.c`](https://github.com/libsdl-org/libtiff/blob/v4.7.1/libtiff/tif_ojpeg.c),
  header comment. Old-style JPEG is read as the JPEGInterchangeFormat stream
  followed by the strip data. Without a usable interchange stream, the header
  is built from JPEGQTables/DCTables/ACTables (519–521) and
  YCbCrSubSampling, with restart markers inserted between strips.

### AX-9: ACM codecs and General MIDI

- Pinned Wine 10.0 [`dlls/msg711.acm/msg711.c`](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/msg711.acm/msg711.c),
  local copy `build/external/wine-10.0`, SHA-256
  `9608df5715dc92e67fa3be9eacaf3a351e1513f9f9af37a32f8637e705d5c512`
  (Eric Pouech, LGPL-2.1-or-later; it includes the Sun Microsystems g711.c,
  "provided for unrestricted use", with Borge Lindberg's 1994 table
  corrections). From it:
  - the format tags 6 (A-law) and 7 (u-law), with 8 bits and nBlockAlign =
    nChannels;
  - the standard formats: 8, 11.025, 22.05 and 44.1 kHz, mono and stereo;
  - the conversions: PCM16 to and from either law, and law to law, at the same
    rate and channel count;
  - the stream sizes, which follow the byte ratios.
- [Microsoft mmreg.h product IDs](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/include/mmreg.h):
  `MM_MSFT_ACM_G711` = 0x25 and `MM_MSFT_ACM_GSM610` = 0x24.
- ITU-T G.711, as implemented by the ITU-T G.191 Software Tool Library
  (`alaw_compress`, `ulaw_compress`). It is used as the independent encoder
  oracle in the tests (`tests/host/win32/codecs/fixtures.py`).
- [Microsoft Multimedia Standards Update, rev. 3](https://www.mmsp.ece.mcgill.ca/Documents/AudioFormats/WAVE/Docs/RIFFNEW.pdf):
  a non-PCM WAVE carries a `fact` chunk.
- MCIWAVE converts byte positions to samples through nAvgBytesPerSec
  (pinned Wine 10.0 [`dlls/mciwave/mciwave.c`](https://gitlab.winehq.org/wine/wine/-/blob/wine-10.0/dlls/mciwave/mciwave.c),
  `WAVE_ConvertByteToTimeFormat`), for any format the ACM plays.
- SoundFont 2.01 Technical Specification, section 8.4 (default modulators),
  as [FluidSynth v2.4.0 `fluid_synth.c`](https://github.com/FluidSynth/fluidsynth/blob/v2.4.0/src/synth/fluid_synth.c)
  implements it:
  - 8.4.3: MIDI channel pressure drives the vibrato LFO pitch depth, 50 cents;
  - 8.4.4: CC1 drives the vibrato LFO pitch depth, 50 cents;
  - the modulators are linear, unipolar and additive.
- MIDI RP-015 (Response to Reset All Controllers), as
  [FluidSynth v2.4.0 `fluid_chan.c`](https://github.com/FluidSynth/fluidsynth/blob/v2.4.0/src/synth/fluid_chan.c)
  `fluid_channel_init_ctrl(chan, 1)` implements it:
  - reset: pitch bend, channel and key pressure, controllers, RPN/NRPN to
    null, and expression to 127;
  - keep: bank, volume, pan, the effects and sound controllers, and the
    pitch-wheel sensitivity.
  The RP-015 document itself was not retrievable from midi.org during this
  lane.
- MIDI 1.0: the mode messages 124–127 also act as All Notes Off. Data
  Increment and Decrement (CC 96/97) step the selected RPN.

## Decisions

### AX-6

1. **Wang annotations stay editable in TIFF.** Opening a TIFF reads tag 32932
   for every page into the Viewer's annotation list. Saving a TIFF writes, for
   each page:
   - the raster without marks, turned as viewed;
   - the page's marks in tag 32932, in that raster's coordinates.

   This is what Imaging does. PNG, BMP and JPEG still burn the marks in, as
   does printing. The close prompt says so.
2. **Kinds.** The Viewer edits:
   - straight lines (3) and freehand lines (4);
   - hollow (5) and filled (6) rectangles, and the highlighter (6 with
     bHighlighting);
   - typed text (7) and text from file (8, kept as type 8);
   - text stamps (9) and Attach-a-Note (10);
   - hollow and filled polygons (14, 15).

   Image embedded or referenced (1, 2), forms (12) and OCR regions (13) are
   kept byte for byte, move with their bounds and are not drawn. Hidden marks
   (bVisible false) are kept and not drawn.
3. **Round trip.** An imported mark keeps its 164-byte attribute record and
   every named block the Viewer does not rebuild: OiGroup, OiHypLnk, OiFilNam,
   OiDIB, unknown blocks, and OiAnoDat for kept kinds. Only these are
   rewritten from the model:
   - bounds, colours, line width, highlight and visibility;
   - OiAnoDat (points) and OiAnText (orientation and creation scale kept);
   - OiIndex, renumbered from 0 per page, with the default OiIndex set to the
     next number.

   New marks write a 12-point Arial LOGFONT, the save time, bVisible=1 and
   dwReserved4=0x0FF83F. They write uCreationScale 1000, because the Viewer
   writes no resolution tags, so 72 dpi applies.
4. **LOGFONT and time width.** The record is 164 bytes either way:
   - this Viewer copies it whole and reads LOGFONT as 60 bytes (a 32-byte
     face) followed by a 4-byte `time_t`, which is the 32-bit MSVC layout of
     Windows 98 programs;
   - WangTagReading reads a 28-byte face and an 8-byte time, which yields the
     same fields for face names under 28 characters.
5. **16-bit blocks.** A 16-bit (Windows 3.1) or malformed block is kept whole
   for its page and written back unchanged. Adding marks on such a page is
   refused (`-ENOTSUP`) rather than lose data.
6. **Editing.** The Annotation menu has the Imaging tools:
   - Select Annotations, which hit-tests in the view's rotation, drags to
     move, and shows a dotted outline;
   - Freehand Line, Line, Highlight, Rectangle, Filled Rectangle and Text;
   - Attach-a-Note (light yellow, black text) and Rubber Stamp (default
     "Approved");
   - Delete Annotation (Del), Undo and Color.

   A moved mark is first turned into the view's rotation frame. Rendering
   uses the toolkit face; LOGFONT sizes and text orientation are kept, not
   drawn.
7. **TIFF variants.** The Viewer now decodes:
   - tiles (any compression the strip path decodes, with the edge padding);
   - new-style JPEG (7): 8-bit gray, RGB, or YCbCr decoded to RGB; JPEGTables
     merged into each strip or tile stream;
   - old-style JPEG (6), in three forms: a complete JPEGInterchangeFormat
     stream; an interchange header followed by the strips; or table tags with
     RST markers inserted between strips (libtiff's ojpeg reading).

   JPEG uses the existing stb_image decoder. LZW and PackBits with the
   horizontal predictor were already supported for strips and now also apply
   to tiles. Planar configuration 2, 16-bit samples, CMYK, raw YCbCr and
   Deflate are not Windows 98 Imaging formats, and remain refused.

### AX-9

1. **CCITT G.711 is a stock msacm32 driver (id 6)** that owns the format
   tags PCM, A-law (6) and u-law (7), like msg711.acm:
   - details: wPid 0x25 and three format tags, named "CCITT A-Law" and
     "CCITT u-Law";
   - eight standard formats per law;
   - conversions with whole frames only;
   - stream sizes;
   - format suggestions (PCM16 to the requested law, either law to the other
     or to PCM16);
   - the driver messages for DriverProc callers;
   - enumeration, metrics and priorities among the five stock drivers.

   Like Wine, it admits any rate up to 192 kHz in a stream (Wine lists the four
   standard rates).

   The code lives in `sdk/win32/codecs/g711.inc`, which is included by
   `adpcm.c` like the GSM code, so every ACM image and harness links it
   unchanged. A separate `msg711.acm` PE is not shipped: programs reach the
   driver through msacm32, as the stock drivers.
2. **The u-law encoder copies msg711.c.**
   - A-law output equals the ITU-T STL `alaw_compress` for all 65536 inputs.
   - For negative u-law input, Sun/Wine take the magnitude as ceil(-x/4)
     where the STL takes floor((-x-1)/4). This gives 508 one-step differences
     from the STL at segment edges.
   - CiukiOS follows Wine (driver method rule 2). The oracle in the test
     encodes this rule explicitly.
   - Decoding matches FFmpeg's pcm_alaw/pcm_mulaw and an independent
     G.711 expansion for all 256 codes of each law.
3. **Defect class: hard-coded format lists.** Fixed in four places:
   - **MCIWAVE** played only tags 2, 17 and 49. It now plays any format the
     ACM decodes whose block holds a whole number of frames
     (align·rate/avg). It decodes runs of whole blocks with one read and one
     conversion, where it previously read one block at a time (a one-frame
     G.711 block would have cost a file read per frame).
   - **acmFormatEnum** listed PCM destinations of a compressed source under
     the PCM converter (id 1), which cannot open them. It now lists them under
     the decoding driver, so every enumerated driver id opens its conversion.
   - **acmDriverDetails** reported GSM 6.10 with the IMA product id (0x22). It
     now reports 0x24.
   - **The fixed driver-id arrays** of the ACM manager grew from 20 to 21
     entries (16 installable plus 5 stock).
4. **Sound Recorder** offers CCITT A-Law and u-Law in its format list. Save
   As writes fmt (cbSize 0), fact and data. Open reads G.711 files with or
   without a fact chunk (many writers omit it); a partial stereo frame is
   refused as for PCM. As before, an opened compressed file defaults to
   16-bit PCM for saving.
5. **General MIDI on the SoundFont synthesizer** (the Win32 wavetable path):
   - channel pressure and the modulation wheel drive each voice's own vibrato
     LFO by 50 cents each (SF2.01 8.4.3/8.4.4, a `TSF_CIUKI_MODULATORS`
     patch of the vendored TinySoundFont, recorded in `sdk/win32/NOTICE.md`).
     This replaces the 5 Hz channel pitch-wheel imitation, whose depth
     depended on the pitch-bend range.
   - Reset All Controllers follows RP-015: it no longer resets volume, pan,
     bank, tuning or the pitch-bend range.
   - CC 96/97 step RPN 0/1/2.
   - Mode messages 124–127 turn the channel's notes off.

   The native/DOS FM synthesizer already had these controllers
   ([fx-bc-dos](fx-bc-dos.md)) and is unchanged.

## Remaining limits

AX-6:
- the 16-bit Wang form is kept but not edited;
- image-embedded, image-reference, form and OCR marks are kept and moved,
  not drawn;
- LOGFONT size and face, and text orientation, are not rendered;
- marks cannot be resized, only moved;
- the Viewer writes no XResolution/YResolution;
- real Imaging files from Windows 98 need checking on the guest;
- the TWAIN hardware items of AX-6 are unchanged.

AX-9:
- TrueSpeech and MPEG Layer-3 ACM codecs are not part of this lane;
- Sound Recorder offers a fixed format list, not acmFormatChoose;
- the CiukiOS Music app still plays PCM WAV only;
- the FM path keeps its 18-voice limit;
- hardware capture throughput and original media remain lead checks.
