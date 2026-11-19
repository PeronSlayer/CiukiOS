# fx-gap61 formats: XF-3 (SMF type 2) and XF-4 (AVI layouts)

Host evidence only. No QEMU, image or hardware run; no differential run on
Windows 98 is claimed.

## XF-3 Standard MIDI File type 2 (`sdk/win32/audio/mciseq.c`)

Sources
- MIDI Association, Standard MIDI-File Format Spec 1.1: <https://midi.org/standard-midi-files-specification>
  (type 2 = one or more single-track sequences, each independent, played one after another; running status is cancelled by sysex and meta events; sysex continuation with F7 packets; division bit 15 = SMPTE).
- Wine 10.0 `dlls/mciseq/mcimidi.c` (local copy `build/external/wine-10.0`): `MIDI_GetMThdLengthMS` sums track lengths for format 2 and takes the maximum otherwise; track *n* starts at the end of track *n-1* (`dwEventPulse = tracks[n-1].dwLength`); `MCI_STATUS_NUMBER_OF_TRACKS` returns `nTracks` for format 2 and 1 otherwise; `MCI_STATUS_LENGTH` with `MCI_TRACK` returns that track's length for format 2.

Before: `load()` rejected every format other than 0/1 (`MCIERR_INVALID_FILE`), so a type 2 file could not be opened; track status always answered 1.

After (decision: lay the songs end to end on one tick axis, so the existing merge, seek, chase and timing code is reused unchanged):
- Song *i* starts at the tick where song *i-1* ends (`base[i]`, `tend[i]`); an empty song has zero length; a song without End of Track ends at its last event.
- The tempo map is reset to 500000 us/qn at each song start (a tempo event at tick 0 of the song overrides the reset). SMPTE division has no tempo map and songs still follow each other.
- `MCI_STATUS_NUMBER_OF_TRACKS` = song count; `MCI_STATUS_LENGTH` total = sum of songs, with `MCI_TRACK n` (1-based, out of range = `MCIERR_OUTOFRANGE`) = that song; `MCI_STATUS_POSITION` with `MCI_TRACK n` = song start; `MCI_STATUS_CURRENT_TRACK` = song containing the current position. Play, seek, `from`/`to` and pause/resume use the total axis.
- Seeking into song *k* chases controller/program state only from songs >= k (songs are independent). Hanging notes at a song boundary are not force-silenced (not done; a song that omits Note Off keeps sounding until the next one retunes it, same as Wine).
- Open question kept visible: Wine counts `MCI_TRACK` from 0 for format 2 while MCI convention is 1-based; this implementation is 1-based (consistent with the existing `track != 1` check for formats 0/1).
- Format 0/1 behaviour unchanged (the tempo handling was only factored into `note_event`).

Audit of the SMF class (tested, no defect found needing change beyond type 2): running status (kept across channel events, cancelled by meta/sysex/none at track start), meta events (unknown ignored, tempo only with length 3, length overrun rejected, zero tempo rejected), sysex F0 plus F7 continuation and escape packets (length overrun rejected, bounded 1024 bytes on playback), SMPTE divisions 24/25/29/30 (invalid fps and zero subframes rejected), tempo changes (exact us), 5-byte variable length quantities rejected, F1-FE rejected, track length beyond the file, format 3, zero division, header declared track counts. Decision: a track chunk longer than the file stays an error (the existing `classaudit_midi.c` pins this), not clamped.

Tests
- `tests/host/win32/media/mciseq_formats_test.c` (authored by a builder in the file; ASan+UBSan), run by `Media.test_midi_type2_and_smf_audit` in `tests/host/win32/media/test_media.py`. Includes a sweep over every truncation of formats 0, 1 and 2 files (all rejected, no crash) and a byte-flip sweep.
- Old code: a type 2 file loads as `MCIERR_INVALID_FILE (0x128)` on `git show HEAD:` source (probe built in the scratchpad); the new test also does not compile against it (no per-song fields), i.e. it fails on the old code.
- `classaudit_midi.c` still passes.

## XF-4 AVI layouts (`sdk/win32/codecs/avi.c`)

