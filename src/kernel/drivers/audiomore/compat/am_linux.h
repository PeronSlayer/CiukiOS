/* SPDX-License-Identifier: GPL-2.0-only
 * Private Linux/ALSA adapter for the preserved upstream Solo-1, Vortex and AWE hardware units.
 * No declarations in this file are part of the native SDK. */
#ifndef CIUKI_AUDIOMORE_LINUX_H
#define CIUKI_AUDIOMORE_LINUX_H
#include <ciuki/kernel.h>
#include <ciuki/audio_backend.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#undef kmalloc
#undef kzalloc

#define __KERNEL__ 1
#define SNDRV_LITTLE_ENDIAN 1
#define __iomem
#define __user
#define __init
#define __maybe_unused __attribute__((unused))
#define GFP_KERNEL 0
#define GFP_ATOMIC 0
#define HZ 1000
#define jiffies audiomore_ticks()
#define time_after_eq(a,b) ((long)((a)-(b))>=0)
#define IS_REACHABLE(x) 1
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
#define KBUILD_MODNAME "audiomore"
#define KERN_DEBUG ""
#define KERN_ERR ""
#define KERN_INFO ""
#define dev_dbg(...) ((void)0)
#define dev_info(dev,...) audiomore_log(__VA_ARGS__)
#define dev_warn(dev,...) audiomore_log(__VA_ARGS__)
#define dev_err(dev,...) audiomore_error(__VA_ARGS__)
#define printk(...) audiomore_log(__VA_ARGS__)
#define snd_BUG_ON(x) audiomore_bug(!!(x))
#define snd_BUG() ((void)audiomore_bug(true))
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
#define cpu_relax() __asm__ volatile("pause")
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
#define SNDRV_PCM_TRIGGER_STOP 0
#define SNDRV_PCM_TRIGGER_RESUME 6
#define SNDRV_PCM_TRIGGER_SUSPEND 5
#define SNDRV_PCM_TRIGGER_PAUSE_PUSH 3
#define SNDRV_PCM_TRIGGER_PAUSE_RELEASE 4
#define SNDRV_PCM_INFO_MMAP 1
#define SNDRV_PCM_INFO_MMAP_VALID 2
#define SNDRV_PCM_INFO_INTERLEAVED 4
#define SNDRV_PCM_INFO_BLOCK_TRANSFER 8
#define SNDRV_PCM_INFO_PAUSE 16
#define SNDRV_PCM_INFO_RESUME 32
#define SNDRV_PCM_INFO_SYNC_APPLPTR 64
#define SNDRV_PCM_FMTBIT_U8 2
#define SNDRV_PCM_FMTBIT_S8 1
#define SNDRV_PCM_FMTBIT_U16_LE 16
#define SNDRV_PCM_FMTBIT_S16_LE 4
#define SNDRV_PCM_FMTBIT_U16_BE 32
#define SNDRV_PCM_FMTBIT_S16_BE 8
#define SNDRV_PCM_FMTBIT_U32_LE 4096
#define SNDRV_PCM_FMTBIT_S32_LE 1024
#define SNDRV_PCM_FMTBIT_U32_BE 8192
#define SNDRV_PCM_FMTBIT_S32_BE 2048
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
#define SNDRV_CTL_ELEM_TYPE_INTEGER 2
#define SNDRV_CTL_ELEM_TYPE_IEC958 5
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
struct audiomore_context;
struct device { struct audiomore_context *context; };
struct pci_dev { struct device dev; unsigned irq; u16 vendor,device; u8 revision; void *driver_data; };
struct pci_device_id { unsigned vendor,device; unsigned long driver_data; };
struct dev_pm_ops { int (*suspend)(struct device *),(*resume)(struct device *); };
struct pci_driver { const char *name; const struct pci_device_id *id_table; int (*probe)(struct pci_dev *,const struct pci_device_id *); struct { const struct dev_pm_ops *pm; } driver; };
#define DEFINE_SIMPLE_DEV_PM_OPS(name,s,r) const struct dev_pm_ops name __attribute__((unused))={s,r}
#define SIMPLE_DEV_PM_OPS(name,s,r) DEFINE_SIMPLE_DEV_PM_OPS(name,s,r)
#define pm_sleep_ptr(p) ((void *)0)
#define dev_get_drvdata(p) audiomore_card(p)
struct firmware { size_t size; const u8 *data; };
struct snd_card { void *module; void *private_data; struct device *dev; int sync_irq,number; void (*private_free)(struct snd_card *); char driver[32],shortname[80],longname[128],mixername[80]; };
struct snd_dma_buffer { u8 *area; dma_addr_t addr; size_t bytes; };
struct snd_pcm_hardware { unsigned info; uint64_t formats; unsigned rates,rate_min,rate_max,channels_min,channels_max,buffer_bytes_max,period_bytes_min,period_bytes_max,periods_min,periods_max,fifo_size; };
struct snd_pcm_control { snd_pcm_uframes_t appl_ptr; };
struct snd_pcm_runtime { struct snd_pcm_control *control; snd_pcm_uframes_t boundary; void *private_data; void (*private_free)(struct snd_pcm_runtime *); struct snd_pcm_hardware hw; unsigned format,channels,rate,periods,rate_num,rate_den; snd_pcm_uframes_t buffer_size,period_size; u8 *dma_area; dma_addr_t dma_addr; size_t dma_bytes; };
struct snd_pcm;
struct snd_pcm_hw_params { unsigned rate,period_bytes,periods,buffer_bytes; };
struct snd_pcm_substream;
struct iov_iter;
struct snd_pcm_ops { int (*open)(struct snd_pcm_substream *),(*close)(struct snd_pcm_substream *),(*hw_params)(struct snd_pcm_substream *,struct snd_pcm_hw_params *),(*hw_free)(struct snd_pcm_substream *),(*prepare)(struct snd_pcm_substream *),(*trigger)(struct snd_pcm_substream *,int),(*ack)(struct snd_pcm_substream *); int (*copy)(struct snd_pcm_substream *,int,unsigned long,struct iov_iter *,unsigned long); int (*fill_silence)(struct snd_pcm_substream *,int,unsigned long,unsigned long); snd_pcm_uframes_t (*pointer)(struct snd_pcm_substream *); };
struct snd_pcm_substream { struct snd_dma_buffer dma_buffer; struct snd_pcm *pcm; struct snd_pcm_runtime *runtime; const struct snd_pcm_ops *ops; int stream,number; struct snd_pcm_substream *next; };
struct snd_pcm { void *private_data; void (*private_free)(struct snd_pcm *); struct snd_card *card; char name[80]; unsigned info_flags,device; struct { struct snd_pcm_substream *substream; } streams[2]; };

