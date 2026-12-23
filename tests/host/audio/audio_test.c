#include "../boot_buffers_fixture.h"
/* Production fd/path/syscall, converter, persistence and transport with fake
 * RAM, disk, time and register boundary. SPDX-License-Identifier: GPL-2.0-only */
#define FD_TABLE_STACK_TEST
#define FILES_TEST_OWN_PLATFORM /* pci_count/pci_get/pmm_alloc_contig below */
#define FILES_TEST_OWN_KMUTEX /* kmutex_lock/unlock below */
#include "../proc/files_test.c"
#undef FD_TABLE_STACK_TEST
#include <stdarg.h>
#include <ciuki/ac97.h>
#include <ciuki/audio_backend.h>
#include <ciuki/registry_value.h>
#include <ciuki/timing.h>
void crystal_model_test(void);
void *crystal_model_map(uint32_t,uint32_t,bool);
void crystal_model_revoke(void *,uint32_t);
int crystal_model_pin(struct mm_pin *);
int crystal_model_unpin(struct mm_pin *,uint32_t);
void emu10k1_model_test(void);
int emu10k1_model_pin(struct mm_pin *);
int emu10k1_model_unpin(struct mm_pin *,uint32_t);
void maestro3_model_test(void);
void audiotrident_model_test(void);
int audiotrident_model_pin(struct mm_pin *);
int audiotrident_model_unpin(struct mm_pin *,uint32_t);
static bool audiotrident_kind(enum audio_backend_kind k)
{return k==AUDIO_ES1370 || k==AUDIO_ES1371 || k==AUDIO_TRIDENT_DX || k==AUDIO_TRIDENT_NX || k==AUDIO_SIS7018;}
int maestro3_model_pin(struct mm_pin *);
int maestro3_model_unpin(struct mm_pin *,uint32_t);
void audiomore_model_test(void);
void audiomore_awe_model_test(void);
int audiomore_model_pin(struct mm_pin *);
int audiomore_model_unpin(struct mm_pin *,uint32_t);
void *audiomore_model_map(uint32_t,uint32_t,bool);
void audiomore_model_revoke(void *,uint32_t);
static unsigned display_exit_calls;
static uint32_t display_exit_pid;
void display_present_process_exit(struct process *p) { display_exit_calls++; display_exit_pid=p->pid; }
/* Storage maintenance is outside this audio fixture. media_dev.c now links
 * these paths through its devctl dispatch; refuse them at the fake boundary. */
int storage_convert(struct storage *s,struct ciuki_media_convert *r,bool apply)
{ (void)s; (void)r; (void)apply; return -FS_EOPNOTSUPP; }
int storage_defrag(struct storage *s,struct ciuki_media_defrag *r,bool step)
{ (void)s; (void)r; (void)step; return -FS_EOPNOTSUPP; }
int storage_format_removable(struct storage *s,struct ciuki_media_format *r,bool apply)
{ (void)s; (void)r; (void)apply; return -FS_EOPNOTSUPP; }
int storage_floppy_copy(struct storage *s,struct ciuki_floppy_image *r,storage_floppy_copy_fn fn,void *ctx,bool write)
{ (void)s; (void)r; (void)fn; (void)ctx; (void)write; return -FS_EOPNOTSUPP; }
int storage_format_status(struct storage *s,struct ciuki_media_format_status *r,bool cancel)
{ (void)s; (void)r; (void)cancel; return -FS_EOPNOTSUPP; }
static uint32_t read_eflags(void) { return host_flags; }
int udelay(uint32_t us) {CHECK(us<=50);if(audio_dma.io.sleep)audio_dma.io.sleep(audio_dma.io.cookie,1);return 0;}
static bool vm_active_hook;
static bool fullscreen_hook;
struct ciuki_boot_info g_boot;
uint64_t g_tsc_per_ms = 1000;
static uint8_t qualification_elcr[2];
static bool routing_mmio, routing_map_failure;
static uint32_t routing_registers[1024];
static unsigned routing_maps, routing_revokes;
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags)
{ CHECK(bytes==4096 && flags==(PTE_PCD|PTE_PWT)); return phys==0xfe003000; }
static bool cache_restore_failure;
static int cache_set_failure=-1;
static unsigned cache_set_calls, cache_restore_calls;
static uint32_t cache_phys[32];
static unsigned cache_count;
int vmm_dma_uncached(uint32_t phys, unsigned pages, bool uncached)
{
    CHECK(phys && pages && pages<=32);
    if (!uncached && cache_restore_failure) return -EIO;
    if (uncached) {
        if (!cache_set_failure) return -ENOMEM;
        if (cache_set_failure>0) cache_set_failure--;
        CHECK(cache_count<32); cache_phys[cache_count++]=phys; cache_set_calls++;
    } else {
        unsigned i=0; while (i<cache_count && cache_phys[i]!=phys) i++;
        CHECK(i<cache_count); cache_phys[i]=cache_phys[--cache_count]; cache_restore_calls++;
    }
    return 0;
}
static uint8_t inb(uint16_t p) { return p==0x4d0 || p==0x4d1 ? qualification_elcr[p-0x4d0] : 0; }
static uint32_t inl(uint16_t p) { (void)p; return 0; }
static void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static void outl(uint16_t p, uint32_t v) { (void)p; (void)v; }
static uint64_t modeled_cycles;
static unsigned modeled_mix_us;
uint64_t ktime_cycles(void) { return g_ticks * 1000 + modeled_cycles; }
static char audio_log[256]; /* match the production klog record capacity */
static bool capture_ec_records;
static char ec_records[64][256];
static unsigned ec_record_count;
static unsigned audio_log_count;
static unsigned late_grow_logs;
static unsigned backend_failure_logs;
static char backend_failure_record[256];
static unsigned analog_warning_logs, response_warning_logs;
static unsigned cold_reset_logs, qemu_reset_logs;
/* fx-vmac97: the whole-source owner's probe-step and channel-reset records. */
static char audioroute_probe_record[256], audioroute_reset_record[256];
static bool slow_playback_log;
static bool serial_is_buffered;
void klog(const char *fmt, ...)
{
    va_list a; va_start(a, fmt); vsnprintf(audio_log,sizeof(audio_log),fmt,a); va_end(a);
    puts(audio_log); audio_log_count++;
    if (strstr(audio_log, "transport late-grow ")) late_grow_logs++;
    if (capture_ec_records && (!strncmp(audio_log,"[smbios]",8) || !strncmp(audio_log,"[ec]",4))) {
        CHECK(ec_record_count < sizeof(ec_records)/sizeof(ec_records[0]));
        memcpy(ec_records[ec_record_count++],audio_log,sizeof(audio_log));
    }
    if(strstr(audio_log,"backend failure ")) {
        backend_failure_logs++;strcpy(backend_failure_record,audio_log);
    }
    /* A physical polled UART record can take 84 ms (T23 transcript).
     * Let the fake DMA clock observe that delay on the next worker call. */
    if (slow_playback_log && !serial_is_buffered) g_ticks += 84;
    if(strstr(audio_log,"result=analog_not_ready"))analog_warning_logs++;
    if(strstr(audio_log,"result=analog_warning_accepted"))response_warning_logs++;
    if(strstr(audio_log,"reset=cold "))cold_reset_logs++;
    if(strstr(audio_log,"reset=qemu_model "))qemu_reset_logs++;
    if(!strncmp(audio_log,"[audio] audioroute probe ",25))strcpy(audioroute_probe_record,audio_log);
    if(!strncmp(audio_log,"[audio] audioroute channel_reset ",33))strcpy(audioroute_reset_record,audio_log);
}
void klog_periodic(const char *fmt, ...)
{
    char line[256]; va_list a; va_start(a,fmt); vsnprintf(line,sizeof(line),fmt,a); va_end(a);
    klog("%s",line);
}
bool ktime_elapsed_us(uint64_t start, uint32_t us) { return ktime_cycles() - start >= us; }
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }
bool deadline_passed(uint64_t deadline) { return (int64_t)(g_ticks - deadline) >= 0; }
gen_t gen_alloc(void) { static gen_t next; return ++next; }
uint32_t pmm_alloc_zone(int zone)
{ CHECK(zone == ZONE_DMA); return fail_alloc() ? 0 : host_alloc_run_zone(zone,1,1); }
void task_yield(void) { task_sleep_ms(0); }
/* fx-5: the production order rule of kmutex_lock_until (sync.h
 * kmutex_order_conflict over the task's held mutexes) and its unlock-order
 * rule. A violation is recorded with both lock names instead of exiting, so
 * the shutdown tests can require zero and a negative control can prove the
 * model is live. Host statics are laid out by clang, not the kernel linker:
 * a nesting across objects passes here only through its level. */
static struct kmutex *held_mutexes;
static unsigned lock_order_violations, lock_acquisitions;
static bool lock_order_expected; /* negative control only; otherwise fatal */
static char lock_order_record[192];
static const char *lock_name(const struct kmutex *m) { return m->name ? m->name : "unnamed"; }
static void held_unlink(struct kmutex *m)
{
    for (struct kmutex **p=&held_mutexes;*p;p=&(*p)->held_next)
        if (*p==m) { *p=m->held_next; m->held_next=0; return; }
}
void kmutex_init(struct kmutex *m) { held_unlink(m); memset(m,0,sizeof(*m)); }
void kmutex_lock(struct kmutex *m)
{
    for (struct kmutex *p=held_mutexes;p;p=p->held_next)
        if (p->owner==g_current && kmutex_order_conflict(p,m)) {
            lock_order_violations++;
            snprintf(lock_order_record,sizeof(lock_order_record),"mutex: %s want=%s/%p held=%s/%p",
                     p==m ? "recursive acquisition" : "lock order",lock_name(m),(void *)m,lock_name(p),(void *)p);
            puts(lock_order_record);
            CHECK(lock_order_expected);
        }
    CHECK(!m->owner); m->owner=g_current; m->held_next=held_mutexes; held_mutexes=m; lock_acquisitions++;
}
static int power_lock_fault = -1;
bool kmutex_lock_until(struct kmutex *m, uint64_t deadline)
{
    CHECK(deadline >= g_ticks);
    /* sync.c refuses an already expired wait, but still diagnoses recursion. */
    if (m->owner && m->owner!=g_current && deadline==g_ticks) return false;
    if (!power_lock_fault) return false;
    if (power_lock_fault > 0) power_lock_fault--;
    kmutex_lock(m); return true;
}
void kmutex_unlock(struct kmutex *m)
{
    CHECK(m->owner==g_current);
    struct kmutex **p=&held_mutexes;
    while (*p!=m) { CHECK(*p && (*p)->owner!=g_current); p=&(*p)->held_next; } /* unlock order */
    *p=m->held_next; m->held_next=0; m->owner=0;
}
static void (*audio_wait_hook)(uint64_t);
bool kwait_wait_until(struct kwait *q, kwait_cond_fn condition, void *arg, uint64_t deadline)
{
    (void)q;
    if (audio_wait_hook) audio_wait_hook(deadline);
    while (!condition(arg) && !deadline_passed(deadline)) task_sleep_ms(1);
    return condition(arg);
}
static struct resource audio_resources[64];
static unsigned resource_releases, resource_quarantines, irq_removals;
const struct resource *registry_get(unsigned i) { CHECK(i<64);return &audio_resources[i]; }
unsigned registry_count(void) {return ARRAY_SIZE(audio_resources);}
bool registry_valid(int h,gen_t generation)
{return h>=0 && h<64 && audio_resources[h].generation==generation && audio_resources[h].state!=RS_RELEASED && audio_resources[h].state!=RS_QUARANTINED;}
int registry_activate(int h,gen_t generation)
{
    CHECK(h>=0&&h<64&&audio_resources[h].generation==generation&&audio_resources[h].state==RS_CLAIMED);
    audio_resources[h].state=RS_ACTIVE;return 0;
}
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{
    CHECK(h>=0&&h<64&&audio_resources[h].generation==generation&&audio_resources[h].state==RS_ACTIVE);
    audio_resources[h].state=RS_QUIESCING;CHECK(proof(h,generation));return 0;
}
int registry_release(int h,uint32_t generation)
{
    CHECK(h>=0&&h<64&&audio_resources[h].generation==generation&&audio_resources[h].state==RS_QUIESCING);
    audio_resources[h].state=RS_RELEASED;resource_releases++;return 0;
}
int registry_quarantine(int h,gen_t generation)
{
    CHECK(h>=0&&h<64&&audio_resources[h].generation==generation);
    audio_resources[h].state=RS_QUARANTINED;resource_quarantines++;return 0;
}
int irq_chain_remove(unsigned irq,irq_chain_handler_t handler,const char *owner)
{ CHECK(irq<16&&handler&&owner);irq_removals++;return 0; }
static struct pci_func second_pci[8];
static unsigned second_pci_count, second_claim_next, second_irq_adds, second_pic_masks, second_pic_unmasks;
static bool second_pic_masked = true;
static irq_handler_t second_isa_handler;
static int second_claim_failure=-1;
static unsigned voice_pins;
static unsigned audioroute_backend_pins;
static bool voice_unpin_failure;
_Static_assert(AUDIO_ICH==1 && AUDIO_ES1370==2 && AUDIO_ES1371==3 && AUDIO_SB16==4 &&
    AUDIO_VIA686==5 && AUDIO_VIA8233==6 && AUDIO_MAESTRO1==7 && AUDIO_MAESTRO2==8 &&
    AUDIO_MAESTRO2E==9 && AUDIO_EMU10K1==10 && AUDIO_EMU10K2==11 && AUDIO_CMIPCI==12 &&
    AUDIO_YMFPCI==13 && AUDIO_TRIDENT_DX==14 && AUDIO_TRIDENT_NX==15 && AUDIO_ALI5451==16,
    "integrated transport IDs retain the original six and distinct chip variants");
static int voice_model_pin(struct mm_pin *pin)
{
    /* Other fixture engines keep their previous no-ledger boundary. */
    if (audio_dma.kind == AUDIO_ICH) {
        CHECK((pin->pages==8 && pin->direction==MM_PIN_FROM_DEVICE && pin->alignment==4) ||
              (pin->pages==1 && pin->direction==MM_PIN_TO_DEVICE && pin->alignment==8));
        pin->ticket=++voice_pins; return 0;
    }
    if (audio_dma.kind < AUDIO_TRIDENT_DX) return 0;
    CHECK(pin->pages==8 && pin->alignment==4 && !pin->boundary);
    CHECK(pin->address_mask==(audio_dma.kind==AUDIO_ALI5451 ? 0x7fffffffu : 0x3fffffffu));
    CHECK(pin->direction==MM_PIN_TO_DEVICE || pin->direction==MM_PIN_FROM_DEVICE);
    CHECK((uint64_t)pin->first_pfn*PAGE_SIZE+pin->pages*PAGE_SIZE-1<=pin->address_mask);
    pin->ticket=++voice_pins; return 0;
}
static int voice_model_unpin(struct mm_pin *pin,uint32_t generation)
{
    CHECK(pin->ticket && pin->generation==generation && voice_pins);
    if(voice_unpin_failure) return -EIO;
    voice_pins--; pin->ticket=0; return 0;
}
unsigned pci_count(void) { return second_pci_count; }
const struct pci_func *pci_get(unsigned i) { CHECK(i<second_pci_count); return &second_pci[i]; }
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    if (second_claim_failure>=0 && second_claim_next>=(unsigned)second_claim_failure) return -EBUSY;
    CHECK(second_claim_next<64 && end>start && owner);
    unsigned h=second_claim_next++;
    audio_resources[h]=(struct resource){type,start,end,owner,100+h,RS_CLAIMED,share};
    return h;
}
int irq_chain_add(unsigned irq,irq_chain_handler_t fn,const char *owner)
{ CHECK(irq<16 && fn && owner); second_irq_adds++; return 0; }
void irq_set_handler(unsigned irq,irq_handler_t handler) { CHECK(irq==5); second_isa_handler=handler; }
void pic_mask(unsigned irq)
{ CHECK(irq==5); if (!second_pic_masked) { second_pic_masked=true; second_pic_masks++; } }
void pic_unmask(unsigned irq)
{ CHECK(irq==5 && second_isa_handler); if (second_pic_masked) { second_pic_masked=false; second_pic_unmasks++; } }
uint32_t pmm_alloc_contig(uint32_t pages) { return host_alloc_contig(pages); }
uint32_t pmm_alloc_dma_run(uint32_t pages,uint32_t alignment)
{
    if (fail_alloc()) return 0;
    return host_alloc_run_zone(ZONE_DMA,pages,alignment);
}
#include "../../../src/kernel/audio/stream.c"
#include "../../../src/kernel/audio/mixer.c"
/* The routing layer has its own machine models (tests/host/pci_irq_test.c,
 * which also runs audio_pci.c on them). Here it knows no router, so the
 * $PIR decoders of audio_pci.c are what is tested, unless a test sets it. */
static bool routing_confirms;
bool pci_irq_confirmed(const struct pci_func *p) { CHECK(p); return routing_confirms; }
#include "../../../src/kernel/drivers/audio_pci.c"
#include "../../../src/kernel/drivers/ac97_codec.c"
#include "../../../src/kernel/drivers/ac97.c"
#include "../../../src/kernel/drivers/es137x.c"
#include "../../../src/kernel/drivers/sb16.c"
#include "../../../src/kernel/drivers/via82xx.c"
#include "../../../src/kernel/drivers/maestro.c"
#include <ciuki/emu10k1.h>
#include "../../../src/kernel/drivers/cmipci.c"
#include "../../../src/kernel/drivers/ymfpci.c"
#include "../../../src/kernel/drivers/trident.c"
#include "../../../src/kernel/drivers/ali5451.c"
#include "../../../src/kernel/audio/voice.c"
#include "../../../src/kernel/audio/backend.c"
#include "../../../src/kernel/audio/lines.c"
#include "../../../src/kernel/audio/audio_dev.c"
bool display_fullscreen_active(void) { return fullscreen_hook; }
void serial_buffered(bool enabled) { serial_is_buffered=enabled; }

