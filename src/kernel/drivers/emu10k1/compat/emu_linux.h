/* SPDX-License-Identifier: GPL-2.0-only
 * Private Linux/ALSA adapter for the preserved upstream EMU10K1 hardware units.
 * No declarations in this file are part of the native SDK. */
#ifndef CIUKI_EMU_LINUX_LINUX_H
#define CIUKI_EMU_LINUX_LINUX_H
#include <ciuki/kernel.h>
#include <ciuki/audio_backend.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include <ciuki/work.h>
#include "namespace.h"
#undef kmalloc
#undef kzalloc
#define CONFIG_PM_SLEEP 1
#define CONFIG_SND_PROC_FS 1
#define __iomem
#define __user
#define __init
#define __maybe_unused __attribute__((unused))
#define GFP_KERNEL 0
#define GFP_ATOMIC 0
#define HZ 1000
#define jiffies emu_linux_ticks()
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
#define KBUILD_MODNAME "emu_linux"
#define KERN_DEBUG ""
#define KERN_ERR ""
#define KERN_INFO ""
#define dev_dbg(...) ((void)0)
#define dev_info(dev,...) emu_linux_log(__VA_ARGS__)
#define dev_warn(dev,...) emu_linux_log(__VA_ARGS__)
#define dev_err(dev,...) emu_linux_error(__VA_ARGS__)
#define printk(...) emu_linux_log(__VA_ARGS__)
#define snd_BUG_ON(x) emu_linux_bug(!!(x))
#define snd_BUG() ((void)emu_linux_bug(true))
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
#define PCI_VENDOR_ID_CREATIVE 0x1102
#define PCI_ANY_ID (~0u)
#define PCI_VENDOR_ID_INTEL 0x8086
#define PCI_VENDOR_ID_IBM 0x1014
#define PCI_DEVICE_ID_INTEL_82371AB_3 0x7113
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
#define SNDRV_PCM_FMTBIT_S8 2
#define SNDRV_PCM_FMTBIT_U16_LE 4
#define SNDRV_PCM_FMTBIT_U16_BE 16
#define SNDRV_PCM_FMTBIT_S16_BE 32
#define SNDRV_PCM_FMTBIT_U32_LE 64
#define SNDRV_PCM_FMTBIT_U32_BE 256
#define SNDRV_PCM_FMTBIT_S32_BE 512
#define SNDRV_PCM_RATE_8000_48000 0x1ffu
#define SNDRV_PCM_RATE_CONTINUOUS (1u<<30)
#define SNDRV_PCM_HW_PARAM_PERIOD_BYTES 1
#define SNDRV_PCM_POS_XRUN ((snd_pcm_uframes_t)-1)


