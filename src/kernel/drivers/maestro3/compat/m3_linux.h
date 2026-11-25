/* SPDX-License-Identifier: GPL-2.0-only
 * Private Linux/ALSA adapter for the unmodified upstream ESS Maestro3/Allegro
 * unit (Linux v6.12 sound/pci/maestro3.c). Nothing here is native SDK; every
 * service maps to the existing audio backend ownership (claims, pins, IRQ
 * chain, codec policy). See third_party/linux-maestro3/PATCHES.md. */
#ifndef CIUKI_MAESTRO3_LINUX_H
#define CIUKI_MAESTRO3_LINUX_H
#include <ciuki/kernel.h>
#include <ciuki/audio_backend.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#undef kmalloc
#undef kzalloc
#define __iomem
#define __user
#define __init
#define __maybe_unused __attribute__((unused))
#define GFP_KERNEL 0
#define HZ 1000
#define IS_ENABLED(x) 0
#define MODULE_AUTHOR(...)
#define MODULE_DESCRIPTION(...)
#define MODULE_LICENSE(...)
#define MODULE_PARM_DESC(...)
#define MODULE_DEVICE_TABLE(...)
#define MODULE_FIRMWARE(...)
#define module_param_array(...)
#define module_pci_driver(x)
#define THIS_MODULE ((void *)0)
#define KBUILD_MODNAME "maestro3"
#define dev_dbg(...) ((void)0)
#define dev_info(dev,...) maestro3_log(__VA_ARGS__)
#define dev_warn(dev,...) maestro3_log(__VA_ARGS__)
#define dev_err(dev,...) maestro3_error(__VA_ARGS__)
#define snd_BUG_ON(x) maestro3_bug(!!(x))
#define DIV_ROUND_CLOSEST(x,d) (((x)+((d)/2))/(d))
#define ALIGN(x,a) (((x)+((a)-1))&~((a)-1))
#define array_size(n,s) ((size_t)(n)>(SIZE_MAX/(s))?SIZE_MAX:(size_t)(n)*(s))
#define le16_to_cpu(x) ((uint16_t)(x))
#define container_of(p,type,member) ((type *)((char *)(p)-offsetof(type,member)))
#define cpu_relax() __asm__ volatile("pause")
#define msecs_to_jiffies(ms) (ms)
#define DMA_BIT_MASK(n) ((n)>=32 ? UINT32_MAX : ((1u<<(n))-1u))
#define ENXIO 6
#define ENOENT 2
#define IRQF_SHARED 1
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define PCI_ANY_ID (~0u)
#define PCI_CLASS_MULTIMEDIA_AUDIO 0x0401
#define PCI_VENDOR_ID_ESS 0x125d
#define PCI_DEVICE_ID_ESS_ALLEGRO_1 0x1988
#define PCI_DEVICE_ID_ESS_ALLEGRO 0x1989
#define PCI_DEVICE_ID_ESS_CANYON3D_2LE 0x1990
#define PCI_DEVICE_ID_ESS_CANYON3D_2 0x1992
#define PCI_DEVICE_ID_ESS_MAESTRO3 0x1998
#define PCI_DEVICE_ID_ESS_MAESTRO3_1 0x1999
#define PCI_DEVICE_ID_ESS_MAESTRO3_HW 0x199a
#define PCI_DEVICE_ID_ESS_MAESTRO3_2 0x199b
#define SNDRV_CARDS 1
#define SNDRV_DEFAULT_IDX {0}
#define SNDRV_DEFAULT_STR {0}
#define SNDRV_DEFAULT_ENABLE_PNP {true}
#define SNDRV_DMA_TYPE_DEV 1
#define SNDRV_PCM_STREAM_PLAYBACK 0
#define SNDRV_PCM_STREAM_CAPTURE 1
#define SNDRV_PCM_TRIGGER_STOP 0
#define SNDRV_PCM_TRIGGER_START 1
#define SNDRV_PCM_TRIGGER_SUSPEND 5
#define SNDRV_PCM_TRIGGER_RESUME 6
#define SNDRV_PCM_INFO_MMAP 1
#define SNDRV_PCM_INFO_MMAP_VALID 2
#define SNDRV_PCM_INFO_INTERLEAVED 4
#define SNDRV_PCM_INFO_BLOCK_TRANSFER 8
#define SNDRV_PCM_INFO_RESUME 32
/* ALSA sample-format numbers (include/uapi/sound/asound.h) and bit masks. */
#define SNDRV_PCM_FORMAT_U8 1u
#define SNDRV_PCM_FORMAT_S16_LE 2u
#define SNDRV_PCM_FMTBIT_U8 (1ull<<SNDRV_PCM_FORMAT_U8)
#define SNDRV_PCM_FMTBIT_S16_LE (1ull<<SNDRV_PCM_FORMAT_S16_LE)
#define SNDRV_PCM_RATE_CONTINUOUS (1u<<30)
#define SNDRV_PCM_RATE_8000_48000 0x1ffu
#define SNDRV_CTL_POWER_D0 0
#define SNDRV_CTL_POWER_D3hot 3
#define SNDRV_CTL_EVENT_MASK_VALUE 1
#define frames_to_bytes(r,n) ((n)*4u)
#define bytes_to_frames(r,n) ((n)/4u)
#define AC97_MASTER 0x02
#define AC97_PCM 0x18
#define AC97_VENDOR_ID1 0x7c
#define AC97_VENDOR_ID2 0x7e

