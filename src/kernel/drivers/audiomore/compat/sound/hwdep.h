#include "../am_linux.h"
#ifndef CIUKI_AUDIOMORE_HWDEP_H
#define CIUKI_AUDIOMORE_HWDEP_H
struct snd_hwdep {void *private_data;char id[80],name[80];unsigned exclusive,iface;struct {int (*open)(struct snd_hwdep *,struct file *),(*ioctl)(struct snd_hwdep *,struct file *,unsigned,unsigned long),(*release)(struct snd_hwdep *,struct file *);int (*ioctl_compat)(struct snd_hwdep *,struct file *,unsigned,unsigned long);long (*write)(struct snd_hwdep *,const char *,long,loff_t *);} ops;};
#define SNDRV_HWDEP_IFACE_EMUX_WAVETABLE 4
#define SNDRV_HWDEP_IFACE_OPL2 1
#define SNDRV_HWDEP_IFACE_OPL3 2
#define SNDRV_HWDEP_IFACE_OPL4 3
#define snd_hwdep_new audiomore_hwdep_new
int audiomore_hwdep_new(struct snd_card *,const char *,int,struct snd_hwdep **);
#endif