#define SNDRV_PCM_DEFAULT_CON_SPDIF 0x02000000
#define SNDRV_CTL_ELEM_ACCESS_READ 1
#define SNDRV_CTL_ELEM_IFACE_MIXER 2
#define SNDRV_CTL_ELEM_IFACE_PCM 3
#define SNDRV_CTL_ELEM_TYPE_INTEGER 1
#define SNDRV_CTL_ELEM_TYPE_IEC958 2
#define SNDRV_CTL_EVENT_MASK_VALUE 1
#define SNDRV_CTL_NAME_IEC958(a,b,c) "IEC958 " #c
#define SNDRV_CTL_POWER_D0 0
#define SNDRV_CTL_POWER_D3hot 3
#define SNDRV_RAWMIDI_INFO_DUPLEX 1
#define SNDRV_RAWMIDI_INFO_INPUT 2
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
struct list_head {struct list_head *next,*prev;};
#define INIT_LIST_HEAD(h) ((h)->next=(h)->prev=(h))
static inline void emu_linux_list_add(struct list_head *n,struct list_head *prev,struct list_head *next) {n->prev=prev;n->next=next;prev->next=n;next->prev=n;}
#define list_add(n,h) emu_linux_list_add(n,h,(h)->next)
#define list_add_tail(n,h) emu_linux_list_add(n,(h)->prev,h)
static inline void list_del(struct list_head *n) {n->prev->next=n->next;n->next->prev=n->prev;}
#define list_del_init(n) do{list_del(n);INIT_LIST_HEAD(n);}while(0)
#define list_move_tail(n,h) do{list_del(n);list_add_tail(n,h);}while(0)
#define list_empty(h) ((h)->next==(h))
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define list_entry(p,t,m) container_of(p,t,m)
#define list_first_entry(p,t,m) list_entry((p)->next,t,m)
#define list_for_each(p,h) for((p)=(h)->next;(p)!=(h);(p)=(p)->next)
#define list_for_each_safe(p,n,h) for((p)=(h)->next,(n)=(p)->next;(p)!=(h);(p)=(n),(n)=(p)->next)
#define list_for_each_entry(p,h,m) for((p)=list_entry((h)->next,__typeof__(*(p)),m); &(p)->m!=(h); (p)=list_entry((p)->m.next,__typeof__(*(p)),m))
#define list_for_each_entry_safe(p,n,h,m) for((p)=list_entry((h)->next,__typeof__(*(p)),m),(n)=list_entry((p)->m.next,__typeof__(*(p)),m); &(p)->m!=(h);(p)=(n),(n)=list_entry((n)->m.next,__typeof__(*(n)),m))
struct work_struct {void (*func)(struct work_struct *); struct emu_linux_context *context; bool pending;};
#define INIT_WORK(w,f) do{(w)->func=(f);(w)->context=emu_linux_active;(w)->pending=false;}while(0)
struct emu_linux_context;
struct device { struct emu_linux_context *context; };
struct pci_dev { struct device dev; unsigned irq; u16 vendor,device,subsystem_vendor,subsystem_device; u8 revision; void *driver_data; };
struct pci_device_id { unsigned vendor,device,subvendor,subdevice; unsigned long driver_data; };
struct dev_pm_ops { int (*suspend)(struct device *),(*resume)(struct device *); };
struct pci_driver { const char *name; const struct pci_device_id *id_table; int (*probe)(struct pci_dev *,const struct pci_device_id *); struct { const struct dev_pm_ops *pm; } driver; };
#define DEFINE_SIMPLE_DEV_PM_OPS(name,s,r) const struct dev_pm_ops name __attribute__((unused))={s,r}
#define SIMPLE_DEV_PM_OPS(name,s,r) DEFINE_SIMPLE_DEV_PM_OPS(name,s,r)
#define pm_sleep_ptr(p) ((void *)0)
#define dev_get_drvdata(p) emu_linux_card(p)
struct firmware { size_t size; const u8 *data; };
struct snd_card { void *private_data; struct device *dev; int sync_irq,number; bool shutdown; void (*private_free)(struct snd_card *); char id[16],driver[32],shortname[80],longname[128],mixername[80]; struct list_head controls; };
struct snd_dma_device { int type; struct device *dev; };
struct snd_dma_buffer { struct snd_dma_device dev; u8 *area; dma_addr_t addr; size_t bytes; };
struct snd_pcm_hardware { unsigned info; uint64_t formats; unsigned rates,rate_min,rate_max,channels_min,channels_max,buffer_bytes_max,period_bytes_min,period_bytes_max,periods_min,periods_max,fifo_size; };
struct snd_pcm_control { snd_pcm_uframes_t appl_ptr; };
struct snd_pcm_runtime { struct snd_pcm_control *control; snd_pcm_uframes_t boundary; void *private_data; void (*private_free)(struct snd_pcm_runtime *); struct snd_pcm_hardware hw; unsigned format,channels,rate,periods,frame_bits; unsigned long delay; snd_pcm_uframes_t buffer_size,period_size; u8 *dma_area; dma_addr_t dma_addr; size_t dma_bytes; };
struct snd_pcm;
struct snd_pcm_hw_params { unsigned rate,period_bytes,periods,buffer_bytes,channels,format; };
struct snd_pcm_substream;
struct snd_pcm_ops { int (*open)(struct snd_pcm_substream *),(*close)(struct snd_pcm_substream *),(*hw_params)(struct snd_pcm_substream *,struct snd_pcm_hw_params *),(*hw_free)(struct snd_pcm_substream *),(*prepare)(struct snd_pcm_substream *),(*trigger)(struct snd_pcm_substream *,int),(*ack)(struct snd_pcm_substream *),(*ioctl)(struct snd_pcm_substream *,unsigned,void *); snd_pcm_uframes_t (*pointer)(struct snd_pcm_substream *); };
struct snd_pcm_substream { struct snd_pcm *pcm; struct snd_pcm_runtime *runtime; const struct snd_pcm_ops *ops; int stream; unsigned number; struct snd_dma_buffer dma_buffer; struct snd_pcm_substream *next; };
struct snd_pcm { void *private_data; struct snd_card *card; char name[80]; unsigned device,dev_subclass,info_flags; struct { struct snd_pcm_substream *substream; } streams[2]; };

