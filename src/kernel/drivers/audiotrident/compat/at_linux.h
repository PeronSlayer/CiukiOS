/* SPDX-License-Identifier: GPL-2.0-only
 * Private Linux/ALSA adapter for the complete upstream Trident and AudioPCI units.
 * No declarations in this file are part of the native SDK. */
#ifndef CIUKI_AUDIOTRIDENT_LINUX_H
#define CIUKI_AUDIOTRIDENT_LINUX_H
#include <ciuki/kernel.h>
#include <ciuki/audio_backend.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#undef kmalloc
#undef kzalloc
#define CONFIG_PM 1
#define CONFIG_PM_SLEEP 1
#define __iomem
#define __user
#define __init
#define __maybe_unused __attribute__((unused))
#define GFP_KERNEL 0
#define GFP_ATOMIC 0
#define HZ 1000
#define jiffies at_ticks()
#define time_after_eq(a,b) ((long)((a)-(b))>=0)
#define IS_REACHABLE(x) 0
#define IS_ENABLED(x) 0
#define MODULE_AUTHOR(...)
#define MODULE_DESCRIPTION(...)
#define MODULE_LICENSE(...)
#define MODULE_PARM_DESC(...)
#define MODULE_DEVICE_TABLE(...)
#define MODULE_FIRMWARE(...)
#define module_param_array(...)
#define module_pci_driver(x)
#define EXPORT_SYMBOL(...)
#define EXPORT_SYMBOL_GPL(...)
#define THIS_MODULE ((void *)0)
#define KBUILD_MODNAME "at"
#define KERN_DEBUG ""
#define KERN_ERR ""
#define KERN_INFO ""
#define dev_dbg(...) ((void)0)
#define dev_info(dev,...) at_log(__VA_ARGS__)
#define dev_warn(dev,...) at_log(__VA_ARGS__)
#define dev_err(dev,...) at_error(__VA_ARGS__)
#define printk(...) at_log(__VA_ARGS__)
#define snd_BUG_ON(x) at_bug(!!(x))
#define snd_BUG() ((void)at_bug(true))
#define WARN_ON(x) snd_BUG_ON(x)
#define DIV_ROUND_UP(n,d) (((n)+(d)-1)/(d))
#define array_size(n,s) ((size_t)(n)>(SIZE_MAX/(s))?SIZE_MAX:(size_t)(n)*(s))
#define lower_32_bits(x) ((uint32_t)(x))
#define cpu_to_le32(x) ((uint32_t)(x))
#define le32_to_cpu(x) ((uint32_t)(x))
#define le16_to_cpu(x) ((uint16_t)(x))
#define min(a,b) ((a)<(b)?(a):(b))
#define max(a,b) ((a)>(b)?(a):(b))
#define min_t(t,a,b) min((t)(a),(t)(b))
#define BUILD_BUG_ON(x) _Static_assert(!(x),#x)
#define U32_MAX UINT32_MAX
#define ENXIO 6
#define EACCES 13
#define EOVERFLOW 75
#define ENOTTY 25
#define ENOENT 2
#define IRQF_SHARED 1
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define PCI_VENDOR_ID_CIRRUS 0x1013
#define PCI_VENDOR_ID_INTEL 0x8086
#define PCI_VENDOR_ID_IBM 0x1014
#define PCI_DEVICE_ID_INTEL_82371AB_3 0x7113
#define PCI_SUBSYSTEM_VENDOR_ID 0x2c
#define PCI_SUBSYSTEM_ID 0x2e
#define PCI_VDEVICE(v,d) .vendor=PCI_VENDOR_ID_##v,.device=(d)
#define SNDRV_CARDS 1
#define SNDRV_DEFAULT_IDX {0}
#define SNDRV_DEFAULT_STR {0}
#define SNDRV_DEFAULT_ENABLE_PNP {true}
#define SNDRV_DMA_TYPE_DEV 1
#define SNDRV_PCM_STREAM_PLAYBACK 0
#define SNDRV_PCM_STREAM_CAPTURE 1
#define SNDRV_RAWMIDI_STREAM_OUTPUT 0
#define SNDRV_RAWMIDI_STREAM_INPUT 1
#define SNDRV_PCM_TRIGGER_START 1
#define SNDRV_PCM_TRIGGER_STOP 2
#define SNDRV_PCM_TRIGGER_RESUME 3
#define SNDRV_PCM_TRIGGER_SUSPEND 4
#define SNDRV_PCM_TRIGGER_PAUSE_PUSH 5
#define SNDRV_PCM_TRIGGER_PAUSE_RELEASE 6
#define SNDRV_PCM_INFO_MMAP 1
#define SNDRV_PCM_INFO_MMAP_VALID 2
#define SNDRV_PCM_INFO_INTERLEAVED 4
#define SNDRV_PCM_INFO_BLOCK_TRANSFER 8
#define SNDRV_PCM_INFO_PAUSE 16
#define SNDRV_PCM_INFO_RESUME 32
#define SNDRV_PCM_INFO_SYNC_APPLPTR 64
#define SNDRV_PCM_FMTBIT_U8 1
#define SNDRV_PCM_FMTBIT_S8 2
#define SNDRV_PCM_FMTBIT_U16_LE 4
#define SNDRV_PCM_FMTBIT_S16_LE 8
#define SNDRV_PCM_FMTBIT_U16_BE 16
#define SNDRV_PCM_FMTBIT_S16_BE 32
#define SNDRV_PCM_FMTBIT_U32_LE 64
#define SNDRV_PCM_FMTBIT_S32_LE 128
#define SNDRV_PCM_FMTBIT_U32_BE 256
#define SNDRV_PCM_FMTBIT_S32_BE 512
#define SNDRV_PCM_RATE_8000_48000 1
#define SNDRV_PCM_RATE_CONTINUOUS 2
#define SNDRV_PCM_HW_PARAM_PERIOD_BYTES 1
#define SNDRV_PCM_POS_XRUN ((snd_pcm_uframes_t)-1)
#define frames_to_bytes(r,n) ((n)*4u)
#define bytes_to_frames(r,n) ((n)/4u)
#define SNDRV_PCM_DEFAULT_CON_SPDIF 0x02000000
#define SNDRV_CTL_ELEM_ACCESS_READ 1
#define SNDRV_CTL_ELEM_IFACE_MIXER 1
#define SNDRV_CTL_ELEM_IFACE_PCM 2
#define SNDRV_CTL_ELEM_TYPE_INTEGER 1
#define SNDRV_CTL_ELEM_TYPE_IEC958 2
#define SNDRV_CTL_EVENT_MASK_VALUE 1
#define SNDRV_CTL_NAME_IEC958(a,b,c) "IEC958 " #c
#define SNDRV_CTL_POWER_D0 0
#define SNDRV_CTL_POWER_D3hot 3
#define SNDRV_RAWMIDI_INFO_DUPLEX 1
#define SNDRV_RAWMIDI_INFO_INPUT 2
#define SNDRV_RAWMIDI_INFO_OUTPUT 4
#define AC97_CSR_ACMODE 0x5e
#define AC97_RESET 0x00
#define AC97_MASTER 0x02
#define AC97_REC_GAIN 0x1c
#define AC97_POWERDOWN 0x26
#define AC97_VENDOR_ID1 0x7c
#define AC97_VENDOR_ID2 0x7e
#define AC97_EXTENDED_MID 0x3c
#define AC97_EXTENDED_MSTATUS 0x3e
#define AC97_GPIO_CFG 0x4c
#define AC97_GPIO_POLARITY 0x4e
#define AC97_SCAP_INV_EAPD 1
#define DECLARE_TLV_DB_SCALE(name,a,b,c) unsigned name[]={0,(unsigned)(a),(b),(c)}