typedef uint32_t u32;
typedef uint16_t u16, __le16;
typedef uint8_t u8;
typedef unsigned long dma_addr_t, snd_pcm_uframes_t;
typedef int irqreturn_t;
typedef struct { uint32_t flags; } spinlock_t;
#define spin_lock_init(p) ((p)->flags=0)
#define spin_lock(p) ((p)->flags=irq_save())
#define spin_unlock(p) irq_restore((p)->flags)
#define spin_lock_irq(p) spin_lock(p)
#define spin_unlock_irq(p) spin_unlock(p)
struct list_head { struct list_head *next,*prev; };
struct work_struct { void (*func)(struct work_struct *); };
#define INIT_WORK(w,f) ((w)->func=(f))
struct maestro3_context;
struct device { struct maestro3_context *context; };
struct pci_dev { struct device dev; unsigned irq; u16 vendor,device,subsystem_vendor,subsystem_device; u32 class; void *driver_data; };
struct pci_device_id { unsigned vendor,device,subvendor,subdevice,class,class_mask; unsigned long driver_data; };
struct dev_pm_ops { int (*suspend)(struct device *),(*resume)(struct device *); };
struct pci_driver { const char *name; const struct pci_device_id *id_table; int (*probe)(struct pci_dev *,const struct pci_device_id *); struct { const struct dev_pm_ops *pm; } driver; };
#define DEFINE_SIMPLE_DEV_PM_OPS(name,s,r) const struct dev_pm_ops name __attribute__((unused))={s,r}
#define dev_get_drvdata(p) maestro3_card(p)
struct snd_pci_quirk { unsigned short subvendor,subdevice,subdevice_mask; int value; const char *name; };
#define SND_PCI_QUIRK(v,d,n,val) {.subvendor=(v),.subdevice=(d),.subdevice_mask=0xffff,.value=(val),.name=(n)}
#define SND_PCI_QUIRK_ID(v,d) {.subvendor=(v),.subdevice=(d),.subdevice_mask=0xffff}
#define snd_pci_quirk_name(q) ((q)->name ? (q)->name : "")
struct firmware { size_t size; const u8 *data; };
struct snd_card { void *private_data; struct device *dev; int sync_irq; void (*private_free)(struct snd_card *); char driver[16],shortname[32],longname[80]; };
struct snd_pcm_hardware { unsigned info; uint64_t formats; unsigned rates,rate_min,rate_max,channels_min,channels_max,buffer_bytes_max,period_bytes_min,period_bytes_max,periods_min,periods_max; };
struct snd_pcm_control { snd_pcm_uframes_t appl_ptr; };
struct snd_pcm_runtime { struct snd_pcm_control *control; void *private_data; struct snd_pcm_hardware hw; unsigned format,channels,rate,periods; snd_pcm_uframes_t buffer_size,period_size; u8 *dma_area; dma_addr_t dma_addr; size_t dma_bytes; };
struct snd_pcm;
struct snd_pcm_hw_params { unsigned rate,period_bytes,periods,buffer_bytes; };
struct snd_pcm_substream;
struct snd_pcm_ops { int (*open)(struct snd_pcm_substream *),(*close)(struct snd_pcm_substream *),(*hw_params)(struct snd_pcm_substream *,struct snd_pcm_hw_params *),(*hw_free)(struct snd_pcm_substream *),(*prepare)(struct snd_pcm_substream *),(*trigger)(struct snd_pcm_substream *,int); snd_pcm_uframes_t (*pointer)(struct snd_pcm_substream *); };
struct snd_pcm_substream { struct snd_pcm *pcm; struct snd_pcm_runtime *runtime; const struct snd_pcm_ops *ops; int stream; };
struct snd_pcm { void *private_data; struct snd_card *card; char name[80]; unsigned info_flags; struct { struct snd_pcm_substream *substream; } streams[2]; };
struct snd_ac97;
struct snd_ac97_bus_ops { void (*reset)(struct snd_ac97 *),(*write)(struct snd_ac97 *,unsigned short,unsigned short); unsigned short (*read)(struct snd_ac97 *,unsigned short); };
struct snd_ac97_bus { const struct snd_ac97_bus_ops *ops; void *private_data; };
struct snd_ac97_template { void *private_data; unsigned num; };
struct snd_ac97 { void *private_data; unsigned num,id; struct snd_ac97_bus *bus; u16 regs[64]; };
struct snd_kcontrol { int unused; };
struct snd_rawmidi;