struct snd_pcm_hw_constraint_list { unsigned count; const unsigned *list; unsigned mask; };
struct snd_ac97;
struct snd_ac97_bus_ops { void (*reset)(struct snd_ac97 *),(*write)(struct snd_ac97 *,u16,u16); u16 (*read)(struct snd_ac97 *,u16); };
struct snd_ac97_bus {bool no_vra; const struct snd_ac97_bus_ops *ops; void *private_data; void (*private_free)(struct snd_ac97_bus *); };
struct snd_ac97_template { void *private_data; void (*private_free)(struct snd_ac97 *); unsigned num,scaps; struct pci_dev *pci; };
struct snd_ac97 { void *private_data; void (*private_free)(struct snd_ac97 *); unsigned num,id,scaps; unsigned ext_id,flags; struct {u32 mask;} rates[8]; struct snd_ac97_bus *bus; u16 regs[64]; };
struct snd_ctl_elem_id { unsigned numid,iface,device,subdevice; char name[44]; unsigned index; };
struct snd_ctl_elem_info { unsigned type,count; union { struct { long min,max; } integer; struct { unsigned items,item; char name[64]; } enumerated; } value; };
struct snd_ctl_elem_value { struct snd_ctl_elem_id id; union { struct { long value[128]; } integer; struct { unsigned item[128]; } enumerated; struct { u8 status[24]; } iec958; } value; };
struct snd_kcontrol { void *private_data; void (*private_free)(struct snd_kcontrol *); unsigned long private_value; struct snd_ctl_elem_id id; struct list_head list; unsigned count; struct {unsigned access;} vd[32]; int (*info)(struct snd_kcontrol *,struct snd_ctl_elem_info *),(*get)(struct snd_kcontrol *,struct snd_ctl_elem_value *),(*put)(struct snd_kcontrol *,struct snd_ctl_elem_value *); union {const unsigned *p;} tlv; };
struct snd_kcontrol_new { unsigned iface,access,count,index,device,subdevice; const char *name; int (*info)(struct snd_kcontrol *,struct snd_ctl_elem_info *),(*get)(struct snd_kcontrol *,struct snd_ctl_elem_value *),(*put)(struct snd_kcontrol *,struct snd_ctl_elem_value *); unsigned long private_value; union { const unsigned *p; } tlv; };
struct snd_rawmidi { void (*private_free)(struct snd_rawmidi *); void *private_data; char name[80]; unsigned device,dev_subclass,info_flags; };
struct snd_rawmidi_substream { struct snd_rawmidi *rmidi; };
struct snd_rawmidi_ops { int (*open)(struct snd_rawmidi_substream *),(*close)(struct snd_rawmidi_substream *); void (*trigger)(struct snd_rawmidi_substream *,int); };
struct snd_opl3 { void (*command)(struct snd_opl3 *,unsigned short,unsigned char); void *private_data; spinlock_t reg_lock; };
typedef long ssize_t;
typedef int64_t loff_t;
struct snd_info_buffer { char *buffer; size_t len,size; int error; };
struct snd_info_entry;
struct file;
struct snd_info_entry_ops { ssize_t (*read)(struct snd_info_entry *,void *,struct file *,char *,size_t,loff_t); };
struct snd_info_entry { void *private_data; unsigned content,size,mode; char name[32]; struct snd_info_entry *next; void (*read)(struct snd_info_entry *,struct snd_info_buffer *); union { const struct snd_info_entry_ops *ops; } c; };
#define SNDRV_INFO_CONTENT_DATA 1
#define OPL3_HW_OPL3_CS4281 1
#define OPL3_RIGHT 0x100
#define snd_card_ro_proc_new emu_linux_proc_ro
#define snd_card_proc_new emu_linux_proc_new
#define snd_iprintf emu_linux_iprintf
#define copy_to_user_fromio(d,s,n) (-EACCES)
#define copy_to_user(d,s,n) (memcpy(d,s,n),0)
struct gameport;