struct mock_hw {
    unsigned bad_civ_reads;
    uint64_t tick;
    uint64_t busy_until, stop_after;
    uint16_t codec[128], posted_reg, posted_value;
    uint8_t civ, piv, cr, lvi;
    uint16_t sr, remaining;
    uint64_t zero_until; /* adversarial IRQ handoff: reload on the next time step */
    uint64_t silence_words;
    int16_t completed[128];
    unsigned completed_count;
    bool busy, posted, stuck, reject, stop_stuck;
    bool reset_stuck;
    bool any_pcm; /* the service publishes mixed or silent periods, not test_bdl's marker */
    unsigned post_delay;
    unsigned writes, lvi_writes;
    uint32_t global_control, global_status;
    uint64_t ready_at, power_ready_at;
    unsigned ready_delay, power_delay, volume_writes[128];
    bool ready_stuck, cold_stuck, release_stuck, power_stuck, sticky_mute, rate_stuck;
    bool qemu_model; /* v9.2.0: GC_CR/GC_WR writes ignored, PCR always set */
    unsigned unready_codec_reads;
    bool codec_model, vra_enable_stuck, vra_disable_stuck;
    bool cas_owned, zero_reads, mixer_zero, master_stuck, reset_defaults;
    uint16_t read_timeout_reg;
    unsigned codec_resets, codec_reads;
    uint64_t analog_wait_started;
    bool ich3, start_stuck, no_progress, exhausted_start, bdbar_stuck, run_clear_stuck;
    unsigned reset_delay, start_delay, resets, starts;
    uint64_t reset_at, start_at;
    uint32_t bdbar, pci_address;
    uint16_t pci_command, input_sr, mic_sr, sis_gate;
    uint32_t input_bdbar;
    unsigned input_civ, input_remaining, input_lvi, input_cr;
    bool input_model, input_stop_stuck, input_start_stuck;
    uint64_t input_start_at;
    uint8_t sibling_cr[8];
    uint16_t sibling_sr[8];
    uint8_t modem_cr[2];
    uint16_t modem_sr[2];
    struct { uint16_t port; unsigned width; uint32_t value; } trace[1024];
    unsigned trace_count;
    struct ac97_device *device;
};
static bool mock_primary_ready(struct mock_hw *h)
{
    return (h->qemu_model || (h->global_control & 2)) &&
           !h->ready_stuck && h->tick >= h->ready_at;
}
static uint32_t mock_read(void *cookie, uint16_t port, unsigned width)
{
    struct mock_hw *h=cookie; (void)width;
    if(port==0xcfc) { CHECK((h->pci_address&0xfc)==4 && width==4);return h->pci_command; }
    if(port>=0x400 && port<0x480) {
        unsigned off=port-0x400;
        if((off&15)==11)return h->modem_cr[off/16];
        if((off&15)==6)return h->modem_sr[off/16];
        return 0;
    }
    if (port >= 0x100 && port < 0x200) {
        CHECK(width==2 && h->cas_owned && !h->posted);
        h->cas_owned=false;h->codec_reads++;
        /* Physical defensive model; upstream QEMU does NOT gate NAM on
         * GC_CR/PCR. Keep that independent model divergence explicit. */
        if(!h->qemu_model && ((h->global_control&0x0e)!=2 || !mock_primary_ready(h))) {
            h->unready_codec_reads++;return 0xffff;
        }
        unsigned reg=port-0x100;
        if(reg==h->read_timeout_reg)h->global_status|=1u<<15;
        if(h->zero_reads || (h->mixer_zero && (reg==2 || reg==0x18 || reg==0x26)))return 0;
        if(h->master_stuck && reg==2)return 0x8000;
        if(reg==0x26) return (h->codec[reg/2]&0xff00) | (!h->power_stuck && h->tick>=h->power_ready_at ? 0xf : 0);
        return h->codec[reg/2];
    }
    unsigned off=port-0x200;
    /* Independent physical SiS register model, not ac97_offset(). */
    if (h->device->sis && off<0x30) {
        unsigned lane=off & 15;
        if (lane==8) off-=2;
        if (lane==6) off+=2;
    }
    if (h->input_model && off<12) {
        if (off==0) return h->input_bdbar;
        if (off==4) return h->input_civ;
        if (off==5) return h->input_lvi;
        if (off==6) {
            if (h->input_cr==1 && !h->input_start_stuck && h->tick>=h->input_start_at) h->input_sr &= ~AC97_DCH;
            return h->input_sr;
        }
        if (off==8) return h->input_remaining;
        if (off==11) return h->input_cr;
    }
    if(off==0x4c) return h->sis_gate;
    if(off>=0x40 && off<0x80 && (off & 15)==6) return h->sibling_sr[off/16];
    if(off>=0x40 && off<0x80 && (off & 15)==11) return h->sibling_cr[off/16];
    if(off==0x34) {
        CHECK(width==1);
        if(h->busy || h->cas_owned || h->tick < h->busy_until)return 1;
        if(h->posted) {
            uint16_t reg=h->posted_reg, value=h->posted_value;
            if(reg==0) {
                h->codec_resets++;
                if(h->reset_defaults) {
                    h->codec[2/2]=h->codec[4/2]=0x8000;h->codec[0x18/2]=0x8808;
                    h->codec[0x26/2]=h->codec[0x2a/2]=0;h->codec[0x2c/2]=48000;
                    h->codec[0x5e/2]=0x80;h->codec[0x60/2]=1;h->codec[0x68/2]=0;
                }
                value=h->codec[0]; /* reset is a command; capabilities are RO */
            }
            if(reg==0x26) { value&=0xff00;h->power_ready_at=h->tick+h->power_delay;h->analog_wait_started=h->tick; }
            if(h->rate_stuck && reg==0x2c) value=h->codec[reg/2];
            if(h->codec_model && reg==0x2a) {
                if(!(h->codec[0x28/2]&1) || h->vra_enable_stuck) value&=~1u;
                if(h->vra_disable_stuck && !(value&1)) value|=1;
            }
            if(h->codec_model && reg==0x2c && !(h->codec[0x2a/2]&1)) value=h->codec[reg/2];
            if(reg==2 || reg==4 || reg==0x18 || reg==0x0a) {
                if(h->sticky_mute && !h->volume_writes[reg/2] && !(value&0x8000)) value|=0x8000;
                h->volume_writes[reg/2]++;
            }
            if(!h->zero_reads && !(h->mixer_zero && (reg==2 || reg==0x18 || reg==0x26)))h->codec[reg/2]=value;
            h->posted=false;
        }
        h->cas_owned=true;
        return 0;
    }
    if(off==0x2c)return h->global_control;
    if(off==0x30)return h->global_status | (mock_primary_ready(h) ? 0x100 : 0);
    if(off==0x14) { if(h->bad_civ_reads) { h->bad_civ_reads--; return 32; } return h->civ; }
    if(off==0x10)return h->bdbar;
    if(off==0x15)return h->lvi;
    if(off==6)return h->input_sr;
    if(off==0x26)return h->mic_sr;
    if(off==0x1a)return h->piv;
    if(off==0x16) {
        if(h->ich3 && (h->cr&1) && !h->start_stuck && h->tick>=h->start_at &&
           (!(h->codec[0x2a/2]&1) || h->codec[0x2c/2]==48000)) {
            h->sr&=~AC97_DCH;h->remaining=ac97_units(h->device);h->piv=1;
            if(!h->no_progress) {
                unsigned used=(unsigned)(h->tick-h->start_at)*96;
                h->remaining-=used<h->remaining ? used : h->remaining-1;
            }
            if(h->exhausted_start) { h->sr|=AC97_DCH|AC97_CELV|AC97_LVBCI;h->civ=h->lvi;h->remaining=0; }
        }
        if(!h->cr && !h->stop_stuck && h->tick >= h->stop_after)h->sr|=AC97_DCH;
        return h->sr;
    }
    if(off==0x18)return h->tick < h->zero_until ? 0 : h->remaining;
    if(off==0x1b) {
        if((h->cr&2) && !h->reset_stuck && h->tick>=h->reset_at)h->cr=0;
        return h->cr;
    }
    return 0;
}
static void mock_write(void *cookie, uint16_t port, uint32_t value, unsigned width)
{
    struct mock_hw *h=cookie; (void)width;h->writes++;
    if(h->trace_count<1024) {
        unsigned n=h->trace_count++;h->trace[n].port=port;h->trace[n].width=width;h->trace[n].value=value;
    }
    if(port==0xcf8) { CHECK(width==4);h->pci_address=value;return; }
    if(port==0xcfc) {
        CHECK((h->pci_address&0xfc)==4 && width==2);
        if(h->ich3 && (value&4)) {
            CHECK(h->bdbar==h->device->bdl_phys && h->bdbar && h->lvi==1);
            for(unsigned i=0;i<2;i++)CHECK(h->device->bdl[i].address && h->device->bdl[i].length==((1u<<31)|ac97_units(h->device)));
        }
        h->pci_command=value;return;
    }
    if(port>=0x100 && port<0x200) {
        CHECK(width==2 && h->cas_owned && !h->posted);
        CHECK(h->qemu_model || ((h->global_control&0x0e)==2 && mock_primary_ready(h)));
        h->cas_owned=false;
        h->posted=true;h->posted_reg=port-0x100;h->posted_value=h->reject ? value^1u : value;
        h->busy_until=h->tick+h->post_delay;return;
    }
    unsigned off=port-0x200;
    if (h->device->sis && off<0x30) {
        unsigned lane=off & 15;
        if (lane==8) off-=2;
        if (lane==6) off+=2;
    }
    if (h->input_model && off<12) {
        if (off==0) { CHECK(width==4); h->input_bdbar=value; }
        if (off==5) { CHECK(width==1 && value<32); h->input_lvi=value; }
        if (off==6) { CHECK(width==2); h->input_sr &= ~value; }
        if (off==11 && !(h->input_stop_stuck && value==0)) {
            CHECK(width==1);
            h->input_cr=value;
            if (value==2) { h->input_cr=0; h->input_civ=0; h->input_remaining=h->device->sis ? 1024 : 512; h->input_sr=AC97_DCH; }
            if (value==1) { h->input_start_at=h->tick+h->start_delay; if (!h->start_delay && !h->input_start_stuck) h->input_sr &= ~AC97_DCH; }
            if (value==0) h->input_sr |= AC97_DCH;
        }
        return;
    }
    if(off==0x4c) { CHECK(width==2); h->sis_gate=value; return; }
    if(off>=0x40 && off<0x80 && (off & 15)==6) { h->sibling_sr[off/16]&=~value; return; }
    if(off>=0x40 && off<0x80 && (off & 15)==11) { h->sibling_cr[off/16]=value; return; }
    if(off==0x2c) {
        if(h->cold_stuck) return;
        if(h->ich3) CHECK(!(h->pci_command&4));
        if(h->qemu_model) {
            if(!(value&6))h->global_control=value&0x3f;
            return;
        }
        if(h->release_stuck && (value&2))return;
        h->global_control=value;
        if(!(value&2)) { h->global_status&=~0x100u;h->cr=0;h->sr=AC97_DCH; }
        else h->ready_at=h->tick+h->ready_delay;
    }
    if(off==0x30) { CHECK(value==(1u<<15));h->global_status&=~value; }
    if(off==0x10 && !h->bdbar_stuck)h->bdbar=value;
    if(off==0x15) {
        unsigned slot=value;
        CHECK(h->device->bdl[slot].length==((1u<<31)|ac97_units(h->device)));
        if(!h->any_pcm)CHECK(h->device->pcm[slot][0].left==123);
        h->lvi=value;h->lvi_writes++;
    }
    if(off==0x16) { CHECK(!(value&~0x1cu));h->sr&=~value; }
    if(off==0x1b) {
        if(value&2) {
            CHECK(!(h->cr&1));h->resets++;h->reset_at=h->tick+h->reset_delay;
            h->civ=h->piv=h->lvi=0;h->remaining=0;h->sr=AC97_DCH;h->bdbar=0;h->cr=2;
        }
        else {
            if(!value && h->run_clear_stuck)return;
            h->cr=value;
            if(value&1) {
                h->starts++;h->start_at=h->tick+h->start_delay;
                if(h->ich3) {
                    CHECK(h->pci_command&4);CHECK(h->bdbar==h->device->bdl_phys && h->bdbar);
                    CHECK(!h->device->ready); /* admission follows this proof */
                    CHECK((h->tick>=h->power_ready_at && !h->power_stuck) ||
                          (h->device->analog_warning && h->tick>=h->analog_wait_started+5000));
                    for(unsigned i=0;i<2;i++)for(unsigned j=0;j<AUDIO_QUANTUM;j++)
                        CHECK(!h->device->pcm[i][j].left && !h->device->pcm[i][j].right);
                } else { h->sr&=~AC97_DCH;h->remaining=ac97_units(h->device);h->piv=(h->civ+1)%32; }
            }
            else if(!h->stop_stuck&&h->tick>=h->stop_after)h->sr|=AC97_DCH;
        }
    }
}
static uint64_t mock_now(void *cookie) { return ((struct mock_hw *)cookie)->tick; }
static void mock_sleep(void *cookie,uint32_t ms) {
    struct mock_hw *h=cookie; h->tick+=ms;
    if (!h->input_model || h->input_cr!=1 || (h->input_sr & AC97_DCH)) return;
    struct ac97_bd *bd=P2V(h->input_bdbar);
    for (unsigned i=0;i<ms*48;i++) {
        unsigned units=h->device->sis ? 1024 : 512, step=h->device->sis ? 4 : 2;
        CHECK(bd[h->input_civ].length==units);
        struct audio_frame *pcm=P2V(bd[h->input_civ].address);
        unsigned frame=(units-h->input_remaining)/step;
        pcm[frame]=(struct audio_frame){(int16_t)(h->input_civ*256+frame),-123};
        h->input_remaining-=step;
        if (!h->input_remaining) {
            if (h->input_civ==h->input_lvi) { h->input_sr |= AC97_DCH; break; }
            h->input_civ=(h->input_civ+1)%32; h->input_remaining=units;
        }
    }
}
static struct mock_hw hw;
/* ICH/QEMU word-count boundary: CIV stays on LVI at exhaustion, and BUP=0
 * outputs silence while RUN remains set. IRQ acknowledgement never clears
 * DCH/CELV. Unlike the old boot fake, this engine cannot run past LVI. */
