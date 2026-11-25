/* SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-value"
#include "../../../../third_party/linux-crystal/ciuki/cs46xx/cs46xx_lib.c"
#pragma clang diagnostic pop
int crystal46xx_create(struct crystal_context *c)
{
    c->card.private_data=crystal_alloc(sizeof(struct snd_cs46xx),true);
    if (!c->card.private_data) return -ENOMEM;
    c->owner->reason="crystal_controller_init";
    int e=snd_cs46xx_create(&c->card,&c->pci,0,0);
    if (!e) e=snd_cs46xx_pcm(c->card.private_data,0);
    c->initializing=false; /* absent secondary codec is optional upstream */
    if (!e) e=snd_cs46xx_mixer(c->card.private_data,0);
    c->initializing=true;
    if (!e) c->owner->reason="crystal_dsp_load";
    if (!e) e=snd_cs46xx_start_dsp(c->card.private_data);
    if (!e) c->codec=((struct snd_cs46xx *)c->card.private_data)->ac97[0];
    return e;
}
int crystal46xx_quiesce(struct crystal_context *c)
{
    if (!c->card.private_free) return 0; /* upstream requires all five banks */
    struct snd_cs46xx *chip=c->card.private_data;
    chip->active_ctrl(chip,1);
    snd_cs46xx_hw_stop(chip);
    u32 control=snd_cs46xx_peek(chip,BA1_SPCR);
    u32 clock=snd_cs46xx_peekBA0(chip,BA0_CLKCR1);
    chip->active_ctrl(chip,-1);
    return control!=UINT32_MAX && !(control&SPCR_RUN) && clock==0 ? 0 : -EIO;
}
/* Position validation precedes the upstream indirect helper's ring arithmetic. */
int crystal46xx_position(struct crystal_context *c,unsigned stream,unsigned *position)
{
    struct snd_cs46xx *chip=c->card.private_data;
    struct snd_pcm_substream *s=c->pcm->streams[stream].substream;
    u32 base,ptr;
    if (stream) {base=chip->capt.hw_buf.addr;ptr=snd_cs46xx_peek(chip,BA1_CBA);}
    else {
        struct snd_cs46xx_pcm *p=s->runtime->private_data;
        if (!p || !p->pcm_channel) return -EIO;
        base=p->hw_buf.addr;
        ptr=snd_cs46xx_peek(chip,(p->pcm_channel->pcm_reader_scb->address+2)<<2);
    }
    if (ptr<base || ptr>=base+PAGE_SIZE || (ptr&3)) return -EIO;
    *position=ptr-base;return 0;
}
int crystal46xx_disable(struct crystal_context *c,unsigned stream)
{
    if (stream) return snd_cs46xx_capture_trigger(c->pcm->streams[1].substream,SNDRV_PCM_TRIGGER_STOP);
    return snd_cs46xx_playback_trigger(c->pcm->streams[0].substream,SNDRV_PCM_TRIGGER_STOP);
}
int crystal46xx_idle(struct crystal_context *c,unsigned stream)
{
    struct snd_cs46xx *chip=c->card.private_data;
    if (stream) {
        u32 v=snd_cs46xx_peek(chip,BA1_CCTL);
        return v!=UINT32_MAX && !(v&0xffff) ? 0 : -EIO;
    }
    struct snd_cs46xx_pcm *p=c->pcm->streams[0].substream->runtime->private_data;
    if (!p || !p->pcm_channel || !p->pcm_channel->unlinked) return -EIO;
    struct dsp_scb_descriptor *src=p->pcm_channel->src_scb;
    u32 expected=(src->sub_list_ptr->address<<16)|src->next_scb_ptr->address;
    u32 link=snd_cs46xx_peek(chip,(src->address+SCBsubListPtr)<<2);
    return link==expected && snd_cs46xx_peek(chip,(p->pcm_channel->pcm_reader_scb->address+SCBVolumeCtrl)<<2)==UINT32_MAX ? 0 : -EIO;
}

int crystal46xx_transfer_position(struct crystal_context *c,unsigned stream,unsigned raw,unsigned *frame)
{
    struct snd_cs46xx *chip=c->card.private_data;
    struct snd_pcm_substream *s=c->pcm->streams[stream].substream;
    struct snd_pcm_indirect *rec=stream ? &chip->capt.pcm_rec :
        &((struct snd_cs46xx_pcm *)s->runtime->private_data)->pcm_rec;
    unsigned delta=(raw+PAGE_SIZE-rec->hw_io)%PAGE_SIZE;
    if(!stream && (rec->hw_ready<0 || delta>(unsigned)rec->hw_ready))return -EIO;
    snd_pcm_uframes_t pos=stream ? snd_pcm_indirect_capture_pointer(s,rec,raw) :
        snd_pcm_indirect_playback_pointer(s,rec,raw);
    if(pos>=AUDIO_HW_SLOTS*AUDIO_QUANTUM)return -EIO;
    *frame=pos;return 0;
}
