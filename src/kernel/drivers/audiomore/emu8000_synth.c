/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "compat/awe_linux.h"
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#include "../../../../third_party/linux-audiomore/upstream/sound/isa/sb/emu8000_synth.c"
#pragma clang diagnostic pop

int audiomore_awe_synth_create(void *dev)
{return snd_emu8000_probe(&((struct snd_seq_device *)dev)->dev);}
int audiomore_awe_synth_free(void *dev)
{return snd_emu8000_remove(&((struct snd_seq_device *)dev)->dev);}
void *audiomore_awe_synth(void *dev)
{
 struct snd_emu8000 *hw=*(struct snd_emu8000 **)SNDRV_SEQ_DEVICE_ARGPTR((struct snd_seq_device *)dev);
 return hw ? hw->emu : 0;
}