static void mock_advance(unsigned words)
{
    while ((hw.cr & 1) && words) {
        if (hw.sr & AC97_DCH) { hw.silence_words += words; return; }
        CHECK(hw.remaining && hw.remaining <= ac97_units(hw.device));
        unsigned used = words < hw.remaining ? words : hw.remaining;
        hw.remaining -= used; words -= used;
        if (hw.remaining) continue;
        struct ac97_bd *bd = &hw.device->bdl[hw.civ];
        CHECK(!(bd->length & (1u << 30))); /* BUP=0, never repeat the last sample */
        if (hw.completed_count < 128) hw.completed[hw.completed_count] = hw.device->pcm[hw.civ][0].left;
        hw.completed_count++;
        if (bd->length & (1u << 31)) hw.sr |= AC97_BCIS;
        if (hw.civ == hw.lvi) hw.sr |= AC97_DCH | AC97_CELV | AC97_LVBCI;
        else {
            hw.civ = (hw.civ + 1) & 31; hw.piv = (hw.civ + 1) & 31;
            hw.remaining = hw.device->bdl[hw.civ].length & 0xffff;
            hw.sr &= ~AC97_CELV;
        }
    }
}
static void hardware_setup(struct ac97_device *d)
{
    memset(d,0,sizeof(*d));memset(&hw,0,sizeof(hw));hw.device=d;
    hw.read_timeout_reg=0xffff;
    d->nam=0x100;d->nabm=0x200;d->pcm_unity=0x0808;
    d->software_master=true;hw.global_control=2;
    d->raw_ext_control=d->raw_rate=0xffff;
    d->io=(struct ac97_io){&hw,mock_read,mock_write,mock_now,mock_sleep};
    hw.sr=AC97_DCH;hw.codec[0x7c/2]=0x8384;hw.codec[0x7e/2]=0x7600;
    hw.input_sr=hw.mic_sr=AC97_DCH;
    for(unsigned i=0;i<8;i++)hw.sibling_sr[i]=AC97_DCH;
    hw.codec[0x26/2]=0xf;hw.codec[0x28/2]=1;hw.codec[0x2a/2]=1;hw.codec[0x2c/2]=48000;
    hw.codec[2/2]=0x8000;hw.codec[0x18/2]=0x8808;
}
static void test_codec(void)
{
    audio.master=(struct ciuki_mixer_master){.left=100,.right=100};
    struct ac97_device d;hardware_setup(&d);
    CHECK(!ac97_codec_prepare(&d));
    CHECK(d.codec_id==0x83847600 && hw.codec[2/2]==0 && hw.codec[0x18/2]==0x0808);
    CHECK(hw.codec[0x2a/2]==1 && !hw.posted);
    CHECK(!ac97_set_mute(&d,true) && hw.codec[2/2]==0x8000 && hw.codec[0x18/2]==0x8808);
    CHECK(!ac97_codec_restore(&d) && hw.codec[0x18/2]==0x8808 && hw.codec[0x2a/2]==1);
    hardware_setup(&d);d.pcm_unity=0;CHECK(!ac97_codec_prepare(&d) && hw.codec[0x18/2]==0);
    CHECK(!ac97_set_mute(&d,true) && hw.codec[0x18/2]==0x8000);
    struct ac97_device layout={.pci={.vendor=0x8086,.device=0x2415,.bar={0x1001,0x2001}}};
    CHECK(controller_layout(&layout,0) && layout.nam_bytes==256 && layout.nabm_bytes==64 && layout.pcm_unity==0x0808);
    CHECK(controller_layout(&layout,CBI_F_SMBIOS_QEMU) && layout.nam_bytes==1024 && layout.nabm_bytes==256 && !layout.pcm_unity);
    layout.pci.bar[0]=0x1101;CHECK(controller_layout(&layout,0) && !controller_layout(&layout,CBI_F_SMBIOS_QEMU));
    layout.pci.bar[0]=0x1003;CHECK(!controller_layout(&layout,0));
    layout.pci.bar[0]=0x10001;CHECK(!controller_layout(&layout,0));
    hardware_setup(&d);hw.busy=true;unsigned writes=hw.writes;uint16_t value;
    CHECK(ac97_codec_read(&d,2,&value,500)==-ETIMEDOUT && hw.tick==100 && hw.writes==writes);
    hardware_setup(&d);hw.busy_until=30;hw.post_delay=90;
    CHECK(ac97_codec_write(&d,2,0,500)==-ETIMEDOUT && hw.tick==100 && hw.writes==1);
    hardware_setup(&d);hw.busy=true;d.activation_deadline=50;
    CHECK(ac97_codec_prepare(&d)==-ETIMEDOUT && hw.tick==50 && !hw.writes);
    hardware_setup(&d);hw.codec[0x2c/2]=44100;hw.rate_stuck=true;
    CHECK(!ac97_codec_prepare(&d) && d.codec_changed && !d.quarantine);
    CHECK(d.rate==48000 && d.raw_rate==44100 && !(d.raw_ext_control&1));
    CHECK(!ac97_codec_restore(&d));
    hardware_setup(&d);hw.reject=true;
    CHECK(ac97_codec_prepare(&d)==-EIO && d.quarantine);
    puts("audio codec: posted CAS/readback, 100ms timeout without writes, rollback/mute PASS");
}
static unsigned trace_at(uint16_t port, uint32_t value)
{
    for(unsigned i=0;i<hw.trace_count;i++) if(hw.trace[i].port==port && hw.trace[i].value==value) return i;
    CHECK(false);return 0;
}
static void test_physical_codec(void)
{
    struct ac97_device d;hardware_setup(&d);d.software_master=false;
    audio.master=(struct ciuki_mixer_master){.version=1,.size=32,.left=50,.right=50};
    hw.ready_delay=12;hw.power_delay=25;hw.sticky_mute=true;
    hw.codec[0x7c/2]=0x4352;hw.codec[0x7e/2]=0x5931;hw.codec[0]=0x10;
    hw.codec[4/2]=0x8000;hw.codec[0x0a/2]=0x8000;
    hw.codec[0x26/2]=0xff00;hw.codec[0x2a/2]=0x0405;hw.codec[0x68/2]=0x8000;
    d.activation_deadline=500;
    CHECK(!ac97_controller_reset(&d) && hw.tick==13 && d.global_status==0x100);
    CHECK(hw.trace[0].port==0x22c && hw.trace[0].value==0 && hw.trace[0].width==4);
    CHECK(hw.trace[1].port==0x22c && hw.trace[1].value==2 && hw.trace[1].width==4);
    CHECK(!ac97_codec_prepare(&d) && hw.tick>=38 && !d.quarantine);
    CHECK(d.codec_id==0x43525931 && d.power==0xf && hw.codec[0x26/2]==0);
    CHECK(hw.codec[2/2]==0x0404 && hw.codec[4/2]==0x0404 && hw.codec[0x18/2]==0x0808);
    CHECK(hw.codec[0x0a/2]==0 && hw.codec[0x68/2]==0 && hw.codec[0x2a/2]==0x0401 && d.rate==48000);
    CHECK(hw.volume_writes[2/2]==3 && hw.volume_writes[4/2]==2 && hw.volume_writes[0x18/2]==2 && hw.volume_writes[0x0a/2]==2);
    CHECK(trace_at(0x126,0)<trace_at(0x102,0x0404));
    CHECK(trace_at(0x12a,0x0401)<trace_at(0x12c,48000));
    struct ciuki_mixer_master m={.left=25,.right=100};
    CHECK(!ac97_set_master(&d,&m) && hw.codec[2/2]==0x0800 && hw.codec[4/2]==0x0800);
    m.mute=1;CHECK(!ac97_set_master(&d,&m) && hw.codec[2/2]==0x8800 && hw.codec[0x18/2]==0x8808);
    CHECK(!ac97_codec_restore(&d) && hw.codec[2/2]==0x8000 && hw.codec[4/2]==0x8000 && hw.codec[0x26/2]==0xff00 && hw.codec[0x68/2]==0x8000);
    /* No VRA: never write 2Ch; absence of a secondary codec is normal. */
    hardware_setup(&d);hw.codec[0x28/2]=0;hw.codec[0x2a/2]=0;hw.codec[0x0a/2]=0xffff;
    CHECK(!ac97_controller_reset(&d) && !ac97_codec_prepare(&d) && d.rate==48000 && !d.beep_present);
    for(unsigned i=0;i<hw.trace_count;i++) CHECK(hw.trace[i].port!=0x12c && hw.trace[i].port!=0x104 && hw.trace[i].port!=0x168);
    /* AD1881A has standard EAPD, no Cirrus/vendor register guessing. */
    hardware_setup(&d);hw.codec[0x7c/2]=0x4144;hw.codec[0x7e/2]=0x5348;hw.codec[0x26/2]=0x8000;
    CHECK(!ac97_codec_prepare(&d) && d.codec_id==0x41445348 && !hw.codec[0x26/2]);
    for(unsigned i=0;i<hw.trace_count;i++) CHECK(hw.trace[i].port!=0x168);
    hardware_setup(&d);hw.global_status=1u<<15;
    CHECK(!ac97_controller_reset(&d) && !(hw.global_status&(1u<<15)));
    hardware_setup(&d);hw.cold_stuck=true;CHECK(ac97_controller_reset(&d)==-EIO && hw.trace_count==1);
    hardware_setup(&d);hw.ready_stuck=true;d.activation_deadline=80;
    CHECK(ac97_controller_reset(&d)==-ETIMEDOUT && hw.tick==80 && hw.trace_count==2);
    hardware_setup(&d);hw.power_stuck=true;d.activation_deadline=60;
    CHECK(ac97_codec_prepare(&d)==-ETIMEDOUT && hw.tick==60 && d.quarantine);
    CHECK(!hw.volume_writes[2/2] && !hw.volume_writes[0x18/2]);
    hardware_setup(&d);hw.reject=true;CHECK(ac97_codec_prepare(&d)==-EIO && d.quarantine);
    hardware_setup(&d);d.pci.device=0x2485;
    struct pci_func modem={.vendor=0x8086,.device=0x2486,.class_code=7,.subclass=3,.bar={0,0x401}};
    CHECK(modem_idle(&d,&modem));
    modem.command=5;hw.modem_sr[0]=hw.modem_sr[1]=AC97_DCH;
    CHECK(modem_idle(&d,&modem));
    hw.modem_cr[1]=1;CHECK(!modem_idle(&d,&modem));
    hw.modem_cr[1]=0;hw.modem_sr[0]=AC97_DCH|AC97_BCIS;CHECK(!modem_idle(&d,&modem));
    hw.modem_sr[0]=AC97_DCH;modem.bar[1]=0x403;CHECK(!modem_idle(&d,&modem));
    modem.bar[1]=0x401;modem.command=4;CHECK(!modem_idle(&d,&modem));
    modem.command=0;modem.vendor=0x1234;CHECK(!modem_idle(&d,&modem));
    audio.master=(struct ciuki_mixer_master){.left=100,.right=100};
    puts("audio physical codec: cold reset/primary-ready/power/RO bits/EAPD/sticky mute/VRA/SPDIF and bounded failures PASS");
}
static void test_diagnostic_records(void)
{
    hardware_setup(&ac97);ac97.pci.vendor=0x8086;ac97.pci.device=0x2485;ac97.pci.irq_line=11;
    ac97.codec_id=0x43525931;ac97.global_status=0x100;ac97.power=0xf;
    ac97.master=0x0404;ac97.pcm_volume=0x0808;ac97.rate=48000;audio.reason="ready";
    audio_init_log(0);
    CHECK(!strcmp(audio_log,"[audio] controller=8086:2485 codec=43525931 ready=00000100 power=000f master=0404 pcm=0808 rate=48000 irq=11 error=0 reason=ready"));
    ac97.cursor=(struct ac97_cursor){.civ=3,.remaining=234};ac97.irqs=7;ac97.fetched=999;
    audio.ready=true;ac97.running=true;audio.error=0;audio.init_error=0;
    ac97.ready=true;hw.sr=AC97_BCIS;hw.civ=3;hw.remaining=234;
    CHECK(ac97_irq(11,"ac97") && ac97.irqs==8 && !(hw.sr&AC97_BCIS));
    CHECK(!ac97_irq(11,"ac97") && ac97.irqs==8);ac97.irqs=7;
    struct ciuki_audio_diagnostics info;
    memset(&info,0xff,sizeof(info));audio_diagnostics(&info);
    CHECK(info.codec_id==0x43525931 && info.controller==0x80862485 && info.flags==3 && info.irqs==7 && info.fetched_frames==999 && info.civ==3 && info.picb==234 && !info.reserved);
    vm_active_hook=true;audio_diagnostics(&info);CHECK(info.flags & CIUKI_AUDIO_DIAG_VM_ACTIVE);
    vm_active_hook=false;audio_diagnostics(&info);CHECK(!(info.flags & CIUKI_AUDIO_DIAG_VM_ACTIVE));
    first_playback=true;playback_logged=false;playback_start=playback_next=100;g_ticks=100;g_boot.flags=CBI_F_VERBOSE;
    playback_log(false);
    CHECK(!strcmp(audio_log,"[audio] play=running civ=3 picb=234 irqs=7 fetched=999 elapsed_ms=0"));
    unsigned count=audio_log_count;g_ticks=200;playback_log(false);CHECK(audio_log_count==count);
    g_ticks=1100;playback_log(false);CHECK(strstr(audio_log,"play=complete") && playback_logged);
    first_playback=true;playback_logged=false;playback_next=2000;playback_log(true);CHECK(strstr(audio_log,"play=failed"));
    CHECK(audio_boot_tone_enabled(CBI_F_VERBOSE) && !audio_boot_tone_enabled(0) && !audio_boot_tone_enabled(CBI_F_VERBOSE|CBI_F_SAFE_MODE) && !audio_boot_tone_enabled(CBI_F_VERBOSE|CBI_F_TEST_REQUEST));
    CHECK(boot_sample(0)==0 && boot_sample(AUDIO_RATE-1)==0 && boot_sample(108)==8192 && boot_sample(132)==-8192);
    for(unsigned i=96;i<AUDIO_RATE-144;i++) CHECK(boot_sample(i)==boot_sample(i+48));
    g_boot.flags=0;first_playback=playback_logged=false;audio.ready=false;memset(&ac97,0,sizeof(ac97));
    puts("audio diagnostics: init/play record grammar, snapshot counts and L-only exact 1kHz boot waveform PASS");
}
static void cs4297a_setup(struct ac97_device *d, bool vra)
{
    hardware_setup(d);hw.codec_model=true;d->software_master=false;
    hw.codec[0x7c/2]=0x4352;hw.codec[0x7e/2]=0x5936;
    hw.codec[0]=0x10;hw.codec[4/2]=0x8000;hw.codec[0x68/2]=0x8000;
    hw.codec[0x28/2]=0x0200 | vra;hw.codec[0x2a/2]=0;
    hw.codec[0x2c/2]=vra?44100:48000;
    audio.master=(struct ciuki_mixer_master){.left=50,.right=50};
}
static void test_cs4297a_codec(void)
{
    struct ac97_device d;
    for(unsigned vra=0;vra<2;vra++) {
        /* VRA=1 is a synthetic compatibility case, not real CS4297A silicon. */
        cs4297a_setup(&d,vra);
        CHECK(!ac97_codec_prepare(&d) && d.codec_id==0x43525936 && d.rate==48000);
        CHECK(d.raw_rate==48000 && d.raw_ext_control==vra && !d.quarantine);
        CHECK(hw.codec[4/2]==0x0404 && hw.codec[0x68/2]==0);
        if(vra) CHECK(trace_at(0x12a,1)<trace_at(0x12c,48000));
        else for(unsigned i=0;i<hw.trace_count;i++)CHECK(hw.trace[i].port!=0x12c);
    }
    cs4297a_setup(&d,false);hw.ready_delay=40;hw.power_delay=70;hw.post_delay=2;
    CHECK(!ac97_controller_reset(&d) && !ac97_codec_prepare(&d) && hw.tick>=111 && hw.tick<500);
    CHECK(d.power==0xf && d.rate==48000);
    /* Optional/RO register returns zero: effective fixed output is still 48k. */
    cs4297a_setup(&d,false);hw.codec[0x2c/2]=0;
    CHECK(!ac97_codec_prepare(&d) && d.rate==48000 && !d.raw_rate && !d.raw_ext_control);
    cs4297a_setup(&d,true);hw.rate_stuck=true;
    CHECK(!ac97_codec_prepare(&d) && d.rate==48000 && d.raw_rate==44100 && !d.raw_ext_control);
    CHECK(trace_at(0x12a,1)<trace_at(0x12c,48000) && trace_at(0x12c,48000)<trace_at(0x12a,0));
    cs4297a_setup(&d,true);hw.vra_enable_stuck=true;
    CHECK(!ac97_codec_prepare(&d) && d.rate==48000 && !d.raw_ext_control);
    for(unsigned i=0;i<hw.trace_count;i++)CHECK(hw.trace[i].port!=0x12c);
    cs4297a_setup(&d,true);hw.rate_stuck=hw.vra_disable_stuck=true;
    CHECK(ac97_codec_prepare(&d)==-EIO && !strcmp(d.failure.stage,"codec_rate"));
    CHECK(d.failure.ext_control==1 && d.failure.rate==44100 && !d.rate);
    cs4297a_setup(&d,false);hw.codec[0x2c/2]=0xffff;
    CHECK(ac97_codec_prepare(&d)==-EIO && !d.rate && !d.codec_changed && d.quarantine);
    puts("audio CS4297A: fixed48/read-only rate, synthetic VRA enable/readback/fallback, slow ready and invalid reads PASS");
}
static void ich3_setup(void)
{
    static struct ac97_bd bdl[32];static struct audio_frame buffers[32][256];
    cs4297a_setup(&ac97,false);hw.ich3=hw.any_pcm=true;
    memset(bdl,0,sizeof(bdl));memset(buffers,0xa5,sizeof(buffers));
    ac97.bdl=bdl;ac97.bdl_phys=0x4000;
    for(unsigned i=0;i<32;i++) { ac97.pcm[i]=buffers[i];bdl[i].address=0x8000+i*1024; }
    ac97.pci=(struct pci_func){.vendor=0x8086,.device=0x2485,.command=5,.irq_line=11};
    ac97.command=5;hw.pci_command=5;
    for(unsigned i=0;i<12;i++)ac97.claims[i]=-1;
}
static void test_ich3_bringup(void)
{
    /* Reset-state DCH requires neither CIV!=LVI nor a completion IRQ. */
    ich3_setup();CHECK(!hw.bdbar && !hw.remaining && hw.civ==hw.lvi);
    CHECK(!ac97_pause(&ac97) && hw.sr==AC97_DCH && !hw.resets && !hw.starts);
    for(unsigned variant=0;variant<4;variant++) {
        ich3_setup();
        if(variant==1) { hw.codec[0x28/2]|=1;hw.codec[0x2c/2]=44100; }
        if(variant==2) { hw.ready_delay=40;hw.power_delay=50;hw.reset_delay=4;hw.start_delay=6;hw.post_delay=2;hw.stop_after=150; }
        if(variant==3)hw.exhausted_start=true;
        CHECK(!controller_activate(&ac97) && !ac97.quarantine && !ac97.running && !ac97.stopping);
        CHECK(hw.starts==1 && hw.resets==2 && hw.pci_command==5 && hw.bdbar==0x4000 && hw.sr==AC97_DCH);
        CHECK(!ac97.published && !ac97.retired && !ac97.fetched && ac97.rate==48000 && hw.tick<500);
        CHECK(trace_at(0x21b,2)<trace_at(0x210,0x4000));
        CHECK(trace_at(0x12a,variant==1?1:0)<trace_at(0x215,1));
        CHECK(trace_at(0x215,1)<trace_at(0xcfc,5) && trace_at(0xcfc,5)<trace_at(0x21b,1));
        for(unsigned i=0;i<hw.trace_count;i++) if(hw.trace[i].port==0x21b)CHECK(!(hw.trace[i].value&0x1c));
        bool selected=dma_selected; dma_selected=false; ac97.ready=audio.ready=true;
        uint32_t phys=ac97.bdl_phys; uint16_t master=ac97.saved_master;
        CHECK(!audio_backend_suspend() && !ac97.ready);
        CHECK(!audio_backend_resume() && ac97.ready && ac97.bdl_phys==phys && ac97.saved_master==master);
        dma_selected=selected;
    }
    /* Sample requests absent (zero-rate VRA) cannot prove a start. */
    ich3_setup();hw.pci_command=1;ac97.activation_deadline=30;
    CHECK(!channel_reset(&ac97,30));transport_publish(&ac97);hw.pci_command=5;
    hw.codec[0x2a/2]=1;hw.codec[0x2c/2]=0;
    CHECK(transport_prove(&ac97)==-ETIMEDOUT && hw.tick==30 && hw.resets==1);
    CHECK(!strcmp(ac97.failure.stage,"dma_start") && ac97.failure.status[1]==AC97_DCH);
    for(unsigned fault=0;fault<4;fault++) {
        ich3_setup();
        if(fault==0)hw.start_stuck=true;
        if(fault==1)hw.stop_stuck=true;
        if(fault==2)hw.reset_stuck=true;
        if(fault==3)hw.run_clear_stuck=true;
        int err=controller_activate(&ac97);
        CHECK(err==(fault==0?-ETIMEDOUT:-EIO) && hw.tick>=500 && hw.tick<510 && ac97.failure.stage);
        CHECK(!strcmp(ac97.failure.stage,fault==0?"dma_start":fault==2?"dma_reset":"dma_pause"));
        unsigned resets=hw.resets;uint32_t canary=ac97.bdl[0].address;
        /* A start timeout can still prove a safe stop within cleanup's budget. */
        if(fault==0) { CHECK(!ac97_pause(&ac97) && !ac97.quarantine); }
        else { ac97_shutdown();CHECK(ac97.quarantine && audio.quarantined && hw.resets==resets && ac97.bdl[0].address==canary); }
        audio.quarantined=false;
    }
    ich3_setup();hw.bdbar_stuck=true;
    CHECK(controller_activate(&ac97)==-EIO && !strcmp(ac97.failure.stage,"dma_bdbar") && !hw.starts && !(hw.pci_command&4));
    /* The captured T23 power=0000 case now reaches the silent DMA proof. */
    ich3_setup();hw.power_stuck=true;hw.input_sr=AC97_DCH|AC97_BCIS;hw.mic_sr=AC97_DCH|AC97_LVBCI;
    CHECK(!controller_activate(&ac97) && hw.tick>=5000 && hw.tick<5010 && hw.starts==1);
    CHECK(ac97.analog_warning && !ac97.power && !ac97.failure.stage && !ac97.quarantine && !ac97.running);
    audio.quarantined=false;memset(&ac97,0,sizeof(ac97));
    puts("audio ICH3: reset/default DCH, valid silent BDL before BME, bounded start/stop, failures retained and analog warning PASS");
}
static void test_codec_power_policy(void)
{
    ich3_setup();hw.power_stuck=hw.reset_defaults=true;hw.post_delay=2;
    hw.global_control=0x0a; /* BIOS link off; cold reset must clear it. */
    hw.codec[0x26/2]=0xff00;hw.codec[0x5e/2]=0xffff;hw.codec[0x60/2]=0;
    hw.codec[2/2]=hw.codec[0x18/2]=0; /* the physical capture's zeros */
    unsigned warnings=analog_warning_logs, accepted=response_warning_logs;
    CHECK(!controller_activate(&ac97) && ac97.analog_warning && !ac97.quarantine);
    CHECK(hw.codec_resets==1 && hw.starts==1 && hw.resets==2 && !hw.cas_owned && !hw.posted);
    CHECK(hw.tick>=5000 && hw.tick<5200 && !ac97.ready && !ac97.running && !ac97.failure.stage);
    CHECK(analog_warning_logs==warnings+1 && response_warning_logs==accepted+1);
    CHECK(!ac97.power && ac97.master==0x0404 && ac97.pcm_volume==0x0808 && ac97.codec_valid==7);
    CHECK(hw.codec[0x5e/2]==0x80 && hw.codec[0x60/2]==1 && !hw.codec[0x68/2]);
    CHECK(ac97.saved_master==0x8000 && ac97.saved_pcm==0x8808 && !ac97.saved_power);
    CHECK(trace_at(0x100,0)<trace_at(0x126,0));
    CHECK(trace_at(0x126,0)<trace_at(0x102,0x8101) && trace_at(0x102,0x8101)<trace_at(0x102,0x8000));
    CHECK(trace_at(0x102,0x8000)<trace_at(0x21b,1));
    CHECK(strstr(audio_log,"stage=dma_proved reg26=0000 reg02=0404 reg18=0808 valid=07"));
    CHECK(!ac97_codec_restore(&ac97) && hw.codec[2/2]==0x8000 && hw.codec[0x18/2]==0x8808);

    /* Calibration beyond the old 500 ms cap, still below five seconds. */
    ich3_setup();hw.power_delay=750;
    CHECK(!controller_activate(&ac97) && !ac97.analog_warning && hw.tick>=750 && hw.tick<800 && hw.starts==1);
    /* The warning never grants admission if DMA cannot start. */
    ich3_setup();hw.power_stuck=hw.start_stuck=true;
    CHECK(controller_activate(&ac97)==-ETIMEDOUT && !ac97.ready && ac97.analog_warning);
    CHECK(!strcmp(ac97.failure.stage,"dma_start") && hw.tick>=5500 && hw.tick<5510);

    /* Entire codec absent, including ID, despite the controller ready flag. */
    ich3_setup();hw.zero_reads=true;
    CHECK(controller_activate(&ac97)==-EIO && !hw.starts && !hw.codec_resets);
    CHECK(!strcmp(ac97.failure.stage,"codec_identity") && !strcmp(ac97.codec_error,"identity_invalid"));
    CHECK(strstr(audio_log,"stage=codec_identity") && strstr(audio_log,"access=identity_invalid"));
    /* Plausible ID/rate cannot excuse stale/ignored analog-register writes. */
    ich3_setup();hw.mixer_zero=true;
    accepted=response_warning_logs;
    CHECK(controller_activate(&ac97)==-EIO && !hw.starts && !ac97.ready);
    CHECK(!strcmp(ac97.failure.stage,"codec_response") && strstr(audio_log,"access=write_mismatch"));
    CHECK(response_warning_logs==accepted && !ac97.power && !ac97.master && !ac97.pcm_volume);
    ich3_setup();hw.master_stuck=true;
    CHECK(controller_activate(&ac97)==-EIO && !hw.starts && !strcmp(ac97.failure.stage,"codec_response"));

    /* Timeout with zero data is never downgraded to an analog warning. RCS
     * clear must not consume unrelated W1C GPI/resume status. */
    ich3_setup();hw.read_timeout_reg=0x26;hw.power_stuck=true;hw.global_status=0xc01;
    CHECK(controller_activate(&ac97)==-EIO && !hw.starts && !ac97.analog_warning);
    CHECK(!strcmp(ac97.codec_error,"read_timeout") && !strcmp(ac97.failure.stage,"codec_reset"));
    CHECK((hw.global_status&0x8c01)==0xc01 && (ac97.global_status&(1u<<15)));
    ich3_setup();hw.busy=true;
    CHECK(controller_activate(&ac97)==-ETIMEDOUT && hw.tick==101 && !hw.codec_resets && !hw.starts);
    CHECK(!strcmp(ac97.codec_error,"cas_timeout"));
    uint16_t value;
    for(unsigned fault=0;fault<2;fault++) {
        ich3_setup();
        if(fault)hw.ready_stuck=true;else hw.global_control=0x0a;
        CHECK(ac97_codec_read(&ac97,2,&value,500)==-EIO && !hw.codec_reads && !hw.cas_owned && !hw.writes);
        CHECK(!strcmp(ac97.codec_error,fault?"primary_not_ready":"link_off_or_reset"));
    }
    /* QEMU-style codec identity/software gain still traverses the proof. */
    ich3_setup();hw.codec[0x7c/2]=0x8384;hw.codec[0x7e/2]=0x7600;
    ac97.software_master=true;ac97.pcm_unity=0;
    CHECK(!controller_activate(&ac97) && !ac97.analog_warning && hw.starts==1 && hw.resets==2);
    CHECK(!ac97.master && !ac97.pcm_volume && ac97.rate==48000 && hw.tick<500);
    memset(&ac97,0,sizeof(ac97));
    puts("audio codec power: register reset, 5s warning with response+DMA proof, zero/stale reads, CAS ownership, RCS/link errors, QEMU model PASS");
}
static void qemu_setup(void)
{
    ich3_setup();hw.qemu_model=true;hw.global_control=0;
    ac97.pci.device=0x2415;ac97.software_master=true;ac97.pcm_unity=0;
    hw.codec[0x7c/2]=0x8384;hw.codec[0x7e/2]=0x7600;
    hw.codec[0x28/2]=0x0809;hw.codec[0x2a/2]=0x0009;
    hw.codec[0]=0;hw.reset_defaults=true;
}
static void test_controller_reset_models(void)
{
    uint32_t flags=g_boot.flags;
    uint16_t value;
    /* Prove the physical fake returns FFFF while reset or readiness blocks
     * the link, and that normal activation never performs those reads. */
    ich3_setup();hw.global_control=0;hw.cas_owned=true;
    CHECK(mock_read(&hw,0x12a,2)==0xffff);
    hw.global_control=2;hw.ready_at=750;hw.cas_owned=true;
    CHECK(mock_read(&hw,0x12c,2)==0xffff && hw.unready_codec_reads==2);
    ich3_setup();hw.ready_delay=750;
    unsigned cold=cold_reset_logs, qemu=qemu_reset_logs;
    CHECK(!controller_activate(&ac97) && hw.tick>=751 && hw.tick<1000);
    CHECK(!hw.unready_codec_reads && cold_reset_logs==cold+1 && qemu_reset_logs==qemu);
    CHECK(hw.global_control==2 && hw.starts==1 && hw.resets==2);

    /* Exact upstream divergence: zero persists after BOTH reset requests,
     * PCR is already set, and word mixer reads still return real data. */
    g_boot.flags=flags|CBI_F_SMBIOS_QEMU;qemu_setup();
    hw.pci_command=1; /* raw reset-model check also requires BME clear */
    mock_write(&hw,0x22c,2,4);mock_write(&hw,0x22c,4,4);
    CHECK(!hw.global_control && mock_read(&hw,0x230,4)==0x100);
    hw.cas_owned=true;CHECK(mock_read(&hw,0x17c,2)==0x8384);
    qemu_setup();cold=cold_reset_logs;qemu=qemu_reset_logs;
    CHECK(!controller_activate(&ac97) && !hw.global_control && !ac97.analog_warning);
    CHECK(qemu_reset_logs==qemu+1 && cold_reset_logs==cold && !hw.unready_codec_reads);
    CHECK(hw.codec_resets==1 && hw.starts==1 && hw.resets==2 && !hw.cas_owned && !hw.posted);
    CHECK(ac97.codec_id==0x83847600 && ac97.codec_valid==7 && ac97.rate==48000);
    CHECK(!ac97.master && !ac97.pcm_volume && hw.tick<500 && !ac97.failure.stage);
    CHECK(trace_at(0x22c,0)<trace_at(0x22c,2));

    /* A future compliant QEMU controller takes the ordinary cold path. */
    qemu_setup();hw.qemu_model=false;hw.global_control=2;hw.ready_delay=12;
    cold=cold_reset_logs;qemu=qemu_reset_logs;
    CHECK(!controller_activate(&ac97) && cold_reset_logs==cold+1 && qemu_reset_logs==qemu);
    CHECK(hw.global_control==2 && !hw.unready_codec_reads && hw.starts==1);

    /* The exception requires the boot flag AND both PCI identity fields.
     * Software attenuation by itself must never relax a physical reset. */
    for(unsigned fault=0;fault<3;fault++) {
        g_boot.flags=flags|CBI_F_SMBIOS_QEMU;qemu_setup();
        if(fault==0)g_boot.flags&=~CBI_F_SMBIOS_QEMU;
        if(fault==1)ac97.pci.device=0x2485;
        if(fault==2)ac97.pci.vendor=0x1039;
        CHECK(controller_activate(&ac97)==-EIO && !hw.codec_reads && !hw.starts);
        CHECK(!strcmp(ac97.failure.stage,"controller_reset"));
        CHECK(ac97_codec_read(&ac97,2,&value,500)==-EIO && !hw.codec_reads);
        CHECK(!strcmp(ac97.codec_error,"link_off_or_reset"));
    }
    g_boot.flags=flags|CBI_F_SMBIOS_QEMU;
    /* Even on the twin, missing readiness, bad reads, RCS and CAS cannot
     * be accepted; synthetic fault injection extends the upstream model. */
    qemu_setup();hw.ready_stuck=true;
    CHECK(controller_activate(&ac97)==-ETIMEDOUT && hw.tick==1000 && !hw.codec_reads && !hw.starts);
    qemu_setup();hw.codec[0x7c/2]=hw.codec[0x7e/2]=0xffff;
    CHECK(controller_activate(&ac97)==-EIO && !hw.starts && !strcmp(ac97.failure.stage,"codec_identity"));
    qemu_setup();hw.read_timeout_reg=0x26;
    CHECK(controller_activate(&ac97)==-EIO && !hw.starts && !strcmp(ac97.codec_error,"read_timeout"));
    qemu_setup();hw.busy=true;
    CHECK(controller_activate(&ac97)==-ETIMEDOUT && !hw.codec_reads && !hw.starts && hw.tick==101);
    qemu_setup();hw.cold_stuck=true;hw.global_control=8;
    CHECK(controller_activate(&ac97)==-EIO && !hw.codec_reads && !hw.starts);
    qemu_setup();hw.global_control=4;
    CHECK(ac97_codec_read(&ac97,2,&value,500)==-EIO && !hw.codec_reads);

    /* With the QEMU flag set, real ICH3 still rejects failed release and
     * retains its bounded primary-ready wait without accessing NAM. */
    ich3_setup();hw.release_stuck=true;
    CHECK(controller_activate(&ac97)==-EIO && !hw.codec_reads && !hw.starts);
    ich3_setup();hw.ready_stuck=true;
    CHECK(controller_activate(&ac97)==-ETIMEDOUT && hw.tick==1000 && !hw.codec_reads && !hw.starts);
    g_boot.flags=flags;memset(&ac97,0,sizeof(ac97));
    puts("audio reset models: physical gated NAM, QEMU ignored GC_CR/GC_WR, strict identity/readiness/access gates and both DMA proofs PASS");
}
static uint64_t boot_host_tick;
static unsigned boot_mixed_frames;
static bool boot_traffic_logged;
static struct ciuki_mixer_master boot_expected_master;
static uint16_t boot_expected_codec;
static unsigned boot_peak;
static void boot_host_worker(void)
{
    CHECK(!memcmp(&audio.master,&boot_expected_master,sizeof(audio.master))&&ac97.master==boot_expected_codec);
    unsigned elapsed=(unsigned)(g_ticks-boot_host_tick);boot_host_tick=g_ticks;hw.tick=g_ticks;
    if(ac97.running) {
        mock_advance(elapsed*96);
        if (hw.sr & (AC97_BCIS | AC97_LVBCI)) CHECK(ac97_irq(11,"ac97"));
    }
    audio_service();
    for(unsigned slot=0;slot<32;slot++)for(unsigned i=0;i<AUDIO_QUANTUM;i++) {
        int sample=ac97.pcm[slot][i].left;unsigned peak=(unsigned)(sample<0?-sample:sample);
        if(peak>boot_peak)boot_peak=peak;
    }
    if (slow_playback_log && audio.running && !boot_traffic_logged) {
        boot_traffic_logged=true; klog("[usb] verbose traffic during native playback");
        CHECK(serial_is_buffered);
    }
    if(audio.streams[0]) boot_mixed_frames=(unsigned)audio.streams[0]->consumed;
}
static void test_boot_transport_case(unsigned left,unsigned right,unsigned mute,bool software)
{
    static struct ac97_bd bdl[32];static struct audio_frame buffers[32][256];
    memset(buffers,0,sizeof(buffers));
    hardware_setup(&ac97);hw.any_pcm=true;ac97.software_master=software;ac97.ready=true;
    ac97.bdl=bdl;for(unsigned i=0;i<32;i++)ac97.pcm[i]=buffers[i];
    audio.ready=true;audio.error=0;audio.running=false;audio.output=0;audio.played_output=0;
    audio.master=(struct ciuki_mixer_master){.version=1,.size=32,.left=left,.right=right,.mute=mute,.save_state=CIUKI_MIXER_SAVED};
    audio.master_in_codec=!software;
    CHECK(!ac97_set_master(&ac97,&audio.master));
    uint16_t volume=ac97.master;unsigned pages=pages_used, heap=heap_blocks;
    boot_expected_master=audio.master;boot_expected_codec=volume;boot_peak=0;
    first_playback=playback_logged=false;idle_since=non_silent_end=0;
    g_ticks=boot_host_tick=5000;hw.tick=g_ticks;g_boot.flags=CBI_F_VERBOSE;audio.caps.drain_ms=20;
    slow_playback_log=true; boot_traffic_logged=false;
    on_schedule=boot_host_worker;audio_boot_tone();on_schedule=0;
    slow_playback_log=false;
    CHECK(!audio.error && boot_mixed_frames==AUDIO_RATE && ac97.fetched>=AUDIO_RATE && ac97.irqs>0);
    CHECK(boot_traffic_logged && serial_is_buffered);
    CHECK(strstr(audio_log,"boot_tone=1khz frames=48000 result=0 restore=0"));
    CHECK(!memcmp(&audio.master,&boot_expected_master,sizeof(audio.master))&&ac97.master==volume);
    CHECK(boot_peak==(mute ? 0u : software ? 8192u*left/100u : 8192u));
    CHECK(!audio.streams[0] && pages_used==pages && heap_blocks==heap && !audio.commitment_pages);
    if(left==20 && !mute && !software) {
        uint32_t frames=0; on_schedule=boot_host_worker;
        CHECK(!audio_check_duration(10,&frames) && frames==10*AUDIO_RATE);
        on_schedule=0;
        CHECK(strstr(audio_log,"transport check10s frames=480000 underruns=0"));
        CHECK(strstr(audio_log,"irq_mean_us=") && !audio.commitment_pages);
    }
    CHECK(!ac97_stop(&ac97));audio.running=false;
    /* No worker progress: startup remains bounded and restores the master. */
    uint64_t before=g_ticks;audio_boot_tone();
    CHECK(g_ticks-before==3000 && strstr(audio_log,"result=-110 restore=0"));
    CHECK(ac97.master==volume && audio.master.mute==mute && !audio.streams[0] && pages_used==pages && heap_blocks==heap && !audio.commitment_pages);
    audio.ready=audio.master_in_codec=false;
    first_playback=playback_logged=false;idle_since=non_silent_end=0;g_boot.flags=0;memset(&ac97,0,sizeof(ac97));
    audio.master=(struct ciuki_mixer_master){.left=100,.right=100};
    puts("audio boot transport: 48000 copied frames consumed/fetched, IRQs, restored mute/volume and stream cleanup PASS");
}
static void test_boot_transport(void)
{
    test_boot_transport_case(0,25,1,false);
    test_boot_transport_case(20,20,0,true);
    test_boot_transport_case(73,73,0,true);
    test_boot_transport_case(20,20,0,false);
}
static void test_bdl(void)
{
    struct ac97_device d;hardware_setup(&d);
    struct ac97_bd bdl[32]={0};struct audio_frame buffers[32][256];
    memset(buffers,0xa5,sizeof(buffers));d.bdl=bdl;d.ready=true;
    for(unsigned i=0;i<32;i++)d.pcm[i]=buffers[i];
    struct audio_frame block[256];for(unsigned i=0;i<256;i++)block[i]=(struct audio_frame){123,-123};
    for(unsigned i=0;i<8;i++)CHECK(!ac97_publish(&d,block));
    CHECK(hw.lvi==7 && hw.lvi_writes==8); /* the lead policy lives in the service; the driver limits the ring (31) */
    CHECK(!ac97_start(&d));hw.sr=0;hw.civ=0;hw.piv=1;hw.remaining=512;
    for(unsigned absolute=1;absolute<100;absolute++) {
        hw.civ=absolute%32;hw.piv=(hw.civ+1)%32;hw.remaining=512;hw.tick++;
        CHECK(!ac97_progress(&d) && d.retired==absolute);
        struct audio_frame current= buffers[hw.civ][0],prefetch=buffers[hw.piv][0];
        CHECK(!ac97_publish(&d,block));
        CHECK(!memcmp(&current,&buffers[hw.civ][0],sizeof(current)) && !memcmp(&prefetch,&buffers[hw.piv][0],sizeof(prefetch)));
    }
    /* Ring limit: 31 outstanding periods, then -EAGAIN (idle-tail cushion of 28 fits). */
    for(unsigned i=0;i<23;i++)CHECK(!ac97_publish(&d,block));
    CHECK(d.published-d.retired==31 && ac97_publish(&d,block)==-EAGAIN);
    uint64_t fetched=d.fetched;
    CHECK(!ac97_stop(&d) && d.fetched==fetched);
    d.frame_base=1000000;
    for(unsigned i=0;i<8;i++)CHECK(!ac97_publish(&d,block));
    CHECK(!ac97_start(&d));hw.sr=0;hw.piv=1;hw.remaining=512;
    CHECK(!ac97_progress(&d) && d.fetched==fetched);
    hw.remaining=384;CHECK(!ac97_progress(&d) && d.fetched==fetched+64);
    hw.sr=AC97_FIFOE;CHECK(!ac97_progress(&d) && d.fifo_errors==1 && !(hw.sr&AC97_FIFOE));
    hw.civ=(hw.civ+10)%32;CHECK(ac97_progress(&d)==-EIO);
    hardware_setup(&d);d.running=true;hw.cr=1;hw.sr=0;hw.stop_stuck=true;
    uint32_t canary[4]={1,2,3,4};d.bdl=(struct ac97_bd *)canary;
    CHECK(ac97_stop(&d)==-EIO && d.quarantine && hw.tick==500 && canary[0]==1 && canary[3]==4);
    CHECK(hw.cr==0); /* no reset/BDL overwrite after failed proof */
    hardware_setup(&d);d.running=true;hw.cr=1;hw.sr=0;hw.stop_after=400;hw.reset_stuck=true;d.bdl=(struct ac97_bd *)canary;
    CHECK(ac97_stop(&d)==-EIO && d.quarantine && hw.tick==500 && canary[0]==1);
    puts("audio DMA: 3 wraps, prefetched/current canaries, release-before-LVI, W1C, ambiguity and failed-stop retention PASS");
}
static void test_cursor_handoff(void)
{
    struct ac97_device d; hardware_setup(&d);
    d.running=true; d.published=160; d.retired=152; d.last_progress=hw.tick;
    d.generation_fetched=152*AUDIO_QUANTUM+200; d.fetched=d.generation_fetched;
    hw.cr=1; hw.sr=0; hw.civ=24; hw.piv=25; hw.lvi=31; hw.remaining=0;
    uint64_t fetched=d.fetched;
    CHECK(ac97_progress(&d)==-EAGAIN && d.fetched==fetched && d.retired==152);
    /* PICB reloads before CIV changes, another documented handoff sample. */
    hw.remaining=512; hw.tick++;
    CHECK(ac97_progress(&d)==-EAGAIN && d.fetched==fetched && d.retired==152);
    hw.civ=25; hw.piv=26; hw.remaining=448; hw.tick++;
    CHECK(!ac97_progress(&d) && d.retired==153 && d.generation_fetched==153*AUDIO_QUANTUM+32 && !d.cursor_retrying);
    /* Ring wrap: zero PICB with a new CIV must not commit a full buffer. */
    d.retired=159; d.published=167; d.generation_fetched=159*AUDIO_QUANTUM+200;
    d.fetched=d.generation_fetched; d.last_progress=hw.tick;
    hw.civ=0; hw.piv=1; hw.lvi=6; hw.remaining=0; fetched=d.fetched;
    CHECK(ac97_progress(&d)==-EAGAIN && d.retired==159 && d.fetched==fetched);
    hw.remaining=448; hw.tick++;
    CHECK(!ac97_progress(&d) && d.retired==160 && d.generation_fetched==160*AUDIO_QUANTUM+32);
    /* A stuck zero count and a persistent regression still fail locally. */
    hw.remaining=0;
    CHECK(ac97_progress(&d)==-EAGAIN); hw.tick+=3;
    CHECK(ac97_progress(&d)==-EIO && d.deadline_misses==1);
    d.cursor_retrying=false; hw.remaining=512; d.last_progress=hw.tick;
    CHECK(ac97_progress(&d)==-EAGAIN); hw.tick+=3;
    CHECK(ac97_progress(&d)==-EIO && d.deadline_misses==2);
    /* A real DCH is never retried or replayed. */
    d.cursor_retrying=false; hw.remaining=0; hw.sr=AC97_DCH;
    CHECK(ac97_progress(&d)==-EIO && d.dma_halts==1);
    puts("audio physical cursor: zero/reload handoffs, wrap, bounded retries and genuine halt PASS");
}
static void test_formats(void)
{
    audio.ready=true;audio.master.left=audio.master.right=100;audio.linear_resampling=true;
    for(unsigned format=1;format<=2;format++)for(unsigned channels=1;channels<=2;channels++) {
        struct audio_stream *s;CHECK(!audio_stream_open(&s));
        struct ciuki_audio_format f={1,32,48000,format,channels,0,{0}};
        CHECK(!audio_stream_format(s,&f));
        uint8_t bytes[8]={0,255,128,128,0,128,255,127};
        if(format==2) { bytes[0]=0;bytes[1]=128;bytes[2]=255;bytes[3]=127; }
        unsigned frame=channels*(format==1?1:2);
        CHECK(audio_stream_enqueue(s,bytes,frame)==(int)frame);
        struct audio_frame out;audio_mix(&out,1);
        CHECK(out.left==-32768 && out.right==(channels==1?-32768:format==1?32512:32767));
        CHECK(s->accepted==1&&s->consumed==1);
        f.output_rate=0;
        CHECK(audio_stream_format(s,&f)==-EBUSY);
        audio_stream_reset(s);CHECK(!s->queued&&!s->phase);audio_stream_close(s);
    }
    for(unsigned rate=8000;rate<=48000;rate++) {
        struct audio_stream *s;CHECK(!audio_stream_open(&s));
        s->rate=rate;s->draining=true;s->drain_goal=64;
        struct audio_frame source[64];for(unsigned i=0;i<64;i++)source[i]=(struct audio_frame){(int16_t)(i*200-6000),(int16_t)(6000-i*200)};
        CHECK(audio_stream_enqueue(s,source,sizeof(source))==sizeof(source));
        struct audio_frame out[256];unsigned phase=0,index=0;
        audio_mix(out,256);
        for(unsigned i=0;i<256;i++) {
            if(index<64) {
                int a=source[index].left,b=source[index<63?index+1:index].left;
                CHECK(out[i].left==a+(b-a)*(int)phase/48000);
                phase+=rate;if(phase>=48000){phase-=48000;index++;}
            } else CHECK(!out[i].left&&!out[i].right);
        }
        CHECK(s->phase==phase);audio_stream_close(s);
    }
    struct audio_stream *s;CHECK(!audio_stream_open(&s));s->rate=11025;
    struct audio_frame source[128];for(unsigned i=0;i<128;i++)source[i]=(struct audio_frame){(int16_t)(i*97),-(int16_t)(i*97)};
    CHECK(audio_stream_enqueue(s,source,sizeof(source))==sizeof(source));
    struct audio_frame whole[256],split[256];audio_mix(whole,256);audio_stream_reset(s);
    CHECK(audio_stream_enqueue(s,source,sizeof(source))==sizeof(source));audio_mix(split,17);audio_mix(split+17,239);
    CHECK(!memcmp(whole,split,sizeof(whole)));audio_stream_close(s);
    CHECK(!audio_stream_open(&s));s->rate=8000;s->phase=40000;
    struct audio_frame extrema[2]={{-32768,32767},{32767,-32768}},interpolated;
    CHECK(audio_stream_enqueue(s,extrema,sizeof(extrema))==sizeof(extrema));audio_mix(&interpolated,1);
    CHECK(interpolated.left==21844 && interpolated.right==-21845);audio_stream_close(s);
    CHECK(!audio_stream_open(&s));
    struct audio_frame physical[3]={{10000,10000},{10000,10000},{10000,10000}}, played;
    CHECK(audio_stream_enqueue(s,physical,sizeof(physical))==sizeof(physical));
    audio.master_in_codec=true;audio.master.left=50;audio.master.right=0;
    audio_mix(&played,1);CHECK(played.left==10000 && !played.right); /* codec supplies master attenuation */
    audio.master.mute=1;audio_mix(&played,1);CHECK(!played.left && !played.right);
    audio.master_in_codec=false;audio.master.mute=0;audio.master.left=audio.master.right=100;audio_stream_close(s);
    struct audio_stream *all[8];for(unsigned i=0;i<8;i++)CHECK(!audio_stream_open(&all[i]));
    struct audio_stream *extra;CHECK(audio_stream_open(&extra)==-ENOMEM);
    struct audio_frame positive={30000,30000},negative={-30000,-30000},out;
    CHECK(audio_stream_enqueue(all[0],&positive,4)==4&&audio_stream_enqueue(all[1],&positive,4)==4);
    audio.master.left=audio.master.right=50;audio_mix(&out,1);CHECK(out.left==30000);
    audio.master.left=audio.master.right=100;
    CHECK(audio_stream_enqueue(all[0],&positive,4)==4&&audio_stream_enqueue(all[1],&positive,4)==4);
    audio_mix(&out,1);CHECK(out.left==32767);
    CHECK(audio_stream_enqueue(all[0],&negative,4)==4&&audio_stream_enqueue(all[1],&negative,4)==4);
    audio_mix(&out,1);CHECK(out.left==-32768);
    CHECK(audio_stream_enqueue(all[0],&positive,4)==4&&audio_stream_enqueue(all[1],&negative,4)==4);
    audio_mix(&out,1);CHECK(out.left==0);
    for(unsigned i=0;i<8;i++)audio_stream_close(all[i]);
    CHECK(!audio.commitment_pages);
    for(int failure=0;failure<3;failure++) {
        unsigned before=pages_used,heap_before=heap_blocks;
        alloc_fail=failure;CHECK(audio_stream_open(&s)==-ENOMEM);alloc_fail=-1;
        CHECK(pages_used==before && heap_blocks==heap_before && !audio.commitment_pages);
    }
    audio.linear_resampling=false;
    puts("audio converter: every integer rate 8000..48000, all formats, mono/stereo, sum/master/clipping and split phase PASS");
}
static void test_shutdown(void)
{
    for(unsigned fault=0;fault<2;fault++) {
        unsigned before=pages_used;hardware_setup(&ac97);
        resource_releases=resource_quarantines=irq_removals=0;
        for(unsigned i=0;i<12;i++) {
            ac97.claims[i]=i;ac97.claim_generation[i]=100+i;
            audio_resources[i]=(struct resource){.generation=100+i,.state=RS_CLAIMED};
        }
        ac97.bdl_phys=pmm_alloc();CHECK(ac97.bdl_phys);ac97.bdl=P2V(ac97.bdl_phys);
        for(unsigned i=0;i<8;i++){ac97.payload_pages[i]=pmm_alloc();CHECK(ac97.payload_pages[i]);}
        audio.commitment_pages=9;ac97.ready=true;
        if(fault) {
            for(unsigned i=0;i<12;i++)CHECK(!registry_activate(i,100+i));
            ac97.touched=ac97.running=ac97.irq_attached=true;ac97.pci.irq_line=11;
            hw.cr=1;hw.sr=0;hw.stop_stuck=true;
        }
        uint32_t canary=ac97.bdl[0].address;
        audio.initialized=true; power_stopped=false;
        audio_locks_init();
        for (int lock=0;lock<2;lock++) {
            power_lock_fault=lock;
            CHECK(audio_power_quiesce()==-EBUSY && !audio_lock.control.owner && !audio_lock.service.owner && !resource_releases);
        }
        power_lock_fault=-1;
        CHECK(audio_power_quiesce()==(fault ? -EIO : 0));
        if (!fault) CHECK(!audio_power_quiesce()); /* successful barrier is idempotent */
        if(fault) {
            CHECK(ac97.quarantine && audio.quarantined && resource_quarantines==12 && !resource_releases);
            CHECK(pages_used==before+9 && audio.commitment_pages==9 && ac97.bdl[0].address==canary && irq_removals==1);
            hw.stop_stuck=false;ac97_shutdown();
            CHECK(hw.cr==0 && pages_used==before+9 && !resource_releases && ac97.bdl[0].address==canary);
            /* Host teardown owns this fake device; production retained every page. */
            pmm_free(ac97.bdl_phys);for(unsigned i=0;i<8;i++)pmm_free(ac97.payload_pages[i]);
            audio.commitment_pages=0;audio.quarantined=false;
        } else {
            CHECK(resource_releases==12 && !resource_quarantines && pages_used==before && !audio.commitment_pages);
            CHECK(!hw.writes); /* refused admission before any hardware takeover */
        }
    }
    memset(&ac97,0,sizeof(ac97));
    power_stopped=false;
    puts("audio shutdown: preactivation claims released; unproved stop retains all nine DMA pages/claims; no quarantine reset PASS");
}
static void test_codec_failure_release(void)
{
    for (unsigned fault = 0; fault < 3; fault++) {
        unsigned before = pages_used;
        ich3_setup(); hw.post_delay = 200; /* reset write holds CAS beyond 100 ms */
        CHECK(controller_activate(&ac97) == -ETIMEDOUT);
        CHECK(!ac97.dma_enabled && !hw.starts && ac97.failure.stage &&
              !strcmp(ac97.failure.stage,"codec_reset") && !strcmp(ac97.codec_error,"cas_timeout"));
        ac97.activation_deadline=0;
        resource_releases=resource_quarantines=irq_removals=0;
        for (unsigned i=0;i<12;i++) {
            ac97.claims[i]=(int)i;ac97.claim_generation[i]=100+i;
            audio_resources[i]=(struct resource){.type=i==2 ? RES_IRQ : RES_MMIO,
                .start=i==2 ? 11u : i*4096u,.end=i==2 ? 12u : (i+1)*4096u,
                .shareable=i==2,.generation=100+i,.state=RS_ACTIVE};
        }
        ac97.bdl_phys=pmm_alloc();ac97.bdl=P2V(ac97.bdl_phys);
        for(unsigned i=0;i<8;i++)ac97.payload_pages[i]=pmm_alloc();
        audio.commitment_pages=9;audio.quarantined=false;audio.reason="codec_reset";
        unsigned resets=hw.resets, reads=hw.codec_reads;
        if(fault==1)hw.input_sr=0; /* another channel cannot prove stop */
        if(fault==2)ac97.dma_enabled=true; /* later DMA fault cannot use this rollback */
        ac97_shutdown();
        CHECK(hw.resets==resets && hw.codec_reads==reads && !hw.starts && !irq_removals);
        if(!fault) {
            CHECK(resource_releases==12 && !resource_quarantines && !ac97.quarantine && !audio.quarantined);
            CHECK(pages_used==before && !audio.commitment_pages && !(hw.pci_command&5));
            CHECK(!strcmp(audio.reason,"codec_reset") && strstr(audio_log,"leases=released"));
        } else {
            CHECK(resource_quarantines==12 && !resource_releases && ac97.quarantine && pages_used==before+9);
            pmm_free(ac97.bdl_phys);for(unsigned i=0;i<8;i++)pmm_free(ac97.payload_pages[i]);
            audio.commitment_pages=0;audio.quarantined=false;
        }
    }
    memset(&ac97,0,sizeof(ac97));
    puts("audio codec failure: pre-DMA CAS timeout releases IRQ/controller/pages; unproved input or prior BME retains quarantine PASS");
}
/* f4-05 hooks (weak in audio_dev.c; the VM sources are not linked here). */
static bool vm_attached_hook, vm_nonzero_hook;
static uint64_t delivered_calls, delivered_frames;
void audio_vm_delivered(const struct audio_frame *frames, unsigned count)
{
    CHECK(frames == quantum && count == AUDIO_QUANTUM);
    delivered_calls++; delivered_frames += count;
}
bool audio_vm_active(void) { return vm_active_hook; }
bool audio_vm_playing(void) { return vm_active_hook; }
bool audio_vm_attached(void) { return vm_attached_hook; }
void audio_vm_mix(int64_t (*sums)[2], unsigned frames)
{
    modeled_cycles += modeled_mix_us;
    if (vm_nonzero_hook) for (unsigned i=0;i<frames;i++) { sums[i][0]+=12000; sums[i][1]+=12000; }
}
/* The idle tail with a DOS VM attached keeps AUDIO_LEAD periods. A worker that
 * runs late can find the DMA on the last valid period (published-retired 1)
 * or halted at it; ac97_publish refuses the CIV/PIV slots. Either way the tail
 * must end as a normal transport stop, never as a backend failure, also when
 * a VM sound arrives in that service, and the next sound restarts it
 * (QEMU campaign 13, image 22320ccc: the backend died between VMPLAY stages
 * 4 and 5, after_pages 17 -> 8, no OPL3 event consumed). */
