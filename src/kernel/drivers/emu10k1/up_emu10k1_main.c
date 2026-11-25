/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#include "../../../../third_party/linux-emu10k1/upstream/sound/pci/emu10k1/emu10k1_main.c"
#pragma clang diagnostic pop

/* Use the actual ordered table, with the same non-forced selection as create. */
const struct snd_emu_chip_details *emu_linux_capability(const struct pci_func *p)
{
    u32 serial=(u32)p->sub_device<<16|p->sub_vendor;
    for(const struct snd_emu_chip_details *c=emu_chip_details;c->vendor;c++)
        if(c->vendor==p->vendor && c->device==p->device &&
           (!c->subsystem || c->subsystem==serial) && (!c->revision || c->revision==p->revision))return c;
    return NULL;
}
const struct snd_emu_chip_details *emu_linux_capabilities(size_t *n)
{*n=ARRAY_SIZE(emu_chip_details)-1;return emu_chip_details;}
int emu_linux_create(struct emu_linux_context *c)
{
    struct snd_card *card=&c->card;
    card->private_data=emu_linux_alloc(sizeof(struct snd_emu10k1),true);
    if(!card->private_data)return -ENOMEM;
    c->chip=card->private_data;
    /* Probe's default cache reservation is address space, not committed DMA. */
    int e=snd_emu10k1_create(card,&c->pci,0,0,128L*1024*1024,0,0);
    if(!e)e=snd_emu10k1_pcm(c->chip,0);
    if(!e && c->chip->card_capabilities->ac97_chip)e=snd_emu10k1_pcm_mic(c->chip,1);
    if(!e)e=snd_emu10k1_pcm_efx(c->chip,2);
    if(!e && c->chip->card_capabilities->ca0151_chip) {
        c->chip->p16v_buffer=emu_linux_devm_dma(&c->pci.dev,SNDRV_DMA_TYPE_DEV,1024);
        if(!c->chip->p16v_buffer)e=-ENOMEM;
    }
    if(!e)e=snd_emu10k1_mixer(c->chip,0,3);
    if(!e)e=snd_emu10k1_timer(c->chip,0);
    if(!e)e=snd_emu10k1_pcm_multi(c->chip,3);
    if(!e && c->chip->card_capabilities->ca0151_chip)e=snd_p16v_pcm(c->chip,4);
    if(!e)e=snd_emu10k1_fx8010_new(c->chip,0);
    if(!e)e=emu_linux_synth_create(c);
    c->play_pcm=c->chip->card_capabilities && c->chip->card_capabilities->ca0151_chip?c->chip->pcm_p16v:c->chip->pcm;
    return e?e:c->error;
}
