/* Production parser/table and reset sequence tests, without privileged I/O. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/reboot.h>
#include <ciuki/process.h>
#include "selector.h"

static unsigned calls, begins, ends;
void rec_emit(const char *probe, const char *event, const char *format, ...)
{ (void)probe; (void)event; (void)format; }
void klog(const char *format, ...) { (void)format; }
extern bool probes_operator_mode;
extern bool probes_operator_wait(bool (*)(void *), uint64_t (*)(uint32_t),
                                void (*)(uint32_t), void (*)(bool), void *);
static uint64_t operator_clock, event_at;
static unsigned announcements, redraws, events;
static uint64_t operator_now(uint32_t ms) { return operator_clock + ms; }
static void operator_sleep(uint32_t ms) { operator_clock += ms; }
static bool operator_event(void *arg)
{
    assert(arg == &events);
    if (operator_clock != event_at) return false;
    events++; return true;
}
static void operator_prompt(bool announce) { if (announce) announcements++; else redraws++; }
static void operator_tests(void)
{
    assert(!probes_operator_mode);
    const unsigned arrival[] = { 0, 10, 59990, 60000, 60010 };
    for (unsigned wrap = 0; wrap < 2; wrap++) {
        for (unsigned i = 0; i < sizeof(arrival)/sizeof(*arrival); i++) {
            operator_clock = wrap ? UINT64_MAX - 100 : 0;
            uint64_t start = operator_clock;
            event_at = start + arrival[i]; announcements = redraws = events = 0;
            bool normal = probes_operator_wait(operator_event, operator_now, operator_sleep, operator_prompt, &events);
            assert(normal == (arrival[i] < 60000));
            assert(announcements == 1 && events == (unsigned)normal);
            assert(operator_clock - start == (normal ? arrival[i] : 60000));
            assert(redraws <= 599);
        }
    }
}
static int pass(void) { calls++; return 0; }
static int fail(void) { calls++; return 1; }
static void panic_probe(void) { calls++; }
static void app_begin(const struct probe_selection *p) { assert(p->phase == 2); begins++; }
static void app_end(void) { ends++; }
static void selection_tests(void)
{
    struct probe_selection s; struct sweep_cursor c;
    const char *good[] = { "f0:sweep run=12345678", "all:sweep run=abcdef12",
        "f1:sweep run=12345678 step=16 state=00041000", "f2:sweep run=12345678 step=0",
        "f3:sweep run=12345678 step=0" };
    for (unsigned i=0;i<sizeof(good)/sizeof(*good);i++) {
        assert(sweep_parse(good[i], strlen(good[i]), &c));
        assert(probes_parse_selector(good[i], strlen(good[i]), 0, &s));
        assert(!strcmp(s.probe, "sweep") && !strcmp(s.run, c.run));
    }
    const char *bad[] = { "f0:sweep run=12345678 platform=e500", "f1:sweep run=12345678 safe=1",
        "f2:sweep run=12345678 server=desktop", "all:all run=12345678", "f1:sweep run=12345678 step=64",
        "f1:sweep run=12345678 step=", "f1:sweep run=12345678 step=000", "f1:sweep run=12345678 state=00000000",
        "f1:sweep run=12345678 step=1 state=ffffffff", "f1:fat-write run=12345678 step=1", "f0:sweep run=1234567g" };
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(!probes_parse_selector(bad[i], strlen(bad[i]), 0, &s));
    assert(!sweep_parse(good[0], 65, &c));
    assert(probes_parse_selector("f0:all run=12345678", 19, 0, &s));
    const char *audio_selector="f4:audio-native run=12345678";
    assert(probes_parse_selector(audio_selector,strlen(audio_selector),0,&s));
    assert(s.phase==4 && !strcmp(s.probe,"audio-native"));
    const char *ntfs_selector="f4:ntfs-ro run=12345678";
    assert(probes_parse_selector(ntfs_selector,strlen(ntfs_selector),0,&s));
    assert(s.phase==4 && !strcmp(s.probe,"ntfs-ro"));
    assert(!probes_parse_selector("f4:ntfs run=12345678",20,0,&s));
    assert(!probes_parse_selector("f4:all run=12345678",19,0,&s));
}
static void order_tests(void)
{
    const struct probe_def f0[] = {{"boot",pass},{"fpu",fail}};
    const struct probe_def f1[] = {{"registry",pass},{"input",fail},{"fat-write",pass},
        {"cache",pass},{"mount-crash",pass},{"safe",pass},{"bootlog",pass}};
    const struct ciuki_f2_probe f2[] = {{"elf-load",pass},{"fd-table",fail},{"app-gate",pass}};
    const struct probe_def f3[] = {{"vm-boot",pass}};
    const struct probe_def f4[] = {{"optical",pass},{"audio-native",pass}};
    const struct probe_tables t = {.f0=f0,.f1=f1,.f0_count=2,.f1_count=7,
        .f2=f2,.f2_count=3,.f3=f3,.f3_count=1,.f4=f4,.f4_count=2};
    const struct probe_hooks h = {app_begin,app_end,panic_probe};
    const char *expected[] = {"registry","input","cache","safe","fat-write","fat-write",
        "mount-crash","mount-crash","bootlog","bootlog"};
    struct sweep_step step; struct sweep_cursor cursor = {.run="12345678"};
    assert(sweep_count(0,&t)==3 && sweep_count(1,&t)==10 && sweep_count(2,&t)==3 && sweep_count(3,&t)==1 && sweep_count(SWEEP_ALL_PHASE,&t)==17);
    for (unsigned i=0;i<10;i++) {
        assert(sweep_at(1,i,&t,&step)); assert(!strcmp(step.name,expected[i]));
        assert(step.boot == (i>=4 ? (i-4)%2 : 0));
        sweep_dispatch(&step,&cursor,&t,&h);
    }
    assert(calls==10); // failure at input did not skip following steps
    assert(sweep_at(0,2,&t,&step) && step.panic && !strcmp(step.name,"panic"));
    assert(sweep_at(SWEEP_ALL_PHASE,3,&t,&step) && !strcmp(step.name,"registry"));
    for(unsigned i=0;i<3;i++) { assert(sweep_at(2,i,&t,&step)); sweep_dispatch(&step,&cursor,&t,&h); }
    assert(begins==3 && ends==3 && calls==13);
    assert(sweep_at(3,0,&t,&step) && !strcmp(step.name,"vm-boot"));
    assert(sweep_at(SWEEP_ALL_PHASE,16,&t,&step) && step.phase==3);
    sweep_dispatch(&step,&cursor,&t,&h);
    assert(calls==14);
    assert(!sweep_at(SWEEP_ALL_PHASE,17,&t,&step));
    struct probe_selection optical;
    const char *request="f4:optical run=12345678";
    assert(probes_parse_selector(request,strlen(request),0,&optical));
    probes_dispatch(&optical,&t,&h);
    assert(calls==15 && begins==3 && ends==3);
    struct probe_selection selected={.phase=4,.probe="audio-native",.run="12345678"};
    probes_dispatch(&selected,&t,&h);
    assert(calls==16 && begins==3 && ends==3); /* F4 has no F2 app framing */
}
static unsigned stage, delays, polls, firmwares; static bool stuck;
static void disable(void *c) { (void)c; assert(stage==0); stage=1; }
static uint8_t status(void *c) { (void)c; assert(stage==1); polls++; return stuck ? 2 : 0; }
static void pulse(void *c) { (void)c; assert(stage==1); stage=2; }
static void delay(void *c) { (void)c; assert(stage==1 || stage==2); delays++; }
static void triple(void *c) { (void)c; assert(stage==(stuck ? 1u : 2u)); assert(delays>=100); stage=3; }
/* fx-t34-reboot round 2 (T23 80747ffe: with the hard reset first the
 * apply restart stayed on the splash): the 8042 pulse comes first, then the
 * qualified hard reset (0CF9h), then the triple fault; no CMOS handoff on a
 * restart (only the PCI-only path keeps it). */
