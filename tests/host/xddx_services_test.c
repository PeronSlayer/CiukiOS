/* Shared VGA/font and DRI/firmware service contracts. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/drivers/video/xddx/include/vgahw.h"
#include "src/kernel/drivers/video/xddx/include/bios.h"
#include "src/kernel/drivers/video/xddx/include/ddc_broker.h"
#include "src/kernel/drivers/video/xddx/include/dri1.h"
static cvga_state card;
void kpreempt_point(void) {}
static uint8_t in(void *arg,uint16_t port)
{ (void)arg;return cvga_read_port(&card,port,0); }
static void out(void *arg,uint16_t port,uint8_t v)
{ (void)arg;cvga_write_port(&card,port,v); }
static uint8_t read(void *arg,unsigned at)
{ (void)arg;return cvga_read_vram(&card,0xa0000+at); }
static void write(void *arg,unsigned at,uint8_t v)
{ (void)arg;cvga_write_vram(&card,0xa0000+at,v); }
static unsigned calls,fail;
static int hook(void *arg)
{ assert(arg==&card);calls++;return calls==fail?-5:0; }
static void vga_test(void)
{
    static struct xddx_vgahw hw;struct xddx_vga saved;
    cvga_init(&card);assert(cvga_set_bios_mode(&card,3,0));
    for(unsigned p=0;p<4;p++)for(unsigned i=0;i<65536;i++)card.plane[p][i]=(uint8_t)(i+p*19);
    hw.bus=(struct vga_hardware_bus){.in=in,.out=out,.read=read,.write=write,.readable_enable=true};
    assert(!xddx_vga_save(&hw,&saved,7) && hw.fonts);
    assert(card.seq[4]==saved.Sequencer[4] && card.gc[5]==saved.Graphics[5]);
    memset(card.plane,0,sizeof(card.plane));memset(card.dac,0,sizeof(card.dac));
    assert(!xddx_vga_restore(&hw,&saved,7));
    for(unsigned p=0;p<4;p++)for(unsigned i=0;i<65536;i++)assert(card.plane[p][i]==(uint8_t)(i+p*19));
    assert(!memcmp(card.dac,saved.DAC,768));
    card.seq[3]=7;card.dac[0][0]=23;card.crtc[12]=5;
    assert(!xddx_vga_restore(&hw,&saved,2));
    assert(card.seq[3]==7 && card.dac[0][0]==23 && card.crtc[12]==5);
    assert(!xddx_vga_protect(&hw,true) && (card.seq[1]&32));
    assert(!xddx_vga_protect(&hw,false) && !(card.seq[1]&32) && card.seq[0]==3);
    puts("Shared VGA: retained text/font planes, register restoration, palette, protect/unprotect PASS");
}
static void broker_policy(void)
{
    struct biosvm_regs r={.interrupt=0x10,.eax=0x4f14,.ebx=0x0201,.ecx=0x118};
    assert(xddx_bios_request(&r,0));r.ebx=0x0103;assert(xddx_bios_request(&r,0));
    r.ebx=0x8003;r.ecx=0x83;r.edx=0x118;r.edi=60;assert(xddx_bios_request(&r,0));
    r.ecx=0x100;assert(!xddx_bios_request(&r,0));
    r=(struct biosvm_regs){.interrupt=0x10,.eax=0x4f00};assert(xddx_bios_request(&r,XDDX_VBE_INFO_BYTES));assert(!xddx_bios_request(&r,512));
    r.eax=0x4f01;r.ecx=0x118;assert(xddx_bios_request(&r,256));r.ecx=0x200;assert(!xddx_bios_request(&r,256));
    r.eax=0x4f02;r.ebx=0xc118;assert(xddx_bios_request(&r,0));r.ebx=0x8118;assert(xddx_bios_request(&r,0));
    r.ebx=0xc200;assert(!xddx_bios_request(&r,0));r.eax=0x4f04;assert(!xddx_bios_request(&r,0));
    r.interrupt=0x13;assert(!xddx_bios_request(&r,0));
    r=(struct biosvm_regs){.interrupt=0x10,.eax=0x4f15};
    assert(xddx_bios_request(&r,0) && !xddx_guest_vbe_request(&r,0));
    r.ebx=1;assert(xddx_bios_request(&r,128) && !xddx_bios_request(&r,0));
    r.ecx=1;assert(xddx_bios_request(&r,128));r.ecx=0; /* existing display-unit selector */
    r.edx=1;assert(!xddx_bios_request(&r,128));
    /* fx-q3native: the upstream SavageGetBIOSModes 0201h query reuses the
     * registers of its 4F01h call (the broker returns DI=0800h, its scratch
     * offset); DI is an output there. The set-refresh input stays bounded. */
    r=(struct biosvm_regs){.interrupt=0x10,.eax=0x4f14,.ebx=0x0201,.ecx=0x112,.edi=0x800};
    assert(xddx_bios_request(&r,0));r.ebx=0x0101;assert(xddx_bios_request(&r,0));
    r.ebx=0x0001;assert(!xddx_bios_request(&r,0));r.edi=60;assert(xddx_bios_request(&r,0));
    r.ebx=0x0201;r.ecx=0x200;assert(!xddx_bios_request(&r,0));
    /* SavageSetTextMode: INT 10h AX=0083h (mode 3, memory kept). */
    r=(struct biosvm_regs){.interrupt=0x10,.eax=0x83};assert(xddx_bios_request(&r,0));
    assert(!xddx_bios_request(&r,4));r.eax=0x84;assert(!xddx_bios_request(&r,0));
    puts("Kernel display firmware: exact S3/VBE allowlist, scratch sizes, mode bounds, foreign service rejection PASS");
}
static void dri_test(void)
{
    struct xddx_dri1 s={0};struct xddx_dri1_ops ops={hook,hook,hook,hook};
    assert(!xddx_dri1_screen_init(&s,&card,&ops,7) && calls==1);
    assert(xddx_dri1_resume(&s,7)==-16);
    fail=2;assert(xddx_dri1_finish_screen_init(&s)==-5 && s.state==1);
    fail=0;assert(!xddx_dri1_finish_screen_init(&s) && s.state==2);
    assert(xddx_dri1_resume(&s,6)==-16);assert(!xddx_dri1_resume(&s,7));
    fail=calls+1;assert(xddx_dri1_close_screen(&s)==-5 && s.state==2);
    fail=0;assert(!xddx_dri1_close_screen(&s) && !s.state);
    assert(xddx_dri1_close_screen(&s)==-16);
    puts("DRI1: screen/finish/resume/close callbacks, generation and failed-close retention PASS");
}
static uint8_t ddc_page[4096];
static unsigned ddc_calls;
static int ddc_error;
static void *ddc_view(void *ctx, uint32_t linear, unsigned bytes)
{ assert(ctx == &card); return linear == 0x90000 && bytes <= sizeof(ddc_page) ? ddc_page : NULL; }
static int ddc_call(void *ctx, struct xddx_regs *x, void *data, unsigned bytes)
{
    assert(ctx == &card); ddc_calls++;
    assert((x->ax == 0x4f00 && bytes == XDDX_VBE_INFO_BYTES) ||
        (x->ax == 0x4f15 && bytes == (x->bx ? 128u : 0u)));
    if (ddc_error) return ddc_error;
    if (bytes) memset(data, 0x5a, bytes);
    x->ax = 0x004f; x->bx = 3; x->es = 0; x->di = 0;
    return 0;
}
static void ddc_transport(void)
{
    struct xddx_regs x = {.num = 0x10, .ax = 0x4f00, .es = 0x9000};
    memset(ddc_page, 0xa5, sizeof(ddc_page));
    assert(!xddx_ddc_broker(&card, &x, ddc_call, ddc_view) && x.ax == 0x4f && x.es == 0x9000 && !x.di);
    for (unsigned i = 0; i < sizeof(ddc_page); i++) assert(ddc_page[i] == (i < 512 ? 0x5a : 0xa5));
    x = (struct xddx_regs){.num = 0x10, .ax = 0x4f15};
    assert(!xddx_ddc_broker(&card, &x, ddc_call, ddc_view) && x.bx == 3); /* actual capability reply */
    x = (struct xddx_regs){.num = 0x10, .ax = 0x4f15, .bx = 1, .es = 0x9000};
    ddc_error = -5; memset(ddc_page, 0xa5, sizeof(ddc_page));
    assert(xddx_ddc_broker(&card, &x, ddc_call, ddc_view) == -5 && x.ax == 0x4f15 && ddc_page[0] == 0xa5);
    ddc_error = 0;
    assert(!xddx_ddc_broker(&card, &x, ddc_call, ddc_view) && ddc_page[127] == 0x5a && ddc_page[128] == 0xa5);
    unsigned before = ddc_calls;
    x.ax = 0x4f02; assert(xddx_ddc_broker(&card, &x, ddc_call, ddc_view) == -22);
    x.ax = 0x4f15; x.bx = 1; x.es = 0xa000; assert(xddx_ddc_broker(&card, &x, ddc_call, ddc_view) == -22);
    x.es = 0x9000; x.di = 1; assert(xddx_ddc_broker(&card, &x, ddc_call, ddc_view) == -22);
    assert(ddc_calls == before);
    puts("R7 native DDC: normalized info/read/capability queries, exact page, returned registers, no mode writes, failed broker leaves page unchanged PASS");
}
int main(void) { vga_test();broker_policy();dri_test();ddc_transport();return 0; }