Sources
- Microsoft, AVI RIFF file reference: <https://learn.microsoft.com/en-us/windows/win32/directshow/avi-riff-file-reference> (hdrl/strl, movi, `rec ` lists, `idx1` offsets, `ddcc` chunk names, pad bytes).
- OpenDML AVI File Format Extensions v1.02 ("AVI 2.0"): `indx` super index, `ix##` standard index, `odml`/`dmlh`, `RIFF AVIX` segments.
- Wine 10.0 `dlls/avifil32/` (`avifile.c`, `extrachunk.c`, `api.c`), which parses the physical `movi` and treats indexes as optional.

Before -> after

| Layout | Before | After |
| --- | --- | --- |
| Streams | 4 `strl` max, a 5th rejected the file | 32 kept (`AVI_STREAMS`); further `strl` skipped, their numbered chunks ignored |
| Chunk for a stream number not in the table | file rejected | ignored |
| Non-AV streams (txts, mids) | strict scale/rate/format checks could reject the file | carried, not validated; at least one valid vids/auds stream required |
| Duplicate strh/strf in a strl | file rejected | first pair wins |
| 48-byte strh (no rcFrame) | rejected | accepted, rcFrame zero |
| Unknown LISTs (INFO, odml) / chunks (JUNK, indx, ix##, 00pc) | descended or accepted unless malformed | only hdrl/strl/movi/`rec ` descended; the rest skipped by size |
| Final odd chunk without pad byte | rejected | accepted |
| Bytes after the RIFF | RIFF size had to equal file size - 8 | RIFF may be shorter than the file; trailing bytes ignored; RIFF longer than the file still rejected |
| `RIFF AVIX` segments | rejected (one movi only) | any number (`AVI_SEGMENTS` 4096) of AVIX segments, several movi (`AVI_MOVIS` 4096); an AVIX that overruns the file ends the walk and keeps the earlier segments |
| Chunks per stream | 65536 | 262144 (`AVI_FRAMES`); more is an error |
| `idx1` naming a non-sample chunk (`00pc`, skipped stream) | file rejected | accepted when it names a real chunk of the same id and size |
| `idx1` relative to movi fourcc or to the file start, no `idx1` | accepted | unchanged (tested) |
| `rec ` lists with/without AVIIF_LIST entries, audio-only, video-only | accepted | unchanged (tested) |
| `idx1` with offsets outside the file / inconsistent with the scan | rejected | still rejected (pinned by `test_avi_fixed_audio_samples_and_index_bounds`) |

Decision: samples always come from the physical `movi` scan; `idx1`, `indx` and `ix##` are never used to read data, so none can introduce an out-of-range read. `idx1` remains validated against the scan (existing policy). Not done: reading `indx` super indexes to recover data from a damaged movi, `idx1` with offsets relative to the first chunk (neither base is documented), audio chunk sizes that are not a multiple of `nBlockAlign` (still an error), and a stream table above 32 (a 33rd+ audio stream is lost).

Tests (`tests/host/win32/codecs/test_codecs.py`, fixtures generated by `tests/host/win32/codecs/avi_layouts.py`): `test_avi_index_arrangements`, `test_avi_opendml_segments_and_audio_video_only`, `test_avi_many_streams_duplicates_junk_and_padding`, `test_avi_layout_malformed` (every truncation of an AVIX/rec/idx1 file returns an error or opens cleanly), and three layouts added as seeds of the ASan+UBSan `test_sanitized_malformed_input` (24000 mutated inputs). Running the new tests with `CIUKI_AVI_C` pointing at `git show HEAD:sdk/win32/codecs/avi.c` fails 3 of the 5 AVI tests (the first AVIX, many-stream and `00pc` case each return `AVIERR_BADFORMAT`).

Run counts (host, `nice -n 19`, final tree):
- `python3 -m unittest tests.host.win32.codecs.test_codecs`: Ran 40 tests, OK (includes the 4 new AVI layout tests and the extended ASan+UBSan fuzz seeds).
- `python3 -m unittest tests.host.win32.media.test_media`: Ran 17 tests, OK (includes `test_midi_type2_and_smf_audit` and the unchanged format-0 and AVI index-bound tests).