typedef uint32_t u32, __le32;
typedef uint16_t u16, __le16;
typedef uint8_t u8;
typedef unsigned long dma_addr_t, snd_pcm_uframes_t;
typedef long snd_pcm_sframes_t;
typedef int irqreturn_t;
typedef struct { uint32_t flags; } spinlock_t;
struct mutex { struct kmutex lock; };
#define mutex_init(p) kmutex_init(&(p)->lock)
#define mutex_lock(p) kmutex_lock(&(p)->lock)
#define mutex_unlock(p) kmutex_unlock(&(p)->lock)
#define spin_lock_init(p) ((p)->flags=0)
#define spin_lock(p) ((p)->flags=irq_save())
#define spin_unlock(p) irq_restore((p)->flags)
#define spin_lock_irq(p) spin_lock(p)
#define spin_unlock_irq(p) spin_unlock(p)
#define spin_lock_irqsave(p,f) do{(void)(p);(f)=irq_save();}while(0)
#define spin_unlock_irqrestore(p,f) do{(void)(p);irq_restore(f);}while(0)
struct at_context;
struct device { struct at_context *context; };
struct pci_dev { struct device dev; unsigned irq; u16 vendor,device,subsystem_vendor,subsystem_device; u8 revision; u32 class; void *driver_data; };
struct pci_device_id { unsigned vendor,device,subvendor,subdevice,class,class_mask; unsigned long driver_data; };
struct dev_pm_ops { int (*suspend)(struct device *),(*resume)(struct device *); };
struct pci_driver { const char *name; const struct pci_device_id *id_table; int (*probe)(struct pci_dev *,const struct pci_device_id *); struct { const struct dev_pm_ops *pm; } driver; };
#define DEFINE_SIMPLE_DEV_PM_OPS(name,s,r) const struct dev_pm_ops name __attribute__((unused))={s,r}
#define SIMPLE_DEV_PM_OPS(name,s,r) DEFINE_SIMPLE_DEV_PM_OPS(name,s,r)
#define pm_sleep_ptr(p) ((void *)0)
#define dev_get_drvdata(p) at_card(p)
struct firmware { size_t size; const u8 *data; };
struct snd_card { void *private_data; struct device *dev; int sync_irq; void (*private_free)(struct snd_card *); char driver[32],shortname[80],longname[128],mixername[80]; };
struct snd_dma_device { unsigned type; struct device *dev; };
struct snd_dma_buffer { u8 *area; dma_addr_t addr; size_t bytes; struct snd_dma_device dev; };
struct snd_pcm_hardware { unsigned info; uint64_t formats; unsigned rates,rate_min,rate_max,channels_min,channels_max,buffer_bytes_max,period_bytes_min,period_bytes_max,periods_min,periods_max,fifo_size; };
struct snd_pcm_control { snd_pcm_uframes_t appl_ptr; };
struct snd_pcm_runtime { struct snd_pcm_control *control; snd_pcm_uframes_t boundary; void *private_data; void (*private_free)(struct snd_pcm_runtime *); struct snd_pcm_hardware hw; unsigned elapsed; bool buffer_changed; unsigned format,channels,rate,periods; snd_pcm_uframes_t buffer_size,period_size; u8 *dma_area; dma_addr_t dma_addr; size_t dma_bytes; };
struct snd_pcm;
struct snd_pcm_hw_params { unsigned rate,period_bytes,periods,buffer_bytes; };
struct snd_pcm_substream;
struct snd_pcm_ops { int (*open)(struct snd_pcm_substream *),(*close)(struct snd_pcm_substream *),(*hw_params)(struct snd_pcm_substream *,struct snd_pcm_hw_params *),(*hw_free)(struct snd_pcm_substream *),(*prepare)(struct snd_pcm_substream *),(*trigger)(struct snd_pcm_substream *,int),(*ack)(struct snd_pcm_substream *); snd_pcm_uframes_t (*pointer)(struct snd_pcm_substream *); };
struct snd_pcm_substream { struct snd_pcm *pcm; struct snd_pcm_runtime *runtime; const struct snd_pcm_ops *ops; int stream; char name[80]; unsigned number; struct snd_pcm_substream *next; struct snd_dma_buffer dma_buffer; };
struct snd_pcm { void *private_data; struct snd_card *card; char name[80]; unsigned info_flags,dev_subclass; struct { struct snd_pcm_substream *substream; } streams[2]; };

