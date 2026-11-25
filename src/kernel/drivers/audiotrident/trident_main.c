/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../../third_party/linux-audiotrident/port/sound/pci/trident/trident_main.c"
#pragma clang diagnostic pop

static int at_trident_idle(struct at_context *c,unsigned s)
{
    struct snd_trident *t=c->card.private_data;
    if(!t || !t->port)return 0;
    if(s && t->device!=TRIDENT_DEVICE_ID_SI7018)
        return inb(TRID_REG(t,T4D_SBCTRL_SBE2R_SBDD))==0 ? 0 : -EIO;
    struct snd_trident_voice *v=c->stream[s]->runtime->private_data;
    if(!v)return 0;
    u32 mask=1u<<(v->number&31);
    unsigned bank=v->number<32 ? T4D_START_A : T4D_START_B;
    if(v->extra)mask|=1u<<(v->extra->number&31);
    u32 run=inl(t->port+bank);
    return run!=UINT32_MAX && !(run&mask) ? 0 : -EIO;
}
static int at_trident_position(struct at_context *c,unsigned s,unsigned *frame)
{
    struct snd_trident *t=c->card.private_data;
    struct snd_pcm_substream *sub=c->stream[s];
    if(s && t->device!=TRIDENT_DEVICE_ID_SI7018) {
        unsigned count=inw(t->port+0xc0);
        if(count==0xffff || count>=AUDIO_HW_BYTES/2)return -EIO;
        *frame=(AUDIO_HW_BYTES/2-1-count)/2;return 0;
    }
    struct snd_trident_voice *v=sub->runtime->private_data;
    if(!v)return -EIO;
    spin_lock(&t->reg_lock);
    outb(v->number,t->port+0xa0);
    u32 raw=inl(t->port+0xe0);
    spin_unlock(&t->reg_lock);
    if(raw==UINT32_MAX)return -EIO;
    *frame=t->device==TRIDENT_DEVICE_ID_NX ? raw&0xffffff : raw>>16;
    return *frame<sub->runtime->buffer_size ? 0 : -EIO;
}
static int at_trident_quiesce(struct at_context *c)
{
    struct snd_trident *t=c->card.private_data;
    if(!t || !t->port)return 0;
    snd_trident_stop_all_voices(t);
    outb(0,t->port+0xc4);
    snd_trident_disable_eso(t);
    if(t->device==TRIDENT_DEVICE_ID_NX)outl(0,t->port+NX_TLBC);
    if(inl(t->port+T4D_START_A)!=0 || inl(t->port+T4D_START_B)!=0 ||
       inl(t->port+T4D_AINTEN_A)!=0 || inl(t->port+T4D_AINTEN_B)!=0 ||
       inb(t->port+0xc4)!=0 ||
       (t->device==TRIDENT_DEVICE_ID_NX && inl(t->port+NX_TLBC)!=0))return -EIO;
    return 0;
}
int at_create_trident(struct at_context *c)
{
    c->idle=at_trident_idle;c->quiesce=at_trident_quiesce;c->position=at_trident_position;
    c->card.private_data=at_alloc(sizeof(struct snd_trident),true);
    if(!c->card.private_data)return -ENOMEM;
    bool sis=c->pci.vendor==PCI_VENDOR_ID_SI;
    int e=snd_trident_create(&c->card,&c->pci,32,sis ? 1 : 2,8192);
    struct snd_trident *t=c->card.private_data;
    if(e)return e;
    c->codec=t->ac97;
    e=snd_trident_pcm(t,0);
    if(!e && !sis)e=snd_trident_foldback_pcm(t,1);
    if(!e && (sis || t->device==TRIDENT_DEVICE_ID_NX))e=snd_trident_spdif_pcm(t,sis ? 1 : 2);
    if(e)return e;
    c->stream[0]=t->pcm->streams[0].substream;c->stream[1]=t->pcm->streams[1].substream;
    (void)snd_trident_create_gameport(t);
    return 0;
}