struct snd_pcm_hw_constraint_list { unsigned count; const unsigned *list; unsigned mask; };
struct snd_ac97;
struct snd_ac97_bus_ops { void (*reset)(struct snd_ac97 *),(*write)(struct snd_ac97 *,u16,u16); u16 (*read)(struct snd_ac97 *,u16); };
struct snd_ac97_bus { const struct snd_ac97_bus_ops *ops; void *private_data; void (*private_free)(struct snd_ac97_bus *); };
struct snd_ac97_template { void *private_data; void (*private_free)(struct snd_ac97 *); unsigned num,scaps; struct pci_dev *pci; };
struct snd_ac97 { void *private_data; void (*private_free)(struct snd_ac97 *); unsigned num,id,scaps,ext_id; struct snd_ac97_bus *bus; u16 regs[64]; };
struct snd_ctl_elem_id { unsigned iface,device,subdevice,index,numid; char name[48]; };
struct snd_ctl_elem_info { unsigned type,count; union { struct { long min,max; } integer; } value; };
struct snd_ctl_elem_value { union { struct { unsigned item[8]; } enumerated; struct { long value[8]; } integer; struct { u8 status[24]; } iec958; } value; };
struct snd_kcontrol { int (*info)(struct snd_kcontrol *,struct snd_ctl_elem_info *),(*get)(struct snd_kcontrol *,struct snd_ctl_elem_value *),(*put)(struct snd_kcontrol *,struct snd_ctl_elem_value *); struct { unsigned access; } vd[1]; void *private_data; void (*private_free)(struct snd_kcontrol *); unsigned long private_value; struct snd_ctl_elem_id id; };
struct snd_kcontrol_new { unsigned iface,access,count,index; const char *name; int (*info)(struct snd_kcontrol *,struct snd_ctl_elem_info *),(*get)(struct snd_kcontrol *,struct snd_ctl_elem_value *),(*put)(struct snd_kcontrol *,struct snd_ctl_elem_value *); unsigned long private_value; union { const unsigned *p; } tlv; };
struct snd_rawmidi_ops;
struct snd_rawmidi { void *private_data; void (*private_free)(struct snd_rawmidi *); struct device *dev; char name[80]; unsigned info_flags; const struct snd_rawmidi_ops *ops[2]; };
struct snd_rawmidi_substream { struct snd_rawmidi *rmidi; unsigned head,count; u8 buffer[512]; };
struct snd_rawmidi_ops { int (*open)(struct snd_rawmidi_substream *),(*close)(struct snd_rawmidi_substream *); void (*trigger)(struct snd_rawmidi_substream *,int); };
struct snd_midi_channel;
struct snd_midi_channel_set;
struct snd_opl3;
typedef long ssize_t;
typedef int64_t loff_t;
struct snd_info_buffer;
struct snd_info_entry;
struct file;
struct snd_info_entry_ops { ssize_t (*read)(struct snd_info_entry *,void *,struct file *,char *,size_t,loff_t); };
struct snd_info_entry { void *private_data; unsigned content,size; union { const struct snd_info_entry_ops *ops; } c; };
#define SNDRV_INFO_CONTENT_DATA 1
#define snd_card_ro_proc_new(...) ((void)0)
#define snd_card_proc_new(...) (-ENOTSUP)
#define snd_iprintf(...) ((void)0)
#define copy_to_user_fromio(d,s,n) (-EACCES)
#define copy_to_user(d,s,n) (memcpy(d,s,n),0)
struct gameport;