struct snd_pcm_hw_constraint_list { unsigned count; const unsigned *list; unsigned mask; };
struct snd_ac97;
struct snd_ac97_bus_ops { void (*wait)(struct snd_ac97 *); void (*reset)(struct snd_ac97 *),(*write)(struct snd_ac97 *,u16,u16); u16 (*read)(struct snd_ac97 *,u16); };
struct snd_ac97_bus { const struct snd_ac97_bus_ops *ops; void *private_data; void (*private_free)(struct snd_ac97_bus *); };
struct snd_ac97_template { void *private_data; void (*private_free)(struct snd_ac97 *); unsigned num,scaps; struct pci_dev *pci; };
struct snd_ac97 { void *private_data; void (*private_free)(struct snd_ac97 *); unsigned num,id,scaps,ext_id; struct snd_ac97_bus *bus; u16 regs[64]; };
struct snd_ctl_elem_id { unsigned iface,device,index; char name[48]; };
struct snd_ctl_elem_info { unsigned type,count; union { struct { long min,max; } integer; } value; };
struct snd_ctl_elem_value { struct snd_ctl_elem_id id; union { struct { long value[8]; } integer; struct { u8 status[24]; } iec958; } value; };
struct snd_kcontrol { int (*put)(struct snd_kcontrol *,struct snd_ctl_elem_value *); struct { unsigned access; } vd[32]; void *private_data; unsigned long private_value; struct snd_ctl_elem_id id; };
struct snd_kcontrol_new { unsigned iface,access,count,index; const char *name; int (*info)(struct snd_kcontrol *,struct snd_ctl_elem_info *),(*get)(struct snd_kcontrol *,struct snd_ctl_elem_value *),(*put)(struct snd_kcontrol *,struct snd_ctl_elem_value *); unsigned long private_value; union { const unsigned *p; } tlv; };
struct snd_rawmidi { void *private_data; char name[80]; unsigned info_flags; };
struct snd_rawmidi_substream { struct snd_rawmidi *rmidi; uint8_t buffer[512]; unsigned head,count; };
struct snd_rawmidi_ops { int (*open)(struct snd_rawmidi_substream *),(*close)(struct snd_rawmidi_substream *); void (*trigger)(struct snd_rawmidi_substream *,int); };
struct snd_opl3 { void (*command)(struct snd_opl3 *,unsigned short,unsigned char); void *private_data; spinlock_t reg_lock; };
typedef long ssize_t;
typedef int64_t loff_t;
struct snd_info_buffer;
struct snd_info_entry;
struct file;
struct snd_info_entry_ops { ssize_t (*read)(struct snd_info_entry *,void *,struct file *,char *,size_t,loff_t); };
struct snd_info_entry { struct snd_card *card; void *private_data; unsigned content,size; union { const struct snd_info_entry_ops *ops; } c; };
#define SNDRV_INFO_CONTENT_DATA 1
#define snd_card_ro_proc_new(...) ((void)0)
#define snd_card_proc_new(...) (-ENOTSUP)
#define snd_iprintf(...) ((void)0)
#define copy_to_user_fromio(d,s,n) (-EACCES)
#define copy_to_user(d,s,n) (memcpy(d,s,n),0)
struct gameport;

