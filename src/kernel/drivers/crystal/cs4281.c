/* SPDX-License-Identifier: GPL-2.0-only
 * Compile the entire upstream unit; native registration is below. */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-value"
#include "../../../../third_party/linux-crystal/ciuki/cs4281.c"
#pragma clang diagnostic pop
int crystal4281_create(struct crystal_context *c)
{
    c->card.private_data=crystal_alloc(sizeof(struct cs4281),true);
    if (!c->card.private_data) return -ENOMEM;
    int e=snd_cs4281_create(&c->card,&c->pci,0);
    if (!e) e=snd_cs4281_pcm(c->card.private_data,0);
    if (!e) e=snd_cs4281_mixer(c->card.private_data);
    if (!e) c->codec=((struct cs4281 *)c->card.private_data)->ac97;
    /* Native service owns only DMA0/1; disable MIDI/FM/gameport IRQ sources. */
    if (!e) {
        snd_cs4281_pokeBA0(c->card.private_data,BA0_MIDCR,0);
        snd_cs4281_pokeBA0(c->card.private_data,BA0_HIMR,0x7fffffff &
            ~(BA0_HISR_DMAI|BA0_HISR_DMA(0)|BA0_HISR_DMA(1)));
    }
    return e;
}
int crystal4281_quiesce(struct crystal_context *c)
{
    if (!c->card.private_free) return 0; /* create did not finish mapping */
    struct cs4281 *chip=c->card.private_data;
    snd_cs4281_free(&c->card);
    u32 clock=snd_cs4281_peekBA0(chip,BA0_CLKCR1);
    u32 power=snd_cs4281_peekBA0(chip,BA0_SSPM);
    u32 mask=snd_cs4281_peekBA0(chip,BA0_HIMR);
    return clock!=UINT32_MAX && !(clock&(BA0_CLKCR1_SWCE|BA0_CLKCR1_DLLP)) &&
        power==0 && mask==0x7fffffff ? 0 : -EIO;
}
void crystal4281_inhibit(struct crystal_context *c,unsigned stream)
{
    struct cs4281 *chip=c->card.private_data;
    struct cs4281_dma *dma=&chip->dma[stream];
    dma->valDCR|=BA0_DCR_MSK;
    snd_cs4281_pokeBA0(chip,dma->regDCR,dma->valDCR);
    dma->valDMR&=~(BA0_DMR_DMA|BA0_DMR_POLL);
    snd_cs4281_pokeBA0(chip,dma->regDMR,dma->valDMR);
}
int crystal4281_idle(struct crystal_context *c,unsigned stream)
{
    struct cs4281 *chip=c->card.private_data;
    struct cs4281_dma *dma=&chip->dma[stream];
    u32 status=snd_cs4281_peekBA0(chip,dma->regHDSR);
    u32 mode=snd_cs4281_peekBA0(chip,dma->regDMR);
    u32 command=snd_cs4281_peekBA0(chip,dma->regDCR);
    return status!=UINT32_MAX && mode!=UINT32_MAX && command!=UINT32_MAX &&
        !(status&BA0_HDSR_DRUN) && !(mode&BA0_DMR_DMA) && (command&BA0_DCR_MSK) ? 0 : -EIO;
}