static void test_idle_tail_drain(void)
{
    static struct ac97_bd bdl[32]; static struct audio_frame buffers[32][AUDIO_QUANTUM];
    hardware_setup(&ac97); hw.any_pcm=true;
    ac97.bdl=bdl; ac97.ready=true; for(unsigned i=0;i<32;i++) ac97.pcm[i]=buffers[i];
    for(unsigned i=0;i<12;i++) ac97.claims[i]=-1;
    audio.ready=true; audio.error=0; audio.running=false; audio.output=0;
    audio.adaptive_lead=0; idle_since=non_silent_end=0;
    vm_attached_hook=vm_active_hook=true; g_ticks=hw.tick=1000;
    audio_service(); CHECK(audio.running && ac97.published==AUDIO_VM_LEAD);
    vm_active_hook=false; g_ticks++; hw.tick++; audio_service();
    CHECK(idle_since && ac97.published==AUDIO_TAIL_LEAD);
    /* Deep silence covers the measured 134 ms gap even with a paused VM. */
    mock_advance(134*96); g_ticks+=134; hw.tick+=134; audio_service();
    CHECK(!audio.error && audio.running && !audio.halts);
    /* Source arrival cuts only silence, without waiting for the deep tail. */
    vm_active_hook=true; audio_service();
    CHECK(!audio.error && audio.running && ac97.published-ac97.retired==audio.lead_periods);
    vm_active_hook=vm_attached_hook=false; audio.ready=audio.running=false;
    audio.adaptive_lead=0; idle_since=non_silent_end=0; memset(&ac97,0,sizeof(ac97));
    puts("audio idle tail: paused VM receives measured-gap cushion, source cuts proven silence PASS");
}
static void test_idle_tail_cursor_error(void)
{
    static struct ac97_bd bdl[32]; static struct audio_frame buffers[32][256];
    for(unsigned fault=0;fault<5;fault++) {
    hardware_setup(&ac97); hw.any_pcm=true;
    ac97.bdl=bdl; ac97.ready=true; for(unsigned i=0;i<32;i++) ac97.pcm[i]=buffers[i];
    for(unsigned i=0;i<12;i++) ac97.claims[i]=-1;
    audio.ready=true; audio.error=0; audio.running=false; audio.output=0; idle_since=0;
    audio.master=(struct ciuki_mixer_master){.left=100,.right=100};
    vm_attached_hook=vm_active_hook=true; g_ticks=1000;
    audio.adaptive_lead=0; non_silent_end=0;
    audio_service();
    hw.sr=0; hw.civ=1; hw.piv=2; hw.remaining=512;
    vm_nonzero_hook=fault!=4; g_ticks++; audio_service();
    CHECK(ac97.published==AUDIO_VM_LEAD+1 && buffers[AUDIO_VM_LEAD][0].left==(fault==4?0:12000));
    vm_nonzero_hook=vm_active_hook=false;
    /* Source becomes inactive after rendering silence; the earlier PCM is
     * still queued. Invalid CIV cannot establish that it was fetched. */
    ac97.touched=true;
    if(fault==0 || fault==4) hw.bad_civ_reads=2;
    if(fault==1) hw.piv=32;
    if(fault==2) ac97.generation_fetched=AUDIO_QUANTUM+200;
    if(fault==3) hw.tick=ac97.last_progress+101;
    g_ticks++; audio_service();
    if(fault==2) {
        CHECK(!audio.error && audio.ready); /* transient backwards count: retry without consuming sources */
        hw.tick+=3; g_ticks+=3; audio_service();
    }
    printf("idle cursor error with queued PCM: error=%d ready=%u running=%u published=%llu\n",audio.error,audio.ready,audio.running,(unsigned long long)ac97.published);
    if(fault<2 || fault==4) CHECK(audio.error==-EIO && !audio.ready);
    else CHECK(!audio.error && audio.ready && !audio.running); /* stop proof allows error recovery */
    vm_active_hook=vm_attached_hook=false; audio.ready=audio.running=false; idle_since=0;
    memset(&ac97,0,sizeof(ac97)); non_silent_end=0;
    }
    puts("audio idle tail: CIV/PIV/regression/timeout fail backend, zero PCM alone does not prove drain PASS");
}
static struct audio_stream *waiting_stream;
static void signal_waiter(void) { client_thread->interrupted=true; }
static void reset_waiter(void) { audio_stream_reset(waiting_stream); }
static void fail_waiter(void) { audio_fail(-EIO); }
static void finish_drain(void)
{
    struct audio_frame output;
    CHECK(waiting_stream->draining && waiting_stream->queued==1);
    audio_mix(&output,1);audio.played_output=waiting_stream->last_output;
    on_schedule=0;
}
static int ctl(int fd,unsigned op,void *record,unsigned bytes)
{
    CHECK(!ua_write(client->memory,USER2,record,bytes));
    int r=call(CIUKI_SYS_DEVCTL,fd,op,USER2,bytes,0);
    CHECK(!ua_read(client->memory,record,USER2,bytes));return r;
}
static bool watch_source_read, source_urgent;
void __real_fs_lock_acquired(fs_lock *lock);
void __wrap_fs_lock_acquired(fs_lock *lock)
{
    __real_fs_lock_acquired(lock);
    const struct vfs_request *r=fs_request_current();
    if (watch_source_read && r && r->operation && !strcmp(r->operation,"read")) source_urgent=r->urgent_reader;
}
static void test_refill_demand(void)
{
    audio.ready=true; audio.error=0;
    int fd=file_open(client,"/dev/audio",O_WRONLY|O_NONBLOCK,0); CHECK(fd>=0);
    struct file_description *d=file_fd(client,fd); struct audio_stream *s=d->audio;
    struct ciuki_audio_command c={.version=1,.size=sizeof(c)};
    CHECK(!audio_refill_reader(client,4096)); /* open but unused */
    CHECK(!ctl(fd,AUDIO_REFILL_READ,&c,sizeof(c)) && !audio_refill_reader(client,4096));
    s->started=true; s->queued=AUDIO_RING;
    CHECK(!ctl(fd,AUDIO_REFILL_READ,&c,sizeof(c)) && !audio_refill_reader(client,4096));
    s->queued=AUDIO_RING*3/4;
    d->flags=O_RDONLY;
    CHECK(ctl(fd,AUDIO_REFILL_READ,&c,sizeof(c))==-EACCES && !audio_refill_reader(client,4096));
    struct file_description probe={.node=d->node};
    CHECK(!audio_device_open(&probe,O_RDONLY) && !probe.audio && !probe.capture_generation);
    d->flags=O_WRONLY|O_NONBLOCK;
    CHECK(!ctl(fd,AUDIO_REFILL_READ,&c,sizeof(c)));
    struct task *saved=g_current, other={.generation=1,.prio=P_NORMAL,.state=T_RUNNING};
    g_current=&other; CHECK(!audio_refill_reader(client,4096)); g_current=saved;
    CHECK(audio_refill_reader(client,65536) && !audio_refill_reader(client,1));
    CHECK(!ctl(fd,AUDIO_REFILL_READ,&c,sizeof(c))); g_ticks+=20;
    CHECK(!audio_refill_reader(client,1));
    CHECK(!ctl(fd,AUDIO_REFILL_READ,&c,sizeof(c))); audio_stream_reset(s);
    s->started=true; CHECK(!audio_refill_reader(client,1)); /* generation withdrawn */
    int source=file_open(client,"/refill-demand.bin",O_CREAT|O_RDWR,0666); CHECK(source>=0);
    CHECK(!ctl(fd,AUDIO_REFILL_READ,&c,sizeof(c)));
    watch_source_read=true; source_urgent=false;
    CHECK(call(CIUKI_SYS_READ,source,USER,4096,0,0)==0 && source_urgent);
    g_ticks+=20; source_urgent=true;
    CHECK(call(CIUKI_SYS_READ,source,USER,4096,0,0)==0 && !source_urgent);
    watch_source_read=false;
    CHECK(!file_close(client,source) && !file_close(client,fd));
    puts("F1-87 C refill: writable started low-water stream, explicit reading thread, 64KiB/20ms bound, reset generation; native read urgency PASS");
}
/* f1-101: the scheduler side is task.c (t23_audio_producer_test.c); here a
 * recording fake checks what the production device path and mixer report:
 * who the producers are and the lead the mixer really has. */
