/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_HOST_H
#define CIUKI_NETLINUX_HOST_H
#define CIUKI_CPU_H
#include <stdint.h>
#include <time.h>
#undef CLOCKS_PER_SEC
uint32_t netlinux_host_irq_save(void);
void netlinux_host_irq_restore(uint32_t);
#define irq_save netlinux_host_irq_save
#define irq_restore netlinux_host_irq_restore
uint32_t netlinux_host_mmio_narrow_read(const volatile void *,unsigned,unsigned);
void netlinux_host_mmio_narrow_write(volatile void *,unsigned,uint32_t,unsigned);
#define NLC_MMIO_NARROW_READ netlinux_host_mmio_narrow_read
#define NLC_MMIO_NARROW_WRITE netlinux_host_mmio_narrow_write
#endif
