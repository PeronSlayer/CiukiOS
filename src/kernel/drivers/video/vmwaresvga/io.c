/* CiukiOS SVGA II platform I/O; no donor implementation code.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "engine.h"
#include "vmwgfx/vmw_port.h"
#include <ciuki/cpu.h>
#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
#include <ciuki/hw_delay.h>
#include <ciuki/mm.h>
static uint32_t read_reg(void *ctx,unsigned reg)
{
    struct vmsvga_ports *p=ctx;
    outl(p->base+SVGA_INDEX_PORT,reg);
    return inl(p->base+SVGA_VALUE_PORT);
}
static void write_reg(void *ctx,unsigned reg,uint32_t value)
{
    struct vmsvga_ports *p=ctx;
    outl(p->base+SVGA_INDEX_PORT,reg); outl(p->base+SVGA_VALUE_PORT,value);
}
static uint32_t read_fifo(void *ctx,unsigned off)
{ return ((struct vmsvga_ports *)ctx)->fifo[off/4]; }
static void write_fifo(void *ctx,unsigned off,uint32_t value)
{ ((struct vmsvga_ports *)ctx)->fifo[off/4]=value; }
static void drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static uint64_t now(void *ctx)
{
    (void)ctx;
    uint64_t cycles=g_tsc_per_ms ? read_tsc_unserialized() : 0;
    return g_tsc_per_ms ? cycles/g_tsc_per_ms*1000 + cycles%g_tsc_per_ms*1000/g_tsc_per_ms : g_ticks*1000;
}
static int delay(void *ctx,unsigned us) { (void)ctx; return udelay(us); }
struct vmsvga_io vmsvga_port_io(struct vmsvga_ports *ports)
{
    return (struct vmsvga_io){.ctx=ports,.read=read_reg,.write=write_reg,
        .fifo_read=read_fifo,.fifo_write=write_fifo,.drain=drain,.now=now,.delay=delay};
}
/* fx-svga round 3: the rest of the production port boundary (replaced by
 * fakes on the host). The DDX's X server role reaches the SVGA index/value
 * pair and the VGA register file only through these, after driver.c's
 * ownership checks. */
uint8_t vmsvga_io_in8(uint16_t port) { return inb(port); }
void vmsvga_io_out8(uint16_t port,uint8_t value) { outb(port,value); }
uint32_t vmsvga_io_in32(uint16_t port) { return inl(port); }
void vmsvga_io_out32(uint16_t port,uint32_t value) { outl(port,value); }
/* The vmwgfx port's preflight services (vmw_port.h): register access through
 * the claimed index/value pair, counted so the boot record shows that the
 * preflight only read (index selects are index-port writes, never register
 * writes). */
static struct vmsvga_vmwgfx_counts *counts;
static uint32_t vmw_read(void *ctx,uint32_t port)
{
    struct vmsvga_ports *p=ctx;
    if (port<p->base || port>=p->base+16u) { if (counts) counts->refused++; return UINT32_MAX; }
    if (counts && port==p->base+SVGA_VALUE_PORT) counts->value_reads++;
    return inl((uint16_t)port);
}
static void vmw_write(void *ctx,uint32_t port,uint32_t value)
{
    struct vmsvga_ports *p=ctx;
    if (port<p->base || port>=p->base+16u) { if (counts) counts->refused++; return; }
    if (counts) { if (port==p->base+SVGA_INDEX_PORT) counts->index_selects++; else counts->value_writes++; }
    outl((uint16_t)port,value);
}
static void *vmw_alloc(void *ctx,size_t bytes) { (void)ctx; return kmalloc(bytes); }
static void vmw_free(void *ctx,void *p) { (void)ctx; kfree(p); }
static uint64_t vmw_now(void *ctx) { return now(ctx)*1000u; }
static void vmw_delay(void *ctx,unsigned us) { (void)ctx; (void)hw_delay_us(us,HW_DELAY_STEP_US,0); }
static void vmw_log(void *ctx,const char *text) { (void)ctx; klog("[vmwaresvga] vmwgfx %s",text); }
struct vmw_port_io vmsvga_vmwgfx_io(struct vmsvga_ports *ports,struct vmsvga_vmwgfx_counts *c)
{
    counts=c;
    return (struct vmw_port_io){.ctx=ports,.alloc=vmw_alloc,.free=vmw_free,.port_read=vmw_read,.port_write=vmw_write,
        .now_ns=vmw_now,.delay_us=vmw_delay,.log=vmw_log};
}