uint32_t emu_linux_readl(const volatile void *);
void emu_linux_writel(uint32_t,volatile void *);
void emu_linux_delay(unsigned us);
unsigned long emu_linux_ticks(void);
void emu_linux_log(const char *,...) __attribute__((format(printf,1,2)));
void emu_linux_error(const char *,...) __attribute__((format(printf,1,2)));
bool emu_linux_bug(bool);
void *emu_linux_alloc(size_t,bool);
void emu_linux_free(void *);
void *emu_linux_array(size_t,size_t,bool);
char *emu_linux_strdup(const char *);
struct snd_card *emu_linux_card(struct device *);
void *emu_linux_map(struct device *,unsigned long,size_t);
int emu_linux_irq(struct device *,unsigned,irqreturn_t (*)(int,void *),unsigned,const char *,void *);
unsigned long emu_linux_resource(struct pci_dev *,unsigned);
void emu_linux_master(struct pci_dev *);
void emu_linux_config_word(struct pci_dev *,unsigned,u16 *);
void emu_linux_config_byte(struct pci_dev *,unsigned,u8 *);
struct pci_dev *emu_linux_pci_get(unsigned,unsigned,struct pci_dev *);
int emu_linux_firmware(const struct firmware **,const char *,struct device *);
int emu_linux_dma_alloc(int,struct device *,size_t,struct snd_dma_buffer *);
void emu_linux_dma_free(struct snd_dma_buffer *);
int emu_linux_pcm_new(struct snd_card *,const char *,int,int,int,struct snd_pcm **);
int emu_linux_ac97_bus(struct snd_card *,int,const struct snd_ac97_bus_ops *,void *,struct snd_ac97_bus **);
int emu_linux_ac97_mixer(struct snd_ac97_bus *,const struct snd_ac97_template *,struct snd_ac97 **);
int emu_linux_control_add(struct snd_card *,struct snd_kcontrol *);
struct snd_kcontrol *emu_linux_control_new(const struct snd_kcontrol_new *,void *);
int emu_linux_card_new(struct device *,int,const char *,void *,size_t,struct snd_card **);

#define readl(p) emu_linux_readl(p)
#define writel(v,p) emu_linux_writel(v,p)
#define udelay(us) emu_linux_delay(us)
#define mdelay(ms) emu_linux_delay((ms)*1000u)
#define msleep(ms) emu_linux_delay((ms)*1000u)
#define schedule_timeout_uninterruptible(ms) emu_linux_delay((ms)*1000u)
#define kmalloc(n,f) emu_linux_alloc(n,false)
#define kzalloc(n,f) emu_linux_alloc(n,true)
#define kcalloc(n,s,f) emu_linux_array(n,s,true)
#define kmalloc_array(n,s,f) emu_linux_array(n,s,false)
#define kstrdup(s,f) emu_linux_strdup(s)
#define vmalloc(n) emu_linux_alloc(n,false)
#define vfree(p) emu_linux_free(p)
#define kfree(p) emu_linux_free((void *)(p))
u16 emu_linux_port_read(unsigned);
void emu_linux_port_write(unsigned,u16);
#define snprintf ksnprintf
#define sprintf(b,...) ksnprintf(b,128,__VA_ARGS__)
static inline char *emu_linux_strcpy(char *d,const char *s) {memcpy(d,s,strlen(s)+1);return d;}
#define strcpy emu_linux_strcpy
#define strcmp(a,b) strncmp(a,b,max(strlen(a),strlen(b))+1)
#define pcim_enable_device(p) 0
#define pci_request_regions(p,n) 0
#define pci_resource_start emu_linux_resource
#define pci_set_master emu_linux_master
#define pci_set_drvdata(p,c) ((p)->driver_data=(c))
#define pci_read_config_word emu_linux_config_word
#define pci_read_config_byte emu_linux_config_byte
#define pci_get_device emu_linux_pci_get
#define pci_dev_put(p) ((void)(p))
#define pci_name(p) "emu_linux"
#define devm_ioremap emu_linux_map
#define devm_request_irq emu_linux_irq
#define devm_kmalloc_array(d,n,s,f) emu_linux_array(n,s,false)
#define request_firmware emu_linux_firmware
#define release_firmware(p) ((void)(p))
#define snd_dma_alloc_pages emu_linux_dma_alloc
#define snd_dma_free_pages emu_linux_dma_free
#define snd_pcm_substream_chip(s) ((s)->pcm->private_data)
#define snd_kcontrol_chip(c) ((c)->private_data)
static inline int snd_pcm_format_width(unsigned f) {return f==2?16:f==10?32:8;}
#define snd_pcm_format_unsigned(f) 0
#define snd_pcm_format_big_endian(f) 0
#define snd_pcm_lib_buffer_bytes(s) ((s)->runtime->dma_bytes)
#define params_rate(p) ((p)->rate)
#define params_period_bytes(p) ((p)->period_bytes)
#define params_periods(p) ((p)->periods)
#define params_buffer_bytes(p) ((p)->buffer_bytes)
#define snd_pcm_new emu_linux_pcm_new
#define snd_ac97_bus(...) emu_linux_ac97_bus(__VA_ARGS__)
#define snd_ac97_mixer emu_linux_ac97_mixer
#define snd_ctl_add emu_linux_control_add
#define snd_ctl_new1 emu_linux_control_new
#define snd_devm_card_new emu_linux_card_new
#define snd_ctl_notify(...) ((void)0)
#define snd_power_change_state(...) ((void)0)

