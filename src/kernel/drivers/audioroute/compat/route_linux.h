/* SPDX-License-Identifier: GPL-2.0-only
 * Private Linux/ALSA services for the complete v6.12 Intel and VIA units.
 * No declarations in this file are part of the native SDK. */
#ifndef CIUKI_AUDIOROUTE_LINUX_H
#define CIUKI_AUDIOROUTE_LINUX_H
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
#define GFP_ATOMIC 0
#define HZ 1000
#define jiffies audioroute_ticks()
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
#define module_pci_driver(x) const struct pci_driver *audioroute_driver_##x(void) {return &(x);}
#define EXPORT_SYMBOL(...)
#define EXPORT_SYMBOL_GPL(...)
#define THIS_MODULE ((void *)0)
#define KBUILD_MODNAME "audioroute"
#define KERN_DEBUG ""
#define KERN_ERR ""
#define KERN_INFO ""
#define dev_dbg(...) ((void)0)
#define dev_info(dev,...) audioroute_log(__VA_ARGS__)
#define dev_warn(dev,...) audioroute_log(__VA_ARGS__)
#define dev_err(dev,...) audioroute_error(__VA_ARGS__)
#define printk(...) audioroute_log(__VA_ARGS__)
#define snd_BUG_ON(x) audioroute_bug(!!(x))
#define snd_BUG() ((void)audioroute_bug(true))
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
#include "../../../../../third_party/linux-audioroute/upstream/include/linux/pci_ids.h"
#define PCI_SUBSYSTEM_VENDOR_ID 0x2c
#define PCI_SUBSYSTEM_ID 0x2e
#define PCI_VDEVICE(v,d) .vendor=PCI_VENDOR_ID_##v,.device=(d),.subvendor=~0u,.subdevice=~0u,.class=0,.class_mask=0
#define SNDRV_CARDS 1
#define SNDRV_DEFAULT_IDX {0}
#define SNDRV_DEFAULT_STR {0}
#define SNDRV_DEFAULT_ENABLE_PNP {true}
#define SNDRV_DMA_TYPE_DEV 2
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
#define SNDRV_PCM_FMTBIT_U8 (1ull<<1)
#define SNDRV_PCM_FMTBIT_S8 (1ull<<0)
#define SNDRV_PCM_FMTBIT_U16_LE (1ull<<4)
#define SNDRV_PCM_FMTBIT_S16_LE (1ull<<2)
#define SNDRV_PCM_FMTBIT_U16_BE (1ull<<5)
#define SNDRV_PCM_FMTBIT_S16_BE (1ull<<3)
#define SNDRV_PCM_FMTBIT_U32_LE (1ull<<12)
#define SNDRV_PCM_FMTBIT_S32_LE (1ull<<10)
#define SNDRV_PCM_FMTBIT_U32_BE (1ull<<13)
#define SNDRV_PCM_FMTBIT_S32_BE (1ull<<11)
#define SNDRV_PCM_RATE_8000_48000 0x1feu
#define SNDRV_PCM_RATE_CONTINUOUS (1u<<30)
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
struct audioroute_context;
struct device { struct audioroute_context *context; void *platform_data; };
struct pci_dev { struct device dev; unsigned irq; u16 vendor,device,subsystem_vendor,subsystem_device; u8 revision; u32 class; void *driver_data; };
struct pci_device_id { unsigned vendor,device,subvendor,subdevice,class,class_mask; unsigned long driver_data; };
struct dev_pm_ops { int (*suspend)(struct device *),(*resume)(struct device *); };
struct pci_driver { const char *name; const struct pci_device_id *id_table; int (*probe)(struct pci_dev *,const struct pci_device_id *); struct { const struct dev_pm_ops *pm; } driver; };
#define DEFINE_SIMPLE_DEV_PM_OPS(name,s,r) const struct dev_pm_ops name __attribute__((unused))={s,r}
#define SIMPLE_DEV_PM_OPS(name,s,r) DEFINE_SIMPLE_DEV_PM_OPS(name,s,r)
#define pm_sleep_ptr(p) ((void *)0)
#define dev_get_drvdata(p) audioroute_card(p)
struct firmware { size_t size; const u8 *data; };
struct snd_card { unsigned power_state; void *private_data; struct device *dev; int sync_irq; void (*private_free)(struct snd_card *); char driver[32],shortname[80],longname[128],mixername[80]; };
struct snd_dma_buffer { u8 *area; dma_addr_t addr; size_t bytes; };
struct snd_pcm_hardware { unsigned info; uint64_t formats; unsigned rates,rate_min,rate_max,channels_min,channels_max,buffer_bytes_max,period_bytes_min,period_bytes_max,periods_min,periods_max,fifo_size; };
struct snd_pcm_control { snd_pcm_uframes_t appl_ptr; };
struct snd_pcm_runtime { struct snd_pcm_control *control; snd_pcm_uframes_t boundary; void *private_data; void (*private_free)(struct snd_pcm_runtime *); struct snd_pcm_hardware hw; unsigned format,channels,rate,periods,sample_bits; snd_pcm_uframes_t buffer_size,period_size; u8 *dma_area; dma_addr_t dma_addr; size_t dma_bytes; };
struct snd_pcm;
struct snd_pcm_hw_params { unsigned rate,period_bytes,periods,buffer_bytes,channels; };
struct snd_pcm_substream;
struct snd_pcm_ops { int (*open)(struct snd_pcm_substream *),(*close)(struct snd_pcm_substream *),(*hw_params)(struct snd_pcm_substream *,struct snd_pcm_hw_params *),(*hw_free)(struct snd_pcm_substream *),(*prepare)(struct snd_pcm_substream *),(*trigger)(struct snd_pcm_substream *,int),(*ack)(struct snd_pcm_substream *); snd_pcm_uframes_t (*pointer)(struct snd_pcm_substream *); };
struct snd_pcm_substream { struct snd_pcm *pcm; struct snd_pcm_runtime *runtime; const struct snd_pcm_ops *ops; int stream; unsigned number; struct snd_pcm_substream *next; struct snd_dma_buffer dma_buffer; };
struct snd_pcm { unsigned device,buffer_type; size_t buffer_min,buffer_max; void *private_data; struct snd_card *card; char name[80]; unsigned info_flags; struct { struct snd_pcm_substream *substream; } streams[2]; };