static struct { const void *source; struct task *task[SCHED_PRODUCER_ROLES]; bool behind; unsigned reports, ends; } producer_fake[AUDIO_STREAMS];
static unsigned producer_fake_slot(const void *source)
{
    unsigned i=0;
    while (i<AUDIO_STREAMS && producer_fake[i].source!=source) i++;
    if (i==AUDIO_STREAMS) for (i=0;i<AUDIO_STREAMS && producer_fake[i].source;i++);
    CHECK(i<AUDIO_STREAMS); producer_fake[i].source=source; return i;
}
void sched_audio_producer(const void *source,struct task *t,unsigned role)
{ CHECK(role<SCHED_PRODUCER_ROLES); producer_fake[producer_fake_slot(source)].task[role]=t; }
void sched_audio_lead(const void *source,bool behind)
{
    unsigned i=0; while (i<AUDIO_STREAMS && producer_fake[i].source!=source) i++;
    if (i<AUDIO_STREAMS) { producer_fake[i].behind=behind; producer_fake[i].reports++; }
}
void sched_audio_source_end(const void *source)
{
    for (unsigned i=0;i<AUDIO_STREAMS;i++) if (producer_fake[i].source==source) {
        unsigned ends=producer_fake[i].ends+1;
        memset(&producer_fake[i],0,sizeof(producer_fake[i])); producer_fake[i].ends=ends;
    }
}
void sched_audio_producer_stats(const void *source,struct sched_producer_stats *out)
{
    memset(out,0,sizeof(*out));
    for (unsigned i=0;i<AUDIO_STREAMS;i++) if (producer_fake[i].source==source) {
        out->flags=producer_fake[i].behind ? SCHED_PRODUCER_BEHIND|SCHED_PRODUCER_BOOSTED : 0;
        out->boosts=7; out->over_budget=2; out->boost_cycles=3500; out->cycles_per_ms=1000;
        for (unsigned r=0;r<SCHED_PRODUCER_ROLES;r++) if (producer_fake[i].task[r]) out->producers++;
    }
}
static void test_producer_lead(void)
{
    audio.ready=true;audio.error=0;audio.running=true;idle_since=0;
    memset(producer_fake,0,sizeof(producer_fake));
    int fd=file_open(client,"/dev/audio",O_WRONLY|O_NONBLOCK,0); CHECK(fd>=0);
    struct audio_stream *s=file_fd(client,fd)->audio;
    struct ciuki_audio_producer r={.version=1,.size=sizeof(r)};
    CHECK(!ctl(fd,AUDIO_GET_PRODUCER,&r,sizeof(r)) && !r.flags && !r.producers && !r.boosts);
    /* the writing thread registers as the writer; one queued frame is behind */
    uint8_t bytes[4*AUDIO_RING]; memset(bytes,0,sizeof(bytes));
    CHECK(!ua_write(client->memory,USER,bytes,1024));
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,4,0,0)==4);
    unsigned slot=producer_fake_slot(s);
    CHECK(producer_fake[slot].task[SCHED_PRODUCER_WRITER]==g_current && producer_fake[slot].behind);
    /* the declared reader registers too; the call itself never sets the state */
    struct ciuki_audio_command c={.version=1,.size=sizeof(c)};
    unsigned reports=producer_fake[slot].reports;
    CHECK(!ctl(fd,AUDIO_REFILL_READ,&c,sizeof(c)));
    CHECK(producer_fake[slot].task[SCHED_PRODUCER_READER]==g_current);
    CHECK(producer_fake[slot].reports==reports+1 && producer_fake[slot].behind); /* re-pushed state */
    /* refilled only at the target lead (output frames, 48 kHz) */
    unsigned fill=AUDIO_PRODUCER_TARGET-1-s->queued;
    CHECK(audio_stream_enqueue(s,bytes,fill*4)==(int)fill*4);
    CHECK(producer_fake[slot].behind && s->queued==AUDIO_PRODUCER_TARGET-1);
    CHECK(audio_stream_enqueue(s,bytes,4)==4 && !producer_fake[slot].behind && s->queued==AUDIO_PRODUCER_TARGET);
    /* the mixer's consumption, not the application, reports it behind again */
    struct audio_frame out[AUDIO_QUANTUM];
    audio_mix(out,AUDIO_QUANTUM); CHECK(!producer_fake[slot].behind && s->queued==AUDIO_PRODUCER_BEHIND);
    audio_mix(out,1); CHECK(producer_fake[slot].behind);
    /* the observation record translates the scheduler's state */
    CHECK(!ctl(fd,AUDIO_GET_PRODUCER,&r,sizeof(r)));
    CHECK(r.flags==(CIUKI_AUDIO_PRODUCER_BEHIND|CIUKI_AUDIO_PRODUCER_BOOSTED) && r.boosts==7 &&
          r.over_budget==2 && r.producers==2 && r.boost_us==3500);
    struct ciuki_audio_producer bad={.version=1,.size=sizeof(bad)-4};
    CHECK(ctl(fd,AUDIO_GET_PRODUCER,&bad,sizeof(bad))==-EINVAL);
    /* reset ends the source; the next write registers again */
    struct ciuki_audio_command cmd={1,16,{0}};
    unsigned ends=producer_fake[slot].ends;
    CHECK(!ctl(fd,AUDIO_RESET,&cmd,sizeof(cmd)));
    CHECK(producer_fake[slot].ends==ends+1 && !producer_fake[slot].task[0] && !s->producer_behind);
    /* a 22.05 kHz stream: the lead is converted to output frames */
    struct ciuki_audio_format f={1,32,22050,CIUKI_AUDIO_S16LE,2,0,{0}}; CHECK(!ctl(fd,AUDIO_SET_FORMAT,&f,sizeof(f)));
    CHECK(audio_stream_enqueue(s,bytes,706*4)==706*4 && !s->producer_behind); /* 1536 output frames */
    s->queued--; audio_stream_lead(s); CHECK(s->producer_behind);              /* 1534 < 1536 */
    for (unsigned i=0;i<AUDIO_STREAMS;i++) CHECK(producer_fake[i].source!=s); /* nobody to raise yet */
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,4,0,0)==4);
    slot=producer_fake_slot(s);
    CHECK(producer_fake[slot].task[SCHED_PRODUCER_WRITER]==g_current && producer_fake[slot].behind); /* registered while behind */
    /* failure and close end every boost */
    audio_fail(-EIO); CHECK(!producer_fake[slot].behind); audio.ready=true; audio.error=0;
    ends=producer_fake[slot].ends;
    CHECK(!file_close(client,fd)); CHECK(producer_fake[slot].ends==ends+1 && !producer_fake[slot].source);
    static const unsigned rates[]={11025,22050,44100,48000};
    for (unsigned i=0;i<4;i++) {
        fd=file_open(client,"/dev/audio",O_WRONLY|O_NONBLOCK,0); CHECK(fd>=0);
        s=file_fd(client,fd)->audio;
        CHECK(!s->producer_target);
        f=(struct ciuki_audio_format){.version=1,.size=sizeof(f),.rate=rates[i],
            .format=CIUKI_AUDIO_S16LE,.channels=2};
        CHECK(!ctl(fd,AUDIO_SET_FORMAT,&f,sizeof(f)));
        struct ciuki_audio_producer_target target={.version=1,.size=sizeof(target),.output_frames=256};
        CHECK(ctl(fd,AUDIO_SET_PRODUCER_TARGET,&target,sizeof(target))==-EINVAL);
        target.output_frames=AUDIO_RING*48000/rates[i]+1;
        CHECK(ctl(fd,AUDIO_SET_PRODUCER_TARGET,&target,sizeof(target))==-EINVAL);
        target.output_frames=512*48000/rates[i]; target.reserved=1;
        CHECK(ctl(fd,AUDIO_SET_PRODUCER_TARGET,&target,sizeof(target))==-EINVAL);
        target.reserved=0; target.version=2;
        CHECK(ctl(fd,AUDIO_SET_PRODUCER_TARGET,&target,sizeof(target))==-EOPNOTSUPP);
        target.version=1;
        CHECK(!ctl(fd,AUDIO_SET_PRODUCER_TARGET,&target,sizeof(target)));
        CHECK(s->producer_target==target.output_frames);
        CHECK(call(CIUKI_SYS_WRITE,fd,USER,4,0,0)==4 && s->producer_behind);
        slot=producer_fake_slot(s);
        CHECK(producer_fake[slot].task[SCHED_PRODUCER_WRITER]==g_current);
        CHECK(audio_stream_enqueue(s,bytes,511*4)==511*4 && !s->producer_behind);
        CHECK(ctl(fd,AUDIO_SET_PRODUCER_TARGET,&target,sizeof(target))==-EBUSY);
        audio_mix(out,256); audio_mix(out,256); CHECK(s->producer_behind);
        CHECK(!ctl(fd,AUDIO_RESET,&cmd,sizeof(cmd)) && s->producer_target==target.output_frames);
        f.output_rate=0;
        CHECK(!ctl(fd,AUDIO_SET_FORMAT,&f,sizeof(f)) && !s->producer_target);
        CHECK(!file_close(client,fd));
    }
    audio.running=false;
    puts("F1-101 producer lead: native 1536/1792 unchanged; declared output targets recover at 11025/22050/44100/48000; copied validation/reset/format/close PASS");
}
static void test_midi_syscalls(void)
{
    audio.ready=true; audio.error=0; audio.running=true; audio.caps.output_rate=48000;
    unsigned pages=pages_used;
    int input=file_open(client,"/dev/audio",O_RDONLY,0);
    int fd=file_open(client,"/dev/audio",O_WRONLY|O_NONBLOCK,0); CHECK(input>=0 && fd>=0);
    struct ciuki_midi_data r={.version=1,.size=sizeof(r),.bytes=3,.data={0x90,60,100}};
    CHECK(ctl(input,AUDIO_MIDI_WRITE,&r,sizeof(r))==-EACCES);
    r.reserved[0]=1; CHECK(ctl(fd,AUDIO_MIDI_WRITE,&r,sizeof(r))==-EINVAL);
    r.reserved[0]=0; r.version=2; CHECK(ctl(fd,AUDIO_MIDI_WRITE,&r,sizeof(r))==-EOPNOTSUPP);
    r.version=1; r.bytes=129; CHECK(ctl(fd,AUDIO_MIDI_WRITE,&r,sizeof(r))==-EINVAL);
    r.bytes=3; CHECK(!ctl(fd,AUDIO_MIDI_WRITE,&r,sizeof(r)) && r.accepted==3);
    struct audio_stream *stream=file_fd(client,fd)->audio;
    CHECK(stream->midi && native_source_count()==1 && stream->source==CIUKI_MIXER_MIDI);
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,4,0,0)==-EBUSY);
    struct ciuki_audio_route route={.version=1,.size=sizeof(route),.source=CIUKI_MIXER_WAVE};
    CHECK(ctl(fd,AUDIO_SET_SOURCE,&route,sizeof(route))==-EBUSY);
    struct ciuki_audio_command cmd={.version=1,.size=sizeof(cmd)};
    CHECK(ctl(fd,AUDIO_DRAIN,&cmd,sizeof(cmd))==-EOPNOTSUPP);
    r.accepted=0; r.bytes=128; memset(r.data,0xf8,sizeof(r.data));
    for (unsigned i=0;i<4;i++) { r.accepted=0; CHECK(!ctl(fd,AUDIO_MIDI_WRITE,&r,sizeof(r))); CHECK(r.accepted==(i==3 ? 125u : 128u)); }
    r.accepted=0; CHECK(ctl(fd,AUDIO_MIDI_WRITE,&r,sizeof(r))==-EAGAIN);
    static struct audio_frame rendered[AUDIO_QUANTUM];
    struct ciuki_mixer_master old_master=audio.master;
    struct ciuki_mixer_line old_midi=audio.lines[CIUKI_MIXER_MIDI];
    bool old_lines=audio.lines_initialized;
    audio.master=(struct ciuki_mixer_master){.left=100,.right=100}; audio.lines_initialized=false;
    audio_mix(rendered,AUDIO_QUANTUM);
    bool audible=false;
    for (unsigned i=0;i<AUDIO_QUANTUM;i++) if (rendered[i].left || rendered[i].right) audible=true;
    CHECK(audible && native_source_count()==1); /* held note survives an empty byte queue */
    audio.lines_initialized=true; audio.lines[CIUKI_MIXER_MIDI].mute=1;
    audio_mix(rendered,AUDIO_QUANTUM);
    for (unsigned i=0;i<AUDIO_QUANTUM;i++) CHECK(!rendered[i].left && !rendered[i].right);
    audio.master=old_master; audio.lines_initialized=old_lines; audio.lines[CIUKI_MIXER_MIDI]=old_midi;
    CHECK(!ctl(fd,AUDIO_RESET,&cmd,sizeof(cmd)) && !stream->midi && !stream->configured && stream->source==CIUKI_MIXER_WAVE);
    r.accepted=0; r.bytes=3; CHECK(!ctl(fd,AUDIO_MIDI_WRITE,&r,sizeof(r)) && stream->midi);
    int duplicate=file_dup(client,fd,0,false,0); CHECK(duplicate>=0);
    CHECK(!file_close(client,fd) && file_fd(client,duplicate)->audio->midi);
    CHECK(!file_close(client,duplicate) && !file_close(client,input) && pages_used==pages);
    puts("Native MIDI public devctl: copied validation/access/mode/source/partial queue/reset/last-close PASS");
}

