# ESS Maestro3/Allegro audio engine contract (fx-audioqual)

Lane 13b of the hardware matrix (`build/codex/cxhwmatrix-report.md`, Audio):
the ESS Maestro3 (ES1998), Allegro (ES1988/ES1989) and Canyon3D-2 controllers
of 1999–2002 laptops and PCI cards had no CiukiOS engine. `maestro.c` covers
only the Maestro-1/2/2E (`es1968.c`), whose APU/WaveCache design is
unrelated: the Maestro3 runs an ASSP DSP with downloadable kernel/minisrc
code and DSP-resident client instances.

## Primary sources

- [Linux v6.12 `sound/pci/maestro3.c`](https://github.com/torvalds/linux/blob/v6.12/sound/pci/maestro3.c)
  (git blob `f4d21197`, verified through the GitHub contents API): the
  complete chip init (PCI 40h/50h/58h, ASSP clocks), ASSP code download,
  kernel lists, client instances, minisrc parameters, AC-link reset, external
  amplifier GPIO, hardware-volume counters, PCM ops, interrupt handler.
- [linux-firmware `ess/` at tag 20241110](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/tree/ess?h=20241110):
  `maestro3_assp_kernel.fw` (1898 bytes) and `maestro3_assp_minisrc.fw`
  (786 bytes); WHENCE entry `snd-maestro3`, "Licence: Unknown".
- [Linux v6.12 `include/linux/pci_ids.h`](https://github.com/torvalds/linux/blob/v6.12/include/linux/pci_ids.h):
  ESS vendor 125dh; device IDs 1988h, 1989h, 1990h, 1992h, 1998h, 1999h,
  199ah, 199bh.
- AC'97 2.3 (codec reset/identity), via the shared codec policy already in
  `ac97_codec.c`.

## Decisions

1. **Whole upstream unit, no edits.** `upstream.c` includes the exact
   maestro3.c. Platform services live in a private compat layer
   (`src/kernel/drivers/maestro3/compat/m3_linux.h`, `port.c`). Every change is
   listed in `third_party/linux-maestro3/PATCHES.md`; there are no source
   patches.
2. **Admission** matches `snd_m3_ids` exactly: vendor 125dh, class 0401h,
   the eight devices. Modem functions (class 0703h) are refused, as by the
   upstream probe. The generic I/O-BAR checks of `audio_backend_init` apply
   (256-byte I/O BAR, firmware I/O decode, qualified INTx route), and
   `maestro3_prepare` additionally refuses a function not in D0 or reading
   all ones before any write.
3. **Ownership** stays with `backend.c`: port/IRQ/DMA claims, an arena from
   `pmm_alloc_dma_run` (below 16 MiB, so within upstream's 28-bit DMA mask),
   pins with `address_mask=0x0fffffff`, capture pages with the same mask
   (`audio_voice_mask`). The adapter cannot reach other ports or PCI
   registers: only the claimed BAR and configuration registers 40h/50h/58h,
   saved before upstream runs and restored with readback on release.
4. **Transport**: one stereo S16_LE 48 kHz playback client and one capture
   client over the 32 x 256-frame rings, through upstream open, hw_params,
   prepare, trigger and pointer. The pointer is validated (inside the ring,
   frame aligned, all-ones refused) before the backend uses it. IRQs only
   acknowledge (upstream handler after a qualified HOST_INT_STATUS read).
5. **Codec**: upstream `snd_m3_ac97_read/write` are the bus; the shared
   CiukiOS policy owns quirks, mute, master and capture source. The ES1988
   MASTER double write stays active because it is inside the upstream write.
6. **Stop/release proof**: STOP, then INSTANCE_READY=0 and the kernel task
   word (mixer task count or ADC1 request) read back, plus a stable pointer
   within 500 ms. Release closes the clients (list removal), runs
   `snd_m3_free` and `snd_m3_assp_halt`, reads back DSP reset and zero
   interrupt enables, then restores PCI configuration. Any refused readback
   keeps every allocation and the context (quarantine); there is no recovery
   entry point and no panic path.
7. **Not provided**: MPU-401 (disabled upstream too), the Linux input device
   for volume buttons (`CONFIG_SND_MAESTRO3_INPUT` off; counters are reset),
   multichannel and the Linux PM image save (native suspend rebuilds).
8. **DOS**: DOS VMs keep the virtual SB16/OPL3 path rendered into the native
   mixer. Upstream disables the chip's legacy SB/FM/MPU decode while CiukiOS
   owns the function; the firmware value returns on release.

## Evidence required

| Piece | Tier |
| --- | --- |
| ID table, firmware bytes, chip-init values, list/instance programming, codec workaround, playback/capture cursors, IRQ ack, suspend/resume, fault unwinds, quarantine | host (`tests/host/audio/maestro3_test.c`, `run.sh --maestro3`) |
| kernel target build, frame limit, symbol namespace, firmware pin | host (`run.sh` group `maestro3-target`) |
| boot to desktop with the engine compiled in | QEMU smoke (lead); QEMU has no Maestro3 model |
| analogue output, amplifier GPIO, codec routing, IRQ routing on real boards | real board or tester logs (`[audio] backend=maestro3 ...`) |
