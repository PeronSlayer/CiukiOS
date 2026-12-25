/* Authoritative native System VM state; independent of DOS application VMs
 * and the firmware BIOS worker. SPDX-License-Identifier: GPL-2.0-only */
#include "system_vm.h"
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include "../../../sdk/pe/pe.h"
#define RM_CODE 0xf0000u
#define RM_SENTINEL 0xf1000u
#define RM_STACK 0x9000u
#define RM_SP 0xfff0u
static void descriptor(uint8_t d[8],uint32_t base,uint32_t limit,uint8_t access,bool big)
{
    pe_put16(d,(uint16_t)limit);pe_put16(d+2,(uint16_t)base);d[4]=(uint8_t)(base>>16);
    d[5]=access;d[6]=(uint8_t)((limit>>16)&15u)|(big?0x40u:0u);d[7]=(uint8_t)(base>>24);
}
bool ndis_system_vm_address(const struct ndis_system_vm *v,uint16_t sel,uint32_t off,unsigned bytes,
                            bool write,bool execute,uint32_t *linear,bool *big)
{
    if(!v || !v->published || !bytes || !linear || (sel&7u)!=7u || (sel>>3)>=NDIS_SYSVM_LDT_ENTRIES) return false;
    const uint8_t *d=v->ldt[sel>>3];uint8_t type=d[5]&15u;
    if((d[5]&0xf0u)!=0xf0u || (execute?!(type&8u):(type&8u) && !(type&2u)) ||
       (write && ((type&8u) || !(type&2u)))) return false;
    uint32_t base=pe_u16(d+2)|((uint32_t)d[4]<<16)|((uint32_t)d[7]<<24);
    uint32_t limit=pe_u16(d)|((uint32_t)(d[6]&15u)<<16);
    if(d[6]&0x80u) limit=(limit<<12)|4095u;
    bool large=(d[6]&0x40u)!=0;
    uint32_t last=off+bytes-1u;if(last<off) return false;
    if(!(type&8u) && (type&4u)) { if(off<=limit || last>(large?UINT32_MAX:65535u)) return false; }
    else if(last>limit) return false;
    if(base>=0xc0000000u || last>=0xc0000000u-base) return false;
    *linear=base+off;if(big) *big=large;return true;
}
static void *low_memory(void *ctx,uint32_t at,unsigned bytes,bool write)
{
    struct ndis_system_vm *v=ctx;
    if(!bytes || at>=NDIS_SYSVM_LOW_BYTES || bytes>NDIS_SYSVM_LOW_BYTES-at ||
       (write && at<RM_CODE+8192u && RM_CODE<at+bytes)) return NULL;
    return v->low+at;
}
static int port(void *ctx,uint16_t p,unsigned width,bool write,uint32_t *value)
{
    struct ndis_system_vm *v=ctx;
    /* The System VM's PIC is virtual, never the physical interrupt controller.
     * Other devices require their actual native provider, not guessed I/O. */
    if(width!=1 || (p!=0x20 && p!=0x21 && p!=0xa0 && p!=0xa1)) return -EACCES;
    *value=dosvm_pic_register(&v->monitor.pic[p>=0xa0],(p&1)!=0,write,(uint8_t)*value);return 0;
}
int ndis_system_vm_init(struct ndis_system_vm *v,uint32_t generation,uint32_t handle,
                       uint32_t code_base,uint32_t low_base,uint8_t *low,uint8_t *code,
                       struct ndis_system_vm_control *control)
{
    if(!v || v->generation || !generation || !low || !code || !control ||
       handle<0x10000 || handle>=0xc0000000u-4096u || (handle&4095) ||
       code_base<0x10000 || code_base>=0xc0000000u-4096u || (code_base&4095) ||
       low_base<0x10000 || low_base>0xc0000000u-NDIS_SYSVM_LOW_BYTES || (low_base&4095) ||
       (handle<code_base+4096u && code_base<handle+4096u) ||
       (handle<low_base+NDIS_SYSVM_LOW_BYTES && low_base<handle+4096u) ||
       (code_base<low_base+NDIS_SYSVM_LOW_BYTES && low_base<code_base+4096u)) return 0;
    memset(v,0,sizeof(*v));v->generation=generation;v->handle=handle;v->code_base=code_base;
    v->low_base=low_base;v->low=low;v->code=code;v->control=control;
    memset(low,0,NDIS_SYSVM_LOW_BYTES);memset(code,0xf4,NDIS_SYSVM_CODE_BYTES);
    /* Separate D bits; offsets identify 256 actual INT3 entry instructions.
     * The native adapter consumes the trap and executes V86, never RETs as
     * a pretend successful interrupt. Following bytes are fail-stop HLTs. */
    for(unsigned i=0;i<256;i++) {
        code[i*4]=0xcc;code[2048u+i*4]=0xcc;
        /* Windows 95/98's System VM has a 16-bit protected-mode client,
         * even while native 32-bit processes are members of that VM. */
        v->vectors[i]=(struct ndis_vxd_pm_vector){i*4,NDIS_SYSVM_CS16,true};
        pe_put16(low+i*4,(uint16_t)(i*8));pe_put16(low+i*4+2,0xf000);
        /* Genuine unhooked real-mode handlers: software vectors IRET;
         * IRQ vectors acknowledge their own virtual controller first. */
        uint8_t *p=low+RM_CODE+i*8;
        if(i>=0x70 && i<0x78) {
            p=low+RM_CODE+2048u+(i-0x70u)*16u;
            const uint8_t slave[]={0x50,0xb0,0x20,0xe6,0xa0,0xe6,0x20,0x58,0xcf};
            memcpy(p,slave,sizeof(slave));pe_put16(low+i*4,(uint16_t)(2048u+(i-0x70u)*16u));
        } else if(i>=8 && i<16) {
            *p++=0x50;*p++=0xb0;*p++=0x20;
            *p++=0xe6;*p++=0x20;*p++=0x58;
            *p=0xcf;
        } else *p=0xcf;
    }
    low[RM_SENTINEL]=0xf4;
    descriptor(v->ldt[1],code_base,1023,0xfa,true);
    descriptor(v->ldt[2],code_base+2048,1023,0xfa,false);
    descriptor(v->ldt[3],low_base,NDIS_SYSVM_LOW_BYTES-1u,0xf2,true);
    descriptor(v->ldt[4],low_base+((uint32_t)RM_STACK<<4),65535,0xf2,false);
    struct v86_ops ops={.memory=low_memory,.arg=v};v86_init(&v->monitor,&ops);v->monitor.io=port;
    v->monitor.ports=NULL;v->monitor.nports=0;
    v->monitor.track_boundaries=true;
    v->monitor.sentinel_cs=0xf000;v->monitor.sentinel_ip=0x1000;
    v->monitor.sentinel_ss=RM_STACK;v->monitor.sentinel_sp=RM_SP;
    *control=(struct ndis_system_vm_control){.high_linear=low_base,.id=1};return 1;
}
void ndis_system_vm_save_client(struct ndis_system_vm *v,const struct v86_frame *f)
{
    if(!v || !v->client || !f) return;
    struct ndis_system_vm_client *c=v->client;
    c->edi=f->tf.edi;c->esi=f->tf.esi;c->ebp=f->tf.ebp;c->ebx=f->tf.ebx;
    c->edx=f->tf.edx;c->ecx=f->tf.ecx;c->eax=f->tf.eax;c->error=f->tf.err;
    c->eip=f->tf.eip;c->cs=f->tf.cs;c->esp=f->tf.user_esp;c->ss=f->tf.user_ss;
    c->flags=(f->tf.eflags&0xcd5u)|2u|(v86_vif(&v->monitor)?V86_IF:0u);
    c->es=f->es;c->ds=f->ds;c->fs=f->fs;c->gs=f->gs;
}
static bool owned(void *ctx,uint32_t generation,uint32_t host)
{
    const struct ndis_system_vm_lease *l=ctx;
    return l && l->vm && l->pinned && !l->revoked && l->vm->published &&
        generation==l->generation && generation==l->vm->generation && host && host==l->host_generation;
}
static bool acquire(void *ctx,uint32_t generation,uint32_t host,struct ndis_vxd_vm_view *out)
{
    struct ndis_system_vm_lease *l=ctx;
    if(!l || !l->vm || !out || !host || l->pinned || l->active || !l->vm->published || generation!=l->vm->generation) return false;
    l->generation=generation;l->host_generation=host;l->pinned=true;l->revoked=false;
    *out=(struct ndis_vxd_vm_view){.handle=l->vm->handle,.pic=l->vm->monitor.pic,.vectors=l->vm->vectors,
        .client=l->vm->control->client_pointer};return true;
}
static bool callable(void *ctx,uint32_t generation,uint32_t host,uint16_t sel,uint32_t off)
{
    struct ndis_system_vm_lease *l=ctx;uint32_t linear=0;
    if(!owned(ctx,generation,host) || (sel!=NDIS_SYSVM_CS32 && sel!=NDIS_SYSVM_CS16) ||
       off>1020 || (off&3) || !ndis_system_vm_address(l->vm,sel,off,1,false,true,&linear,NULL)) return false;
    return linear>=l->vm->code_base && linear-l->vm->code_base<NDIS_SYSVM_CODE_BYTES &&
        l->vm->code[linear-l->vm->code_base]==0xcc;
}
static void revoke(void *ctx,uint32_t generation,uint32_t host)
{ struct ndis_system_vm_lease *l=ctx;if(l && generation==l->generation && host==l->host_generation) l->revoked=true; }
static bool drained(void *ctx,uint32_t generation,uint32_t host)
{ const struct ndis_system_vm_lease *l=ctx;return l && l->pinned && l->revoked && generation==l->generation && host==l->host_generation && !l->active; }
static void release(void *ctx,uint32_t generation,uint32_t host)
{ struct ndis_system_vm_lease *l=ctx;if(drained(ctx,generation,host)) { l->pinned=false;l->host_generation=0; } }
int ndis_system_vm_owner(struct ndis_system_vm *v,struct ndis_system_vm_lease *l,struct ndis_vxd_vm_owner *out)
{
    if(!v || !v->published || !v->generation || !l || !out || l->pinned || l->active) return 0;
    l->vm=v;*out=(struct ndis_vxd_vm_owner){.context=l,.generation=v->generation,.acquire=acquire,.owned=owned,
        .callable=callable,.revoke=revoke,.drained=drained,.release=release};return 1;
}
static bool stack_address(const struct ndis_system_vm *v,uint16_t ss,uint32_t off,unsigned bytes,uint32_t *at,bool *big)
{
    if(ss==0x23) { if(off<0x10000 || off>=0xc0000000u || bytes>0xc0000000u-off) return false;*at=off;*big=true;return true; }
    return ndis_system_vm_address(v,ss,off,bytes,true,false,at,big);
}
int ndis_system_vm_enter(struct ndis_system_vm_lease *l,const struct trap_frame *f,
                         const struct ndis_system_vm_access *a,unsigned w,uint64_t now,uint32_t timeout_ms,struct ndis_system_vm_call *c)
{
    if(!l || !f || !a || !a->read || !a->code || !c || c->active || (w!=2 && w!=4) || f->vector!=3 || !f->eip ||
       !callable(l,l->generation,l->host_generation,(uint16_t)f->cs,f->eip-1u)) return 0;
    struct ndis_system_vm *v=l->vm;if(v->running) return -EAGAIN;
    /* Entry CS.D, the caller's frame operand width, and SS.B are three
     * independent attributes. Never derive the frame width from CS.D. */
    uint32_t sp=f->user_esp,at=0;bool big=false;
    if(f->user_ss==0x23) big=true;
    else {
        uint16_t ss=(uint16_t)f->user_ss;
        if((ss&7u)!=7u || (ss>>3)>=NDIS_SYSVM_LDT_ENTRIES) return 0;
        big=(v->ldt[ss>>3][6]&0x40u)!=0;
    }
    if(!big) sp&=65535u;
    uint32_t words[3]={0};
    for(unsigned i=0;i<3;i++) {
        uint32_t slot=big?sp+i*w:(uint16_t)(sp+i*w);
        if(slot<sp && big) return 0;
        if(!stack_address(v,(uint16_t)f->user_ss,slot,w,&at,&big) || !a->read(a->context,at,&words[i],w)) return 0;
    }
    if(!a->code(a->context,(uint16_t)words[1],words[0])) return 0;
    if(!owned(l,l->generation,l->host_generation)) return 0;
    if(v->running) return -EAGAIN;
    struct trap_frame ret=*f;ret.eip=words[0];ret.cs=(uint16_t)words[1];
    ret.user_esp=big?sp+3u*w:(f->user_esp&0xffff0000u)|(uint16_t)(sp+3u*w);
    if(big && ret.user_esp<sp) return 0;
    ret.eflags=(words[2]&0xcd5u)|0x202u;
    struct v86_frame rm={0};rm.tf=*f;
    rm.tf.cs=0xf000;rm.tf.eip=0x1000;rm.tf.user_ss=RM_STACK;rm.tf.user_esp=RM_SP;
    rm.tf.ds=rm.tf.es=rm.tf.fs=rm.tf.gs=0x23;rm.tf.eflags=(words[2]&0xcd5u)|V86_VM|V86_IF|2u;
    /* Segment registers passed to a real-mode handler must name real-mode
     * memory, not reuse protected-mode selectors as paragraph addresses. */
    uint16_t segments[4]={(uint16_t)f->es,(uint16_t)f->ds,(uint16_t)f->fs,(uint16_t)f->gs};
    uint32_t *dest[4]={&rm.es,&rm.ds,&rm.fs,&rm.gs};
    for(unsigned i=0;i<4;i++) {
        if(!segments[i] || segments[i]==0x23 || segments[i]==0x4b) continue;
        uint32_t linear=0;
        if(!ndis_system_vm_address(v,segments[i],0,1,false,false,&linear,NULL) || linear<v->low_base ||
           linear-v->low_base>0xffff0u || ((linear-v->low_base)&15u)) return 0;
        *dest[i]=(linear-v->low_base)>>4;
    }
    bool saved=v86_vif(&v->monitor);
    /* Inherit the enclosing callback's remaining watchdog interval. This
     * owner does not impose a new shorter timeout on a valid client call. */
    v->monitor.max_call_ms=timeout_ms;
    if(!timeout_ms || v86_begin(&v->monitor,now,timeout_ms)) return 0;
    v86_set_vif(&v->monitor,(words[2]&V86_IF)!=0);
    if(v86_reflect(&v->monitor,&rm,(uint8_t)((f->eip-1u)/4u))) {
        v86_set_vif(&v->monitor,saved);return 0;
    }
    *c=(struct ndis_system_vm_call){.lease=l,.returned=ret,.real=rm,.saved_if=saved,.active=true};
    if(v->client) {
        struct ndis_system_vm_client *client=v->client;
        client->alt_eip=ret.eip;client->alt_cs=ret.cs;client->alt_flags=words[2];
        client->alt_esp=ret.user_esp;client->alt_ss=ret.user_ss;
        client->alt_es=ret.es;client->alt_ds=ret.ds;client->alt_fs=ret.fs;client->alt_gs=ret.gs;
        ndis_system_vm_save_client(v,&rm);
    }
    l->active++;v->running=l;return 1;
}
void ndis_system_vm_cancel(struct ndis_system_vm_call *c)
{
    if(!c || !c->active || !c->lease) return;
    struct ndis_system_vm_lease *l=c->lease;struct ndis_system_vm *v=l->vm;
    v86_set_vif(&v->monitor,c->saved_if);v->monitor.state=V86_IDLE;v->running=NULL;
    if(v->client) v->client->flags=(v->client->flags&~V86_IF)|(c->saved_if?V86_IF:0u);
    if(l->active) l->active--;c->active=false;
}
int ndis_system_vm_leave(struct ndis_system_vm_call *c,struct trap_frame *out)
{
    if(!c || !c->active || !c->lease || !out) return 0;
    struct ndis_system_vm_lease *l=c->lease;struct ndis_system_vm *v=l->vm;
    bool ok=owned(l,l->generation,l->host_generation) && v->running==l && v->monitor.state==V86_DONE &&
        c->real.tf.cs==v->monitor.sentinel_cs && c->real.tf.eip==v->monitor.sentinel_ip &&
        c->real.tf.user_ss==v->monitor.sentinel_ss && (uint16_t)c->real.tf.user_esp==v->monitor.sentinel_sp;
    if(ok) {
        c->result_if=v86_vif(&v->monitor);
        *out=c->returned;out->eax=c->real.tf.eax;out->ebx=c->real.tf.ebx;out->ecx=c->real.tf.ecx;
        out->edx=c->real.tf.edx;out->esi=c->real.tf.esi;out->edi=c->real.tf.edi;out->ebp=c->real.tf.ebp;
        out->eflags=(out->eflags&~0xcd5u)|(c->real.tf.eflags&0xcd5u)|0x202u;
    }
    ndis_system_vm_cancel(c);return ok;
}