uint32_t audiomore_readl(const volatile void *);
void audiomore_writel(uint32_t,volatile void *);
void audiomore_delay(unsigned us);
unsigned long audiomore_ticks(void);
void audiomore_log(const char *,...) __attribute__((format(printf,1,2)));
void audiomore_error(const char *,...) __attribute__((format(printf,1,2)));
bool audiomore_bug(bool);
void *audiomore_alloc(size_t,bool);
void audiomore_free(void *);
void *audiomore_array(size_t,size_t,bool);
char *audiomore_strdup(const char *);
struct snd_card *audiomore_card(struct device *);
void *audiomore_map(struct device *,unsigned long,size_t);
int audiomore_irq(struct device *,unsigned,irqreturn_t (*)(int,void *),unsigned,const char *,void *);
unsigned long audiomore_resource(struct pci_dev *,unsigned);
void audiomore_master(struct pci_dev *);
int audiomore_config_word(struct pci_dev *,unsigned,u16 *);
int audiomore_config_byte(struct pci_dev *,unsigned,u8 *);
struct pci_dev *audiomore_pci_get(unsigned,unsigned,struct pci_dev *);
int audiomore_firmware(const struct firmware **,const char *,struct device *);
int audiomore_dma_alloc(int,struct device *,size_t,struct snd_dma_buffer *);
void audiomore_dma_free(struct snd_dma_buffer *);
int audiomore_pcm_new(struct snd_card *,const char *,int,int,int,struct snd_pcm **);
int audiomore_ac97_bus(struct snd_card *,int,const struct snd_ac97_bus_ops *,void *,struct snd_ac97_bus **);
int audiomore_ac97_mixer(struct snd_ac97_bus *,const struct snd_ac97_template *,struct snd_ac97 **);
int audiomore_control_add(struct snd_card *,struct snd_kcontrol *);
struct snd_kcontrol *audiomore_control_new(const struct snd_kcontrol_new *,void *);
int audiomore_card_new(struct device *,int,const char *,void *,size_t,struct snd_card **);

