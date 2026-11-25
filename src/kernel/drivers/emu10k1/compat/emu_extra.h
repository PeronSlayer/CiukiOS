/* SPDX-License-Identifier: GPL-2.0-only
 * Linux platform types used by the complete EMU10K1 hardware units. */
#ifndef CIUKI_EMU_EXTRA_H
#define CIUKI_EMU_EXTRA_H
typedef unsigned int uint;
typedef uint64_t u64;
typedef uint32_t __u32;
typedef uint16_t __u16;
typedef uint8_t __u8;
typedef int32_t s32;
typedef int8_t s8;
#define PAGE_SHIFT 12
#define GFP_NOWAIT 0
#define __force
#define __packed __attribute__((packed))
#define __aligned(n) __attribute__((aligned(n)))
#define PCI_SUBSYSTEM_VENDOR_ID 0x2c
#define PCI_SUBSYSTEM_ID 0x2e
#define PCI_CLASS_MULTIMEDIA_AUDIO 0x0401
#define DMA_BIT_MASK(n) ((uint64_t)((1ull<<(n))-1))
#define SNDRV_DMA_TYPE_DEV_SG 2
#define SNDRV_PCM_FORMAT_U8 1
#define SNDRV_PCM_FORMAT_S16_LE 2
#define SNDRV_PCM_FORMAT_S32_LE 10
#define SNDRV_PCM_FMTBIT_U8 (1ull<<SNDRV_PCM_FORMAT_U8)
#define SNDRV_PCM_FMTBIT_S16_LE (1ull<<SNDRV_PCM_FORMAT_S16_LE)
#define SNDRV_PCM_FMTBIT_S32_LE (1ull<<SNDRV_PCM_FORMAT_S32_LE)
#define SNDRV_PCM_RATE_48000 (1u<<7)
#define SNDRV_PCM_RATE_96000 (1u<<10)
#define SNDRV_PCM_RATE_192000 (1u<<12)
#define SNDRV_PCM_RATE_KNOT (1u<<31)
#define SNDRV_PCM_HW_PARAM_PERIODS 2
#define SNDRV_PCM_HW_PARAM_CHANNELS 3
#define SNDRV_PCM_HW_PARAM_RATE 4
#define SNDRV_PCM_HW_PARAM_BUFFER_SIZE 5
#define SNDRV_PCM_HW_PARAM_PERIOD_SIZE 6
#define SNDRV_PCM_HW_PARAM_BUFFER_BYTES 7
#define SNDRV_PCM_INFO_NONINTERLEAVED 128
#define SNDRV_PCM_INFO_SYNC_START 256
#define SNDRV_PCM_INFO_JOINT_DUPLEX 512
#define SNDRV_PCM_IOCTL1_SYNC_ID 1
#define SNDRV_CTL_ELEM_TYPE_ENUMERATED 2
#define SNDRV_CTL_ELEM_TYPE_BOOLEAN 3
#define SNDRV_CTL_ELEM_ACCESS_WRITE 2
#define SNDRV_CTL_ELEM_ACCESS_READWRITE 3
#define SNDRV_CTL_ELEM_ACCESS_INACTIVE 4
#define SNDRV_CTL_ELEM_ACCESS_TLV_READ 8
#define SNDRV_CTL_ELEM_ACCESS_TLV_CALLBACK 16
#define SNDRV_CTL_EVENT_MASK_INFO 2
#define SNDRV_CTL_EVENT_MASK_ADD 4
#define SNDRV_CTL_ELEM_ID_NAME_MAXLEN 44
#define SNDRV_RAWMIDI_INFO_OUTPUT 4
#define SNDRV_HWDEP_IFACE_EMU10K1 1
#define SNDRV_TIMER_CLASS_CARD 1
#define SNDRV_TIMER_HW_AUTO 1
#define SNDRV_PROTOCOL_VERSION(a,b,c) (((a)<<16)|((b)<<8)|(c))
#define CAP_SYS_ADMIN 0
#define capable(c) 0
#define array_index_nospec(i,n) ((i)<(n)?(i):0)
#define _IOC(d,t,n,s) (((d)<<30)|((unsigned)(s)<<16)|((t)<<8)|(n))
#define _IOR(t,n,s) _IOC(2,t,n,sizeof(s))
#define _IOW(t,n,s) _IOC(1,t,n,sizeof(s))
#define _IOWR(t,n,s) _IOC(3,t,n,sizeof(s))
#define _IO(t,n) _IOC(0,t,n,0)
#define EPERM 1
#define EFAULT 14
#define ENOSYS 38
#define ERESTARTSYS 512
#define ENOIOCTLCMD 515
#define EOPNOTSUPP 95
#define dev_notice dev_info
#define dev_err_ratelimited dev_err
#define dev_warn_ratelimited dev_warn
#define dev_dbg_ratelimited dev_dbg
#define dev_warn_once dev_warn
#define pr_err(...) emu_linux_error(__VA_ARGS__)
#define pr_debug(...) ((void)0)
#define module_param(...)
#define module_param_named(...)
#define dma_set_mask_and_coherent emu_linux_dma_mask
#define pci_read_config_dword emu_linux_config_dword
#define pci_write_config_dword emu_linux_config_write_dword
#define pci_write_config_word emu_linux_config_write_word
#define devm_kzalloc(d,n,f) emu_linux_alloc(n,true)
#define devm_kcalloc(d,n,s,f) emu_linux_array(n,s,true)
#define kvzalloc(n,f) emu_linux_alloc(n,true)
#define kvfree(p) emu_linux_free(p)
#define vzalloc(n) emu_linux_alloc(n,true)
#define kvmalloc_array(n,s,f) emu_linux_array(n,s,false)
#define memdup_user(p,n) emu_linux_memdup(p,n)
#define kmemdup(p,n,f) emu_linux_memdup(p,n)
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define PTR_ERR(p) ((long)(p))
#define ERR_PTR(e) ((void *)(long)(e))
#define cpu_to_le16(x) ((u16)(x))
#define cpu_to_le64(x) ((u64)(x))
#define le64_to_cpu(x) ((u64)(x))
#define swab32(x) __builtin_bswap32(x)
#define upper_32_bits(x) ((u32)((u64)(x)>>32))
#define ALIGN(x,a) (((x)+((a)-1))&~((a)-1))
#define DIV_ROUND_CLOSEST(x,d) (((x)+(d)/2)/(d))
#define clamp(v,l,h) min(max(v,l),h)
#define clamp_t(t,v,l,h) clamp((t)(v),(t)(l),(t)(h))
#define size_mul(a,b) array_size(a,b)
#define BIT(n) (1ul<<(n))
#define BITS_PER_LONG (sizeof(unsigned long)*8)
#define DECLARE_BITMAP(n,b) unsigned long n[((b)+BITS_PER_LONG-1)/BITS_PER_LONG]
#define set_bit(n,b) ((b)[(n)/BITS_PER_LONG]|=1ul<<((n)%BITS_PER_LONG))
#define clear_bit(n,b) ((b)[(n)/BITS_PER_LONG]&=~(1ul<<((n)%BITS_PER_LONG)))
#define test_bit(n,b) (!!((b)[(n)/BITS_PER_LONG]&(1ul<<((n)%BITS_PER_LONG))))
#define bitmap_zero(b,n) memset(b,0,(((n)+BITS_PER_LONG-1)/BITS_PER_LONG)*sizeof(unsigned long))
#define bitmap_fill(b,n) memset(b,255,(((n)+BITS_PER_LONG-1)/BITS_PER_LONG)*sizeof(unsigned long))
#define bitmap_empty(b,n) emu_linux_bitmap_empty(b,n)
#define get_user(v,p) ((v)=*(p),0)
#define put_user(v,p) (*(p)=(v),0)
#define copy_from_user(d,s,n) (memcpy(d,s,n),0)
#define mutex_lock_interruptible(p) (mutex_lock(p),0)
#define schedule_work emu_linux_work_submit
#define cancel_work_sync emu_linux_work_cancel
#define flush_work(w) ((void)(w))
#define cond_resched() emu_linux_delay(0)
#define schedule_timeout_interruptible(n) (emu_linux_delay((n)*1000u),0)
#define cpu_relax() __asm__ volatile("pause")
#define usleep_range(l,h) emu_linux_delay(l)
#define inb(p) emu_linux_port_in(p,1)
#define inw(p) emu_linux_port_in(p,2)
#define inl(p) emu_linux_port_in(p,4)
#define outb(v,p) emu_linux_port_out(p,v,1)
#define outw(v,p) emu_linux_port_out(p,v,2)
#define outl(v,p) emu_linux_port_out(p,v,4)
#define frames_to_bytes(r,n) ((n)*((r)->frame_bits/8))
#define bytes_to_frames(r,n) ((n)/((r)->frame_bits/8))
#define params_channels(p) ((p)->channels)
#define params_format(p) ((p)->format)
#define params_period_size(p) ((p)->period_bytes/((p)->channels*(snd_pcm_format_width((p)->format)/8))))
#define snd_pcm_lib_period_bytes(s) frames_to_bytes((s)->runtime,(s)->runtime->period_size)
#define snd_pcm_hw_constraint_integer(...) 0
#define snd_pcm_hw_constraint_step(...) 0
#define snd_pcm_hw_constraint_minmax(...) 0
#define snd_pcm_hw_constraint_ratnums(...) 0
#define snd_pcm_hw_constraint_pow2(...) 0
#define snd_pcm_hw_rule_add(...) 0
#define snd_pcm_set_sync_per_card(...) ((void)0)
#define snd_pcm_lib_ioctl(...) (-ENOTTY)
#define snd_pcm_group_for_each_entry(s,sub) for((s)=(sub);(s);(s)=NULL)
#define snd_pcm_trigger_done(...) ((void)0)
#define snd_pcm_lib_malloc_pages emu_linux_pcm_malloc
#define snd_pcm_lib_free_pages emu_linux_pcm_free
#define snd_pcm_sgbuf_get_addr(s,o) ((s)->runtime->dma_addr+(o))
#define snd_pcm_sgbuf_get_ptr(s,o) ((s)->runtime->dma_area+(o))
#define snd_pcm_set_managed_buffer(...) 0
#define snd_pcm_period_elapsed(s) emu_linux_period(s)
#define snd_ctl_find_id_mixer emu_linux_find_control
#define snd_ctl_find_id emu_linux_find_id
#define snd_ctl_remove emu_linux_control_remove
#define snd_ctl_get_ioffidx(c,i) ((i)->index-(c)->id.index)
#define snd_ctl_get_ioff(c,id) snd_ctl_get_ioffidx(c,id)
#define snd_ctl_enum_info emu_linux_enum_info
#define snd_ac97_set_rate(a,r,v) 0
#define snd_ac97_suspend emu_linux_ac97_suspend
#define snd_ac97_resume emu_linux_ac97_resume
struct snd_pcm_hw_constraint_ratnums {unsigned nrats; const void *rats;};
struct snd_ratnum {unsigned num,den_min,den_max,den_step;};
struct snd_pcm_chmap_elem {unsigned channels; unsigned char map[32];};
extern const struct snd_pcm_chmap_elem snd_pcm_std_chmaps[];
#define SNDRV_CHMAP_FL 3
#define SNDRV_CHMAP_FR 4
#define SNDRV_CHMAP_RL 5
#define SNDRV_CHMAP_RR 6
#define SNDRV_CHMAP_FC 7
#define SNDRV_CHMAP_LFE 8
#define SNDRV_CHMAP_SL 9
#define SNDRV_CHMAP_SR 10
#define SNDRV_CHMAP_TYPE_FIXED 1
#define snd_pcm_add_chmap_ctls(...) 0
struct snd_hwdep {void *private_data; char name[80]; unsigned iface,exclusive; struct {int (*open)(struct snd_hwdep *,struct file *); int (*release)(struct snd_hwdep *,struct file *); int (*ioctl)(struct snd_hwdep *,struct file *,unsigned,unsigned long); int (*ioctl_compat)(struct snd_hwdep *,struct file *,unsigned,unsigned long);} ops;};
struct snd_timer_id {int dev_class,dev_sclass,card,device,subdevice;};
struct snd_timer;
struct snd_timer_hardware {unsigned flags,resolution,ticks; int (*start)(struct snd_timer *),(*stop)(struct snd_timer *); unsigned long (*c_resolution)(struct snd_timer *); int (*precise_resolution)(struct snd_timer *,unsigned long *,unsigned long *);};
struct snd_timer {void *private_data; void (*private_free)(struct snd_timer *); char name[80]; struct snd_timer_hardware hw; unsigned sticks;};
struct iommu_domain {unsigned type;};
#define IOMMU_DOMAIN_IDENTITY 0
#define iommu_get_domain_for_dev(d) ((struct iommu_domain *)0)
#define snd_hwdep_new emu_linux_hwdep_new
#define snd_timer_new emu_linux_timer_new
#define snd_timer_interrupt(t,n) ((void)0)
#define AC97_SCAP_NO_SPDIF 2
#define AC97_SCAP_NO_TONE 4
#define AC97_SCAP_NO_STD_PCM 8
#define AC97_HAS_NO_TONE 1
#define AC97_HAS_NO_STD_PCM 2
#define AC97_HAS_NO_REC_GAIN 4
#define AC97_STEREO_MUTES 8
#define AC97_SURROUND_MASTER 0x38
#define AC97_CENTER_LFE_MASTER 0x36
#define AC97_EXTENDED_ID 0x28
#define AC97_EXTENDED_STATUS 0x2a
#define AC97_PCM 0x18
#define AC97_PCM_FRONT_DAC_RATE 0x2c
#define AC97_PCM_LR_ADC_RATE 0x32
#define AC97_PCM_MIC_ADC_RATE 0x34
u32 emu_linux_port_in(unsigned long,unsigned);
void emu_linux_port_out(unsigned long,u32,unsigned);
void emu_linux_config_dword(struct pci_dev *,unsigned,u32 *);
void emu_linux_config_write_dword(struct pci_dev *,unsigned,u32);
void emu_linux_config_write_word(struct pci_dev *,unsigned,u16);
int emu_linux_dma_mask(struct device *,u64);
void *emu_linux_memdup(const void *,size_t);
bool emu_linux_bitmap_empty(const unsigned long *,unsigned);
int emu_linux_pcm_malloc(struct snd_pcm_substream *,size_t);
int emu_linux_pcm_free(struct snd_pcm_substream *);
void emu_linux_period(struct snd_pcm_substream *);
struct snd_kcontrol *emu_linux_find_control(struct snd_card *,const char *);
struct snd_kcontrol *emu_linux_find_id(struct snd_card *,const struct snd_ctl_elem_id *);
int emu_linux_control_remove(struct snd_card *,struct snd_kcontrol *);
int emu_linux_enum_info(struct snd_ctl_elem_info *,unsigned,unsigned,const char *const *);
int emu_linux_hwdep_new(struct snd_card *,const char *,int,struct snd_hwdep **);
int emu_linux_timer_new(struct snd_card *,const char *,struct snd_timer_id *,struct snd_timer **);
void emu_linux_ac97_suspend(struct snd_ac97 *);
void emu_linux_ac97_resume(struct snd_ac97 *);
#define __always_unused __attribute__((unused))
#define mutex_destroy(m) ((void)(m))
#define array3_size(a,b,c) array_size(array_size(a,b),c)
static inline size_t strscpy(char *d,const char *s,size_t n) {size_t l=strlen(s);if(n){size_t c=l<n-1?l:n-1;memcpy(d,s,c);d[c]=0;}return l;}
static inline void snd_ctl_build_ioff(struct snd_ctl_elem_id *i,struct snd_kcontrol *k,unsigned n) {*i=k->id;i->index+=n;}
typedef uint32_t u_int32_t;
#define IRQ_RETVAL(x) (!!(x))
#define fallthrough __attribute__((fallthrough))
#define static_assert(x,...) _Static_assert(x,#x)
#define SNDRV_PCM_SUBCLASS_GENERIC_MIX 1
#define SNDRV_PCM_RATE_11025 (1u<<2)
#define SNDRV_PCM_RATE_12000 (1u<<3)
#define SNDRV_PCM_RATE_22050 (1u<<4)
#define SNDRV_PCM_RATE_24000 (1u<<5)
#define SNDRV_PCM_RATE_44100 (1u<<6)
#define SNDRV_PCM_RATE_8000_96000 0x7ffu
#define snd_pcm_hw_rule_noresample(...) 0
#define snd_pcm_rate_to_rate_bit(r) SNDRV_PCM_RATE_48000
#define mutex_is_locked(m) ((m)->lock.owner!=NULL)
#define TLV_DB_GAIN_MUTE (-9999999)
#define DECLARE_TLV_DB_LINEAR(n,l,h) unsigned n[]={2,8,(unsigned)(l),(h)}
#define snd_timer_chip(t) ((t)->private_data)
#define snd_card_rw_proc_new(c,n,d,r,w) emu_linux_proc_ro(c,n,d,r)
#define snd_info_get_line(...) 1
#define sscanf(...) 0
#define snd_devm_alloc_pages emu_linux_devm_dma
struct snd_dma_buffer *emu_linux_devm_dma(struct device *,int,size_t);
#define SNDRV_PCM_RATE_8000 1
#define SNDRV_TIMER_SCLASS_NONE 0
#define AC97_REC_SEL 0x1a
#define AC97_GENERAL_PURPOSE 0x20
#define AC97_HEADPHONE 4
#define snd_pcm_lib_preallocate_pages(...) ((void)0)
#define snd_device_free(c,p) emu_linux_free(p)
#define snd_ctl_remove_id emu_linux_control_remove_id
#define snd_ctl_rename(c,k,n) strscpy((k)->id.name,n,sizeof((k)->id.name))
static inline int snd_ac97_update(struct snd_ac97 *a,u16 r,u16 v) {return snd_ac97_update_bits(a,r,0xffff,v);}
int emu_linux_control_remove_id(struct snd_card *,const struct snd_ctl_elem_id *);
bool emu_linux_work_submit(struct work_struct *);
void emu_linux_work_cancel(struct work_struct *);
/* Private registration records for the optional upstream driver units. */
#define __must_check __attribute__((warn_unused_result))
#define S_IFREG 0100000
#define MIDI_CTL_E1_REVERB_DEPTH 91
#define MIDI_CTL_E3_CHORUS_DEPTH 93
#define snd_emux_new emu_linux_emux_new
#define snd_emux_register emu_linux_emux_register
#define snd_emux_free emu_linux_emux_free
#define module_driver(...)
struct module;
struct snd_seq_event;
struct timer_list { unsigned long expires; };
struct device_driver { const char *name; int (*probe)(struct device *),(*remove)(struct device *); };
struct snd_emux;
struct snd_seq_device;
int emu_linux_emux_new(struct snd_emux **);
int emu_linux_emux_register(struct snd_emux *,struct snd_card *,int,char *);
int emu_linux_emux_free(struct snd_emux *);
int emu_linux_proc_new(struct snd_card *,const char *,struct snd_info_entry **);
int emu_linux_proc_ro(struct snd_card *,const char *,void *,void (*)(struct snd_info_entry *,struct snd_info_buffer *));
void emu_linux_iprintf(struct snd_info_buffer *,const char *,...) __attribute__((format(printf,2,3)));
#endif