static void test_stream_syscalls(void)
{
    audio.ready=false;CHECK(file_open(client,"/dev/audio",O_WRONLY,0)==-ENODEV);
    audio.ready=true;audio.error=0;audio.running=true;idle_since=0; /* fd-only fixture: transport already running */
    int capture=file_open(client,"/dev/audio",O_RDONLY,0); CHECK(capture>=0);
    struct ciuki_audio_capture cap={.version=1,.size=sizeof(cap)};
    CHECK(!ctl(capture,AUDIO_CAPTURE_CAPS,&cap,sizeof(cap)) && !cap.available);
    cap.gain=100; CHECK(ctl(capture,AUDIO_CAPTURE_START,&cap,sizeof(cap))==-EOPNOTSUPP);
    CHECK(!file_close(client,capture));
    CHECK(file_open(client,"/dev/mixer",O_RDWR,0)==-EACCES);
    int fd=file_open(client,"/dev/audio",O_WRONLY|O_NONBLOCK,0);CHECK(fd>=0);
    waiting_stream=file_fd(client,fd)->audio;
    /* fx-census: endpoint selection is per open description. Capture
     * selection needs a capture (read-only) descriptor, playback selection
     * the descriptor's own stream before it is configured; the mixer fd and
     * a malformed record are refused. */
    struct ciuki_audio_endpoint pick={.version=1,.size=sizeof(pick),.role=CIUKI_ENDPOINT_CAPTURE};
    CHECK(ctl(fd,AUDIO_CAPTURE_SELECT,&pick,sizeof(pick))==-EACCES && !file_fd(client,fd)->capture_device);
    int listen=file_open(client,"/dev/audio",O_RDONLY,0),mixer_fd=file_open(client,"/dev/mixer",O_RDONLY,0);
    CHECK(listen>=0 && mixer_fd>=0);
    pick.role=CIUKI_ENDPOINT_PLAYBACK;CHECK(ctl(listen,AUDIO_PLAYBACK_SELECT,&pick,sizeof(pick))==-EACCES);
    CHECK(ctl(mixer_fd,AUDIO_PLAYBACK_SELECT,&pick,sizeof(pick))==-ENOTTY);
    pick.role=CIUKI_ENDPOINT_CAPTURE;CHECK(ctl(mixer_fd,AUDIO_CAPTURE_SELECT,&pick,sizeof(pick))==-ENOTTY);
    pick.flags=1;CHECK(ctl(listen,AUDIO_CAPTURE_SELECT,&pick,sizeof(pick))==-EINVAL);pick.flags=0;
    CHECK(!file_close(client,listen) && !file_close(client,mixer_fd));
    struct ciuki_audio_format f={1,32,11025,CIUKI_AUDIO_U8,1,0,{0}};CHECK(!ctl(fd,AUDIO_SET_FORMAT,&f,sizeof(f))&&f.output_rate==48000);
    uint8_t bytes[2048];memset(bytes,128,sizeof(bytes));CHECK(!ua_write(client->memory,USER,bytes,sizeof(bytes)));
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,2048,0,0)==1024);
    CHECK(waiting_stream->sound_pid==client->pid);
    bytes[0]=255;CHECK(!ua_write(client->memory,USER,bytes,1));
    CHECK(audio_frame_at(waiting_stream,waiting_stream->head)->left==0);
    bytes[0]=128;CHECK(!ua_write(client->memory,USER,bytes,1));
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,2048,0,0)==1024);
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,1,0,0)==-EAGAIN);
    pick.role=CIUKI_ENDPOINT_PLAYBACK;CHECK(ctl(fd,AUDIO_PLAYBACK_SELECT,&pick,sizeof(pick))==-EBUSY);   /* fx-census: stream already playing */
    struct ua_pin *pins_before=client->memory->pins;
    CHECK(call(CIUKI_SYS_WRITE,fd,UINT32_MAX,1,0,0)==-EFAULT);
    CHECK(waiting_stream->accepted==2048 && client->memory->pins==pins_before);
    ac97.published=8;ac97.generation_fetched=128;
    struct ciuki_audio_status status={.version=1,.size=112};
    CHECK(!ctl(fd,AUDIO_GET_STATUS,&status,sizeof(status)));
    CHECK(status.queued_frames==2048 && status.transport_frames==1920 && status.latency_frames>=status.transport_frames);
    CHECK(!ctl(fd,AUDIO_GET_STATUS,&status,sizeof(status))); /* output field is not reserved input */
    unsigned drain=audio.caps.drain_ms; uint64_t played=audio.played_output;
    audio.caps.drain_ms=20; audio.played_output=1000; waiting_stream->last_output=1100;
    waiting_stream->queued=0; ac97.published=28; ac97.generation_fetched=0;
    CHECK(!ctl(fd,AUDIO_GET_STATUS,&status,sizeof(status)));
    CHECK(status.transport_frames==7168 && status.latency_frames==1060); /* excludes later idle silence */
    waiting_stream->queued=2048; waiting_stream->last_output=0;
    audio.caps.drain_ms=drain; audio.played_output=played;
    ac97.published=ac97.generation_fetched=0;
    CHECK(call(CIUKI_SYS_WRITE,fd,UINT32_MAX,0,0,0)==0);
    CHECK(call(CIUKI_SYS_LSEEK64,fd,0,0,SEEK_SET,USER2)==-ESPIPE);
    CHECK(!file_fcntl(client,fd,F_SETFL,0));on_schedule=signal_waiter;
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,1,0,0)==-EINTR);on_schedule=0;client_thread->interrupted=false;
    on_schedule=reset_waiter;CHECK(call(CIUKI_SYS_WRITE,fd,USER,1,0,0)==-EINTR);on_schedule=0;
    struct ciuki_audio_command cmd={1,16,{0}};CHECK(!ctl(fd,AUDIO_RESET,&cmd,sizeof(cmd)));
    CHECK(audio_stream_enqueue(waiting_stream,bytes,2047)==2047);
    on_schedule=signal_waiter;CHECK(call(CIUKI_SYS_WRITE,fd,USER,4,0,0)==1);on_schedule=0;client_thread->interrupted=false;
    on_schedule=fail_waiter;CHECK(call(CIUKI_SYS_WRITE,fd,USER,1,0,0)==-EIO);on_schedule=0;audio.ready=true;audio.error=0;
    int duplicate=file_dup(client,fd,0,false,0);CHECK(file_fd(client,duplicate)->audio==waiting_stream);
    struct process *child;CHECK(!proc_prepare(client,&child));
    struct ciuki_spawn_fd map={fd,9};CHECK(!proc_inherit(child,client,&map,1));
    CHECK(file_fd(child,9)->audio==waiting_stream);
    CHECK(!file_close(client,fd));CHECK(!file_close(client,duplicate));CHECK(audio.commitment_pages==2);
    proc_discard(child);CHECK(!audio.commitment_pages);
    fd=file_open(client,"/dev/audio",O_WRONLY,0);CHECK(fd>=0);
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,3,0,0)==-EINVAL);
    CHECK(file_fd(client,fd)->audio->accepted==0);
    struct ciuki_audio_gain gain={2,24,100,100,{0}};CHECK(ctl(fd,AUDIO_SET_GAIN,&gain,sizeof(gain))==-EOPNOTSUPP);
    gain.version=1;gain.reserved[0]=1;CHECK(ctl(fd,AUDIO_SET_GAIN,&gain,sizeof(gain))==-EINVAL);
    CHECK(call(CIUKI_SYS_DEVCTL,fd,0xffffffff,UINT32_MAX,24,0)==-ENOTTY);
    CHECK(!ctl(fd,AUDIO_RESET,&cmd,sizeof(cmd)));
    waiting_stream=file_fd(client,fd)->audio;
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,4,0,0)==4);
    audio.caps.drain_ms=20;uint64_t before=g_ticks;on_schedule=finish_drain;
    CHECK(!ctl(fd,AUDIO_DRAIN,&cmd,sizeof(cmd)) && g_ticks>=before+20);
    CHECK(!waiting_stream->queued && !waiting_stream->started && waiting_stream->configured);
    CHECK(call(CIUKI_SYS_WRITE,fd,USER,4,0,0)==4);on_schedule=signal_waiter;
    CHECK(ctl(fd,AUDIO_DRAIN,&cmd,sizeof(cmd))==-EINTR && !waiting_stream->draining);
    on_schedule=0;client_thread->interrupted=false;
    CHECK(!file_close(client,fd));
    puts("audio fds: copied EFAULT, short/EAGAIN/EINTR/partial/EIO, reset generation, dup/inheritance/final close and quota PASS");
}
uint32_t supervisor_desktop_pid(void) { return fake_desktop_pid; }
static void test_sound_notifications(void)
{
    struct ciuki_credential saved_credential=client->subject->credential;
    client->subject->credential.session_id=1;
    client->subject->credential.flags|=CIUKI_CRED_INTERACTIVE;
    audio_locks_init(); audio.ready=true; audio.error=0;
    memset(&sounds,0,sizeof(sounds));
    int fd=file_open(client,"/dev/audio",O_WRONLY|O_NONBLOCK,0); CHECK(fd>=0);
    int mixer=file_open(client,"/dev/mixer",O_RDONLY,0); CHECK(mixer>=0);
    struct ciuki_sound_event e={.version=1,.size=sizeof(e),.window=0x1234,
        .kind=CIUKI_SOUND_PLAYSOUND,.flags=CIUKI_SOUND_HWND};
    CHECK(!ctl(fd,AUDIO_NOTIFY_SOUND,&e,sizeof(e)) && e.pid==client->pid);
    e=(struct ciuki_sound_event){.version=1,.size=sizeof(e)};
    CHECK(ctl(mixer,MIXER_GET_SOUND,&e,sizeof(e))==-EACCES);
    fake_desktop_pid=client->pid;
    CHECK(!ctl(mixer,MIXER_GET_SOUND,&e,sizeof(e)) && e.pid==client->pid && e.window==0x1234 && e.kind==CIUKI_SOUND_PLAYSOUND);
    struct ciuki_sentry_policy policy={.version=1,.size=sizeof(policy),.effect=CIUKI_SENTRY_BORDER};
    CHECK(!ctl(mixer,MIXER_SET_SENTRY,&policy,sizeof(policy)) && audio_sentry_effect()==2);
    policy.effect=1; CHECK(ctl(mixer,MIXER_SET_SENTRY,&policy,sizeof(policy))==-EINVAL);
    fake_desktop_pid=0; policy.effect=0;
    CHECK(ctl(mixer,MIXER_SET_SENTRY,&policy,sizeof(policy))==-EACCES);
    e=(struct ciuki_sound_event){.version=1,.size=sizeof(e),.pid=123,.kind=CIUKI_SOUND_NATIVE};
    CHECK(ctl(fd,AUDIO_NOTIFY_SOUND,&e,sizeof(e))==-EINVAL);
    CHECK(ctl(mixer,MIXER_REPORT_SOUND,&e,sizeof(e))==-EACCES);
    struct audio_stream *stream=file_fd(client,fd)->audio;
    audio_stream_reset(stream); stream->sound_pid=client->pid; stream->sound_window=0;
    stream->sound_kind=stream->sound_flags=0;
    int16_t sample[4]={4,5,6,7}; CHECK(audio_stream_enqueue(stream,sample,sizeof(sample))==sizeof(sample));
    struct audio_frame mixed[2]; audio_mix(mixed,2);
    struct ciuki_sound_event event=sound_event_pop(&sounds);
    CHECK(event.pid==client->pid && event.kind==CIUKI_SOUND_NATIVE && !event.window);
    CHECK(!file_close(client,fd) && !file_close(client,mixer));
    sentry_effect=0; memset(&sounds,0,sizeof(sounds));
    client->subject->credential=saved_credential;
    puts("SoundSentry: native mixer, Win32 API hint, authenticated identity, desktop read/policy/relay permissions PASS");
}
static void test_security_mixer(void)
{
    audio_locks_init();audio.ready=false;audio.initialized=true;audio_settings_load(&vfs);
    client->subject->credential=(struct ciuki_credential){.version=1,.size=64,.uid=1001,
        .session_id=1,.flags=CIUKI_CRED_INTERACTIVE,.primary_gid=545,.group_count=1,.groups={545}};
    fake_desktop_pid=client->pid;
    int mixer=file_open(client,"/dev/mixer",O_RDONLY,0);CHECK(mixer>=0);
    struct ciuki_mixer_master m={.version=1,.size=sizeof(m),.left=31,.right=42};
    CHECK(ctl(mixer,MIXER_SET_MASTER,&m,sizeof(m))==-EACCES);
    struct ciuki_audio_defaults defaults={.version=1,.size=sizeof(defaults),.capture=123};
    CHECK(!ctl(mixer,MIXER_SET_DEFAULTS,&defaults,sizeof(defaults)) && defaults.capture==123);
    defaults.reserved=1; CHECK(ctl(mixer,MIXER_SET_DEFAULTS,&defaults,sizeof(defaults))==-EINVAL);
    defaults.reserved=0;
    file_fd(client,mixer)->mixer_control=true;
    unsigned sequence=saved_sequence;uint64_t writes=disk[0].writes;
    CHECK(!ctl(mixer,MIXER_SET_MASTER,&m,sizeof(m)) && m.left==31 && m.right==42);
    CHECK(m.save_state==CIUKI_MIXER_UNSAVED && m.save_error==-EOPNOTSUPP);
    CHECK(master_session && !master_pending && saved_sequence==sequence && disk[0].writes==writes);
    CHECK(!audio_settings_flush() && saved_sequence==sequence && disk[0].writes==writes);
    client->subject->credential.uid=501;client->subject->credential.groups[0]=546;
    m=(struct ciuki_mixer_master){.version=1,.size=sizeof(m),.left=40,.right=40};
    CHECK(!ctl(mixer,MIXER_SET_MASTER,&m,sizeof(m)) && saved_sequence==sequence && disk[0].writes==writes);
    /* fx-midisf: only the designated desktop (or SYSTEM) renders the system
     * synth; its mixer handle's close returns every client to FM. */
    struct ciuki_synth_batch synth={.version=1,.size=sizeof(synth),.action=CIUKI_SYNTH_CLAIM,.enabled=1};
    CHECK(!ctl(mixer,MIXER_SYNTH_CONTROL,&synth,sizeof(synth)) && midi_service_ready());
    synth=(struct ciuki_synth_batch){.version=1,.size=sizeof(synth),.action=CIUKI_SYNTH_POLL};synth.reserved=1;
    CHECK(ctl(mixer,MIXER_SYNTH_CONTROL,&synth,sizeof(synth))==-EINVAL);
    synth.reserved=0;CHECK(!ctl(mixer,MIXER_SYNTH_CONTROL,&synth,sizeof(synth)) && !synth.count);
    struct ciuki_midi_map map={.version=1,.size=sizeof(map),.enabled=1};map.channel[15]=CIUKI_MIDI_FM;
    CHECK(!ctl(mixer,MIXER_SET_MIDI_MAP,&map,sizeof(map)) && midi_mapper_enabled());
    map=(struct ciuki_midi_map){.version=1,.size=sizeof(map)};
    CHECK(!ctl(mixer,MIXER_GET_MIDI_MAP,&map,sizeof(map)) && map.enabled && map.channel[15]==CIUKI_MIDI_FM);
    map.reserved=1;CHECK(ctl(mixer,MIXER_SET_MIDI_MAP,&map,sizeof(map))==-EINVAL);map.reserved=0;
    map.enabled=0;CHECK(!ctl(mixer,MIXER_SET_MIDI_MAP,&map,sizeof(map)) && !midi_mapper_enabled());
    int second=file_open(client,"/dev/mixer",O_RDONLY,0);CHECK(second>=0);
    synth=(struct ciuki_synth_batch){.version=1,.size=sizeof(synth),.action=CIUKI_SYNTH_CLAIM,.enabled=1};
    CHECK(ctl(second,MIXER_SYNTH_CONTROL,&synth,sizeof(synth))==-EBUSY);
    CHECK(!file_close(client,second) && midi_service_ready()); /* another handle's close keeps the renderer */
    fake_desktop_pid=0;m.save_state=m.save_error=0;
    synth=(struct ciuki_synth_batch){.version=1,.size=sizeof(synth),.action=CIUKI_SYNTH_POLL};
    CHECK(ctl(mixer,MIXER_SYNTH_CONTROL,&synth,sizeof(synth))==-EACCES);
    CHECK(ctl(mixer,MIXER_SET_MASTER,&m,sizeof(m))==-EACCES);
    CHECK(ctl(mixer,MIXER_SET_DEFAULTS,&defaults,sizeof(defaults))==-EACCES);
    map=(struct ciuki_midi_map){.version=1,.size=sizeof(map),.enabled=1};
    CHECK(ctl(mixer,MIXER_SET_MIDI_MAP,&map,sizeof(map))==-EACCES);
    map.enabled=0;CHECK(!ctl(mixer,MIXER_GET_MIDI_MAP,&map,sizeof(map)) && !map.enabled);
    CHECK(!file_close(client,mixer) && !midi_service_ready());audio.initialized=false;
    puts("H05 mixer: Standard/Guest designated control changes current mixer only, no machine writes/flush; ordinary fd and lost owner denied PASS");
}
static void test_persistence(void)
{
    CHECK(!make_dir("/system"));
    audio_locks_init();saved_sequence=0;audio_settings_load(&vfs);
    CHECK(audio.master.left==20&&audio.master.right==20&&!audio.master.mute);
    int mixer=file_open(client,"/dev/mixer",O_RDONLY,0);CHECK(mixer>=0);
    struct ciuki_audio_diagnostics info={.version=1,.size=64};
    ac97.codec_id=0x43525931;ac97.irqs=123;ac97.fetched=4567;
    CHECK(!ctl(mixer,MIXER_GET_DIAGNOSTICS,&info,sizeof(info)) && info.codec_id==0x43525931 && info.irqs==123 && info.fetched_frames==4567);
    audio.ready=false;audio.init_error=-ETIMEDOUT;
    CHECK(!ctl(mixer,MIXER_GET_DIAGNOSTICS,&info,sizeof(info)) && !(info.flags&CIUKI_AUDIO_DIAG_READY) && info.last_error==-ETIMEDOUT);
    info.reserved=1;CHECK(ctl(mixer,MIXER_GET_DIAGNOSTICS,&info,sizeof(info))==-EINVAL);
    info.reserved=0;info.version=2;CHECK(ctl(mixer,MIXER_GET_DIAGNOSTICS,&info,sizeof(info))==-EOPNOTSUPP);
    info.version=1;CHECK(ctl(mixer,MIXER_GET_DIAGNOSTICS,&info,60)==-EINVAL);
    audio.init_error=0;audio.ready=true;
    struct ciuki_mixer_master m={1,32,60,40,1,0,0,0};
    CHECK(ctl(mixer,MIXER_SET_MASTER,&m,32)==-EACCES);
    /* f1-100: a requested hardware read needs the control handle too. */
    CHECK(ctl(mixer,MIXER_REFRESH_MASTER,&m,32)==-EACCES);
    file_fd(client,mixer)->mixer_control=true; /* bootstrap authority is tested separately below */
    struct ciuki_mixer_master refreshed={1,32,0,0,0,0,0,0};
    CHECK(!ctl(mixer,MIXER_REFRESH_MASTER,&refreshed,32) && refreshed.left==audio.master.left &&
          refreshed.right==audio.master.right && refreshed.mute==audio.master.mute);
    refreshed.reserved=1;CHECK(ctl(mixer,MIXER_REFRESH_MASTER,&refreshed,32)==-EINVAL);
    refreshed.reserved=0;CHECK(ctl(mixer,MIXER_REFRESH_MASTER,&refreshed,28)==-EINVAL);
    hardware_setup(&ac97);ac97.software_master=false;audio.ready=true;
    CHECK(!ctl(mixer,MIXER_SET_MASTER,&m,32)&&m.save_state==1);
    CHECK(hw.codec[2/2]==0x8305 && hw.codec[0x18/2]==0x8808);
    m=(struct ciuki_mixer_master){1,32,25,75,0,0,0,0};CHECK(!ctl(mixer,MIXER_SET_MASTER,&m,32));
    CHECK(hw.codec[2/2]==0x0802 && hw.codec[0x18/2]==0x0808);
    saved_sequence=0;audio_settings_load(&vfs);CHECK(audio.master.left==25&&audio.master.right==75&&!audio.master.mute);
    volumes[0].readonly=true;m=(struct ciuki_mixer_master){1,32,10,20,1,0,0,0};
    CHECK(!ctl(mixer,MIXER_SET_MASTER,&m,32)&&m.save_state==2&&m.save_error==-EROFS);
    CHECK(audio.master.left==10&&audio.master.mute);
    volumes[0].readonly=false;saved_sequence=0;audio_settings_load(&vfs);
    CHECK(audio.master.left==25&&!audio.master.mute);
    /* fx-26: poll readiness. Readable until this description reads the
     * master; a change by another path (a key mirrored by the EC worker, a
     * tray set on another description) makes it readable again; its own SET
     * and a GET consume it; a second description is independent. */
    {
        struct file_description *fd=file_fd(client,mixer);
        int other=file_open(client,"/dev/mixer",O_RDONLY,0);CHECK(other>=0);
        struct file_description *od=file_fd(client,other);
        CHECK(audio_mixer_poll_events(od)==POLLIN);
        struct ciuki_mixer_master seen={1,32,0,0,0,0,0,0};
        CHECK(!ctl(mixer,MIXER_GET_MASTER,&seen,32) && !audio_mixer_poll_events(fd));
        CHECK(!ctl(other,MIXER_GET_MASTER,&seen,32) && !audio_mixer_poll_events(od));
        audio.master.left=audio.master.right=55;          /* the EC worker mirrored a key */
        CHECK(audio_mixer_poll_events(fd)==POLLIN && audio_mixer_poll_events(od)==POLLIN);
        CHECK(!ctl(mixer,MIXER_GET_MASTER,&seen,32) && seen.left==55 && !audio_mixer_poll_events(fd));
        CHECK(audio_mixer_poll_events(od)==POLLIN);
        m=(struct ciuki_mixer_master){1,32,30,30,0,0,0,0};CHECK(!ctl(mixer,MIXER_SET_MASTER,&m,32));
        CHECK(!audio_mixer_poll_events(fd) && audio_mixer_poll_events(od)==POLLIN);
        CHECK(!ctl(other,MIXER_GET_MASTER,&seen,32) && seen.left==30 && !audio_mixer_poll_events(od));
        audio.master.save_state=CIUKI_MIXER_UNSAVED;     /* a save-state change is a change too */
        CHECK(audio_mixer_poll_events(od)==POLLIN);
        CHECK(!ctl(other,MIXER_GET_MASTER,&seen,32) && !audio_mixer_poll_events(od));
        CHECK(!file_close(client,other));
        m=(struct ciuki_mixer_master){1,32,25,75,0,0,0,0};CHECK(!ctl(mixer,MIXER_SET_MASTER,&m,32));
        puts("audio fx-26: /dev/mixer poll readiness per description (unread, changed elsewhere, own SET, save state) PASS");
    }
    CHECK(!file_close(client,mixer));
    struct process *supervisor=proc_supervisor();supervisor->cwd=space->root;
    int delegated=audio_mixer_delegate(supervisor,client);CHECK(delegated>=0);
    CHECK(!file_fd(client,delegated)->object.inheritable);
    struct process *child;CHECK(!proc_prepare(client,&child));
    struct ciuki_spawn_fd map={delegated,9};CHECK(proc_inherit(child,client,&map,1)==-EBADF || proc_fd_validate(client,&map,1)==-EPERM);
    proc_discard(child);CHECK(!file_close(client,delegated));supervisor->cwd=0;
    puts("audio settings: defaults, public refusal/delegation, alternating durable records and applied-unsaved/last saved restoration PASS");
}
/* fx-isodevices: feed actual two-stream mixer output to each matrix
 * transport. Keep the fixture's other sources/preferences outside this
 * measurement and restore them before returning. */