#define readl(p) audiomore_readl(p)
#define writel(v,p) audiomore_writel(v,p)
#define udelay(us) audiomore_delay(us)
#define mdelay(ms) audiomore_delay((ms)*1000u)
#define msleep(ms) audiomore_delay((ms)*1000u)
#define schedule_timeout_uninterruptible(ms) audiomore_delay((ms)*1000u)
#define kmalloc(n,f) audiomore_alloc(n,false)
#define kzalloc(n,f) audiomore_alloc(n,true)
#define kcalloc(n,s,f) audiomore_array(n,s,true)
#define kmalloc_array(n,s,f) audiomore_array(n,s,false)
#define kstrdup(s,f) audiomore_strdup(s)
#define vmalloc(n) audiomore_alloc(n,false)
#define vfree(p) audiomore_free(p)
#define kfree(p) audiomore_free(p)
#define inw(p) audiomore_in(p,2)
#define outw(v,p) audiomore_out(p,v,2)
u16 audiomore_port_read(unsigned);
void audiomore_port_write(unsigned,u16);
#define snprintf ksnprintf
#define sprintf(b,...) ksnprintf(b,128,__VA_ARGS__)
static inline char *audiomore_strcpy(char *d,const char *s) {memcpy(d,s,strlen(s)+1);return d;}
#define strcpy audiomore_strcpy
#define strcmp(a,b) strncmp(a,b,max(strlen(a),strlen(b))+1)
#define pcim_enable_device(p) 0
#define pci_request_regions(p,n) 0
#define pci_resource_start audiomore_resource
#define pci_set_master audiomore_master
#define pci_set_drvdata(p,c) ((p)->driver_data=(c))
#define pci_read_config_word audiomore_config_word
#define pci_read_config_byte audiomore_config_byte
#define pci_get_device audiomore_pci_get
#define pci_dev_put(p) ((void)(p))
#define pci_name(p) "audiomore"
#define devm_ioremap audiomore_map
#define devm_request_irq audiomore_irq
#define devm_kmalloc_array(d,n,s,f) audiomore_array(n,s,false)
#define request_firmware audiomore_firmware
#define release_firmware(p) ((void)(p))
#define snd_dma_alloc_pages audiomore_dma_alloc
#define snd_dma_free_pages audiomore_dma_free
#define snd_pcm_substream_chip(s) ((s)->pcm->private_data)
#define snd_kcontrol_chip(c) ((c)->private_data)
static inline int snd_pcm_format_width(unsigned f) {return f==2 || f==3 || f==4 || f==5 ? 16 : f<=1 ? 8 : f>=10 && f<=13 ? 32 : 0;}
#define snd_pcm_format_unsigned(f) ((f)==1 || (f)==4 || (f)==5 || (f)==12 || (f)==13)
#define snd_pcm_format_big_endian(f) ((f)==3 || (f)==5 || (f)==11 || (f)==13)
#define snd_pcm_lib_buffer_bytes(s) ((s)->runtime->buffer_size*4u)
#define params_rate(p) ((p)->rate)
#define params_period_bytes(p) ((p)->period_bytes)
#define params_periods(p) ((p)->periods)
#define params_buffer_bytes(p) ((p)->buffer_bytes)
#define snd_pcm_new audiomore_pcm_new
#define snd_ac97_bus(...) audiomore_ac97_bus(__VA_ARGS__)
#define snd_ac97_mixer audiomore_ac97_mixer
#define snd_ctl_add audiomore_control_add
#define snd_ctl_new1 audiomore_control_new
#define snd_devm_card_new audiomore_card_new
#define snd_ctl_notify(...) ((void)0)
#define snd_power_change_state(...) ((void)0)
#define snd_pcm_period_elapsed(s) ((void)(s))
#define snd_pcm_hw_constraint_msbits(...) 0
#define snd_pcm_hw_constraint_list(...) 0
#define snd_pcm_set_managed_buffer_all(...) ((void)0)
#define snd_pcm_lib_preallocate_pages_for_all(...) ((void)0)
#define snd_pcm_set_ops(p,s,o) do { for(struct snd_pcm_substream *am_sub_=(p)->streams[s].substream;am_sub_;am_sub_=am_sub_->next)am_sub_->ops=(o); } while(0)
#define snd_card_register(c) 0
#define snd_card_free(c) ((void)(c))
#define snd_card_free_on_error(d,e) (e)
#define snd_ctl_find_id_mixer(c,n) ((struct snd_kcontrol *)0)
#define snd_rawmidi_new audiomore_rawmidi_new
int audiomore_rawmidi_new(struct snd_card *,const char *,int,int,int,struct snd_rawmidi **);
#define snd_rawmidi_set_ops(r,s,o) ((r)->ops[s]=(o))
#define snd_rawmidi_receive audiomore_rawmidi_receive
#define snd_rawmidi_transmit audiomore_rawmidi_transmit
int audiomore_iomap_regions(struct pci_dev *);
#define pcim_iomap_regions(p,m,n) audiomore_iomap_regions(p)
void **audiomore_iomap_table(struct pci_dev *);
#define pcim_iomap_table audiomore_iomap_table
static inline void snd_pcm_set_runtime_buffer(struct snd_pcm_substream *s,struct snd_dma_buffer *b) {s->runtime->dma_area=b?b->area:0;s->runtime->dma_addr=b?b->addr:0;s->runtime->dma_bytes=b?b->bytes:0;}
static inline int snd_pcm_lib_free_pages(struct snd_pcm_substream *s) {(void)s;return 0;}
static inline int snd_pcm_lib_malloc_pages(struct snd_pcm_substream *s,size_t n) {return s->runtime->dma_area && n==AUDIO_HW_BYTES ? 0 : -ENOTSUP;}
static inline u16 snd_ac97_read(struct snd_ac97 *a,u16 r) {return a->bus->ops->read(a,r);}
static inline void snd_ac97_write(struct snd_ac97 *a,u16 r,u16 v) {a->bus->ops->write(a,r,v);}
static inline void snd_ac97_write_cache(struct snd_ac97 *a,u16 r,u16 v) {snd_ac97_write(a,r,v);a->regs[r/2]=v;}
static inline int snd_ac97_update_bits(struct snd_ac97 *a,u16 r,u16 m,u16 v) {u16 o=snd_ac97_read(a,r);snd_ac97_write_cache(a,r,(o&~m)|(v&m));return (o&m)!=(v&m);}
static inline void snd_ac97_suspend(struct snd_ac97 *a) {(void)a;}
static inline void snd_ac97_resume(struct snd_ac97 *a) {(void)a;}