uint32_t at_readl(const volatile void *);
void at_writel(uint32_t,volatile void *);
void at_delay(unsigned us);
unsigned long at_ticks(void);
void at_log(const char *,...) __attribute__((format(printf,1,2)));
void at_error(const char *,...) __attribute__((format(printf,1,2)));
bool at_bug(bool);
void *at_alloc(size_t,bool);
void at_free(void *);
void *at_array(size_t,size_t,bool);
char *at_strdup(const char *);
struct snd_card *at_card(struct device *);
void *at_map(struct device *,unsigned long,size_t);
int at_irq(struct device *,unsigned,irqreturn_t (*)(int,void *),unsigned,const char *,void *);
unsigned long at_resource(struct pci_dev *,unsigned);
void at_master(struct pci_dev *);
void at_config_word(struct pci_dev *,unsigned,u16 *);
void at_config_byte(struct pci_dev *,unsigned,u8 *);
struct pci_dev *at_pci_get(unsigned,unsigned,struct pci_dev *);
int at_firmware(const struct firmware **,const char *,struct device *);
int at_dma_alloc(int,struct device *,size_t,struct snd_dma_buffer *);
void at_dma_free(struct snd_dma_buffer *);
int at_pcm_new(struct snd_card *,const char *,int,int,int,struct snd_pcm **);
int at_ac97_bus(struct snd_card *,int,const struct snd_ac97_bus_ops *,void *,struct snd_ac97_bus **);
int at_ac97_mixer(struct snd_ac97_bus *,const struct snd_ac97_template *,struct snd_ac97 **);
int at_control_add(struct snd_card *,struct snd_kcontrol *);
struct snd_kcontrol *at_control_new(const struct snd_kcontrol_new *,void *);
int at_card_new(struct device *,int,const char *,void *,size_t,struct snd_card **);

