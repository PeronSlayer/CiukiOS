# fx-26-dukeaudio: Duke acceptance audio deadline

Written 2026-11-05. Scope: fx-dos26 item dukeaudio, host evidence only.

## Primary sources and decision

- [QEMU invocation manual, `-icount`](https://www.qemu.org/docs/master/system/invocation.html):
  a fixed shift advances virtual time by a fixed number of nanoseconds per
  instruction. This clock can differ from host time and is not cycle accurate.
- [QEMU 11.1.2 WAV backend](https://github.com/qemu/qemu/blob/v11.1.2/audio/wavaudio.c),
  `wav_write_out`: `audio_rate_get_bytes` limits the bytes written to the sink.
- [QEMU 11.1.2 audio backend](https://github.com/qemu/qemu/blob/v11.1.2/audio/audio-mixeng-be.c),
  `audio_reset_timer`, `audio_rate_start` and `audio_rate_peek_bytes`: both
  timer scheduling and byte-rate control use `QEMU_CLOCK_VIRTUAL`.

Repository check: `scripts/test/dos_output.py` measures real sink frames;
`acceptance.Session` also waits for publication duration and fresh final
snapshots. The capture FIFO is drained throughout boot and play, retaining
at most 35 seconds of PCM. `audio_vm_delivered` counts accepted backend
publications; `dosvm_clock_service` queues their periodic snapshots outside
the IRQ-disabled device turns. These paths agree with the observed progress.

Decision: allow 300 host seconds for the common DOS play observation, replacing
180. The supplied Duke window needs approximately 212 host seconds for 20
seconds of publication at its measured rate; 300 provides about 40% margin
for scheduling variation and the final snapshot. This is a fixed upper bound,
not an extension on every sample. Keep the profile, 20-second requirement,
three-host-second snapshot freshness, energy/channel checks, starvation/FIFO/halt
checks and 35-second capture storage bound. This change qualifies audio delivery;
it does not qualify native T23 gameplay speed or fix the separate DPMI costs.
Regenerate `tests/suites/acc-t23.json` with `scripts/test/dos_games.py write-cases`:
the 20 single-title and 20 paired-guest play deadlines must match the common
recipe, or acceptance rejects the suite before starting a guest.

## Supplied evidence

The img24 `acc-dos-duke3d` run is `2b21376a`, image SHA-256
`8af8a81d289110eca7c316ed40c7f8451b9775522c4634da4af97a3ba950807c`.
Its result records QEMU 11.1.2 with `-icount shift=1,sleep=on` on qemu-t23.
The play step ran from 466.836 to 646.869 host seconds and failed its deadline.

| Measurement during play | Observed |
| --- | --- |
| Publication delta, each of PCM/OPL/sink | 816,128 frames / 48,000 = 17.003 s |
| WAV sink capture | 869,376 frames / 48,000 = 18.112 s |
| Last snapshot | 645.038 host seconds, fresh at failure |
| New starvation / FIFO / halts | 0 / 0 / 0 |
| PCM energy delta, left / right | 24,899,890,802 / 13,919,786,259 |
| OPL energy delta, left / right | 3,996,727,771 / 3,996,727,771 |

The final cadence records show 215 DMA blocks per window, zero late ACKs,
merged blocks and underruns; the clock record reports zero IRQ0 loss. All
three publication counters continue increasing to the last record. Thus the
observed failure is insufficient *virtual* audio duration at a host deadline,
not evidence of missing digital delivery or a frozen SB/DMA/audio pump. No
img25 acceptance directory was supplied in this worktree; its T23 BOOT.LOG
and the VME/exit-cost reports describe other performance work and do not
provide a replacement QEMU capture. Completion after the longer deadline is
a host replay prediction pending the lead's acceptance run.

## Regression and next trial

The host session/FIFO regression models the supplied img24 cutoff (869,376
captured frames, 17 seconds of publication at 180 host seconds), then continues
to sufficient sink data, sufficient publication, and a fresh endpoint. It must
remain active beyond the old deadline and finish only when both durations and
freshness qualify. The old 180-second constant must fail this regression.
Stalled sink/publication controls must still expire at the new fixed deadline,
including during an unfinished action. Exact test results are in the implementer
report under `build/codex/`.

The lead's next QEMU acceptance must show at least 960,000 captured sink frames
and at least that publication delta on every required path at 48 kHz, fresh
endpoint snapshots, passing energy/channel/error checks, then successful quit,
`[dpmi] exit`, console return and lifecycle cleanup. The next T23 trial must
retain matching `[dos-output] vm=... gen=... path=pcm|opl|sink` records spanning
at least 20 seconds at the reported rate, with advancing energy/nonzero counters
and no new FIFO/halts or excessive starvation. Retain `[vm-audio]` cadence and
cadence_clock records (DMA blocks/ACK latency/underruns and IRQ0 loss), the
matching DPMI exit/cleanup records, serial capture and image SHA-256. Physical
listening and gameplay fluidity remain hardware checks; QEMU icount wall time
cannot certify either.
