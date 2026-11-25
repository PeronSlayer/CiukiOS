/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_AUDIOMORE_PNP_LINUX_H
#define CIUKI_AUDIOMORE_PNP_LINUX_H
#include "am_linux.h"
#define __initdata
#define __setup(...)
#define device_initcall(...)
#define module_param(...)
#define DEFINE_MUTEX(n) struct mutex n
#define DEFINE_SPINLOCK(n) spinlock_t n
#define KERN_ERR ""
#define IORESOURCE_IRQ 0x400
#define IORESOURCE_DMA 0x800
#define IORESOURCE_DISABLED 0x10000
#define IORESOURCE_IRQ_HIGHEDGE 1
#define IORESOURCE_IO_16BIT_ADDR 1
#define IORESOURCE_IO_FIXED 2
#define PNP_CONFIGURABLE 1
#define PNP_READ 2
#define PNP_WRITE 4
#define PNP_DISABLE 8
#define PNP_RES_PRIORITY_ACCEPTABLE 1
#define DEVICE_COUNT_COMPATIBLE 4
#define PNP_IRQ_NR 256


typedef uint32_t resource_size_t;
typedef struct {unsigned long bits[PNP_IRQ_NR/(8*sizeof(unsigned long))];} pnp_irq_mask_t;

struct pnp_protocol;
struct pnp_card;
struct pnp_option {unsigned type,set,min,max,align,size,mask,flags;};
struct pnp_dev {struct device dev;struct pnp_card *card;struct pnp_dev *next;char name[80],ids[5][8];unsigned number,capabilities,active,num_dependent_sets,id_count,noptions;struct resource io[8],mem[4],irq[2],dma[2];unsigned counts[4];struct pnp_option options[64];};
struct pnp_card {struct device dev;struct pnp_protocol *protocol;struct pnp_card *next;struct pnp_dev *first;struct list_head devices;unsigned number,serial,pnpver,productver,checksum;char name[80],id[8];};
struct pnp_protocol {const char *name;int (*get)(struct pnp_dev *),(*set)(struct pnp_dev *),(*disable)(struct pnp_dev *);};
extern struct pnp_card *audiomore_pnp_cards;
extern struct pnp_protocol isapnp_protocol;
#define pnp_for_each_card(c) for((c)=audiomore_pnp_cards;(c);(c)=(c)->next)
#define protocol_for_each_card(p,c) pnp_for_each_card(c)
#define card_for_each_dev(c,d) for((d)=(c)->first;(d);(d)=(d)->next)
#define pnp_dbg(...) ((void)0)
#define bitmap_zero(b,n) memset(b,0,((n)+7)/8)
#define bitmap_copy(d,s,n) memcpy(d,s,((n)+7)/8)
#define isapnp_proc_init() 0
#define get_option(s,v) 0
#define printk(...) audiomore_log(__VA_ARGS__)
#define pnp_resource_enabled(r) ((r) && !((r)->flags&IORESOURCE_DISABLED))
#define pnp_eisa_id_to_string audiomore_pnp_id_string
#define pnp_alloc_card audiomore_pnp_alloc_card
#define pnp_alloc_dev audiomore_pnp_alloc_dev
#define pnp_add_card audiomore_pnp_add_card
#define pnp_add_card_device audiomore_pnp_add_card_device
#define pnp_init_resources audiomore_pnp_init_resources
#define pnp_add_id audiomore_pnp_add_id
#define pnp_register_protocol audiomore_pnp_register_protocol
#define pnp_register_irq_resource audiomore_pnp_register_irq_resource
#define pnp_register_dma_resource audiomore_pnp_register_dma_resource
#define pnp_register_port_resource audiomore_pnp_register_port_resource
#define pnp_register_mem_resource audiomore_pnp_register_mem_resource
#define pnp_add_io_resource audiomore_pnp_add_io_resource
#define pnp_add_mem_resource audiomore_pnp_add_mem_resource
#define pnp_add_irq_resource audiomore_pnp_add_irq_resource
#define pnp_add_dma_resource audiomore_pnp_add_dma_resource
#define pnp_get_resource audiomore_pnp_get_resource
#define pnp_new_dependent_set audiomore_pnp_new_dependent_set
#define isapnp_protocol audiomore_isapnp_protocol
#define isapnp_present audiomore_isapnp_present
#define isapnp_cfg_begin audiomore_isapnp_cfg_begin
#define isapnp_cfg_end audiomore_isapnp_cfg_end
#define isapnp_read_byte audiomore_isapnp_read_byte
#define isapnp_write_byte audiomore_isapnp_write_byte
#define isapnp_disable audiomore_isapnp_disable
#undef inb
#undef outb
#undef udelay
#undef mdelay
#define inb(p) audiomore_pnp_in(p)
#define outb(v,p) audiomore_pnp_out(p,v)
#define udelay(n) audiomore_pnp_delay(n)
#define mdelay(n) audiomore_pnp_delay((n)*1000u)
#undef request_region
#define request_region(b,s,n) audiomore_pnp_claim(b,s)
#define release_region(b,s) audiomore_pnp_unclaim(b,s)
bool audiomore_pnp_failed(void);
void audiomore_pnp_malformed(void);
bool audiomore_pnp_bytes(int);
unsigned char audiomore_pnp_in(unsigned);
void audiomore_pnp_out(unsigned,unsigned char);
void audiomore_pnp_delay(unsigned);
struct resource *audiomore_pnp_claim(unsigned,unsigned);
void audiomore_pnp_unclaim(unsigned,unsigned);
void pnp_eisa_id_to_string(u32,char *);
struct pnp_card *pnp_alloc_card(struct pnp_protocol *,int,char *);
struct pnp_dev *pnp_alloc_dev(struct pnp_protocol *,int,const char *);
int pnp_add_card(struct pnp_card *);
int pnp_add_card_device(struct pnp_card *,struct pnp_dev *);
void pnp_init_resources(struct pnp_dev *);
void pnp_add_id(struct pnp_dev *,const char *);
int pnp_register_protocol(struct pnp_protocol *);
int pnp_register_irq_resource(struct pnp_dev *,unsigned,pnp_irq_mask_t *,unsigned char);
int pnp_register_dma_resource(struct pnp_dev *,unsigned,unsigned char,unsigned char);
int pnp_register_port_resource(struct pnp_dev *,unsigned,resource_size_t,resource_size_t,resource_size_t,resource_size_t,unsigned char);
int pnp_register_mem_resource(struct pnp_dev *,unsigned,resource_size_t,resource_size_t,resource_size_t,resource_size_t,unsigned char);
void pnp_add_io_resource(struct pnp_dev *,resource_size_t,resource_size_t,unsigned);
void pnp_add_mem_resource(struct pnp_dev *,resource_size_t,resource_size_t,unsigned);
void pnp_add_irq_resource(struct pnp_dev *,resource_size_t,unsigned);
void pnp_add_dma_resource(struct pnp_dev *,resource_size_t,unsigned);
struct resource *pnp_get_resource(struct pnp_dev *,unsigned,unsigned);
unsigned pnp_new_dependent_set(struct pnp_dev *,int);
u8 isapnp_read_byte(u8);
void isapnp_write_byte(u8,u8);
int isapnp_cfg_begin(int,int);
int isapnp_cfg_end(void);
extern struct pnp_protocol audiomore_isapnp_protocol;
#endif
