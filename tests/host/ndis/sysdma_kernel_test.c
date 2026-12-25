/* DMA buffer release must retain the ledger identity after an unpin failure.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/ndis/native.h"
#include <ciuki/mm.h>
#define CIUKI_CPU_H
#define P2V(p) ((void *)(uintptr_t)(p))
static void outb(uint16_t port,uint8_t value) { (void)port;(void)value; }
static uint8_t inb(uint16_t port) { (void)port;return 0; }
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t flags) { assert(!flags); }
static bool unpin_fails=true;static unsigned freed,unpins;
int mm_unpin(struct mm_pin *pin,uint32_t generation)
{ assert(pin->ticket==17 && generation==9);unpins++;return unpin_fails?-1:0; }
void pmm_free_owned(uint32_t physical,enum mm_owner owner)
{ assert(owner==MM_DMA && (physical==0x200000 || physical==0x201000));freed++; }
void klog(const char *format,...) { (void)format; }
#include "src/kernel/ndis/sysdma_kernel.c"
static struct ndis_native host;
int main(void)
{
    struct mm_pin original={.ticket=17,.generation=9,.first_pfn=0x200,.pages=2};host.sysdma_pin[0]=original;
    buffer_free(&host,0,8192,0x200000,false);
    assert(unpins==1 && !freed && !memcmp(&host.sysdma_pin[0],&original,sizeof(original)));
    buffer_free(&host,0,8192,0x200000,true);
    assert(unpins==1 && !freed && host.sysdma_pin[0].ticket==17);
    unpin_fails=false;buffer_free(&host,0,8192,0x200000,false);
    assert(unpins==2 && freed==2 && !host.sysdma_pin[0].pages && !host.sysdma_pin[0].ticket);
    puts("PASS system DMA provider: failed unpin retains pin/backing, quarantine keeps it, later successful unpin releases once");
    return 0;
}
