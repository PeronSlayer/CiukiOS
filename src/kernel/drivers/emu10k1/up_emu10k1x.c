/* SPDX-License-Identifier: GPL-2.0-or-later */
#define CIUKI_EMU10K1X_UNIT 1
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#include "../../../../third_party/linux-emu10k1/upstream/sound/pci/emu10k1/emu10k1x.c"
#pragma clang diagnostic pop

int emu_linux_x_create(struct emu_linux_context *c)
{
    c->card.private_data=emu_linux_alloc(sizeof(struct emu10k1x),true);
    if(!c->card.private_data)return -ENOMEM;
    struct emu10k1x *x=c->card.private_data;
    int e=snd_emu10k1x_create(&c->card,&c->pci);
    for(unsigned i=0;!e && i<3;i++)e=snd_emu10k1x_pcm(x,(int)i);
    if(!e)e=snd_emu10k1x_ac97(x);
    if(!e)e=snd_emu10k1x_mixer(x);
    c->play_pcm=c->pcms[0];return e?e:c->error;
}
int emu_linux_x_stop(struct emu_linux_context *c,bool all)
{
    struct emu10k1x *x=c->card.private_data;
    if(all)snd_emu10k1x_free(&c->card);
    u32 trigger=snd_emu10k1x_ptr_read(x,TRIGGER_CHANNEL,0);
    return trigger==0 && inl(x->port+INTE)==0 ? 0 : -EIO;
}

int emu_linux_x_idle(struct emu_linux_context *c,unsigned s)
{
    struct emu10k1x *x=c->card.private_data;
    return snd_emu10k1x_ptr_read(x,TRIGGER_CHANNEL,0)&(s?TRIGGER_CAPTURE:TRIGGER_CHANNEL_0)?-EIO:0;
}
int emu_linux_x_position(struct emu_linux_context *c,unsigned s,u32 *pos)
{
    struct emu10k1x *x=c->card.private_data;
    *pos=snd_emu10k1x_ptr_read(x,s?CAPTURE_POINTER:PLAYBACK_POINTER,0);
    return *pos<AUDIO_HW_BYTES?0:-EIO;
}