static unsigned hards, hard_stage, hard_delays, hard_polls; static bool hard_qualified=true;
static bool hard(void *c)
{
    (void)c; assert(stage==2 || stuck || (stage==1 && firmwares==1)); hard_stage=stage; hard_delays=delays; hard_polls=polls;
    if (hard_qualified) hards++;
    return hard_qualified;
}
static void firmware(void *c) { (void)c; assert(stage==1 && !polls && !delays && !hards); firmwares++; }
static void cf9_tests(void)
{
    uint8_t w[3];
    /* ICH: one write 06h from a clear register, reserved bits kept, FULL_RST cleared. */
    assert(reboot_cf9_writes(0x00,false,w)==1 && w[0]==0x06);
    assert(reboot_cf9_writes(0xf9,false,w)==1 && w[0]==0xf7);   /* 1111 1001: bit 3 dropped, bits 7:4 and 0 kept */
    /* A set RST_CPU first falls with SYS_RST 0 (no reset event), then 06h. */
    assert(reboot_cf9_writes(0x06,false,w)==2 && w[0]==0x00 && w[1]==0x06);
    assert(reboot_cf9_writes(0x02,false,w)==1 && w[0]==0x06);
    /* ICH never writes SYS_RST alone with RST_CPU 0 (ICH3-M Table 5-30: INIT#). */
    for (unsigned v=0; v<256; v++) {
        unsigned n=reboot_cf9_writes((uint8_t)v,false,w); uint8_t prev=(uint8_t)v;
        assert(n>=1 && n<=2 && (w[n-1]&0x0e)==0x06);
        for (unsigned i=0;i<n;i++) {
            assert(!((w[i]&0x02) && !(w[i]&0x04)));
            assert((w[i]&0xf1)==(v&0xf1));
            prev=w[i];
        }
        (void)prev;
    }
    /* PIIX keeps the Linux BOOT_CF9 two-write order. */
    assert(reboot_cf9_writes(0x00,true,w)==2 && w[0]==0x02 && w[1]==0x06);
    assert(reboot_cf9_writes(0x04,true,w)==3 && w[0]==0x00 && w[1]==0x02 && w[2]==0x06);
}
int main(void)
{
    selection_tests(); order_tests(); operator_tests(); cf9_tests();
    const struct reboot_ops ops = {disable,status,pulse,delay,triple,0,0};   /* no hard reset: the former sequence */
    reboot_sequence(&ops,0); assert(stage==3 && polls==1 && delays==100 && !firmwares);
    stuck=true; stage=delays=polls=0; reboot_sequence(&ops,0);
    assert(stage==3 && polls==10000 && delays==10100);
    const struct reboot_ops with_hard = {disable,status,pulse,delay,triple,hard,firmware};
    stuck=false; stage=delays=polls=0; reboot_sequence(&with_hard,0);
    /* the pulse, 100 delays, then the hard reset and its 1 ms settle, then triple */
    assert(stage==3 && hards==1 && hard_stage==2 && hard_delays==100 && hard_polls==1 && !firmwares &&
           polls==1 && delays==REBOOT_HARD_SETTLE+100);
    /* A hard reset that did not take still ends in the 8042 pulse and the triple fault. */
    stuck=true; stage=delays=polls=hards=firmwares=0; reboot_sequence(&with_hard,0);
    assert(stage==3 && hards==1 && polls==10000 && delays==REBOOT_HARD_SETTLE+10100);
    /* Unqualified (no Intel bridge): nothing written, straight to the pulse. */
    hard_qualified=false; stuck=false; stage=delays=polls=hards=firmwares=0; reboot_sequence(&with_hard,0);
    assert(stage==3 && !hards && polls==1 && delays==100);
    hard_qualified=true;
    /* Review 5, finding 1: with the DMA unresolved only the hard PCI reset is
     * written, never the CPU-only steps; unqualified, nothing at all. */
    stuck=false; stage=1; delays=polls=hards=firmwares=0;
    assert(reboot_pci_reset(&with_hard,0) && hards==1 && hard_stage==1 && !polls && delays==REBOOT_HARD_SETTLE && stage==1);
    hard_qualified=false; stage=1; delays=polls=hards=firmwares=0;
    assert(!reboot_pci_reset(&with_hard,0) && !hards && !polls && !delays && stage==1);
    assert(!reboot_pci_reset(&ops,0) && !polls && !delays);   /* no hard op: unqualified */
    hard_qualified=true;
    puts("PASS sweep: selectors, stable tables, continue after failure, F2 framing, 8042 pulse then hard reset then triple (T23 order), 0CF9h writes");
}