void isodevices_audio_mix(struct audio_frame *out)
{
    bool ready = audio.ready, vm = vm_nonzero_hook;
    struct ciuki_mixer_master master = audio.master;
    unsigned baseline = pages_used;
    audio.ready = true; vm_nonzero_hook = false;
    audio.master = (struct ciuki_mixer_master){.left=100,.right=100};
    struct audio_stream *a, *b;
    CHECK(!audio_stream_open(&a) && !audio_stream_open(&b));
    a->rate = b->rate = audio_output_rate();
    a->source = b->source = CIUKI_AUDIO_MIXED;
    a->playback_endpoint = b->playback_endpoint = 0;
    struct audio_frame first[AUDIO_QUANTUM], second_pcm[AUDIO_QUANTUM];
    for (unsigned i=0;i<AUDIO_QUANTUM;i++) {
        first[i]=(struct audio_frame){1000,-2000};
        second_pcm[i]=(struct audio_frame){234,-345};
    }
    CHECK(audio_stream_enqueue(a,first,sizeof(first)) == sizeof(first));
    CHECK(audio_stream_enqueue(b,second_pcm,sizeof(second_pcm)) == sizeof(second_pcm));
    audio_mix_endpoint(out,AUDIO_QUANTUM,0,audio_output_rate(),0,false);
    for (unsigned i=0;i<AUDIO_QUANTUM;i++) CHECK(out[i].left==1234 && out[i].right==-2345);
    CHECK(a->consumed==AUDIO_QUANTUM && b->consumed==AUDIO_QUANTUM);
    audio_stream_close(a); audio_stream_close(b);
    CHECK(pages_used==baseline);
    audio.ready=ready; audio.master=master; vm_nonzero_hook=vm;
}
#include "second_set_test.inc"
#include "audioroute_test.inc"
#include "ac97_qualification_test.inc"
#include "maestro_test.inc"
#define mm_pin(...) emu_model_pin(__VA_ARGS__)
#define mm_unpin(...) emu_model_unpin(__VA_ARGS__)

#undef mm_pin
#undef mm_unpin
#define mm_pin(...) cmi_model_pin(__VA_ARGS__)
#define mm_unpin(...) cmi_model_unpin(__VA_ARGS__)
#include "cmipci_test.inc"
#undef mm_pin
#undef mm_unpin
#define mm_pin(...) ymf_model_pin(__VA_ARGS__)
#define mm_unpin(...) ymf_model_unpin(__VA_ARGS__)
#include "ymfpci_test.inc"
#undef mm_pin
#undef mm_unpin
#include "voice_test.inc"
/* Each engine retains its independent pin oracle; one ledger adapter dispatches
 * requests from the integrated production backend to the selected model. */
