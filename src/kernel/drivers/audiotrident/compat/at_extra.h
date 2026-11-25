/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_AT_EXTRA_H
#define CIUKI_AT_EXTRA_H
#include "../../../../../third_party/linux-audiotrident/upstream/include/linux/pci_ids.h"
#define PCI_ANY_ID (-1)
#define PCI_CLASS_MULTIMEDIA_AUDIO 0x0401
#define PCI_DEVICE(v,d) (v),(d),PCI_ANY_ID,PCI_ANY_ID
#define DMA_BIT_MASK(n) ((n)>=32 ? UINT32_MAX : ((1u<<(n))-1u))
#define PAGE_SHIFT 12
#define SNDRV_DMA_TYPE_DEV_SG 2
#define SNDRV_CTL_ELEM_IFACE_CARD 3
#define SNDRV_CTL_ELEM_ACCESS_READWRITE 3
#define SNDRV_CTL_ELEM_ACCESS_INACTIVE 256
#define SNDRV_CTL_ELEM_ACCESS_TLV_READ 16
#define SNDRV_CTL_EVENT_MASK_INFO 2
#define SNDRV_PCM_INFO_SYNC_START 256
#define SNDRV_PCM_FORMAT_S16_LE SNDRV_PCM_FMTBIT_S16_LE
#define SNDRV_PCM_RATE_KNOT 4
#define SNDRV_PCM_RATE_8000 8
#define SNDRV_PCM_RATE_11025 16
#define SNDRV_PCM_RATE_22050 32
#define SNDRV_PCM_RATE_44100 64
#define SNDRV_PCM_HW_PARAM_BUFFER_SIZE 2
#define SNDRV_PCM_HW_PARAM_PERIOD_SIZE 3
#define SNDRV_PCM_HW_PARAM_CHANNELS 4
#define AC97_SCAP_AUDIO 2
#define AC97_EI_SPDIF 4
#define AC97_EI_SDAC 128
#define SNDRV_DEV_CODEC 1
#define snd_pcm_set_sync(s) ((void)(s))
#define snd_pcm_hw_constraint_minmax(...) 0
#define snd_pcm_hw_constraint_integer(...) 0
#define snd_pcm_lib_period_bytes(s) ((s)->runtime->period_size*4u)
#define params_buffer_size(p) ((p)->buffer_bytes/4u)
#define params_period_size(p) ((p)->period_bytes/4u)
#define snd_pcm_format_signed(f) 1
#define snd_pcm_format_physical_width snd_pcm_format_width
#define snd_ctl_get_ioffnum(k,i) ((i)->index)
#define snd_component_add(c,n) 0
#define snd_device_new(c,t,p,o) 0
#define get_device(d) (d)
#define put_device(d) ((void)(d))
struct snd_device { void *device_data; };
struct snd_device_ops { int (*dev_free)(struct snd_device *); };
struct snd_pcm_hw_constraint_ratnum { unsigned num,min,max,step; };
struct snd_ratnum { unsigned num,den_min,den_max,den_step; };
struct snd_pcm_hw_constraint_ratnums { unsigned nrats; const struct snd_ratnum *rats; };
#define snd_pcm_hw_constraint_ratnums(...) 0
struct snd_pci_quirk { unsigned short subvendor,subdevice,subdevice_mask; int value; const char *name; };
#define SND_PCI_QUIRK_ID(v,d) {.subvendor=(v),.subdevice=(d),.subdevice_mask=0xffff}
#define SND_PCI_QUIRK(v,d,n,val) {.subvendor=(v),.subdevice=(d),.subdevice_mask=0xffff,.name=(n),.value=(val)}
const struct snd_pci_quirk *at_quirk(struct pci_dev *,const struct snd_pci_quirk *);
#define snd_pci_quirk_lookup at_quirk
int at_dma_mask(struct device *,u32);
#define dma_set_mask_and_coherent at_dma_mask
void at_config_write(struct pci_dev *,unsigned,u32,unsigned);
#define pci_write_config_byte(p,o,v) at_config_write(p,o,v,1)
#define pci_write_config_dword(p,o,v) at_config_write(p,o,v,4)
struct snd_dma_buffer *at_devm_pages(struct device *,unsigned,size_t);
#define snd_devm_alloc_pages at_devm_pages
#define snd_pcm_sgbuf_get_addr(s,o) ((s)->runtime->dma_addr+(o))
struct list_head { struct list_head *next,*prev; };
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define list_entry(p,t,m) container_of(p,t,m)
#define INIT_LIST_HEAD(h) ((h)->next=(h)->prev=(h))
#define list_for_each(p,h) for((p)=(h)->next;(p)!=(h);(p)=(p)->next)
static inline void list_del(struct list_head *p) {p->prev->next=p->next;p->next->prev=p->prev;}
static inline void list_add(struct list_head *p,struct list_head *prev) {p->next=prev->next;p->prev=prev;prev->next->prev=p;prev->next=p;}
#define ALIGN(x,a) (((x)+((a)-1))&~((a)-1))
#define cpu_relax() __asm__ volatile("pause")
#define time_after(a,b) ((long)((a)-(b))>0)
#define snd_pcm_group_for_each_entry(s,sub) for((s)=(sub);(s);(s)=0)
#define snd_pcm_trigger_done(s,sub) ((void)0)
#define snd_pcm_add_chmap_ctls(...) 0
#define SNDRV_CHMAP_MONO 1
#define SNDRV_CHMAP_RL 5
#define SNDRV_CHMAP_RR 6
struct snd_pcm_chmap_elem { unsigned channels,map[8]; };
int at_rawmidi_new(struct snd_card *,const char *,int,int,int,struct snd_rawmidi **);
#define snd_rawmidi_new at_rawmidi_new
struct snd_ratden { unsigned den,num_min,num_max,num_step; };
struct snd_pcm_hw_constraint_ratdens { unsigned nrats; const struct snd_ratden *rats; };
#define SNDRV_PCM_HW_PARAM_RATE 5
#define snd_pcm_hw_constraint_ratdens(...) 0
#define cond_resched() cpu_relax() /* timer-preemptible native thread; bounded upstream poll */
#define DIV_ROUND_CLOSEST(x,d) (((x)+(d)/2)/(d))
#define SNDRV_PCM_RATE_32000 128
#define SNDRV_PCM_RATE_48000 256
#define SNDRV_PCM_SUBCLASS_GENERIC_MIX 1
#define SNDRV_CTL_ELEM_TYPE_BOOLEAN 4
#define snd_pcm_set_managed_buffer(s,t,d,min,max) ((s)->dma_buffer.dev=(struct snd_dma_device){t,d})
#define snd_mpu401_uart_interrupt(i,p) ((void)0)
#define MPU401_HW_TRID4DWAVE 1
#define MPU401_INFO_INTEGRATED 1
#define MPU401_INFO_IRQ_HOOK 2
#define snd_mpu401_uart_new(...) 0
static inline char *at_strcat(char *d,const char *s) {memcpy(d+strlen(d),s,strlen(s)+1);return d;}
#define strcat at_strcat

int at_rawmidi_transmit(struct snd_rawmidi_substream *,u8 *,unsigned);
#undef snd_rawmidi_transmit
#define snd_rawmidi_transmit at_rawmidi_transmit
#endif