static inline int snd_ctl_boolean_mono_info(struct snd_kcontrol *c,struct snd_ctl_elem_info *i) {(void)c;i->type=1;i->count=1;i->value.integer.min=0;i->value.integer.max=1;return 0;}
#define __always_unused __attribute__((unused))
#define PCI_VENDOR_ID_ESS 0x125d
#define PCI_VDEVICE(v,d) .vendor=PCI_VENDOR_ID_##v,.device=(d)
#define IORESOURCE_IO 0x100
#define IORESOURCE_MEM 0x200
#define DMA_BIT_MASK(n) ((n)==32 ? UINT32_MAX : (UINT32_MAX>>(32-(n))))
#define IRQ_RETVAL(x) (!!(x))
#define SNDRV_PCM_INFO_JOINT_DUPLEX 128
#define SNDRV_PCM_HW_PARAM_RATE 2
#define SNDRV_PCM_FORMAT_S16_LE 2
#define SNDRV_PCM_FORMAT_U8 1
#define SNDRV_PCM_RATE_KNOT 4
#define SNDRV_CTL_ELEM_ACCESS_READWRITE 3
#define SNDRV_CTL_ELEM_ACCESS_TLV_READ 4
#define dma_set_mask_and_coherent audiomore_dma_mask
#define pci_write_config_word(p,o,v) audiomore_config_write(p,o,v,2)
#define pci_write_config_dword(p,o,v) audiomore_config_write(p,o,v,4)
#define pci_resource_flags(p,b) IORESOURCE_IO
#define request_irq(i,f,g,n,c) audiomore_request_irq(i,f,c)
#define free_irq(i,c) audiomore_free_irq(i,c)
#define to_pci_dev(d) container_of(d,struct pci_dev,dev)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define snd_card_disconnect(c) ((void)(c))
#define snd_pcm_lib_period_bytes(s) ((s)->runtime->period_size*4u)
#define snd_pcm_hw_constraint_ratnums(...) 0
#define snd_ctl_enum_info audiomore_enum_info
#define inb(p) audiomore_in(p,1)
#define inl(p) audiomore_in(p,4)
#define outb(v,p) audiomore_out(p,v,1)
#define outl(v,p) audiomore_out(p,v,4)
struct snd_ratnum { unsigned num,den_min,den_max,den_step; };
struct snd_pcm_hw_constraint_ratnums { unsigned nrats; const struct snd_ratnum *rats; };
struct iov_iter { unsigned char *data; size_t size,at; };
#define copy_to_iter audiomore_copy_to_iter
size_t copy_to_iter(const void *,size_t,struct iov_iter *);
unsigned audiomore_in(unsigned long,unsigned);
void audiomore_out(unsigned long,unsigned,unsigned);
int audiomore_dma_mask(struct device *,u32);
int audiomore_config_write(struct pci_dev *,unsigned,u32,unsigned);
int audiomore_request_irq(unsigned,irqreturn_t (*)(int,void *),void *);
void audiomore_free_irq(unsigned,void *);
int audiomore_enum_info(struct snd_ctl_elem_info *,unsigned,unsigned,const char * const *);
struct gameport { unsigned long io; void *port_data; int (*open)(struct gameport *,int); unsigned char (*read)(struct gameport *); void (*trigger)(struct gameport *); int fuzz; int (*cooked_read)(struct gameport *,int *,int *); };
#define gameport_allocate_port audiomore_gameport_allocate_port
#define gameport_register_port audiomore_gameport_register_port
#define gameport_unregister_port audiomore_gameport_unregister_port
struct gameport *gameport_allocate_port(void);
void gameport_unregister_port(struct gameport *);
void gameport_register_port(struct gameport *);
#define gameport_set_name(...) ((void)0)
#define gameport_set_phys(...) ((void)0)
#define gameport_set_dev_parent(...) ((void)0)

