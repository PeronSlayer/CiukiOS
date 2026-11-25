/* SPDX-License-Identifier: MIT
 * fx-nv30 round 1: the entry points that the compiled Linux v6.1.100 units
 * reference but this round does not compile (build.py ROUND1). Generated from
 * the undefined symbols of the combined object and the prototypes of
 * include/nvkm; tests/host/test_nv30_port.py fails when an entry is missing.
 *
 * Constructors return -ENODEV, the value nvkm_device_ctor (engine/device/
 * base.c, NVKM_LAYOUT_ONCE/INST) treats as "subdevice not present": the
 * device continues without it, exactly as Linux does for a subdevice whose
 * constructor reports -ENODEV. Every call is recorded (nv61_excluded_name).
 * No constructor here allocates or touches the hardware. */
#include <core/device.h>
#include <engine/bsp.h>
#include <engine/ce.h>
#include <engine/cipher.h>
#include <engine/disp.h>
#include <engine/dma.h>
#include <engine/fifo.h>
#include <engine/gr.h>
#include <engine/mpeg.h>
#include <engine/mspdec.h>
#include <engine/msppp.h>
#include <engine/msvld.h>
#include <engine/nvdec.h>
#include <engine/nvenc.h>
#include <engine/pm.h>
#include <engine/sec.h>
#include <engine/sec2.h>
#include <engine/sw.h>
#include <engine/vp.h>
#include <subdev/acr.h>
#include <subdev/bar.h>
#include <subdev/bios.h>
#include <subdev/bus.h>
#include <subdev/clk.h>
#include <subdev/devinit.h>
#include <subdev/fault.h>
#include <subdev/fb.h>
#include <subdev/fuse.h>
#include <subdev/gpio.h>
#include <subdev/gsp.h>
#include <subdev/i2c.h>
#include <subdev/iccsense.h>
#include <subdev/instmem.h>
#include <subdev/ltc.h>
#include <subdev/mc.h>
#include <subdev/mmu.h>
#include <subdev/mxm.h>
#include <subdev/pci.h>
#include <subdev/pmu.h>
#include <subdev/privring.h>
#include <subdev/therm.h>
#include <subdev/timer.h>
#include <subdev/top.h>
#include <subdev/volt.h>
#include <subdev/bios.h>
#include <subdev/bios/bit.h>
#include <subdev/bios/init.h>
#include <subdev/bios/pll.h>
#include <subdev/bios/M0203.h>
#include <subdev/clk.h>
#include <subdev/devinit.h>
#include <subdev/therm.h>
#include "subdev/clk/pll.h"
#include "port.h"

