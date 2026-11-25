/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#include "../../../../third_party/linux-audiomore/ciuki/sound/pci/es1938.c"
#pragma clang diagnostic pop

static int am_solo_create(struct audiomore_context *c)
{
 int e=snd_es1938_probe(&c->pci,&snd_es1938_ids[0]);
 struct es1938 *chip=c->card.private_data;
 if(!e)c->pcm=chip->pcm;
 return e;
}
static int am_solo_position(struct audiomore_context *c,unsigned stream,unsigned *frame)
{
 struct es1938 *chip=c->card.private_data;
 if(!chip)return -EIO;
 if(!stream) {
  unsigned count=inw(SLIO_REG(chip,AUDIO2DMACOUNT));
  if(count>chip->dma2_size || (count&3))return -EIO;
 } else {
  unsigned addr=inl(SLDM_REG(chip,DMAADDR));
  if(addr<chip->dma1_start || addr-chip->dma1_start>=chip->dma1_size)return -EIO;
 }
 struct snd_pcm_substream *sub=c->pcm->streams[stream].substream;
 unsigned v=sub->ops->pointer(sub);
 if(v>=AUDIO_HW_SLOTS*AUDIO_QUANTUM && v!=AUDIO_HW_SLOTS*AUDIO_QUANTUM)return -EIO;
 if(c->error)return c->error;
 *frame=v%(AUDIO_HW_SLOTS*AUDIO_QUANTUM);return 0;
}
static int am_solo_idle(struct audiomore_context *c,unsigned stream)
{
 struct es1938 *chip=c->card.private_data;
 if(!chip)return -EIO;
 if(stream)return snd_es1938_read(chip,ESS_CMD_DMACONTROL)==0 ? 0 : -EIO;
 return inb(SLIO_REG(chip,AUDIO2MODE))==0 && snd_es1938_mixer_read(chip,ESSSB_IREG_AUDIO2CONTROL1)==0 ? 0 : -EIO;
}
static int am_solo_quiesce(struct audiomore_context *c)
{
 struct es1938 *chip=c->card.private_data;
 if(!chip || !chip->io_port)return 0;
 outb(0,SLIO_REG(chip,AUDIO2MODE));
 outb(1,SLDM_REG(chip,DMAMASK));
 snd_es1938_write(chip,ESS_CMD_DMACONTROL,0);
 if(c->card.private_free){c->card.private_free(&c->card);c->card.private_free=0;}
 return inb(SLIO_REG(chip,IRQCONTROL))==0 && inb(SLIO_REG(chip,AUDIO2MODE))==0 &&
        (inb(SLDM_REG(chip,DMAMASK))&1) && !snd_es1938_read(chip,ESS_CMD_DMACONTROL) ? 0 : -EIO;
}
static int am_solo_suspend(struct audiomore_context *c){return es1938_suspend(&c->pci.dev);}
static int am_solo_resume(struct audiomore_context *c){return es1938_resume(&c->pci.dev);}
/* AC'97-shaped native capture registers map to the native ESS control bus;
 * the native capture service owns snapshots and software gain. */
static int am_solo_read(struct audio_dma_device *d,u16 r,u16 *v)
{
 if(audiomore.owner!=d || !audiomore.card.private_data || !v)return -EINVAL;
 struct es1938 *chip=audiomore.card.private_data;
 if(r==0x1a)*v=snd_es1938_mixer_read(chip,0x1c)&7;
 else if(r==0x1c)*v=snd_es1938_read(chip,0xb4);
 else return -EINVAL;
 return audiomore.error ? -EIO : 0;
}
static int am_solo_write(struct audio_dma_device *d,u16 r,u16 v)
{
 if(audiomore.owner!=d || !audiomore.card.private_data)return -EINVAL;
 struct es1938 *chip=audiomore.card.private_data;
 if(r==0x1a)snd_es1938_mixer_bits(chip,0x1c,7,v&7);
 else if(r==0x1c)snd_es1938_write(chip,0xb4,v&255);
 else return -EINVAL;
 return audiomore.error ? -EIO : 0;
}
static bool am_solo_ack(struct audiomore_context *c)
{
 struct es1938 *chip=c->card.private_data;
 if(!chip)return false;
 unsigned status=inb(SLIO_REG(chip,IRQCONTROL));
 return status!=255 && (status&0xf0) && snd_es1938_interrupt(c->pci.irq,chip)==IRQ_HANDLED;
}
const struct audiomore_engine audiomore_solo1={am_solo_create,am_solo_idle,am_solo_position,am_solo_quiesce,am_solo_suspend,am_solo_resume,am_solo_read,am_solo_write,am_solo_ack};