#define SNDRV_PCM_HW_PARAM_BUFFER_BYTES 3
#define SNDRV_CTL_ELEM_TYPE_BOOLEAN 1
#define SNDRV_CTL_ELEM_TYPE_ENUMERATED 3
#define snd_pcm_hw_constraint_minmax(...) 0
#define TLV_DB_SCALE_ITEM(a,b,c) 0,(unsigned)(a),(b),(c)
#define DECLARE_TLV_DB_RANGE(n,...) unsigned n[]={__VA_ARGS__}
static inline int snd_ctl_boolean_stereo_info(struct snd_kcontrol *c,struct snd_ctl_elem_info *i) {int e=snd_ctl_boolean_mono_info(c,i);i->count=2;return e;}

typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef unsigned snd_pcm_format_t;
#define PCI_VENDOR_ID_AUREAL 0x12eb
#define PCI_DEVICE_ID_AUREAL_VORTEX_1 1
#define PCI_DEVICE_ID_AUREAL_VORTEX_2 2
#define PCI_DEVICE_ID_AUREAL_ADVANTAGE 3
#define PCI_VENDOR_ID_VIA 0x1106
#define PCI_VENDOR_ID_AMD 0x1022
#define PCI_DEVICE_ID_VIA_8365_1 0x8305
#define PCI_DEVICE_ID_VIA_82C598_1 0x8598
#define PCI_DEVICE_ID_AMD_FE_GATE_7007 0x7007
#define fallthrough __attribute__((fallthrough))
static inline dma_addr_t snd_pcm_sgbuf_get_addr(struct snd_pcm_substream *s,unsigned offset) {return offset<s->runtime->dma_bytes ? s->runtime->dma_addr+offset : 0;}

#define unlikely(x) __builtin_expect(!!(x),0)
#define SNDRV_PCM_FORMAT_MU_LAW 20
#define SNDRV_PCM_FORMAT_A_LAW 21
#define SNDRV_PCM_FORMAT_SPECIAL 31
#define SNDRV_PCM_FORMAT_IEC958_SUBFRAME_LE 18
#define SNDRV_PCM_FORMAT_S16_BE 3
#define SNDRV_PCM_FMTBIT_MU_LAW (1ull<<20)
#define SNDRV_PCM_FMTBIT_A_LAW (1ull<<21)
#define SNDRV_PCM_FMTBIT_IEC958_SUBFRAME_LE (1ull<<18)
#define SNDRV_PCM_RATE_32000 (1u<<5)
#define SNDRV_PCM_RATE_44100 (1u<<6)
#define SNDRV_PCM_RATE_48000 (1u<<7)
#define SNDRV_CTL_ELEM_ACCESS_INACTIVE 8
#define SNDRV_CTL_EVENT_MASK_INFO 2
#define SNDRV_PCM_HW_PARAM_PERIODS 4
#define snd_pcm_hw_constraint_integer(...) 0
#define snd_pcm_hw_constraint_pow2(...) 0
#define snd_pcm_hw_constraint_step(...) ((void)0)
#define params_channels(p) 2
#define params_format(p) SNDRV_PCM_FORMAT_S16_LE
#define params_period_size(p) ((p)->period_bytes/4u)
#define SNDRV_DMA_TYPE_DEV_SG 2
#define dma_get_device(p) (p)
#define snd_pcm_get_dma_buf(s) (&(s)->dma_buffer)
#define snd_pcm_stream_lock(s) ((void)(s))
#define snd_pcm_stream_unlock(s) ((void)(s))
#define pci_write_config_byte(p,o,v) audiomore_config_write(p,o,v,1)
#define pci_read_config_dword audiomore_config_dword
int audiomore_config_dword(struct pci_dev *,unsigned,u32 *);

