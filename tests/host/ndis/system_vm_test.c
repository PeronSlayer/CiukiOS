/* Real owner/descriptor/monitor code, modeled CPU instruction execution.
 * Does not execute a vendor VxD or the privileged IRET trampoline.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ciuki/abi.h>
#include "src/kernel/ndis/system_vm.h"
#include "sdk/pe/pe.h"
uint64_t g_ticks;
void klog(const char *fmt,...) { (void)fmt; }
static uint8_t stack[65536];
static uint8_t *low;
static bool deny_read,deny_code;
static struct ndis_system_vm_lease *revoke_in_code;
static bool read_memory(void *ctx,uint32_t at,void *out,unsigned bytes)
{
    (void)ctx;if(deny_read) return false;
    if(at>=0x200000 && at<0x210000 && bytes<=0x210000-at) { memcpy(out,stack+(at-0x200000),bytes);return true; }
    if(at>=0x71100000 && at<0x71210000 && bytes<=0x71210000-at) { memcpy(out,low+(at-0x71100000),bytes);return true; }
    return false;
}
static bool code(void *ctx,uint16_t cs,uint32_t off)
{ (void)ctx;if(revoke_in_code) revoke_in_code->revoked=true;return !deny_code && ((cs==0x1b && off==0x123456) || (cs==0x37 && off==0x3456)); }
static void frame(struct trap_frame *f,bool small)
{
    *f=(struct trap_frame){.vector=3,.cs=small?NDIS_SYSVM_CS16:NDIS_SYSVM_CS32,.eip=0x2d*4+1,
        .user_ss=small?NDIS_SYSVM_SS16:0x23,.user_esp=small?0xfffe:0x200800,
        .ds=0x23,.es=0x23,.fs=0x4b,.eax=0x99887766,.eflags=0x202};
    if(small) {
        /* 16-bit SS wraps SP between individual WORDs, not within a WORD. */
        pe_put16(low+0x9fffe,0x3456);pe_put16(low+0x90000,0x37);pe_put16(low+0x90002,0x603);
    } else {
        pe_put32(stack+0x800,0x123456);pe_put32(stack+0x804,0xfeed001b);pe_put32(stack+0x808,0x300267);
    }
}
static void iret(struct ndis_system_vm *v,struct ndis_system_vm_call *c)
{
    /* A real IRET is decoded by the actual shared V86 monitor. */
    assert(c->real.tf.cs==0xf000 && c->real.tf.eip==0x2d*8);
    assert(low[(c->real.tf.cs<<4)+c->real.tf.eip]==0xcf);
    c->real.tf.eax=0x76543210;
    assert(v86_emulate(&v->monitor,&c->real)==1);
}
int main(void)
{
    struct ndis_system_vm v={0};struct ndis_system_vm_control cb={0};
    low=calloc(1,NDIS_SYSVM_LOW_BYTES);uint8_t *instructions=malloc(4096);assert(low && instructions);
    assert(ndis_system_vm_init(&v,11,0x71000000,0x71001000,0x71100000,low,instructions,&cb));
    struct ndis_vxd_vm_owner owner;struct ndis_system_vm_lease l={0},other={0};
    assert(!ndis_system_vm_owner(&v,&l,&owner));v.published=true;
    assert(ndis_system_vm_owner(&v,&l,&owner));struct ndis_vxd_backend b={0};
    assert(ndis_vxd_backend_open(&b,73,&owner,NULL));
    assert(cb.id==1 && cb.high_linear==0x71100000 && b.view.handle==0x71000000);
    assert(ndis_vxd_provider_available(&b.provider,1,0x44));
    for(unsigned i=0;i<256;i++) {
        assert(v.vectors[i].selector==NDIS_SYSVM_CS16);
        assert(owner.callable(&l,11,73,NDIS_SYSVM_CS32,i*4) && owner.callable(&l,11,73,NDIS_SYSVM_CS16,i*4));
    }
    assert(!owner.callable(&l,11,73,0x08,0) && !owner.callable(&l,11,73,NDIS_SYSVM_CS32,1));
    uint32_t linear;bool big;
    assert(ndis_system_vm_address(&v,NDIS_SYSVM_CS16,0,1,false,true,&linear,&big) && !big && linear==0x71001800);
    assert(!ndis_system_vm_address(&v,NDIS_SYSVM_CS16,1024,1,false,true,&linear,NULL));
    assert(!ndis_system_vm_address(&v,NDIS_SYSVM_CS32,0,1,true,false,&linear,NULL));
    /* Real PIC initialization changes the view after lease acquisition. */
    dosvm_pic_register(&v.monitor.pic[0],false,true,0x11);dosvm_pic_register(&v.monitor.pic[0],true,true,0x58);
    struct trap_frame tf={.eax=5,.ebx=v.handle};
    assert(ndis_vxd_provider_call(&b.provider,3,0x0d,&tf) && tf.eax==0x5d);
    struct ndis_system_vm_access access={NULL,read_memory,code};struct ndis_system_vm_call c={0};
    frame(&tf,false);struct trap_frame before=tf;
    deny_read=true;assert(!ndis_system_vm_enter(&l,&tf,&access,4,100,500,&c));deny_read=false;
    deny_code=true;assert(!ndis_system_vm_enter(&l,&tf,&access,4,100,500,&c));deny_code=false;
    assert(!c.active && !l.active && !v.running && !memcmp(&before,&tf,sizeof(tf)));
    revoke_in_code=&l;assert(!ndis_system_vm_enter(&l,&tf,&access,4,100,500,&c));
    assert(!c.active && !l.active && !v.running);revoke_in_code=NULL;l.revoked=false;
    assert(ndis_system_vm_enter(&l,&tf,&access,4,100,500,&c)==1 && l.active==1 && v.running==&l);
    struct ndis_system_vm_call next={0};
    assert(ndis_system_vm_owner(&v,&other,&owner));struct ndis_vxd_vm_view view;
    assert(owner.acquire(&other,11,74,&view));assert(ndis_system_vm_enter(&other,&tf,&access,4,100,500,&next)==-EAGAIN);
    iret(&v,&c);assert(ndis_system_vm_leave(&c,&tf));
    assert(tf.eip==0x123456 && tf.cs==0x1b && tf.user_esp==0x20080c && tf.eax==0x76543210);
    assert(!(tf.eflags&(0x3000u|V86_VM|V86_VIF|V86_VIP)) && (tf.eflags&0x200) && !v.running && !l.active);
    frame(&tf,true);assert(ndis_system_vm_enter(&l,&tf,&access,2,101,500,&c)==1);iret(&v,&c);
    assert(ndis_system_vm_leave(&c,&tf) && tf.cs==0x37 && tf.eip==0x3456 && tf.user_esp==4);
    frame(&tf,false);assert(ndis_system_vm_enter(&l,&tf,&access,4,102,500,&c)==1);
    ndis_vxd_backend_revoke(&b);assert(!b.provider.drained(&b,73) && !ndis_vxd_backend_close(&b));
    iret(&v,&c);before=tf;assert(!ndis_system_vm_leave(&c,&tf) && !memcmp(&before,&tf,sizeof(tf)));
    assert(ndis_vxd_backend_close(&b) && !l.pinned);
    frame(&tf,false);assert(ndis_system_vm_enter(&other,&tf,&access,4,103,500,&c)==1);
    assert(v86_check_deadline(&v.monitor,603)==-V86_ETIMEDOUT);before=tf;
    assert(!ndis_system_vm_leave(&c,&tf) && !c.active && !other.active && !memcmp(&before,&tf,sizeof(tf)));
    owner.revoke(&other,11,74);assert(owner.drained(&other,11,74));owner.release(&other,11,74);
    free(low);free(instructions);puts("PASS System VM owner, live PIC, descriptors, 16/32-bit reflection, revoke/drain/timeout");
}
