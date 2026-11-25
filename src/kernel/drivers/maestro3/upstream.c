/* SPDX-License-Identifier: GPL-2.0-or-later
 * The complete, unmodified Linux v6.12 sound/pci/maestro3.c translation unit
 * (third_party/linux-maestro3/upstream, git blob f4d21197) and the narrow
 * accessors that must share its static scope. No upstream line is changed. */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#include "../../../../third_party/linux-maestro3/upstream/sound/pci/maestro3.c"
#pragma clang diagnostic pop

/* __snd_m3_probe minus Linux card registration: the same card naming, then
 * snd_m3_create with the module defaults (external_amp=1, amp_gpio=-1). Its
 * static instance counter would refuse the rebuild after suspend/resume. */
int maestro3_create(struct maestro3_context *c)
{
    struct snd_card *card=&c->card;
    card->private_data=maestro3_alloc(sizeof(struct snd_m3),true);
    if(!card->private_data)return -ENOMEM;
    switch(c->pci.device) {
    case PCI_DEVICE_ID_ESS_ALLEGRO:
    case PCI_DEVICE_ID_ESS_ALLEGRO_1:
        strcpy(card->driver,"Allegro");break;
    case PCI_DEVICE_ID_ESS_CANYON3D_2LE:
    case PCI_DEVICE_ID_ESS_CANYON3D_2:
        strcpy(card->driver,"Canyon3D-2");break;
    default:
        strcpy(card->driver,"Maestro3");break;
    }
    int e=snd_m3_create(card,&c->pci,external_amp[0],amp_gpio[0]);
    struct snd_m3 *chip=card->private_data;
    if(!e) {c->codec=chip->ac97;c->pcm=chip->pcm;}
    return e;
}
bool maestro3_allegro(struct maestro3_context *c)
{
    struct snd_m3 *chip=c->card.private_data;
    return chip && chip->allegro_flag;
}
static struct m3_dma *maestro3_dma(struct maestro3_context *c,unsigned stream)
{
    if(!c->pcm || stream>1)return 0;
    struct snd_pcm_substream *s=c->pcm->streams[stream].substream;
    return s && s->runtime ? s->runtime->private_data : 0;
}
/* Upstream's retried CURRENTH/L read, validated before any ring arithmetic:
 * an all-ones bus read or a cursor outside the programmed ring is an error. */
int maestro3_hw_position(struct maestro3_context *c,unsigned stream,unsigned *bytes)
{
    struct snd_m3 *chip=c->card.private_data;
    struct m3_dma *s=maestro3_dma(c,stream);
    if(!chip || !s || !s->buffer_addr || s->dma_size<=0)return -EIO;
    spin_lock(&chip->reg_lock);
    unsigned ptr=snd_m3_get_pointer(chip,s,s->substream);
    spin_unlock(&chip->reg_lock);
    if(ptr>(unsigned)s->dma_size || (ptr&3))return -EIO;
    *bytes=ptr==(unsigned)s->dma_size ? 0 : ptr;
    return 0;
}
/* Stop readback: INSTANCE_READY cleared and the kernel task state that
 * snd_m3_pcm_stop wrote (mixer task count or ADC1 request) read back. */
int maestro3_stream_idle(struct maestro3_context *c,unsigned stream)
{
    struct snd_m3 *chip=c->card.private_data;
    struct m3_dma *s=maestro3_dma(c,stream);
    if(!chip || !s)return -EIO;
    spin_lock(&chip->reg_lock);
    u16 ready=snd_m3_assp_read(chip,MEMTYPE_INTERNAL_DATA,s->inst.data+CDATA_INSTANCE_READY);
    u16 task=stream ? snd_m3_assp_read(chip,MEMTYPE_INTERNAL_DATA,KDATA_ADC1_REQUEST) :
        snd_m3_assp_read(chip,MEMTYPE_INTERNAL_DATA,KDATA_MIXER_TASK_NUMBER);
    int expected=stream ? 0 : chip->dacs_active;
    spin_unlock(&chip->reg_lock);
    return !s->running && ready==0 && task==expected ? 0 : -EIO;
}
/* Upstream teardown order: snd_m3_free (interrupt enables cleared, surviving
 * streams stopped), then snd_m3_assp_halt from the suspend path holds the DSP
 * in reset. Both are proved by readback before the PCI master bit drops. */
int maestro3_quiesce(struct maestro3_context *c)
{
    struct snd_m3 *chip=c->card.private_data;
    if(!chip || !chip->iobase)return 0;
    if(c->card.private_free) {c->card.private_free(&c->card);c->card.private_free=0;}
    snd_m3_assp_halt(chip);
    u8 control=snd_m3_inb(chip,DSP_PORT_CONTROL_REG_B);
    u16 enables=snd_m3_inw(chip,HOST_INT_CTRL);
    return control!=0xff && !(control&REGB_ENABLE_RESET) && enables==0 ? 0 : -EIO;
}
