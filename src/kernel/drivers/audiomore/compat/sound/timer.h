#include "../am_linux.h"
#ifndef CIUKI_AUDIOMORE_ALSA_TIMER_H
#define CIUKI_AUDIOMORE_ALSA_TIMER_H
#define SNDRV_TIMER_HW_STOP 1
#define SNDRV_TIMER_CLASS_CARD 1
#define SNDRV_TIMER_SCLASS_NONE 0
struct snd_timer;
struct snd_timer_hardware {unsigned flags,resolution,ticks;int (*start)(struct snd_timer *),(*stop)(struct snd_timer *);};
struct snd_timer {char name[80];void *private_data;struct snd_timer_hardware hw;unsigned sticks;};
struct snd_timer_id {int dev_class,dev_sclass,card,device,subdevice;};
#define snd_timer_chip(t) ((t)->private_data)
#define snd_timer_new audiomore_timer_new
#define snd_timer_interrupt(t,n) ((void)(t),(void)(n))
int audiomore_timer_new(struct snd_card *,const char *,struct snd_timer_id *,struct snd_timer **);
#endif