struct snd_pcm_hw_constraint_list { unsigned count; const unsigned *list; unsigned mask; };
struct snd_ctl_elem_id { unsigned iface,device,index,subdevice; char name[48]; };
struct snd_ctl_elem_info { unsigned type,count; union { struct { long min,max; } integer; struct { unsigned items,item; char name[64]; } enumerated; } value; };
struct snd_ctl_elem_value { union { struct { long value[8]; } integer; struct { u8 status[24]; } iec958; struct { unsigned item[8]; } enumerated; } value; };
struct snd_kcontrol { const struct snd_kcontrol_new *ops; unsigned count; struct { unsigned access; } vd[1]; void *private_data; unsigned long private_value; struct snd_ctl_elem_id id; };
struct snd_kcontrol_new { unsigned iface,access,count,index,device; const char *name; int (*info)(struct snd_kcontrol *,struct snd_ctl_elem_info *),(*get)(struct snd_kcontrol *,struct snd_ctl_elem_value *),(*put)(struct snd_kcontrol *,struct snd_ctl_elem_value *); unsigned long private_value; union { const unsigned *p; } tlv; };
struct snd_rawmidi { void *private_data; char name[80]; unsigned info_flags; };
struct snd_rawmidi_substream { struct snd_rawmidi *rmidi; };
struct snd_rawmidi_ops { int (*open)(struct snd_rawmidi_substream *),(*close)(struct snd_rawmidi_substream *); void (*trigger)(struct snd_rawmidi_substream *,int); };
struct snd_opl3 { void (*command)(struct snd_opl3 *,unsigned short,unsigned char); void *private_data; spinlock_t reg_lock; };
typedef long ssize_t;
typedef int64_t loff_t;
struct snd_info_buffer;
struct snd_info_entry;
struct file;
struct snd_info_entry_ops { ssize_t (*read)(struct snd_info_entry *,void *,struct file *,char *,size_t,loff_t); };
struct snd_info_entry { void *private_data; unsigned content,size; union { const struct snd_info_entry_ops *ops; } c; };
#define SNDRV_INFO_CONTENT_DATA 1
#define OPL3_HW_OPL3_CS4281 1
#define OPL3_RIGHT 0x100
#define snd_card_ro_proc_new(...) ((void)0)
#define snd_card_proc_new(...) (-ENOTSUP)
#define snd_iprintf(...) ((void)0)
#define copy_to_user_fromio(d,s,n) (-EACCES)
#define copy_to_user(d,s,n) (memcpy(d,s,n),0)
struct gameport;

