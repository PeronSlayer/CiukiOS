#include "seq_kernel.h"
struct snd_virmidi_dev {int seq_mode,client,port;};
#define SNDRV_VIRMIDI_SEQ_ATTACH 1
int snd_virmidi_new(struct snd_card *,int,struct snd_rawmidi **);
