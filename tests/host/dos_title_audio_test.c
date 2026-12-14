/* f3-53: actual software cadence/OPL producers, no physical device access.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#define CIUKI_CPU_H
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
static inline uint32_t irq_save(void) { return 0; }
static inline void irq_restore(uint32_t f) { (void)f; }
#include "../../src/kernel/vm/dosvm_sb16.c"
#include "../../src/kernel/vm/dosvm_opl.c"
volatile uint64_t g_ticks;
volatile bool g_need_resched;
struct ciuki_boot_info g_boot;
uint64_t g_tsc_per_ms;
uint64_t dosvm_perf_clock(void) { return 0; }
uint64_t dosvm_perf_stamp(void) { return 0; }   /* fx-oplpoll: exit stamps are outside this fixture */
void dosvm_pit_io_delay(struct dosvm *v, unsigned us) { (void)v; (void)us; } /* ISA access timing is outside this fixture */
/* fx-dukeirq (bca36f075): the SB16 interrupt output is a level line (dosvm_irq_line); the 8259A model is
 * outside this fixture, so the line level and the last request are recorded. */
static unsigned line_irq=99, line_high;   /* the last level request sb_line made */
static bool title_sb_line;
void dosvm_irq_line(struct dosvm *v, unsigned irq, unsigned source, bool high)
{ (void)v; (void)source; line_irq=irq; line_high=high; title_sb_line=high; }
static struct dosvm title_vm;
#define REQUIRE(c) do { if (!(c)) return __LINE__; } while (0)
int main(void)
{
    struct dosvm *v=&title_vm;
    v->audio.sb.irq=DOSVM_SB_IRQ; v->audio.sb.irq_entry_pending=true; /* fx-sbirq5: factory IRQ 5 */
    v->audio.clock=960; /* 20 ms at 48 kHz */
    dosvm_audio_irq_enter(v,7);   /* the former factory IRQ: not this card's line any more */
    REQUIRE(!v->audio.cadence_irq_entries);
    dosvm_audio_irq_enter(v,5);
    REQUIRE(v->audio.cadence_irq_entries==1 && v->audio.cadence_irq_latency_max_us==20000);
    REQUIRE(!v->audio.title_irq_latency_max_us);
    v->audio.title_interval=true; v->audio.sb.irq_entry_pending=true;
    v->audio.clock=48; dosvm_audio_irq_enter(v,5);
    REQUIRE(v->audio.title_irq_latency_max_us==1000 && v->audio.cadence_irq_latency_max_us==20000);
    dosvm_audio_irq_enter(v,5); REQUIRE(v->audio.cadence_irq_entries==2);
    v->audio.sb.causes=1;v->audio.sb.unserviced=2;v->audio.sb.x.waiting=false;
    sb_ack(v,1);
    REQUIRE(v->audio.cadence_late_acks==1);
    sb_ack(v,1); REQUIRE(v->audio.cadence_late_acks==1);
    REQUIRE(!title_sb_line);   /* fx-dukeirq: the last acknowledged cause lowers the line */
    dosvm_opl_init(v);
    dosvm_opl_io(v,0,true,0x20);
    REQUIRE(!v->audio.opl_writes);
    dosvm_opl_io(v,1,true,0x01);
    REQUIRE(v->audio.opl_writes==1);
    memset(&v->audio.sb.cadence,0,sizeof(v->audio.sb.cadence));
    dosvm_opl_init(v); sb_reset_port(v,1);sb_reset_port(v,0);
    REQUIRE(v->audio.opl_writes==1 && v->audio.cadence_irq_entries==2 &&
            v->audio.cadence_late_acks==1 && v->audio.cadence_irq_latency_max_us==20000);
    REQUIRE(!v->audio.opl_key_writes && !v->audio.title_music_windows);
    /* Detection and key-off resets cannot qualify as music. */
    dosvm_opl_io(v,0,true,4);dosvm_opl_io(v,1,true,0x80);
    dosvm_opl_io(v,0,true,0xb0);dosvm_opl_io(v,1,true,0);
    dosvm_opl_io(v,0,true,0xa0);dosvm_opl_io(v,1,true,0x42);
    REQUIRE(!v->audio.opl_key_writes && !v->audio.title_music_windows);
    for (unsigned i=0;i<3;i++) {
        g_ticks=i*10000;
        dosvm_opl_io(v,0,true,0xb0);dosvm_opl_io(v,1,true,0x20);
        dosvm_opl_io(v,0,true,0xa0);dosvm_opl_io(v,1,true,0x44);
    }
    REQUIRE(v->audio.opl_key_writes==6 && v->audio.title_music_windows==7);
    g_ticks=30000;dosvm_opl_io(v,1,true,0x45);
    REQUIRE(v->audio.title_music_windows==7);
    /* The amended title profile uses the existing configurable mixer. */
    v->audio.sb.mixer_index=0x80;sb_mixer_write(&v->audio.sb,2);
    REQUIRE(v->audio.sb.irq==5 && sb_mixer_read(&v->audio.sb)==2);
    v->audio.sb.mixer_index=0x80;sb_mixer_write(&v->audio.sb,4);    /* a title plan for IRQ 7 moves the card */
    REQUIRE(v->audio.sb.irq==7 && sb_mixer_read(&v->audio.sb)==4);
    sb_line(v,true); REQUIRE(line_irq==7 && line_high);               /* the DSP line follows 80h */
    v->audio.sb.mixer_index=0x80;sb_mixer_write(&v->audio.sb,2);
    sb_line(v,true); REQUIRE(line_irq==5 && line_high);
    v->audio.sb.mixer_index=0x81;sb_mixer_write(&v->audio.sb,0x22);
    REQUIRE(v->audio.sb.dma8==1 && v->audio.sb.dma16==5 && sb_mixer_read(&v->audio.sb)==0x22);
    return 0;
}