#include "ac97_api.h"
void audioroute_delay(unsigned us);
unsigned long audioroute_ticks(void);
void audioroute_log(const char *,...) __attribute__((format(printf,1,2)));
void audioroute_error(const char *,...) __attribute__((format(printf,1,2)));
bool audioroute_bug(bool);
void *audioroute_alloc(size_t,bool);
void audioroute_free(void *);
void *audioroute_array(size_t,size_t,bool);
struct snd_card *audioroute_card(struct device *);
int audioroute_irq(struct device *,unsigned,irqreturn_t (*)(int,void *),unsigned,const char *,void *);
unsigned long audioroute_resource(struct pci_dev *,unsigned);
void audioroute_master(struct pci_dev *);
void audioroute_config_word(struct pci_dev *,unsigned,u16 *);
void audioroute_config_byte(struct pci_dev *,unsigned,u8 *);
struct pci_dev *audioroute_pci_get(unsigned,unsigned,struct pci_dev *);
int audioroute_dma_alloc(int,struct device *,size_t,struct snd_dma_buffer *);
void audioroute_dma_free(struct snd_dma_buffer *);
int audioroute_pcm_new(struct snd_card *,const char *,int,int,int,struct snd_pcm **);
int audioroute_control_add(struct snd_card *,struct snd_kcontrol *);
struct snd_kcontrol *audioroute_control_new(const struct snd_kcontrol_new *,void *);
int audioroute_card_new(struct device *,int,const char *,void *,size_t,struct snd_card **);

#define udelay(us) audioroute_delay(us)
#define mdelay(ms) audioroute_delay((ms)*1000u)
#define msleep(ms) audioroute_delay((ms)*1000u)
#define schedule_timeout_uninterruptible(ms) audioroute_delay((ms)*1000u)
#define kmalloc(n,f) audioroute_alloc(n,false)
#define kzalloc(n,f) audioroute_alloc(n,true)
#define kcalloc(n,s,f) audioroute_array(n,s,true)
#define kmalloc_array(n,s,f) audioroute_array(n,s,false)
#define kstrdup(s,f) audioroute_strdup(s)
#define vmalloc(n) audioroute_alloc(n,false)
#define vfree(p) audioroute_free(p)
#define kfree(p) audioroute_free(p)
#define snprintf ksnprintf
#define sprintf(b,...) ksnprintf(b,sizeof(b),__VA_ARGS__)
static inline char *audioroute_strcpy(char *d,const char *s) {memcpy(d,s,strlen(s)+1);return d;}
#define strcpy audioroute_strcpy
#define strcmp(a,b) strncmp(a,b,max(strlen(a),strlen(b))+1)
#define pcim_enable_device audioroute_enable
#define pci_request_regions audioroute_regions
#define pci_resource_start audioroute_resource
#define pci_set_master audioroute_master
#define pci_set_drvdata(p,c) ((p)->driver_data=(c))
#define pci_read_config_word audioroute_config_word
#define pci_read_config_byte audioroute_config_byte
#define pci_get_device audioroute_pci_get
#define pci_dev_put(p) ((void)(p))
#define pci_name(p) "audioroute"
#define devm_request_irq audioroute_irq
#define devm_kmalloc_array(d,n,s,f) audioroute_array(n,s,false)
#define snd_dma_alloc_pages audioroute_dma_alloc
#define snd_dma_free_pages audioroute_dma_free
#define snd_pcm_substream_chip(s) ((s)->pcm->private_data)
#define snd_kcontrol_chip(c) ((c)->private_data)
static inline int snd_pcm_format_width(unsigned f) {return f==2?16:f==10?32:8;}
#define snd_pcm_format_unsigned(f) 0
#define snd_pcm_format_big_endian(f) 0
#define snd_pcm_lib_buffer_bytes(s) ((s)->runtime->buffer_size*4u)
#define params_rate(p) ((p)->rate)
#define params_period_bytes(p) ((p)->period_bytes)
#define params_periods(p) ((p)->periods)
#define params_buffer_bytes(p) ((p)->buffer_bytes)
#define snd_pcm_new audioroute_pcm_new