int mm_pin(struct mm_pin *pin)
{
    if(audiomore_kind(audio_dma.kind))return audiomore_model_pin(pin);
    if(audiotrident_kind(audio_dma.kind))return audiotrident_model_pin(pin);
    if(audio_dma.ops==&audioroute_native_ops) {pin->ticket=++audioroute_backend_pins;return 0;}
    if(crystal_kind(audio_dma.kind))return crystal_model_pin(pin);
    if(audio_dma.kind==AUDIO_MAESTRO3)return maestro3_model_pin(pin);
    if (emu10k1_kind(audio_dma.kind)) return emu10k1_model_pin(pin);
    if (audio_dma.kind==AUDIO_CMIPCI) return cmi_model_pin(pin);
    if (audio_dma.kind==AUDIO_YMFPCI) return ymf_model_pin(pin);
    return voice_model_pin(pin);
}
bool mm_pin_valid(const struct mm_pin *pin,uint32_t generation)
{return pin->ticket && pin->generation==generation;}
int mm_unpin(struct mm_pin *pin,uint32_t generation)
{
    if(audiomore_kind(audio_dma.kind))return audiomore_model_unpin(pin,generation);
    if(audiotrident_kind(audio_dma.kind))return audiotrident_model_unpin(pin,generation);
    if(audio_dma.ops==&audioroute_native_ops) {CHECK(pin->ticket && pin->generation==generation && audioroute_backend_pins);audioroute_backend_pins--;pin->ticket=0;return 0;}
    if(crystal_kind(audio_dma.kind))return crystal_model_unpin(pin,generation);
    if(audio_dma.kind==AUDIO_MAESTRO3)return maestro3_model_unpin(pin,generation);
    if (emu10k1_kind(audio_dma.kind)) return emu10k1_model_unpin(pin,generation);
    if (audio_dma.kind==AUDIO_CMIPCI) return cmi_model_unpin(pin,generation);
    if (audio_dma.kind==AUDIO_YMFPCI) return ymf_model_unpin(pin,generation);
    return voice_model_unpin(pin,generation);
}
#include "late_refill_test.inc"
#include "lead_hold_test.inc"
#include "vm_creation_test.inc"
#include "vm_paging_test.inc"
#include "thinkpad_ec_test.inc"
#include "shutdown_order_test.inc"
#include "deadline_test.inc"
#include "pipeline_test.inc"
#include "transient_test.inc"
static void registry_fixture(const char *text)
{
    static struct vfs_table table;CHECK(!vfs_table_init(&vfs,&table,2));
    int fd=vfs_open(&table,"C:\\System\\Registry\\System.reg",VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0);
    CHECK(fd>=0);size_t n;CHECK(!vfs_write(&table,fd,text,strlen(text),&n)&&n==strlen(text));CHECK(!vfs_close(&table,fd));
    vfs_table_destroy(&table);
}
static void test_registry_master(void)
{
    CHECK(!make_dir("/System/Registry"));
    unsigned before=heap_blocks;
    bool was_ready=audio.ready; int was_error=audio.error;
    audio.ready=true; audio.error=0;
    registry_fixture("[System\\Audio]\nSource1=19250\n");
    audio_lines_load(&vfs);
    CHECK(audio_source_gain(CIUKI_MIXER_WAVE,0)==50 && audio_source_gain(CIUKI_MIXER_WAVE,1)==75 && heap_blocks==before);
    registry_fixture("[System\\Audio]\nSource1=101\n");
    audio_lines_load(&vfs); CHECK(audio_source_gain(CIUKI_MIXER_WAVE,0)==50);
    audio.lines_initialized=false; audio.ready=was_ready; audio.error=was_error;
    registry_fixture("; ciuki-registry generation=2\n[System\\Identity]\nName=\"CiukiOS\"\n[system\\audio]\n\"mASTer\"=65561\n");
    audio_settings_load(&vfs);CHECK(audio.master.left==25&&audio.master.right==0&&audio.master.mute==1);
    CHECK(!strcmp(audio.settings_reason,"registry")&&heap_blocks==before);
    registry_fixture("[System\\Audio]\nMaster=19481\n");
    audio_settings_load(&vfs);CHECK(audio.master.left==25&&audio.master.right==76&&!audio.master.mute);
    const char *bad[]={"[System\\Audio]\nMaster=101\n", "[System\\Audio]\nMaster=-1\n",
        "[System\\Audio]\nMaster=131072\n", "[System\\Audio]\nMaster=\"20\"\n",
        "[System\\Audio]\nMaster=5140\n[System\\Other]\nBad=not_valid\n"};
    for(unsigned i=0;i<ARRAY_SIZE(bad);i++) { registry_fixture(bad[i]);audio_settings_load(&vfs);CHECK(audio.master.left==25&&audio.master.right==75&&!audio.master.mute&&heap_blocks==before); }
    registry_fixture("[System\\Audio]\nMaster=5140\n");
    int fd=file_open(client,"/System/Registry/System.reg.txn",O_WRONLY|O_CREAT,0644);
    CHECK(fd>=0);CHECK(!file_close(client,fd));audio_settings_load(&vfs);CHECK(audio.master.left==25&&audio.master.right==75);
    CHECK(!remove_path_native("/System/Registry/System.reg.txn",false));
    audio_settings_load(&vfs);CHECK(audio.master.left==20&&audio.master.right==20);
    registry_fixture("[System\\Display\\Savage]\nEngineConfig=73\n");
    int32_t config=0;
    CHECK(kernel_registry_int(&vfs,"System\\Display\\Savage","EngineConfig",&config) && config==73);
    CHECK(!kernel_registry_int(&vfs,"System\\Display\\Savage","Missing",&config));
    CHECK(heap_blocks==before);
    puts("boot registry: shared production parser reads Savage EngineConfig integer, missing values release all storage PASS");
    CHECK(!remove_path_native("/System/Registry/System.reg",false));
    audio_settings_load(0);CHECK(audio.master.left==20&&audio.master.right==20&&!audio.master.mute);
    puts("audio registry: whole production grammar, case-folded packed master, precedence, malformed root/value and pending journal fallback PASS");
}
#ifdef CIUKI_DEVICE_PREFERENCES_TEST
#include "device_preferences_test.inc"
#endif
static void test_ich_input(void) {
    unsigned before=pages_used;
    /* The SiS input engine uses swapped registers and byte counts. */
    hardware_setup(&ac97); ac97.ready=true; ac97.sis=true; hw.input_model=true;
    audio.quarantined=false; audio.ready=true; second_claim_next=12; second_claim_failure=-1;
    ac97_capture_attach();
    uint32_t sis_generation;
    CHECK(audio_dma.capture_ops && !audio_capture_open(&audio_dma,&sis_generation));
    struct ac97_bd *sis_bd=P2V(hw.input_bdbar);
    CHECK(sis_bd[0].length==1024 && sis_bd[31].length==1024);
    mock_sleep(&hw,15);
    struct audio_frame sis_frames[128];
    CHECK(audio_capture_read(&audio_dma,sis_generation,sis_frames,128)==128);
    CHECK(sis_frames[127].left==127 && sis_frames[127].right==-123);
    CHECK(!audio_capture_close(&audio_dma,sis_generation) && pages_used==before);
    CHECK(!voice_pins && !ac97.quarantine);
    hardware_setup(&ac97); ac97.ready=true; hw.input_model=true;
    /* Reuse the complete input lifecycle fixture for 440MX's UC lease. */
    ac97.pci.vendor=0x8086; ac97.pci.device=0x7195;
    audio.quarantined=false; audio.error=0; audio.ready=true;
    ac97.codec.variable_rate=true; hw.codec[0x32/2]=44100;
    hw.codec[0x1a/2]=0x0303; hw.codec[0x1c/2]=0x8000;
    second_claim_next=12; second_claim_failure=-1;
    ac97_capture_attach();
#ifdef CIUKI_DEVICE_PREFERENCES_TEST
    test_device_preferences();
#endif
    /* Two real capture inputs on one admitted fake transport have distinct
     * stable identities; detected but inactive devices are never invented. */
    struct ciuki_audio_endpoint mic_ep={.version=1,.size=sizeof(mic_ep),.role=CIUKI_ENDPOINT_CAPTURE};
    struct ciuki_audio_endpoint line_ep=mic_ep; line_ep.index=1;
    CHECK(!audio_endpoint_control(&mic_ep) && !audio_endpoint_control(&line_ep));
    CHECK(mic_ep.identity && line_ep.identity && mic_ep.identity!=line_ep.identity);
    CHECK(mic_ep.source==CIUKI_CAPTURE_MIC && line_ep.source==CIUKI_CAPTURE_LINE);
    int endpoint_fd=file_open(client,"/dev/mixer",O_RDONLY,0); CHECK(endpoint_fd>=0);
    struct ciuki_audio_endpoint via_ctl={.version=1,.size=sizeof(via_ctl),.role=CIUKI_ENDPOINT_CAPTURE,.index=1};
    CHECK(!ctl(endpoint_fd,MIXER_ENUM_ENDPOINT,&via_ctl,sizeof(via_ctl)) && via_ctl.identity==line_ep.identity);
    via_ctl=(struct ciuki_audio_endpoint){.version=1,.size=sizeof(via_ctl),.role=CIUKI_ENDPOINT_CAPTURE,.index=99};
    CHECK(ctl(endpoint_fd,MIXER_ENUM_ENDPOINT,&via_ctl,sizeof(via_ctl))==-ENOENT);
    CHECK(!file_close(client,endpoint_fd));

    struct ciuki_audio_defaults defaults={.version=1,.size=sizeof(defaults),.capture=line_ep.identity};
    CHECK(!audio_defaults_control(&defaults,true) && audio_default_capture()==CIUKI_CAPTURE_LINE);
    int capture_fd=file_open(client,"/dev/audio",O_RDONLY,0), contender=file_open(client,"/dev/audio",O_RDONLY,0);
    CHECK(capture_fd>=0 && contender>=0);
    CHECK(file_fd(client,capture_fd)->capture_source==CIUKI_CAPTURE_LINE);
    defaults.capture=mic_ep.identity; CHECK(!audio_defaults_control(&defaults,true));
    CHECK(file_fd(client,capture_fd)->capture_source==CIUKI_CAPTURE_LINE); /* existing opens keep routing */
    int reopened=file_open(client,"/dev/audio",O_RDONLY,0);
    CHECK(reopened>=0 && file_fd(client,reopened)->capture_source==CIUKI_CAPTURE_MIC);
    CHECK(!file_close(client,reopened));
    defaults.capture=123; CHECK(!audio_defaults_control(&defaults,true));
    CHECK(audio_default_capture()==CIUKI_CAPTURE_MIC && defaults.capture==123); /* absent preference retained */
    defaults.capture=0; CHECK(!audio_defaults_control(&defaults,true));
    bool endpoint_was_ready=audio.ready; audio.ready=false;
    CHECK(audio_endpoint_control(&mic_ep)==-ENOENT); audio.ready=endpoint_was_ready;
    struct ciuki_audio_capture reserve={.version=1,.size=sizeof(reserve)};
    CHECK(!ctl(capture_fd,AUDIO_CAPTURE_ACQUIRE,&reserve,sizeof(reserve)) && pages_used==before);
    reserve=(struct ciuki_audio_capture){.version=1,.size=sizeof(reserve)};
    CHECK(ctl(contender,AUDIO_CAPTURE_ACQUIRE,&reserve,sizeof(reserve))==-EBUSY);
    reserve=(struct ciuki_audio_capture){.version=1,.size=sizeof(reserve),.gain=100,.rate=48000,.channels=2,.format=CIUKI_AUDIO_S16LE};
    CHECK(ctl(contender,AUDIO_CAPTURE_START,&reserve,sizeof(reserve))==-EBUSY);
    CHECK(!file_close(client,capture_fd));
    reserve=(struct ciuki_audio_capture){.version=1,.size=sizeof(reserve)};
    CHECK(!ctl(contender,AUDIO_CAPTURE_ACQUIRE,&reserve,sizeof(reserve)));
    reserve=(struct ciuki_audio_capture){.version=1,.size=sizeof(reserve)};
    CHECK(!ctl(contender,AUDIO_CAPTURE_RELEASE,&reserve,sizeof(reserve)));
    CHECK(!file_close(client,contender) && !capture_reserved_owner);
    /* Per-process exclusive ownership must retire through the real fd
     * teardown, with no USER/DLL callback required on kill or fault. */
    for (unsigned path=0;path<3;path++) {
        struct process *parent=client,*owner;
        struct proc_thread *parent_thread=client_thread;
        client_thread=make_process(parent,&owner);client=owner;
        g_current=client_thread->task;g_current->state=T_RUNNING;
        int owned=file_open(owner,"/dev/audio",O_RDONLY,0);CHECK(owned>=0);
        reserve=(struct ciuki_audio_capture){.version=1,.size=sizeof(reserve)};
        CHECK(!ctl(owned,AUDIO_CAPTURE_ACQUIRE,&reserve,sizeof(reserve)) && capture_reserved_owner);
        struct task *victim=client_thread->task;
        unsigned display_before=display_exit_calls;uint32_t victim_pid=owner->pid;
        client=parent;client_thread=parent_thread;g_current=&controller;
        if(path==1)proc_stop(owner,0,SIGKILL);
        else { if(path==2)victim->fault_vector=14;task_kill(victim,0); }
        proc_collect();CHECK(owner->state==PROC_ZOMBIE && !capture_reserved_owner);
        CHECK(display_exit_calls==display_before+1 && display_exit_pid==victim_pid);
        CHECK(!proc_reap(parent,owner));g_current=parent_thread->task;
        int next=file_open(parent,"/dev/audio",O_RDONLY,0);CHECK(next>=0);
        reserve=(struct ciuki_audio_capture){.version=1,.size=sizeof(reserve)};
        CHECK(!ctl(next,AUDIO_CAPTURE_ACQUIRE,&reserve,sizeof(reserve)));
        CHECK(!file_close(parent,next) && !capture_reserved_owner);
    }
    puts("PASS fx-t23lease audio exclusive: normal/kill/fault fd teardown, next process acquires");
    uint32_t generation,other;
    struct ciuki_mixer_line wave={.version=1,.size=sizeof(wave),.line=CIUKI_MIXER_WAVE,.left=50,.right=25};
    CHECK(!audio_line_control(&wave,true) && wave.available);
    struct audio_stream *stream; CHECK(!audio_stream_open(&stream));
    struct audio_frame sample={10000,20000},out;
    audio.master=(struct ciuki_mixer_master){.left=100,.right=100}; audio.master_in_codec=audio.master_in_hardware=false;
    CHECK(audio_stream_enqueue(stream,&sample,4)==4); audio_mix(&out,1);
    CHECK(out.left==5000 && out.right==5000);
    stream->source=CIUKI_AUDIO_MIXED;
    CHECK(audio_stream_enqueue(stream,&sample,4)==4); audio_mix(&out,1);
    CHECK(out.left==10000 && out.right==20000); audio_stream_close(stream);
    hw.codec[0x0e/2]=0x8040;
    struct ciuki_mixer_line mic={.version=1,.size=sizeof(mic),.line=CIUKI_MIXER_MIC,.left=50,.right=50};
    CHECK(!audio_line_control(&mic,true) && hw.codec[0x0e/2]==0x004f);
    CHECK(!audio_lines_restore() && hw.codec[0x0e/2]==0x8040 && !audio_dma.mixer_line_mask);
    audio_dma.codec.profile=ac97_codec_lookup(0x41445372); hw.codec[0x10/2]=0x0909;
    struct ciuki_mixer_line stereo={.version=1,.size=sizeof(stereo),.line=CIUKI_MIXER_LINE,.left=100,.right=100,.mute=1};
    CHECK(!audio_line_control(&stereo,true) && hw.codec[0x10/2]==0x8080);
    CHECK(!audio_lines_restore() && hw.codec[0x10/2]==0x0909);
    audio_dma.codec.profile=NULL;
    /* Optional tone capability, field isolation, quantization and restoration. */
    unsigned saved_caps=audio_dma.codec.caps;audio_dma.codec.caps&=~4u;
    struct ciuki_mixer_line tone={.version=1,.size=sizeof(tone),.line=CIUKI_MIXER_BASS,.left=50,.right=50};
    CHECK(!audio_line_control(&tone,false) && !tone.available);
    tone.left=tone.right=50;CHECK(audio_line_control(&tone,true)==-EOPNOTSUPP);
    audio_dma.codec.caps|=4;
    for (unsigned code=0;code<=14;code++) {
        hw.codec[4]=(uint16_t)(0xa0b5|(code<<8));tone.line=CIUKI_MIXER_BASS;
        CHECK(!audio_line_control(&tone,false) && tone.left==100-code*100/14);
        tone.available=0;CHECK(!audio_line_control(&tone,true) && ((hw.codec[4]>>8)&15)==code);
        CHECK(!audio_lines_restore() && hw.codec[4]==(uint16_t)(0xa0b5|(code<<8)));
    }
    tone.available=0;tone.left=tone.right=50;hw.codec[4]=0xa7b5;
    CHECK(!audio_line_control(&tone,true) && hw.codec[4]==0xa7b5 && tone.available);
    tone.line=CIUKI_MIXER_TREBLE;tone.left=tone.right=100;tone.available=0;
    CHECK(!audio_line_control(&tone,true) && hw.codec[4]==0xa7b0);
    tone.left=tone.right=0;tone.available=0;CHECK(!audio_line_control(&tone,true) && hw.codec[4]==0xa7be);
    hw.codec[4]=0xc7d7;CHECK(!audio_lines_master(&audio.master) && hw.codec[4]==0xc7de);
    CHECK(!audio_lines_restore() && hw.codec[4]==0xa7b5 && !audio_dma.mixer_tone_changed);
    tone.available=0;tone.recording=1;CHECK(audio_line_control(&tone,true)==-EINVAL);tone.recording=0;
    tone.right=1;CHECK(audio_line_control(&tone,true)==-EINVAL);audio_dma.codec.caps=saved_caps;
    puts("PASS fx-mmfm AC97 tone: capability, uniform bounds, nibble preservation and restore");
    struct ciuki_mixer_line boost={.version=1,.size=sizeof(boost),.line=CIUKI_MIXER_MIC_BOOST,.left=100,.right=100};
    hw.codec[0x0e/2]=0x8003;
    CHECK(!audio_line_control(&boost,true) && boost.available && hw.codec[0x0e/2]==0x8043);
    mic.left=mic.right=75;mic.available=0;
    CHECK(!audio_line_control(&mic,true) && (hw.codec[0x0e/2]&0x40));
    CHECK(!audio_lines_restore() && hw.codec[0x0e/2]==0x8003);
    mic.left=101; mic.available=0; CHECK(audio_line_control(&mic,true)==-EINVAL);
    struct ciuki_mixer_line recording={.version=1,.size=sizeof(recording),.line=CIUKI_MIXER_LINE,.recording=1,.left=75,.right=75,.selected=1};
    CHECK(!audio_line_control(&recording,true) && recording.selected && audio.record_gain==75);
    struct ciuki_mixer_line independent={.version=1,.size=sizeof(independent),.line=CIUKI_MIXER_MIC,
        .recording=1,.left=23,.right=41};
    CHECK(!audio_line_control(&independent,true) && independent.left==23 && independent.right==41);
    CHECK(audio.record_gain==75); /* adjusting Mic does not attenuate Line */
    recording=(struct ciuki_mixer_line){.version=1,.size=sizeof(recording),.line=CIUKI_MIXER_LINE,.recording=1};
    CHECK(!audio_line_control(&recording,false) && recording.left==75 && recording.right==75);

    hw.input_start_stuck=true;
    CHECK(audio_capture_open(&audio_dma,&generation)==-ETIMEDOUT && !voice_pins && pages_used==before && !ac97.quarantine);
    hw.input_start_stuck=false; hw.start_delay=3;
    CHECK(!audio_capture_open(&audio_dma,&generation));
    CHECK(voice_pins==2 && pages_used==before+9 && hw.input_cr==1 && hw.codec[0x32/2]==48000);
    CHECK(audio_capture_open(&audio_dma,&other)==-EBUSY);
    CHECK(!audio_capture_source(&audio_dma,generation,CIUKI_CAPTURE_MIC) && !hw.codec[0x1a/2]);
    CHECK(!audio_capture_source(&audio_dma,generation,CIUKI_CAPTURE_LINE) && hw.codec[0x1a/2]==0x0404);
    CHECK(!audio_capture_source(&audio_dma,generation,CIUKI_CAPTURE_CD) && hw.codec[0x1a/2]==0x0101);
    CHECK(!audio_capture_source(&audio_dma,generation,CIUKI_CAPTURE_MIX) && hw.codec[0x1a/2]==0x0505);
    struct audio_frame frames[128];
    CHECK(audio_capture_read(&audio_dma,generation,frames,128)==-EAGAIN);
    mock_sleep(&hw,15);
    CHECK(audio_capture_read(&audio_dma,generation,frames,128)==128);
    CHECK(!frames[0].left && frames[127].left==127 && frames[0].right==-123);
    CHECK(!audio_capture_close(&audio_dma,generation));
    CHECK(!voice_pins && pages_used==before && hw.codec[0x32/2]==44100 && hw.codec[0x1a/2]==0x0303 && hw.codec[0x1c/2]==0x8000);
    CHECK(audio_capture_read(&audio_dma,generation,frames,1)==-EINVAL);
    CHECK(!audio_capture_open(&audio_dma,&generation));
    mock_sleep(&hw,170);
    CHECK(audio_capture_read(&audio_dma,generation,frames,1)==-EIO);
    CHECK(!audio_capture_close(&audio_dma,generation) && pages_used==before);
    CHECK(!audio_capture_open(&audio_dma,&generation));
    hw.input_stop_stuck=true;
    CHECK(audio_capture_close(&audio_dma,generation)==-EIO && ac97.quarantine && audio.quarantined);
    CHECK(pages_used==before+9 && audio_dma.capture.phys);
    CHECK(audio_dma.capture.uncached && cache_count==1);
    /* Fixture alone releases permanently quarantined pages. */
    CHECK(!vmm_dma_uncached(audio_dma.capture.phys,audio_dma.capture.pages,false));
    for (unsigned i=0;i<9;i++) pmm_free(audio_dma.capture.phys+i*PAGE_SIZE);
    voice_pins=0; audio.commitment_pages-=9; memset(&audio_dma,0,sizeof(audio_dma));
    memset(&ac97,0,sizeof(ac97)); audio.quarantined=false; audio.ready=false;
    CHECK(pages_used==before && !cache_count); audio.lines_initialized=false;
    puts("ICH capture: descriptors/PCM/mux/exclusive/rate/overrun/restore/stop-quarantine PASS");
}
static void test_440mx_capture_cache_faults(void)
{
    unsigned before=pages_used;
    for(unsigned fault=0;fault<2;fault++) {
        hardware_setup(&ac97); ac97.ready=true; hw.input_model=true;
        ac97.pci.vendor=0x8086; ac97.pci.device=0x7195;
        audio.quarantined=false; audio.error=0; audio.ready=true;
        second_claim_next=12; second_claim_failure=-1;
        ac97_capture_attach(); uint32_t generation;
        if(!fault) {
            cache_set_failure=0;
            CHECK(audio_capture_open(&audio_dma,&generation)==-ENOMEM);
            cache_set_failure=-1;
            CHECK(!cache_count && !voice_pins && pages_used==before && !ac97.quarantine);
        } else {
            CHECK(!audio_capture_open(&audio_dma,&generation) && cache_count==1 && voice_pins==2);
            cache_restore_failure=true;
            CHECK(audio_capture_close(&audio_dma,generation)==-EIO);
            CHECK(ac97.quarantine && audio_dma.capture.uncached && cache_count==1 && voice_pins==2);
            CHECK(pages_used==before+9 && audio_resources[audio_dma.claims[6]].state==RS_QUARANTINED);
            /* External fixture reset only, after the assertions. */
            cache_restore_failure=false;
            CHECK(!vmm_dma_uncached(audio_dma.capture.phys,9,false));
            for(unsigned i=0;i<9;i++) pmm_free(audio_dma.capture.phys+i*PAGE_SIZE);
            voice_pins=0; audio.commitment_pages-=9;
        }
        memset(&audio_dma,0,sizeof(audio_dma)); memset(&ac97,0,sizeof(ac97));
        audio.quarantined=false; audio.ready=false;
    }
    CHECK(!cache_count && pages_used==before);
    puts("fx-audioroute 440MX capture: UC setup refusal unwinds, failed WB restore retains pages/pins/claim PASS");
}
#ifndef CIUKI_AUDIO_FIXTURE_MAIN
#define CIUKI_AUDIO_FIXTURE_MAIN main
#endif
#include "multiple_devices_test.inc"
#include "audioroute_backend_test.inc"
int CIUKI_AUDIO_FIXTURE_MAIN(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    CHECK(argc==3);ram=aligned_alloc(16384,HOST_PAGES*PAGE_SIZE);CHECK(ram);memset(ram,0,HOST_PAGES*PAGE_SIZE);
    controller.state=T_RUNNING;g_current=&controller;proc_init();
    if(getenv("CIUKI_AUDIOROUTE_ONLY")) {test_audioroute_backend();test_audioroute_ich_backend();test_audioroute_ich_irq();test_audioroute_vbox_ac97();printf("Audioroute backend: %u checks PASS\n",checks);free(ram);return 0;}
    if(getenv("CIUKI_AC97_ONLY")) { test_ac97_qualification(); printf("AC97 qualification: %u checks PASS\n",checks); free(ram);return 0; }
    if(getenv("CIUKI_AUDIO_COST")) { test_service_budget();test_cost_breakdown();test_cubic_cost();free(ram);return 0; }
    CHECK(!fake_open(&disk[0],argv[1])&&!fake_open(&disk[1],argv[2]));
    disk[0].undo_enabled=disk[1].undo_enabled=true;CHECK(!cache_init(&cache,0));vfs_init(&vfs);
    for(unsigned i=0;i<2;i++){CHECK(!fat_mount(&volumes[i],&cache,&disk[i].dev,0,disk[i].dev.capacity,true));CHECK(!vfs_attach(&vfs,i+2,&volumes[i]));}
    CHECK(!files_attach(&vfs,&space));client_thread=make_process(proc_supervisor(),&client);g_current=client_thread->task;g_current->state=T_RUNNING;
    client->cwd=space->root;px_retain(client->cwd);client->cwd_retain=px_retain;client->cwd_release=px_release;
    if(getenv("CIUKI_AUDIO_SECURITY")) { test_security_mixer(); goto security_done; }
    if(getenv("CIUKI_AUDIO_DOSPROOF")) { test_publication_retry(); goto security_done; }
    const char *irqack=getenv("CIUKI_IRQACK_ONLY");
    if(irqack) {
        if(!strcmp(irqack,"cmipci"))test_cmipci();
        else if(!strcmp(irqack,"maestro"))test_maestro();
        else if(!strcmp(irqack,"ali5451"))test_voice_engines();
        else if(!strcmp(irqack,"emu10k1"))emu10k1_model_test();
        else if(!strcmp(irqack,"crystal"))crystal_model_test();
        else if(!strcmp(irqack,"ac97"))test_ac97_layout_matrix();
        else CHECK(false);
        goto security_done;
    }
    if(getenv("CIUKI_AUDIOMORE_ONLY")) { audiomore_model_test(); audiomore_awe_model_test(); goto security_done; }
    if(getenv("CIUKI_CRYSTAL_ONLY")) { crystal_model_test(); goto security_done; }
    if(getenv("CIUKI_AUDIOTRIDENT_ONLY")) { audiotrident_model_test(); goto security_done; }
    if(getenv("CIUKI_EMU10K1_ONLY")) { emu10k1_model_test(); goto security_done; }
    if(getenv("CIUKI_MAESTRO3_ONLY")) { maestro3_model_test(); goto security_done; }
    test_sound_notifications();
    test_ich_input();
    test_440mx_capture_cache_faults();
    test_transient_transport();
    test_cmipci();
    test_cmipci_public();
    test_voice_engines();
    test_vm_creation_lead();
    test_vm_paging_replay();
    test_codec();test_physical_codec();test_diagnostic_records();test_cs4297a_codec();test_ich3_bringup();test_codec_power_policy();test_controller_reset_models();test_boot_transport();test_bdl();test_cursor_handoff();test_formats();test_shutdown();test_shutdown_lock_order();test_safe_mode_quiesce();test_codec_failure_release();test_idle_tail_drain();test_idle_tail_cursor_error();test_t23_cursor_replay();test_late_refill();test_exhausted_recovery();test_lead_hold_replay();test_lead_decay_running();test_publication_retry();test_recovery_failure_record();test_wide_failure_record();test_cheap_arithmetic();test_deferred_service_logs();test_fullscreen_refill_wait();test_service_budget();test_stream_syscalls();test_midi_syscalls();test_persistence();test_registry_master();test_thinkpad_ec();test_second_set();test_ymfpci();test_pipeline();
    test_maestro();
    test_refill_demand();
    test_iso_silent_failures();
    test_producer_lead();
    test_ac97_qualification();
    test_audioroute_backend();test_audioroute_ich_backend();test_audioroute_ich_irq();test_audioroute_vbox_ac97();test_iso_native_silent_failures();
    emu10k1_model_test();
    test_multiple_audio_devices();
    crystal_model_test();
    maestro3_model_test();
    audiomore_model_test();
    audiomore_awe_model_test();
    audiotrident_model_test();
security_done:
    all_closed();stop_collect(client);for(unsigned i=0;i<2;i++)CHECK(!vfs_detach(&vfs,i+2));vfs_destroy(&vfs);cache_destroy(&cache);
    for(unsigned i=0;i<2;i++){fake_reset(&disk[i]);fake_close(&disk[i]);}
    CHECK(!pages_used&&!audio.commitment_pages);printf("audio production: %u checks PASS\n",checks);free(ram);return 0;
}

/* Narrow fixture accessors: production backend remains the test subject. */
void *crystal_host_p2v(uint32_t phys) { return P2V(phys); }
int crystal_host_backend_init(void) { dma_selected=backend_selected=true; return backend_dma_init(&audio_dma); }
void crystal_host_backend_shutdown(void) { backend_dma_shutdown(&audio_dma); }
bool crystal_host_irq(void) { return backend_irq(11,audio_dma.name); }
void crystal_host_reset_resources(void)
{
    second_claim_next=12;second_claim_failure=-1;second_pci_count=1;
    second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x7000,.class_code=6,.subclass=1};
    g_boot.flags|=CBI_F_SMBIOS_QEMU;
    audio.error=audio.init_error=0;audio.ready=audio.running=audio.quarantined=false;
    audio.master=(struct ciuki_mixer_master){.version=1,.size=32,.left=100,.right=100};
}

void crystal_host_external_reset(void)
{
    /* The fixture simulates a lead-owned cold device reset between negative
     * cases. Production deliberately has no quarantine recovery entry point. */
    for(unsigned i=0;i<8;i++)if(audio_dma.claims[i]>=0)
        audio_resources[audio_dma.claims[i]].state=RS_ACTIVE;
    audio_dma.state.quarantine=false;audio.quarantined=false;
}

void crystal_host_bridge(const struct pci_func *bridge)
{second_pci_count=bridge ? 2 : 1;if(bridge)second_pci[1]=*bridge;}
/* Cold reset of the fake registry only: production has no quarantine reset. */
void emu10k1_host_cold_reset(void)
{
    for(unsigned i=0;i<64;i++)if(audio_resources[i].state==RS_QUARANTINED)audio_resources[i].state=RS_ACTIVE;
}

void emu10k1_host_firmware_setup(void)
{
    const char *dirs[]={"/System","/System/firmware","/System/firmware/emu"};
    for(unsigned i=0;i<ARRAY_SIZE(dirs);i++){int e=make_dir(dirs[i]);CHECK(!e || e==-EEXIST);}
    struct vfs_table *table=NULL;CHECK(!vfs_table_open(&vfs,&table,2));
    int fd=vfs_open(table,"C:\\System\\firmware\\emu\\hana.fw",VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0);CHECK(fd>=0);
    static const uint8_t payload[]={0x45,0x4d,0x55,0x10,0x42};size_t written;
    CHECK(!vfs_write(table,fd,payload,sizeof(payload),&written) && written==sizeof(payload));
    CHECK(!vfs_close(table,fd));vfs_table_close(&table);emu10k1_firmware_bind(&vfs);
}
