# Changes to upstream

`upstream/sound/pci/maestro3.c` is byte-exact Linux v6.12 and is compiled
without any textual change: `src/kernel/drivers/maestro3/upstream.c` includes
it, with clang warning pragmas only for unused statics/parameters and
sign-compare. `firmware/` is byte-exact linux-firmware 20241110.

# Platform substitutions (outside upstream code)

All in `src/kernel/drivers/maestro3/` (compat headers, `port.c`,
`native.c`, `firmware.c`):

- Linux PCI probe/registration is replaced by native admission
  (`maestro3_match`, the same eight IDs and class 0401h as `snd_m3_ids`).
  `maestro3_create` repeats `__snd_m3_probe`'s card naming and calls
  `snd_m3_create` with the module defaults (external_amp=1, amp_gpio=-1); the
  probe's static instance counter is not used, so suspend/resume can rebuild.
- `inb/inw/outb/outw` reach only the claimed 256-byte I/O BAR; any other port
  is refused and fails initialization. PCI configuration access is limited to
  40h (word), 50h and 58h (dwords), the three registers upstream programs;
  their firmware values are saved first and restored with readback on release.
- `pci_set_master` sets I/O decode and bus master on the firmware command;
  the backend clears bus master after the proved release.
  `dma_set_mask_and_coherent(DMA_BIT_MASK(28))` succeeds only when the claimed,
  pinned playback arena is below 256 MiB and capture pages use a 28-bit mask
  (`audio_voice_mask`).
- `request_firmware` resolves only the two embedded images and checks their
  SHA-256; `release_firmware` is a no-op on the read-only arrays.
- `udelay/msleep/schedule_timeout_uninterruptible` sleep on the backend clock,
  rounding sub-millisecond holds up to 1 ms (every call is in thread context).
- Slab/vmalloc requests use a bounded table of native heap allocations.
  `IS_ENABLED(CONFIG_PM_SLEEP)` is 0: upstream's DSP image save is not used;
  native suspend/resume rebuilds the controller and proves silent DMA.
- `CONFIG_SND_MAESTRO3_INPUT` is not defined and the ALSA control lookup
  returns no control, so the hardware-volume work only resets the four counter
  ports; master volume stays with the native mixer. `schedule_work` runs the
  work function at once (port writes only, no sleep).
- `snd_pcm_new`, the AC'97 bus and mixer keep the upstream ops tables. Linux
  `snd_ac97_mixer` is reduced to the identity read and bus binding; codec
  quirks, mute, master and capture source use the shared CiukiOS AC'97 policy
  through the upstream `snd_m3_ac97_read/write` callbacks (including the
  ES1988 MASTER double-write workaround).
- PCM: one stereo S16_LE 48 kHz playback client and one capture client over
  the backend's 32 x 256-frame rings (`hw_params` sets `buffer_addr`), using
  the upstream open/prepare/trigger/pointer ops. `snd_pcm_period_elapsed` is
  a no-op: the native service polls the validated upstream pointer.
- IRQ: native `ack` qualifies HOST_INT_STATUS (not 0, not FFh) and then calls
  `snd_m3_interrupt` unchanged.
- Release order: proved stop of each client (INSTANCE_READY and kernel task
  word read back, stable pointer), upstream close (list removal), `snd_m3_free`
  (interrupt enables cleared), `snd_m3_assp_halt` (DSP held in reset), readback
  of both, then the PCI configuration restore. A refused readback retains the
  whole context (quarantine).
- MPU-401 stays disabled, as upstream (`#if 0` TODO in the file).
