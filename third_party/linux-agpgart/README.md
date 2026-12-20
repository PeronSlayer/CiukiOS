# Linux agpgart for CiukiOS

`drivers/char/agp/{agp.h,backend.c,generic.c,isoch.c}` (the agpgart core),
the chipset backends of the hardware baseline (`intel-agp.c`, `intel-agp.h`,
`intel-gtt.c` for Intel 440BX/ZX, i815, 830MP, i845; `via-agp.c` for VIA
KT266 class; `nvidia-agp.c` for nForce2; `ati-agp.c` for the ATI
IGP 320/340/345/7000/9000/9100 host bridges of the Radeon IGP machines),
`drivers/gpu/drm/drm_agpsupport.c` (the DRM AGP calls libdrm reaches), and
the headers they include (`include/linux/{agp_backend,agpgart,pci_ids}.h`,
`include/uapi/linux/{agpgart,pci_regs}.h`, `include/drm/intel-gtt.h`,
`arch/x86/include/asm/agp.h`), all from Linux stable **v6.1.100**.

`SHA256SUMS` records the original bytes. Two files carry CiukiOS hunks,
marked `CIUKI_AGP_PORT` and listed in `UPSTREAM.json` and
[docs/validation/fx-agpport.md](../../docs/validation/fx-agpport.md):
`nvidia-agp.c` stops waiting for a write-back that never completes;
`intel-gtt.c` (fx-legacydrm round 6, `docs/design/mesa-drm-port.md` L.12.5)
keeps the firmware's i81x GTT table live (no new table, PGETBL_CTL never
cleared), clears only the GTT range an integrated i810/i815 display owner
gave agpgart, and clears the scratch-page pointer after its free (the fake
AGP bridge's removal freed it twice).
`ati-agp.c` compiles unmodified; its bridge reads the GATT directory and
flushes its TLB through BAR1 registers, so the glue publishes pending GATT
writes before every write into a mapped bridge window as well.
Everything else compiles unmodified against the Linux service headers in
`src/kernel/drivers/agp/include/` and the glue `src/kernel/drivers/agp/linux_port.c`.
The kernel platform is `src/kernel/drivers/agpgart.c`.

Not ported: the `/dev/agpgart` frontend (`frontend.c`, `compat_ioctl.c`) and
the chipset backends outside the baseline. Host gate:
`nice -n 19 python3 tests/host/test_agpgart.py`.