#define DECLARE_TLV_DB_MINMAX(n,a,b) unsigned n[]={0,(unsigned)(a),(unsigned)(b)}
#define snd_pcm_add_chmap_ctls(...) 0
#define gameport_get_port_data(g) ((g)->port_data)
#define gameport_set_port_data(g,d) ((g)->port_data=(d))
#define GAMEPORT_MODE_COOKED 1
#define GAMEPORT_MODE_RAW 0
#define gameport_free_port audiomore_free

#define AC97_SCAP_NO_SPDIF 2
#define PCI_VENDOR_ID 0
#define PCI_DEVICE_ID 2
#define snd_ctl_remove_id(c,i) 0

#define SNDRV_CTL_ELEM_ACCESS_VOLATILE 16
#define dev_alert(dev,...) audiomore_log(__VA_ARGS__)

#define resource audiomore_linux_resource
struct resource { unsigned long long start,end; unsigned flags; int claim; gen_t generation; };
#define __packed __attribute__((packed))
#define SNDRV_DEV_CODEC 1
#define snd_device_new audiomore_device_new
#define snd_device_free audiomore_device_free
struct snd_device {struct snd_card *card;void *device_data;const struct snd_device_ops *ops;};
struct snd_device_ops {int (*dev_free)(struct snd_device *);};
int audiomore_device_new(struct snd_card *,int,void *,const struct snd_device_ops *);
int audiomore_device_free(struct snd_card *,void *);
#define request_region(b,s,n) ((struct resource *)0)
#define release_and_free_resource(r) ((void)(r))
struct timer_list {void (*function)(struct timer_list *);unsigned long expires;bool pending;};
#define from_timer(v,t,m) container_of(t,__typeof__(*(v)),m)
#define timer_setup(t,f,flags) ((t)->function=(f))
#define mod_timer audiomore_mod_timer
#define del_timer(t) ((t)->pending=false)
#define timer_delete_sync(t) ((t)->pending=false)
int audiomore_mod_timer(struct timer_list *,unsigned long);
#define test_bit(n,p) ((*(p)&(1ul<<(n)))!=0)
#define set_bit(n,p) ((void)(*(p)|=1ul<<(n)))
#define clear_bit(n,p) ((void)(*(p)&=~(1ul<<(n))))
#define test_and_set_bit(n,p) audiomore_test_set(n,p)
#define test_and_clear_bit(n,p) audiomore_test_clear(n,p)
static inline bool audiomore_test_set(unsigned n,unsigned long *p){bool old=test_bit(n,p);set_bit(n,p);return old;}
static inline bool audiomore_test_clear(unsigned n,unsigned long *p){bool old=test_bit(n,p);clear_bit(n,p);return old;}
#define snd_rawmidi_transmit_empty(s) (!(s)->count)
#define snd_rawmidi_transmit_peek audiomore_rawmidi_peek
#define snd_rawmidi_transmit_ack audiomore_rawmidi_ack
int audiomore_rawmidi_receive(struct snd_rawmidi_substream *,const u8 *,int);
int audiomore_rawmidi_transmit(struct snd_rawmidi_substream *,u8 *,int);
int audiomore_rawmidi_peek(struct snd_rawmidi_substream *,u8 *,int);
int audiomore_rawmidi_ack(struct snd_rawmidi_substream *,int);
#define readb(p) audiomore_readb(p)
#define writeb(v,p) audiomore_writeb(v,p)
u8 audiomore_readb(const volatile void *);
void audiomore_writeb(u8,volatile void *);
#define snd_mpu401_uart_new audiomore_mpu401_uart_new
#define snd_mpu401_uart_interrupt audiomore_mpu401_uart_interrupt
#define snd_mpu401_uart_interrupt_tx audiomore_mpu401_uart_interrupt_tx
#define snd_opl3_new audiomore_opl3_new
#define snd_opl3_create audiomore_opl3_create
#define snd_opl3_init audiomore_opl3_init
#define snd_opl3_timer_new audiomore_opl3_timer_new
#define snd_opl3_hwdep_new audiomore_opl3_hwdep_new
#define snd_opl3_interrupt audiomore_opl3_interrupt
#define snd_opl3_reset audiomore_opl3_reset
#define snd_opl3_open audiomore_opl3_open
#define snd_opl3_ioctl audiomore_opl3_ioctl
#define snd_opl3_release audiomore_opl3_release

#define copy_from_user(d,s,n) (!audiomore_access(s,n) ? (n) : (memcpy(d,s,n),0))
#define get_user(v,p) (!audiomore_access(p,sizeof(*(p))) ? ((v)=0,(void)audiomore_bug(true),-EFAULT) : ((v)=*(p),0))
#define array_index_nospec(i,n) (i)
#define snd_opl3_regmap audiomore_opl3_regmap

