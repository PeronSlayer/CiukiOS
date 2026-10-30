# Beta integration merge: implementation decisions

Clock checked with `date -Is`: 2026-10-30T12:07:50+01:00. Host validation only.

The merge preserves integration 12 settings (14 input values), High Contrast,
ordered input, native Media Player idle admission and SoundSentry, together
with integration 11b resident appearance snapshots, creation-time pings,
hidden creation, event-driven audio and durable session teardown.

Primary sources checked before resolving code:

- [Microsoft PeekMessage](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea):
  retrieval services thread queues and nonqueued messages. Retain owner-thread
  creation-time ping answers without allowing input to overtake deferred input.
- [Microsoft Window Features](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features):
  preserve child relationships, hidden creation and message-only windows while
  retaining MDI client-area initialization.
- [Wine 10.0 dsound mixer](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/dsound/mixer.c):
  mixing follows an event wait. Keep the bounded worker pass and timed event
  wait, plus the dedicated Media Player admission gate and capture tick.
- [Microsoft waveOutGetPosition](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveoutgetposition):
  completion follows playback position; keep consumed-frame tests across rates.
- Windows 98 Resource Kit, read-only extraction
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc12_1.htm`, WDM Audio:
  shared kernel mixing and sample-rate conversion inform the existing mixer;
  the chapter does not establish a numeric worker priority. `wrkc10_6.htm`,
  VCACHE: retain existing shared-cache and delayed-write decisions.

The integration directive names no additional external primary sources.
The feature contracts above supply the relevant sources; Wine is implementation
comparison, not proof of Windows 98 internals.

Wire decision: keep `AUDIO_NOTIFY_SOUND=0x4111` from integration 12;
renumber integration 11b `AUDIO_SET_PRODUCER_TARGET` to `0x4112` and update
its ABI oracle. Keep `CIUKI_RECOVERY_FONT=11`; move component service
from 11 to 12. Symbolic users follow the shared header. Keep all 14 input
values; the 352-byte appearance is delivered as four 88-byte parts, each in a
176-byte packet within the 256-byte channel. The former two 162-byte
parts could neither carry integration 12 edge/dimension fields nor fit
the larger input record with 176-byte halves.

SFC decision: follow f4c63e85c, which removed the `.sf2` exclusion because
the soundfont is a required system asset rather than a removable component.
Keep both cursor and firmware prefixes in the SFC source union.

Detailed verification and per-file resolutions are recorded in
`build/codex/integ-beta-report.md` (also copied to the directive report path).

Merged USER fixture decisions:

- [Microsoft BeginPaint](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint)
  clips painting to the update region. Creation-time message retrieval may
  already have painted the window. The clipping regression now compares the
  outside pixel to its value after pending paints are drained, rather than
  assuming it is still zero; it continues to verify both damage rectangles
  and the painted pixel. This changes fixture setup, not rendering code.
- The High Contrast fixture now delivers the desktop's parsed profile state
  through the existing contrast packet. It retains malformed-line parsing,
  colours/flags and reset checks and asserts that USER performs no file reads.
- The obsolete `u32_self_deferred` assignment is removed: integration 12's
  FIFO-head mechanism replaced its declaration/readers. Creation-time PING
  bypass and deferred application-event ordering both remain.

Fixture identity: preserve server-loop console mode 3 and move slow-RPC mode
from 3 to 4. Preserve window-model row_drag_layout_chords at WM_ROW=119;
move incoming row_hidden_create from 119 to 120. The cursor-file fixture
explicitly supplies the mock desktop activation grant after requesting it,
so the preceding hidden/message-only tests need not leave a foreground window.
