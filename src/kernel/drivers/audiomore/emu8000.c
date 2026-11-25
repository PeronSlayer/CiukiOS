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
#include "../../../../third_party/linux-audiomore/ciuki/sound/isa/sb/emu8000.c"
#pragma clang diagnostic pop

int audiomore_awe_chip_create(struct snd_card *card,unsigned port,void **result)
{
 struct snd_seq_device *dev=0;
 int e=snd_emu8000_new(card,0,port,1,&dev);
 *result=dev;
 return e ? e : audiomore.error ? audiomore.error : !dev ? -EIO : 0;
}
int audiomore_awe_chip_quiet(void *device)
{
 struct snd_seq_device *dev=device;
 if(!dev)return 0;
 struct snd_emu8000 *hw=*(struct snd_emu8000 **)SNDRV_SEQ_DEVICE_ARGPTR(dev);
 if(!hw)return 0;
 for(unsigned ch=0;ch<EMU8000_CHANNELS;ch++)EMU8000_DCYSUSV_WRITE(hw,ch,0x80);
 EMU8000_HWCF3_WRITE(hw,0);
 if(EMU8000_HWCF3_READ(hw)!=0)return -EIO;
 for(unsigned ch=0;ch<EMU8000_DRAM_VOICES;ch++)if(EMU8000_DCYSUSV_READ(hw,ch)!=0x80)return -EIO;
 return 0;
}