void maestro3_log(const char *,...) __attribute__((format(printf,1,2)));
void maestro3_error(const char *,...) __attribute__((format(printf,1,2)));
bool maestro3_bug(bool);
void maestro3_delay(unsigned us);
void *maestro3_alloc(size_t,bool);
void maestro3_free(void *);
void *maestro3_array(size_t,size_t);
struct snd_card *maestro3_card(struct device *);
u8 maestro3_inb(unsigned long);
u16 maestro3_inw(unsigned long);
void maestro3_outb(u8,unsigned long);
void maestro3_outw(u16,unsigned long);
void maestro3_config_read(struct pci_dev *,int,unsigned,u32 *);
void maestro3_config_write(struct pci_dev *,int,unsigned,u32);
int maestro3_dma_mask(struct device *,u32);
const struct snd_pci_quirk *maestro3_quirk(struct pci_dev *,const struct snd_pci_quirk *);
int maestro3_firmware(const struct firmware **,const char *,struct device *);
void maestro3_firmware_release(const struct firmware *);
unsigned long maestro3_resource(struct pci_dev *,unsigned);
void maestro3_master(struct pci_dev *);
int maestro3_irq(struct device *,unsigned,irqreturn_t (*)(int,void *),unsigned,const char *,void *);
void maestro3_work(struct work_struct *);
int maestro3_pcm_new(struct snd_card *,const char *,int,int,int,struct snd_pcm **);
int maestro3_ac97_bus(struct snd_card *,int,const struct snd_ac97_bus_ops *,void *,struct snd_ac97_bus **);
int maestro3_ac97_mixer(struct snd_ac97_bus *,const struct snd_ac97_template *,struct snd_ac97 **);
int maestro3_card_new(struct device *,int,const char *,void *,size_t,struct snd_card **);