#define NV61_EXCLUDED_CTOR(name, type) \
    int name(struct nvkm_device *device, enum nvkm_subdev_type t, int inst, struct type **p) \
    { (void)device; (void)t; (void)inst; (void)p; return ciuki_nv61_excluded(#name); }

/* NV30-NV4x/NV6x chip-table units of later rounds (design document, "Kernel
 * port plan"): round 2 adds the VBIOS, devinit, clocks, GPIO, I2C, thermal,
 * voltage, MPEG and performance-counter units; round 4 the NV04 display. */
NV61_EXCLUDED_CTOR(nv04_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(nv04_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(nv04_i2c_new, nvkm_i2c)
NV61_EXCLUDED_CTOR(nv10_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(nv10_gpio_new, nvkm_gpio)
NV61_EXCLUDED_CTOR(nv1a_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(nv20_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(nv31_mpeg_new, nvkm_engine)
NV61_EXCLUDED_CTOR(nv40_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(nv40_mpeg_new, nvkm_engine)
NV61_EXCLUDED_CTOR(nv40_pm_new, nvkm_pm)
NV61_EXCLUDED_CTOR(nv40_therm_new, nvkm_therm)
NV61_EXCLUDED_CTOR(nv40_volt_new, nvkm_volt)
NV61_EXCLUDED_CTOR(nv44_mpeg_new, nvkm_engine)
NV61_EXCLUDED_CTOR(nv4e_i2c_new, nvkm_i2c)
NV61_EXCLUDED_CTOR(nvkm_bios_new, nvkm_bios)

/* Other generations: NV04-NV2x boards belong to the Linux v3.3 port
 * (nv2d/mesa) and never reach this one (nv61_create refuses them before
 * nvkm_device_pci_new); G80 and later are outside the 1998-2004 baseline
 * (docs/design/hardware-baseline.md). These are never called. */
NV61_EXCLUDED_CTOR(g84_bar_new, nvkm_bar)
NV61_EXCLUDED_CTOR(g84_bsp_new, nvkm_engine)
NV61_EXCLUDED_CTOR(g84_cipher_new, nvkm_engine)
NV61_EXCLUDED_CTOR(g84_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(g84_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(g84_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(g84_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(g84_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(g84_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(g84_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(g84_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(g84_mpeg_new, nvkm_engine)
NV61_EXCLUDED_CTOR(g84_pci_new, nvkm_pci)
NV61_EXCLUDED_CTOR(g84_pm_new, nvkm_pm)
NV61_EXCLUDED_CTOR(g84_therm_new, nvkm_therm)
NV61_EXCLUDED_CTOR(g84_vp_new, nvkm_engine)
NV61_EXCLUDED_CTOR(g92_pci_new, nvkm_pci)
NV61_EXCLUDED_CTOR(g94_bus_new, nvkm_bus)
NV61_EXCLUDED_CTOR(g94_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(g94_gpio_new, nvkm_gpio)
NV61_EXCLUDED_CTOR(g94_i2c_new, nvkm_i2c)
NV61_EXCLUDED_CTOR(g94_pci_new, nvkm_pci)
NV61_EXCLUDED_CTOR(g98_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(g98_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(g98_mspdec_new, nvkm_engine)
NV61_EXCLUDED_CTOR(g98_msppp_new, nvkm_engine)
NV61_EXCLUDED_CTOR(g98_msvld_new, nvkm_engine)
NV61_EXCLUDED_CTOR(g98_sec_new, nvkm_engine)
NV61_EXCLUDED_CTOR(ga100_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(ga100_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(ga100_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(ga100_top_new, nvkm_top)
NV61_EXCLUDED_CTOR(ga102_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(ga102_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(ga102_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(ga102_gpio_new, nvkm_gpio)
NV61_EXCLUDED_CTOR(gf100_bar_new, nvkm_bar)
NV61_EXCLUDED_CTOR(gf100_bus_new, nvkm_bus)
NV61_EXCLUDED_CTOR(gf100_ce_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gf100_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(gf100_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(gf100_dma_new, nvkm_dma)
NV61_EXCLUDED_CTOR(gf100_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gf100_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gf100_fuse_new, nvkm_fuse)
NV61_EXCLUDED_CTOR(gf100_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gf100_iccsense_new, nvkm_iccsense)
NV61_EXCLUDED_CTOR(gf100_ltc_new, nvkm_ltc)
NV61_EXCLUDED_CTOR(gf100_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(gf100_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(gf100_mspdec_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gf100_msppp_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gf100_msvld_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gf100_pci_new, nvkm_pci)
NV61_EXCLUDED_CTOR(gf100_pm_new, nvkm_pm)
NV61_EXCLUDED_CTOR(gf100_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gf100_privring_new, nvkm_subdev)
NV61_EXCLUDED_CTOR(gf100_sw_new, nvkm_sw)
NV61_EXCLUDED_CTOR(gf100_volt_new, nvkm_volt)
NV61_EXCLUDED_CTOR(gf104_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gf106_pci_new, nvkm_pci)
NV61_EXCLUDED_CTOR(gf108_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gf108_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gf108_pm_new, nvkm_pm)
NV61_EXCLUDED_CTOR(gf110_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gf117_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gf117_i2c_new, nvkm_i2c)
NV61_EXCLUDED_CTOR(gf117_pm_new, nvkm_pm)
NV61_EXCLUDED_CTOR(gf117_privring_new, nvkm_subdev)
NV61_EXCLUDED_CTOR(gf117_volt_new, nvkm_volt)
NV61_EXCLUDED_CTOR(gf119_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gf119_dma_new, nvkm_dma)
NV61_EXCLUDED_CTOR(gf119_gpio_new, nvkm_gpio)
NV61_EXCLUDED_CTOR(gf119_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gf119_i2c_new, nvkm_i2c)
NV61_EXCLUDED_CTOR(gf119_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gf119_therm_new, nvkm_therm)
NV61_EXCLUDED_CTOR(gk104_ce_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gk104_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(gk104_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gk104_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gk104_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gk104_gpio_new, nvkm_gpio)
NV61_EXCLUDED_CTOR(gk104_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gk104_i2c_new, nvkm_i2c)
NV61_EXCLUDED_CTOR(gk104_ltc_new, nvkm_ltc)
NV61_EXCLUDED_CTOR(gk104_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(gk104_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(gk104_mspdec_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gk104_msvld_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gk104_pci_new, nvkm_pci)
NV61_EXCLUDED_CTOR(gk104_pm_new, nvkm_pm)
NV61_EXCLUDED_CTOR(gk104_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gk104_privring_new, nvkm_subdev)
NV61_EXCLUDED_CTOR(gk104_therm_new, nvkm_therm)
NV61_EXCLUDED_CTOR(gk104_top_new, nvkm_top)
NV61_EXCLUDED_CTOR(gk104_volt_new, nvkm_volt)
NV61_EXCLUDED_CTOR(gk110_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gk110_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gk110_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gk110_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gk110_i2c_new, nvkm_i2c)
NV61_EXCLUDED_CTOR(gk110_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gk110b_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gk208_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gk208_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gk208_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gk20a_bar_new, nvkm_bar)
NV61_EXCLUDED_CTOR(gk20a_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(gk20a_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gk20a_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gk20a_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gk20a_instmem_new, nvkm_instmem)
NV61_EXCLUDED_CTOR(gk20a_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(gk20a_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(gk20a_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gk20a_privring_new, nvkm_subdev)
NV61_EXCLUDED_CTOR(gk20a_timer_new, nvkm_timer)
NV61_EXCLUDED_CTOR(gk20a_volt_new, nvkm_volt)
NV61_EXCLUDED_CTOR(gm107_bar_new, nvkm_bar)
NV61_EXCLUDED_CTOR(gm107_ce_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gm107_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(gm107_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gm107_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gm107_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gm107_fuse_new, nvkm_fuse)
NV61_EXCLUDED_CTOR(gm107_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gm107_ltc_new, nvkm_ltc)
NV61_EXCLUDED_CTOR(gm107_nvdec_new, nvkm_nvdec)
NV61_EXCLUDED_CTOR(gm107_nvenc_new, nvkm_nvenc)
NV61_EXCLUDED_CTOR(gm107_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gm107_therm_new, nvkm_therm)
NV61_EXCLUDED_CTOR(gm200_acr_new, nvkm_acr)
NV61_EXCLUDED_CTOR(gm200_ce_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gm200_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(gm200_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gm200_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gm200_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gm200_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gm200_i2c_new, nvkm_i2c)
NV61_EXCLUDED_CTOR(gm200_ltc_new, nvkm_ltc)
NV61_EXCLUDED_CTOR(gm200_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(gm200_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gm200_privring_new, nvkm_subdev)
NV61_EXCLUDED_CTOR(gm200_therm_new, nvkm_therm)
NV61_EXCLUDED_CTOR(gm20b_acr_new, nvkm_acr)
NV61_EXCLUDED_CTOR(gm20b_bar_new, nvkm_bar)
NV61_EXCLUDED_CTOR(gm20b_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(gm20b_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gm20b_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gm20b_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gm20b_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(gm20b_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gm20b_volt_new, nvkm_volt)
NV61_EXCLUDED_CTOR(gp100_ce_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gp100_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gp100_fault_new, nvkm_fault)
NV61_EXCLUDED_CTOR(gp100_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gp100_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gp100_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gp100_ltc_new, nvkm_ltc)
NV61_EXCLUDED_CTOR(gp100_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(gp100_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(gp100_pci_new, nvkm_pci)
NV61_EXCLUDED_CTOR(gp100_therm_new, nvkm_therm)
NV61_EXCLUDED_CTOR(gp102_acr_new, nvkm_acr)
NV61_EXCLUDED_CTOR(gp102_ce_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gp102_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gp102_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gp102_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gp102_ltc_new, nvkm_ltc)
NV61_EXCLUDED_CTOR(gp102_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gp102_sec2_new, nvkm_sec2)
NV61_EXCLUDED_CTOR(gp104_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gp107_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gp108_acr_new, nvkm_acr)
NV61_EXCLUDED_CTOR(gp108_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gp108_sec2_new, nvkm_sec2)
NV61_EXCLUDED_CTOR(gp10b_acr_new, nvkm_acr)
NV61_EXCLUDED_CTOR(gp10b_fault_new, nvkm_fault)
NV61_EXCLUDED_CTOR(gp10b_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gp10b_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gp10b_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gp10b_ltc_new, nvkm_ltc)
NV61_EXCLUDED_CTOR(gp10b_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(gp10b_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(gp10b_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gp10b_privring_new, nvkm_subdev)
NV61_EXCLUDED_CTOR(gt200_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gt200_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gt200_pm_new, nvkm_pm)
NV61_EXCLUDED_CTOR(gt215_ce_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gt215_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(gt215_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(gt215_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gt215_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gt215_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gt215_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(gt215_mspdec_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gt215_msppp_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gt215_msvld_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gt215_pm_new, nvkm_pm)
NV61_EXCLUDED_CTOR(gt215_pmu_new, nvkm_pmu)
NV61_EXCLUDED_CTOR(gt215_therm_new, nvkm_therm)
NV61_EXCLUDED_CTOR(gv100_ce_new, nvkm_engine)
NV61_EXCLUDED_CTOR(gv100_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(gv100_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(gv100_dma_new, nvkm_dma)
NV61_EXCLUDED_CTOR(gv100_fault_new, nvkm_fault)
NV61_EXCLUDED_CTOR(gv100_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(gv100_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(gv100_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(gv100_gsp_new, nvkm_gsp)
NV61_EXCLUDED_CTOR(gv100_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(mcp77_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(mcp77_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(mcp77_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(mcp77_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(mcp79_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(mcp89_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(mcp89_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(mcp89_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(mcp89_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(mcp89_msvld_new, nvkm_engine)
NV61_EXCLUDED_CTOR(nv04_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(nv05_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(nv15_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(nv17_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(nv25_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(nv2a_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(nv50_bar_new, nvkm_bar)
NV61_EXCLUDED_CTOR(nv50_bus_new, nvkm_bus)
NV61_EXCLUDED_CTOR(nv50_clk_new, nvkm_clk)
NV61_EXCLUDED_CTOR(nv50_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(nv50_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(nv50_dma_new, nvkm_dma)
NV61_EXCLUDED_CTOR(nv50_fb_new, nvkm_fb)
NV61_EXCLUDED_CTOR(nv50_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(nv50_fuse_new, nvkm_fuse)
NV61_EXCLUDED_CTOR(nv50_gpio_new, nvkm_gpio)
NV61_EXCLUDED_CTOR(nv50_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(nv50_i2c_new, nvkm_i2c)
NV61_EXCLUDED_CTOR(nv50_instmem_new, nvkm_instmem)
NV61_EXCLUDED_CTOR(nv50_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(nv50_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(nv50_mpeg_new, nvkm_engine)
NV61_EXCLUDED_CTOR(nv50_mxm_new, nvkm_subdev)
NV61_EXCLUDED_CTOR(nv50_pm_new, nvkm_pm)
NV61_EXCLUDED_CTOR(nv50_sw_new, nvkm_sw)
NV61_EXCLUDED_CTOR(nv50_therm_new, nvkm_therm)
NV61_EXCLUDED_CTOR(tu102_acr_new, nvkm_acr)
NV61_EXCLUDED_CTOR(tu102_bar_new, nvkm_bar)
NV61_EXCLUDED_CTOR(tu102_ce_new, nvkm_engine)
NV61_EXCLUDED_CTOR(tu102_devinit_new, nvkm_devinit)
NV61_EXCLUDED_CTOR(tu102_disp_new, nvkm_disp)
NV61_EXCLUDED_CTOR(tu102_fault_new, nvkm_fault)
NV61_EXCLUDED_CTOR(tu102_fifo_new, nvkm_fifo)
NV61_EXCLUDED_CTOR(tu102_gr_new, nvkm_gr)
NV61_EXCLUDED_CTOR(tu102_mc_new, nvkm_mc)
NV61_EXCLUDED_CTOR(tu102_mmu_new, nvkm_mmu)
NV61_EXCLUDED_CTOR(tu102_sec2_new, nvkm_sec2)

/* Functions of the deferred units that compiled units reference.
 * - fb/ramnv40.c (nv40_ram_calc/prog) and fb/base.c (nvkm_fb_bios_memtype)
 *   call the VBIOS parsers and the PLL calculator only to reclock memory,
 *   which only the clock subdevice's performance-state change requests;
 *   without the clock subdevice (round 2) they are unreachable.
 * - engine/device/ctrl.c calls nvkm_clk_read/nvkm_clk_ustate only after
 *   checking device->clk, which is NULL in this round.
 * - nvkm_devinit_post, nvkm_therm_clkgate_enable and nvkm_therm_clkgate_fini
 *   are called with the (absent, NULL) subdevice by engine/device/base.c;
 *   for NULL they do what devinit/base.c:59-66 and therm/base.c:304-324 do
 *   (nothing, result 0). A non-NULL argument would mean a subdevice this
 *   round does not build: it is recorded and refused. */
int bit_entry(struct nvkm_bios *bios, u8 id, struct bit_entry *e)
{ (void)bios; (void)id; (void)e; return ciuki_nv61_excluded("bit_entry"); }
int nvbios_exec(struct nvbios_init *init)
{ (void)init; return ciuki_nv61_excluded("nvbios_exec"); }
u32 nvbios_M0203Em(struct nvkm_bios *bios, u8 ramcfg, u8 *ver, u8 *hdr, struct nvbios_M0203E *info)
{ (void)bios; (void)ramcfg; (void)ver; (void)hdr; (void)info; ciuki_nv61_excluded("nvbios_M0203Em"); return 0; }
int nvbios_pll_parse(struct nvkm_bios *bios, u32 type, struct nvbios_pll *info)
{ (void)bios; (void)type; (void)info; return ciuki_nv61_excluded("nvbios_pll_parse"); }
u16 nvbios_rd16(struct nvkm_bios *bios, u32 addr)
{ (void)bios; (void)addr; ciuki_nv61_excluded("nvbios_rd16"); return 0; }
int nv04_pll_calc(struct nvkm_subdev *subdev, struct nvbios_pll *info, u32 freq, int *N1, int *M1, int *N2, int *M2, int *pv)
{ (void)subdev; (void)info; (void)freq; (void)N1; (void)M1; (void)N2; (void)M2; (void)pv; return ciuki_nv61_excluded("nv04_pll_calc"); }
int nvkm_clk_read(struct nvkm_clk *clk, enum nv_clk_src src)
{ (void)clk; (void)src; return ciuki_nv61_excluded("nvkm_clk_read"); }
int nvkm_clk_ustate(struct nvkm_clk *clk, int req, int pwr)
{ (void)clk; (void)req; (void)pwr; return ciuki_nv61_excluded("nvkm_clk_ustate"); }
int nvkm_devinit_post(struct nvkm_devinit *init)
{ return init ? ciuki_nv61_excluded("nvkm_devinit_post") : 0; }
void nvkm_therm_clkgate_enable(struct nvkm_therm *therm)
{ if (therm) ciuki_nv61_excluded("nvkm_therm_clkgate_enable"); }
void nvkm_therm_clkgate_fini(struct nvkm_therm *therm, bool suspend)
{ (void)suspend; if (therm) ciuki_nv61_excluded("nvkm_therm_clkgate_fini"); }

int ciuki_nv61_excluded(const char *name)
{
    struct ciuki_nv61_env *e = ciuki_nv61_env;
    unsigned i;
    if (!e)
        return -ENODEV;
    e->stats.excluded_calls++;
    for (i = 0; i < e->excluded_count; i++)
        if (!strcmp(e->excluded[i], name))
            return -ENODEV;
    if (e->excluded_count < CIUKI_NV61_EXCLUDED_MAX)
        e->excluded[e->excluded_count++] = name;
    return -ENODEV;
}