#define snd_ctl_add audioroute_control_add
#define snd_ctl_new1 audioroute_control_new
#define snd_devm_card_new audioroute_card_new
#define snd_ctl_notify(c,m,i) audioroute_notify(c,m,i)
#define snd_power_change_state(c,s) ((c)->power_state=(s))
#define snd_pcm_period_elapsed audioroute_period_elapsed
#define snd_pcm_hw_constraint_msbits audioroute_msbits
#define snd_pcm_hw_constraint_list(...) audioroute_constraint_list(__VA_ARGS__)
#define snd_pcm_set_managed_buffer_all audioroute_managed_buffer
#define snd_pcm_set_ops audioroute_set_ops
#define snd_card_register audioroute_register
#define snd_card_free(c) audioroute_disconnect(c)
#define snd_card_free_on_error(d,e) (e)
#define snd_ctl_find_id_mixer audioroute_find_control
static inline void snd_pcm_set_runtime_buffer(struct snd_pcm_substream *s,struct snd_dma_buffer *b) {s->runtime->dma_area=b?b->area:0;s->runtime->dma_addr=b?b->addr:0;s->runtime->dma_bytes=b?b->bytes:0;}
int audioroute_pcm_free(struct snd_pcm_substream *);
#define snd_pcm_lib_free_pages audioroute_pcm_free
int audioroute_pcm_malloc(struct snd_pcm_substream *,size_t);
#define snd_pcm_lib_malloc_pages audioroute_pcm_malloc

static inline int snd_ctl_boolean_mono_info(struct snd_kcontrol *c,struct snd_ctl_elem_info *i) {(void)c;i->type=1;i->count=1;i->value.integer.min=0;i->value.integer.max=1;return 0;}
/* Whole-source services. All hardware accesses remain behind the owner. */
#define __always_unused __attribute__((unused))
#define module_param(...)
#define module_param_hw(...)
#define SNDRV_DEFAULT_IDX1 0
#define SNDRV_DEFAULT_STR1 ((char *)0)
#define SNDRV_PCM_FORMAT_S16_LE 2
#define SNDRV_PCM_FORMAT_S32_LE 10
#define SNDRV_PCM_RATE_48000 (1u<<7)
#define SNDRV_PCM_RATE_8000_96000 0x7ffu
#define SNDRV_PCM_RATE_KNOT (1u<<31)
#define SNDRV_PCM_HW_PARAM_PERIODS 2
#define SNDRV_PCM_HW_PARAM_CHANNELS 3
#define SNDRV_CTL_ELEM_ACCESS_READWRITE 3
#define SNDRV_CTL_ELEM_ACCESS_TLV_READ (1u<<4)
#define SNDRV_CTL_ELEM_ACCESS_INACTIVE (1u<<8)
#define SNDRV_CTL_EVENT_MASK_INFO (1u<<1)
#define IRQ_RETVAL(x) (!!(x))
#define PAGE_ALIGN(n) (((n)+4095u)&~4095u)
#define msecs_to_jiffies(n) (n)
#define time_before(a,b) ((long)((a)-(b))<0)
#define SND_PCI_QUIRK(v,d,n,val) {.subvendor=(v),.subdevice=(d),.subdevice_mask=0xffff,.value=(val),.name=(n)}
#define SND_PCI_QUIRK_VENDOR(v,n,val) {.subvendor=(v),.value=(val),.name=(n)}
#define SND_PCI_QUIRK_ID(v,d) {.subvendor=(v),.subdevice=(d),.subdevice_mask=0xffff}
#define snd_pci_quirk_name(q) ((q)->name ? (q)->name : "")
struct snd_pci_quirk { u16 subvendor,subdevice,subdevice_mask; int value; const char *name; };
const struct snd_pci_quirk *audioroute_quirk(struct pci_dev *,const struct snd_pci_quirk *);
#define snd_pci_quirk_lookup audioroute_quirk
u32 audioroute_port_read(unsigned long,unsigned);
void audioroute_port_write(unsigned long,u32,unsigned);
#undef inb
#undef inw
#undef inl
#undef outb
#undef outw
#undef outl
#define inb(p) audioroute_port_read(p,1)
#define inw(p) audioroute_port_read(p,2)
#define inl(p) audioroute_port_read(p,4)
#define outb(v,p) audioroute_port_write(p,v,1)
#define outw(v,p) audioroute_port_write(p,v,2)
#define outl(v,p) audioroute_port_write(p,v,4)
void audioroute_config_write(struct pci_dev *,unsigned,u32,unsigned);
#define pci_write_config_byte(p,o,v) audioroute_config_write(p,o,v,1)
#define pci_write_config_word(p,o,v) audioroute_config_write(p,o,v,2)
#define pci_write_config_dword(p,o,v) audioroute_config_write(p,o,v,4)
static inline dma_addr_t snd_pcm_sgbuf_get_addr(struct snd_pcm_substream *s,unsigned n) {return s->runtime->dma_addr+n;}
static inline unsigned snd_pcm_sgbuf_get_chunk_size(struct snd_pcm_substream *s,unsigned n,unsigned z) {(void)s;return min(z,4096-(n&4095));}
int audioroute_constraint_integer(struct snd_pcm_runtime *,unsigned);
int audioroute_noresample(struct snd_pcm_runtime *,unsigned);
void audioroute_limit_rates(struct snd_pcm_runtime *);
#define snd_pcm_hw_constraint_integer audioroute_constraint_integer
#define snd_pcm_hw_rule_noresample audioroute_noresample
#define snd_pcm_limit_hw_rates audioroute_limit_rates
#define MPU401_HW_VIA686A 1
#define MPU401_INFO_INTEGRATED 1
#define MPU401_INFO_IRQ_HOOK 2
struct resource *audioroute_request_region(struct device *,unsigned long,size_t,const char *);
int audioroute_mpu_new(struct snd_card *,int,int,unsigned long,unsigned,int,struct snd_rawmidi **);
irqreturn_t audioroute_mpu_interrupt(int,void *);
#define devm_request_region audioroute_request_region
#define snd_mpu401_uart_new audioroute_mpu_new
#define snd_mpu401_uart_interrupt audioroute_mpu_interrupt
struct snd_pcm_chmap { unsigned channel_mask; };
#define snd_pcm_std_chmaps ((const void *)0)
#define snd_pcm_alt_chmaps ((const void *)0)
#define SND_PCM_CHMAP_MASK_2468 0x154u
int audioroute_chmap(struct snd_pcm *,int,const void *,int,int,struct snd_pcm_chmap **);
#define snd_pcm_add_chmap_ctls audioroute_chmap
int audioroute_enum_info(struct snd_ctl_elem_info *,unsigned,unsigned,const char *const *);
#define snd_ctl_enum_info audioroute_enum_info