#ifndef _IOC
#define _IOC(dir,type,nr,size) (((unsigned)(dir)<<30)|((unsigned)(type)<<8)|(nr)|((unsigned)(size)<<16))
#define _IO(t,n) _IOC(0,t,n,0)
#define _IOR(t,n,s) _IOC(2,t,n,sizeof(s))
#define _IOW(t,n,s) _IOC(1,t,n,sizeof(s))
#endif

bool audiomore_poll_at(const char *,unsigned);
#define audiomore_poll() audiomore_poll_at(__func__,__LINE__)
#define __must_check
#define __printf(a,b) __attribute__((format(printf,a,b)))
#define __bitwise
#define __force
#define module_driver(...)
#define SNDRV_PROTOCOL_VERSION(a,b,c) (((a)<<16)|((b)<<8)|(c))
#define _IOWR(t,n,s) _IOC(3,t,n,sizeof(s))
struct device_driver {const char *name;int (*probe)(struct device *),(*remove)(struct device *);};
struct module;
struct work_struct {void (*func)(struct work_struct *);};
struct rw_semaphore {struct kmutex lock;};
typedef spinlock_t rwlock_t;
struct list_head {struct list_head *next,*prev;};
#define INIT_LIST_HEAD(p) do{(p)->next=(p)->prev=(p);}while(0)
#define LIST_HEAD(n) struct list_head n={&n,&n}
#define list_entry(p,t,m) container_of(p,t,m)
#define list_empty(p) ((p)->next==(p))
static inline void list_add(struct list_head *n,struct list_head *h){n->next=h->next;n->prev=h;h->next->prev=n;h->next=n;}
static inline void list_add_tail(struct list_head *n,struct list_head *h){n->prev=h->prev;n->next=h;h->prev->next=n;h->prev=n;}
static inline void list_del(struct list_head *n){n->prev->next=n->next;n->next->prev=n->prev;}
#define list_for_each(p,h) for((p)=(h)->next;(p)!=(h);(p)=(p)->next)
#define list_for_each_safe(p,n,h) for((p)=(h)->next,(n)=(p)->next;(p)!=(h);(p)=(n),(n)=(p)->next)
#define list_for_each_entry(p,h,m) for((p)=list_entry((h)->next,__typeof__(*(p)),m);&(p)->m!=(h);(p)=list_entry((p)->m.next,__typeof__(*(p)),m))
#define list_for_each_entry_safe(p,n,h,m) for((p)=list_entry((h)->next,__typeof__(*(p)),m),(n)=list_entry((p)->m.next,__typeof__(*(p)),m);&(p)->m!=(h);(p)=(n),(n)=list_entry((n)->m.next,__typeof__(*(n)),m))
#define schedule_timeout_interruptible(ms) audiomore_delay((ms)*1000u)
#define signal_pending(p) (audiomore_poll_at(__func__,__LINE__)?0:1)
#define current g_current
#define cpu_to_le16(x) (x)

#define pr_info(...) audiomore_log(__VA_ARGS__)
#define pr_err(...) audiomore_error(__VA_ARGS__)
#define devm_kzalloc(d,n,f) audiomore_alloc(n,true)
#define devm_kcalloc(d,n,s,f) audiomore_array(n,s,true)
#define devm_request_region(d,b,n,s) audiomore_region(b,n)
struct resource *audiomore_region(unsigned long,size_t);
#define snd_ctl_remove(c,k) audiomore_control_remove(c,k)
int audiomore_control_remove(struct snd_card *,struct snd_kcontrol *);

#define module_param(...)
#define swab16(x) __builtin_bswap16(x)
#define cond_resched() kpreempt_point()
#define access_ok(p,n) audiomore_access(p,n)
bool audiomore_access(const void *,size_t);

#define copy_from_iter audiomore_copy_from_iter
size_t audiomore_copy_from_iter(void *,size_t,struct iov_iter *);
#define snd_device_register(c,d) 0
#define mutex_destroy(p) ((void)(p))
#define timer_delete(t) ((t)->pending=false)
#define min_t(t,a,b) min((t)(a),(t)(b))
#define max_t(t,a,b) max((t)(a),(t)(b))
#define time_after(a,b) ((long)((b)-(a))<0)

#define pr_debug(...) ((void)0)
#endif
