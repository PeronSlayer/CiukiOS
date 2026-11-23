# Mixer, Recorder and Find completion

## Sources and implementation decisions

Read the owner’s Windows 98 Resource Kit in place: `wrkc12_2.htm`
(Recording Sound and Controlling Audio Input Levels), `wrkc11_1.htm`
(Find Computer followed by opening a result), and `wrkappg_4.htm`
(Win+Ctrl+F). Existing implementation/evidence: `fx-mmfm.md` and
`../design/find-files.md`.

Primary online sources checked before implementation:

- [Microsoft mixerGetLineControls](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-mixergetlinecontrolsa)
  and [MIXERCONTROL](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/ns-mmeapi-mixercontrola):
  controls belong to lines; faders and switches have distinct types and capabilities.
- [Microsoft SndVol32](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/systray-and-sndvol32)
  and [faders](https://learn.microsoft.com/en-us/windows/win32/multimedia/faders):
  show Advanced buttons only for the relevant device controls. Master owns
  Bass/Treble, Microphone owns boost in the current CiukiOS line contract.
- [Microsoft acmFormatEnum](https://learn.microsoft.com/en-us/windows/win32/api/msacm/nf-msacm-acmformatenum):
  offer supported formats. Reuse Recorder’s seven existing built-in ACM
  choices and shared codec implementation (PCM 8/16, IMA/MS ADPCM, GSM,
  A-law, mu-law); do not advertise unavailable external codecs.
- [RFC 1002](https://www.rfc-editor.org/rfc/rfc1002): retain the existing
  NBNS validation and cancellable browse/name-resolution worker.

Options > Advanced Controls toggles per-line Advanced buttons; the resulting
form edits the actual optional tone/boost lines through the existing desktop
worker. The single primary mixer restriction is retained: no public record
can address another mixer, and choosing a playback default is a different action.

Recorder Properties offers Sound format and Recording formats. Convert Now
opens a transactional format chooser. Sound conversion encodes then decodes
through the existing WAV/ACM adapter before replacing the editing buffer;
codec quantization is audible immediately and the document becomes unsaved.
Recording-format selection changes the next capture/save format without
altering existing samples. Cancel and codec/I/O errors retain the sound and
format. No source file is written by conversion. GSM recording retains the
existing real-time compression path. Host evidence, reviewed frame hashes,
limitations and lead-only qualification are recorded in
`build/codex/cxmmgaps-report.md`.


## Final host evidence

The focused desktop cases pass (4 tests), as do the production i686 compile
checks for all five changed accessory units and the existing seven-unit UI
frame check using the read-only shared SDK. All 37 saved target frames match
the reviewed pins. Global catalog validation covers 10,396 marked strings;
application literal lint is zero.

Mixer, Recorder and Help C assertions reach PASS with ASan/UBSan; their test
processes fail at the sandbox's LeakSanitizer shutdown scan, which remains
enabled. Localization runs 69 tests; its missing local SDK error is resolved
by the targeted shared-SDK retry, while accents likewise reaches its PASS
marker before LeakSanitizer fails. The full accessories/desktop suites also
expose unrelated unchanged Viewer, terminal, replay-link and theme-reference
fixture failures. Global native-layout classification has 26 unclassified
hits and four stale records, all outside the changed paths. These gates are
not claimed green. Exact commands, results, scope and remaining lead work are
in `build/codex/cxmmgaps-report.md`.