#define fallthrough __attribute__((fallthrough))
#define params_channels(p) ((p)->channels)
#define snd_pcm_lib_period_bytes(s) frames_to_bytes((s)->runtime,(s)->runtime->period_size)
#define to_pci_dev(d) ((struct pci_dev *)((char *)(d)-offsetof(struct pci_dev,dev)))
#define IORESOURCE_MEM 0x200u
#define SNDRV_DMA_TYPE_DEV_WC 5
#define SNDRV_DMA_TYPE_DEV_SG 3
#define ioread8(p) audioroute_ioread(p,1)
#define ioread16(p) audioroute_ioread(p,2)
#define ioread32(p) audioroute_ioread(p,4)
#define iowrite8(v,p) audioroute_iowrite(p,v,1)
#define iowrite16(v,p) audioroute_iowrite(p,v,2)
#define iowrite32(v,p) audioroute_iowrite(p,v,4)
u32 audioroute_ioread(const volatile void *,unsigned);
int audioroute_wait8(const volatile void *,u8,u8);
void audioroute_iowrite(volatile void *,u32,unsigned);
void audioroute_config_dword(struct pci_dev *,unsigned,u32 *);
#define pci_read_config_dword audioroute_config_dword
int audioroute_request_irq(unsigned,irqreturn_t (*)(int,void *),unsigned,const char *,void *);
void audioroute_free_irq(unsigned,void *);
#define request_irq audioroute_request_irq
#define free_irq audioroute_free_irq
void audioroute_disconnect(struct snd_card *);
#define snd_card_disconnect audioroute_disconnect
typedef int64_t ktime_t;
#define ktime_get() ((ktime_t)audioroute_ticks()*1000000)
#define ktime_us_delta(a,b) (((a)-(b))/1000)
void *audioroute_iomap(struct pci_dev *,unsigned,size_t);
unsigned audioroute_resource_flags(struct pci_dev *,unsigned);
struct snd_dma_buffer *audioroute_devm_pages(struct device *,int,size_t);
#define pcim_iomap audioroute_iomap
#define pci_resource_flags audioroute_resource_flags
#define snd_devm_alloc_pages audioroute_devm_pages

int audioroute_enable(struct pci_dev *);
int audioroute_regions(struct pci_dev *,const char *);
void audioroute_set_ops(struct snd_pcm *,int,const struct snd_pcm_ops *);
void audioroute_notify(struct snd_card *,unsigned,const struct snd_ctl_elem_id *);
void audioroute_period_elapsed(struct snd_pcm_substream *);
int audioroute_msbits(struct snd_pcm_runtime *,unsigned,unsigned,unsigned);
int audioroute_constraint_list(struct snd_pcm_runtime *,unsigned,unsigned,const struct snd_pcm_hw_constraint_list *);
void audioroute_managed_buffer(struct snd_pcm *,int,struct device *,size_t,size_t);
int audioroute_register(struct snd_card *);
struct snd_kcontrol *audioroute_find_control(struct snd_card *,const char *);
#endif