#define readl(p) at_readl(p)
#define writel(v,p) at_writel(v,p)
#define udelay(us) at_delay(us)
#define mdelay(ms) at_delay((ms)*1000u)
#define msleep(ms) at_delay((ms)*1000u)
#define schedule_timeout_uninterruptible(ms) at_delay((ms)*1000u)
#define kmalloc(n,f) at_alloc(n,false)
#define kzalloc(n,f) at_alloc(n,true)
#define kcalloc(n,s,f) at_array(n,s,true)
#define kmalloc_array(n,s,f) at_array(n,s,false)
#define kstrdup(s,f) at_strdup(s)
#define vmalloc(n) at_alloc(n,false)
#define vfree(p) at_free(p)
#define kfree(p) at_free(p)
u32 at_port_read(unsigned long,unsigned);
void at_port_write(unsigned long,u32,unsigned);
#define inb(p) ((u8)at_port_read(p,1))
#define inw(p) ((u16)at_port_read(p,2))
#define inl(p) at_port_read(p,4)
#define outb(v,p) at_port_write(p,v,1)
#define outw(v,p) at_port_write(p,v,2)
#define outl(v,p) at_port_write(p,v,4)
#define snprintf ksnprintf
#define sprintf(b,...) ksnprintf(b,128,__VA_ARGS__)
static inline char *at_strcpy(char *d,const char *s) {memcpy(d,s,strlen(s)+1);return d;}
#define strcpy at_strcpy
#define strcmp(a,b) strncmp(a,b,max(strlen(a),strlen(b))+1)
#define pcim_enable_device(p) 0
#define pci_request_regions(p,n) 0
#define pci_resource_start at_resource
#define pci_set_master at_master
#define pci_set_drvdata(p,c) ((p)->driver_data=(c))
#define pci_read_config_word at_config_word
#define pci_read_config_byte at_config_byte
#define pci_get_device at_pci_get
#define pci_dev_put(p) ((void)(p))
#define pci_name(p) "at"
#define devm_ioremap at_map
#define devm_request_irq at_irq
#define devm_kmalloc_array(d,n,s,f) at_array(n,s,false)
#define request_firmware at_firmware
#define release_firmware(p) ((void)(p))
#define snd_dma_alloc_pages at_dma_alloc
#define snd_dma_free_pages at_dma_free
#define snd_pcm_substream_chip(s) ((s)->pcm->private_data)
#define snd_kcontrol_chip(c) ((c)->private_data)
static inline int snd_pcm_format_width(unsigned f) {return f==SNDRV_PCM_FMTBIT_S16_LE?16:0;}
#define snd_pcm_format_unsigned(f) 0
#define snd_pcm_format_big_endian(f) 0
#define snd_pcm_lib_buffer_bytes(s) ((s)->runtime->buffer_size*4u)
#define params_rate(p) ((p)->rate)
#define params_period_bytes(p) ((p)->period_bytes)
#define params_periods(p) ((p)->periods)
#define params_buffer_bytes(p) ((p)->buffer_bytes)
#define snd_pcm_new at_pcm_new
#define snd_ac97_bus(...) at_ac97_bus(__VA_ARGS__)
#define snd_ac97_mixer at_ac97_mixer
#define snd_ctl_add at_control_add
#define snd_ctl_new1 at_control_new
#define snd_devm_card_new at_card_new
#define snd_ctl_notify(...) ((void)0)
#define snd_power_change_state(...) ((void)0)
#define snd_pcm_period_elapsed(s) ((s)->runtime->elapsed++)
#define snd_pcm_hw_constraint_msbits(...) 0
#define snd_pcm_hw_constraint_list(...) 0
#define snd_pcm_set_managed_buffer_all(...) ((void)0)
#define snd_pcm_lib_preallocate_pages_for_all(...) ((void)0)
#define snd_pcm_set_ops(p,s,o) do {struct snd_pcm_substream *at_s_=(p)->streams[s].substream;for(;at_s_;at_s_=at_s_->next)at_s_->ops=(o);}while(0)
#define snd_card_register(c) 0
#define snd_card_free(c) ((void)(c))
#define snd_card_free_on_error(d,e) (e)
#define snd_ctl_find_id_mixer(c,n) ((struct snd_kcontrol *)0)
#define snd_rawmidi_set_ops(...) ((void)0)
int at_rawmidi_receive(struct snd_rawmidi_substream *,const u8 *,unsigned);
#define snd_rawmidi_receive at_rawmidi_receive
#define snd_rawmidi_transmit(s,b,n) 0
static inline int snd_opl3_new(struct snd_card *c,int h,struct snd_opl3 **r) {(void)c;(void)h;*r=0;return -ENOTSUP;}
#define snd_opl3_init(...) (-ENOTSUP)
#define snd_opl3_hwdep_new(...) (-ENOTSUP)
int at_iomap_regions(struct pci_dev *);
#define pcim_iomap_regions(p,m,n) at_iomap_regions(p)
void **at_iomap_table(struct pci_dev *);
#define pcim_iomap_table at_iomap_table
static inline void snd_pcm_set_runtime_buffer(struct snd_pcm_substream *s,struct snd_dma_buffer *b) {s->runtime->dma_area=b?b->area:0;s->runtime->dma_addr=b?b->addr:0;s->runtime->dma_bytes=b?b->bytes:0;}
static inline int snd_pcm_lib_free_pages(struct snd_pcm_substream *s) {(void)s;return 0;}
static inline u16 snd_ac97_read(struct snd_ac97 *a,u16 r) {return a->bus->ops->read(a,r);}
static inline void snd_ac97_write(struct snd_ac97 *a,u16 r,u16 v) {a->bus->ops->write(a,r,v);}
static inline void snd_ac97_write_cache(struct snd_ac97 *a,u16 r,u16 v) {snd_ac97_write(a,r,v);a->regs[r/2]=v;}
static inline int snd_ac97_update_bits(struct snd_ac97 *a,u16 r,u16 m,u16 v) {u16 o=snd_ac97_read(a,r);snd_ac97_write_cache(a,r,(o&~m)|(v&m));return (o&m)!=(v&m);}
static inline void snd_ac97_suspend(struct snd_ac97 *a) {(void)a;}
static inline void snd_ac97_resume(struct snd_ac97 *a) {(void)a;}

