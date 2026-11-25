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
#include "../../../../third_party/linux-emu10k1/upstream/sound/pci/emu10k1/emu10k1_synth.c"
#pragma clang diagnostic pop

/* Private native registration uses the original driver lifecycle directly. */
int emu_linux_synth_create(struct emu_linux_context *c)
{
    struct snd_seq_device *dev=emu_linux_alloc(sizeof(*dev)+sizeof(struct snd_emu10k1_synth_arg),true);
    if(!dev)return -ENOMEM;
    dev->card=&c->card;dev->dev=c->pci.dev;dev->device=1;
    dev->id=SNDRV_SEQ_DEV_ID_EMU10K1_SYNTH;
    dev->argsize=sizeof(struct snd_emu10k1_synth_arg);
    struct snd_emu10k1_synth_arg *arg=SNDRV_SEQ_DEVICE_ARGPTR(dev);
    *arg=(struct snd_emu10k1_synth_arg){.hwptr=c->chip,.index=1,.seq_ports=4,.max_voices=64};
    c->synth_device=dev;
    return emu10k1_synth_driver.driver.probe(&dev->dev);
}
void emu_linux_synth_remove(struct emu_linux_context *c)
{
    if(!c->synth_device)return;
    emu10k1_synth_driver.driver.remove(&c->synth_device->dev);
    emu_linux_free(c->synth_device);c->synth_device=NULL;
}