#define inb(p) maestro3_inb(p)
#define inw(p) maestro3_inw(p)
#define outb(v,p) maestro3_outb(v,p)
#define outw(v,p) maestro3_outw(v,p)
#define udelay(us) maestro3_delay(us)
#define msleep(ms) maestro3_delay((ms)*1000u)
#define schedule_timeout_uninterruptible(ms) maestro3_delay((ms)*1000u)
#define vmalloc(n) maestro3_alloc(n,false)
#define vfree(p) maestro3_free(p)
#define devm_kcalloc(d,n,s,f) maestro3_array(n,s)
#define snprintf ksnprintf
#define sprintf(b,...) ksnprintf(b,sizeof(b),__VA_ARGS__)
static inline char *maestro3_strcpy(char *d,const char *s) {memcpy(d,s,strlen(s)+1);return d;}
#define strcpy maestro3_strcpy
#define pcim_enable_device(p) 0
#define pci_request_regions(p,n) 0
#define pci_resource_start maestro3_resource
#define pci_set_master maestro3_master
#define pci_set_drvdata(p,c) ((p)->driver_data=(c))
#define pci_read_config_word(p,o,v) do{u32 maestro3_v_;maestro3_config_read(p,o,2,&maestro3_v_);*(v)=(u16)maestro3_v_;}while(0)
#define pci_read_config_dword(p,o,v) maestro3_config_read(p,o,4,v)
#define pci_write_config_word(p,o,v) maestro3_config_write(p,o,2,v)
#define pci_write_config_dword(p,o,v) maestro3_config_write(p,o,4,v)
#define pci_name(p) "maestro3"
#define dma_set_mask_and_coherent maestro3_dma_mask
#define snd_pci_quirk_lookup maestro3_quirk
#define devm_request_irq maestro3_irq
#define request_firmware maestro3_firmware
#define release_firmware maestro3_firmware_release
#define schedule_work(w) maestro3_work(w)
#define cancel_work_sync(w) ((void)(w))
#define snd_pcm_substream_chip(s) ((s)->pcm->private_data)
static inline int snd_pcm_format_width(unsigned f) {return f==SNDRV_PCM_FORMAT_S16_LE ? 16 : f==SNDRV_PCM_FORMAT_U8 ? 8 : 0;}
#define snd_pcm_new maestro3_pcm_new
#define snd_pcm_set_ops(p,s,o) ((p)->streams[s].substream->ops=(o))
#define snd_pcm_set_managed_buffer_all(...) ((void)0)
#define snd_pcm_period_elapsed(s) ((void)(s))
#define snd_ac97_bus(...) maestro3_ac97_bus(__VA_ARGS__)
#define snd_ac97_mixer maestro3_ac97_mixer
#define snd_ctl_notify(...) ((void)0)
#define snd_power_change_state(...) ((void)0)
#define snd_devm_card_new maestro3_card_new
#define snd_card_register(c) 0
#define snd_card_free_on_error(d,e) (e)
/* The native mixer owns master volume; ALSA control lookup has no table. */
#define snd_ctl_find_id_mixer(c,n) ((struct snd_kcontrol *)0)
static inline unsigned short snd_ac97_read(struct snd_ac97 *a,unsigned short r) {return a->bus->ops->read(a,r);}
static inline void snd_ac97_write(struct snd_ac97 *a,unsigned short r,unsigned short v) {a->bus->ops->write(a,r,v);a->regs[(r&0x7f)/2]=v;}
static inline int snd_ac97_update(struct snd_ac97 *a,unsigned short r,unsigned short v)
{unsigned short o=snd_ac97_read(a,r);if(o==v)return 0;snd_ac97_write(a,r,v);return 1;}
static inline void snd_ac97_suspend(struct snd_ac97 *a) {(void)a;}
static inline void snd_ac97_resume(struct snd_ac97 *a) {(void)a;}
#endif