static inline int snd_ctl_boolean_mono_info(struct snd_kcontrol *c,struct snd_ctl_elem_info *i) {(void)c;i->type=1;i->count=1;i->value.integer.min=0;i->value.integer.max=1;return 0;}
#define __snd_util_mem_alloc at___snd_util_mem_alloc
#define __snd_util_mem_free at___snd_util_mem_free
#define __snd_util_memblk_new at___snd_util_memblk_new
#define snd_ak4531_mixer at_snd_ak4531_mixer
#define snd_ak4531_resume at_snd_ak4531_resume
#define snd_ak4531_suspend at_snd_ak4531_suspend
#define snd_trident_alloc_pages at_snd_trident_alloc_pages
#define snd_trident_alloc_voice at_snd_trident_alloc_voice
#define snd_trident_create at_snd_trident_create
#define snd_trident_create_gameport at_snd_trident_create_gameport
#define snd_trident_foldback_pcm at_snd_trident_foldback_pcm
#define snd_trident_free_pages at_snd_trident_free_pages
#define snd_trident_free_voice at_snd_trident_free_voice
#define snd_trident_pcm at_snd_trident_pcm
#define snd_trident_pm at_snd_trident_pm
#define snd_trident_spdif_pcm at_snd_trident_spdif_pcm
#define snd_trident_start_voice at_snd_trident_start_voice
#define snd_trident_stop_voice at_snd_trident_stop_voice
#define snd_trident_write_voice_regs at_snd_trident_write_voice_regs
#define snd_util_mem_alloc at_snd_util_mem_alloc
#define snd_util_mem_avail at_snd_util_mem_avail
#define snd_util_mem_free at_snd_util_mem_free
#define snd_util_memblk_argptr at_snd_util_memblk_argptr
#define snd_util_memhdr_free at_snd_util_memhdr_free
#define snd_util_memhdr_new at_snd_util_memhdr_new
#include "at_extra.h"
#endif