#define snd_pcm_hw_constraint_msbits(...) 0
#define snd_pcm_hw_constraint_list(...) 0
#define snd_pcm_set_managed_buffer_all(...) 0
#define snd_pcm_lib_preallocate_pages_for_all(...) ((void)0)
static inline void snd_pcm_set_ops(struct snd_pcm *p,unsigned s,const struct snd_pcm_ops *o) {for(struct snd_pcm_substream *sub=p->streams[s].substream;sub;sub=sub->next)sub->ops=o;}
#define snd_card_register(c) 0
#define snd_card_free(c) ((void)(c))
#define snd_card_free_on_error(d,e) (e)

static inline int snd_rawmidi_new(struct snd_card *c,const char *n,int d,int o,int i,struct snd_rawmidi **r) {(void)c;(void)n;(void)d;(void)o;(void)i;*r=0;return -ENOTSUP;}
#define snd_rawmidi_set_ops(...) ((void)0)
#define snd_rawmidi_receive(s,b,n) 0
#define snd_rawmidi_transmit(s,b,n) 0
static inline int snd_opl3_new(struct snd_card *c,int h,struct snd_opl3 **r) {(void)c;(void)h;*r=0;return -ENOTSUP;}
#define snd_opl3_init(...) (-ENOTSUP)
#define snd_opl3_hwdep_new(...) (-ENOTSUP)
int emu_linux_iomap_regions(struct pci_dev *);
#define pcim_iomap_regions(p,m,n) emu_linux_iomap_regions(p)
void **emu_linux_iomap_table(struct pci_dev *);
#define pcim_iomap_table emu_linux_iomap_table
static inline void snd_pcm_set_runtime_buffer(struct snd_pcm_substream *s,struct snd_dma_buffer *b) {s->runtime->dma_area=b?b->area:0;s->runtime->dma_addr=b?b->addr:0;s->runtime->dma_bytes=b?b->bytes:0;}

static inline u16 snd_ac97_read(struct snd_ac97 *a,u16 r) {return a->bus->ops->read(a,r);}
static inline void snd_ac97_write(struct snd_ac97 *a,u16 r,u16 v) {a->bus->ops->write(a,r,v);}
static inline void snd_ac97_write_cache(struct snd_ac97 *a,u16 r,u16 v) {snd_ac97_write(a,r,v);a->regs[r/2]=v;}
static inline int snd_ac97_update_bits(struct snd_ac97 *a,u16 r,u16 m,u16 v) {u16 o=snd_ac97_read(a,r);snd_ac97_write_cache(a,r,(o&~m)|(v&m));return (o&m)!=(v&m);}

/* CS46xx uses the complete upstream indirect helper through pcm-indirect.h;
 * CS4281 programs its cyclic buffer directly. */

static inline int snd_ctl_boolean_mono_info(struct snd_kcontrol *c,struct snd_ctl_elem_info *i) {(void)c;i->type=1;i->count=1;i->value.integer.min=0;i->value.integer.max=1;return 0;}

#include "emu_extra.h"
#endif
