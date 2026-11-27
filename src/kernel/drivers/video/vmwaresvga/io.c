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
    uint64_t cycles=ktime_tsc_per_ms() ? read_tsc_unserialized() : 0;
    return ktime_tsc_per_ms() ? cycles/ktime_tsc_per_ms()*1000 + cycles%ktime_tsc_per_ms()*1000/ktime_tsc_per_ms() : ktime_ticks()*1000;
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
/* The vmwgfx port's family services (vmw_port.h struct vmw_port_io): the
 * claimed index/value pair, counted per user (the read-only preflight's
 * record shows that it only read: index selects are index-port writes,
 * never register writes; the module's own accesses are counted apart), and
 * PCI bus mastering of the function. Memory, DMA, clock, log and interrupts
 * of the module are the shared layer's kernel platform (fx-svga round 4,
 * linuxdrm/kernel.c). */
static uint32_t vmw_read(void *ctx,uint32_t port)
{
    struct vmsvga_vmwgfx_port *v=ctx;
    if (port<v->ports->base || port>=v->ports->base+16u) { v->counts.refused++; return UINT32_MAX; }
    if (port==v->ports->base+SVGA_VALUE_PORT) v->counts.value_reads++;
    return inl((uint16_t)port);
}
static void vmw_write(void *ctx,uint32_t port,uint32_t value)
{
    struct vmsvga_vmwgfx_port *v=ctx;
    if (port<v->ports->base || port>=v->ports->base+16u) { v->counts.refused++; return; }
    if (port==v->ports->base+SVGA_INDEX_PORT) v->counts.index_selects++; else v->counts.value_writes++;
    outl((uint16_t)port,value);
}
/* pci_set_master (drivers/pci/pci.c __pci_set_master): PCI_COMMAND bit 2 of
 * the owner's function through configuration mechanism #1, as the rage128
 * DRM platform does (rage128/mesa_platform.c r128_mesa_display_master). A
 * function that does not answer, or whose memory decode is off, is left
 * alone and counted. */
static void vmw_bus_master(void *ctx)
{
    struct vmsvga_vmwgfx_port *v=ctx;
    uint32_t address=0x80000004u|(uint32_t)v->bus<<16|(uint32_t)v->slot<<11|(uint32_t)v->function<<8;
    uint32_t f=irq_save();
    outl(0xcf8,address);
    uint16_t old=cpu_inw(0xcfc);
    if (old==0xffffu || !(old&2u)) v->counts.master_refused++;
    else if (!(old&4u)) {
        cpu_outw(0xcfc,(uint16_t)(old|4u));
        if (cpu_inw(0xcfc)&4u) v->counts.master_enabled++; else v->counts.master_refused++;
    }
    irq_restore(f);
}
struct vmw_port_io vmsvga_vmwgfx_io(struct vmsvga_vmwgfx_port *v)
{
    return (struct vmw_port_io){.ctx=v,.port_read=vmw_read,.port_write=vmw_write,.bus_master=vmw_bus_master};
}
