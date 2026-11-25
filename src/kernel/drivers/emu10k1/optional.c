/* SPDX-License-Identifier: GPL-2.0-only
 * Context-owned registration for the optional upstream driver units.
 * No ALSA filesystem, event scheduler or ioctl is exposed to native clients. */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#include <sound/emu10k1_synth.h>
#pragma clang diagnostic pop

int emu_linux_proc_new(struct snd_card *card,const char *name,struct snd_info_entry **out)
{
    if(!card || !card->dev || !out || !name || strlen(name)>=32)return -EINVAL;
    struct emu_linux_context *c=card->dev->context;
    if(c!=emu_linux_active)return -EINVAL;
    unsigned n=0;
    for(struct snd_info_entry *e=c->proc_entries;e;e=e->next) {
        if(!strcmp(e->name,name))return -EEXIST;
        if(++n>=16)return -ENOSPC;
    }
    struct snd_info_entry *e=emu_linux_alloc(sizeof(*e),true);
    if(!e)return -ENOMEM;
    strscpy(e->name,name,sizeof(e->name));
    e->next=c->proc_entries;c->proc_entries=e;*out=e;
    return 0;
}
int emu_linux_proc_ro(struct snd_card *card,const char *name,void *data,
                      void (*read)(struct snd_info_entry *,struct snd_info_buffer *))
{
    struct snd_info_entry *e;
    int err=emu_linux_proc_new(card,name,&e);
    if(!err){e->private_data=data;e->read=read;e->mode=S_IFREG|0444;}
    return err;
}
void emu_linux_iprintf(struct snd_info_buffer *b,const char *fmt,...)
{
    if(!b || b->error || !b->buffer || b->len>=b->size)return;
    va_list args;va_start(args,fmt);
    int n=kvsnprintf(b->buffer+b->len,b->size-b->len,fmt,args);
    va_end(args);
    if(n<0){b->error=-EIO;return;}
    if((size_t)n>=b->size-b->len){b->len=b->size-1;b->error=-ENOSPC;}
    else b->len+=(size_t)n;
}
int emu_linux_emux_new(struct snd_emux **out)
{
    if(!out)return -EINVAL;
    *out=emu_linux_alloc(sizeof(**out),true);
    return *out?0:-ENOMEM;
}
int emu_linux_emux_register(struct snd_emux *emu,struct snd_card *card,int index,char *name)
{
    (void)index;
    if(!emu_linux_active || !emu || !card || card!=&emu_linux_active->card || !emu->hw || emu->voices ||
       emu->max_voices<1 || emu->max_voices>SNDRV_EMUX_MAX_VOICES ||
       emu->num_ports<1 || emu->num_ports>SNDRV_EMUX_MAX_PORTS)return -EINVAL;
    emu->voices=emu_linux_array(emu->max_voices,sizeof(*emu->voices),true);
    if(!emu->voices)return -ENOMEM;
    emu->card=card;emu->name=name;
    spin_lock_init(&emu->voice_lock);mutex_init(&emu->register_mutex);
    for(int i=0;i<emu->max_voices;i++) {
        emu->voices[i].ch=-1;emu->voices[i].emu=emu;emu->voices[i].hw=emu->hw;
    }
    return 0;
}
static void terminate_all(struct snd_emux *emu)
{
    if(!emu || !emu->voices)return;
    for(int i=0;i<emu->max_voices;i++) {
        struct snd_emux_voice *v=&emu->voices[i];
        if(v->ch>=0) {
            emu->ops.terminate(v);
            emu->ops.free_voice(v);
        }
        v->state=SNDRV_EMUX_ST_OFF;
    }
}
void emu_linux_synth_suspend(struct emu_linux_context *c)
{
    if(c->synth_device)terminate_all(c->synth_device->driver_data);
}
int emu_linux_emux_free(struct snd_emux *emu)
{
    if(!emu)return 0;
    terminate_all(emu);
    emu_linux_free(emu->voices);emu_linux_free(emu);
    return 0;
}
