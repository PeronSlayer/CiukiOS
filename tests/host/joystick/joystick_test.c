/* Production analog + HID cache + virtual RC + BIOS; no physical I/O.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../desktop/replay_base.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <ciuki/joystick.h>
#include <ciuki/input.h>
#include <ciuki/usb.h>
#include "../../../apps/dosbox/joystick_settings.h"
#include "../../../src/kernel/vm/dosvm_internal.h"
unsigned joystick_irq_depth;
unsigned gameport_references(uint32_t lo,uint32_t hi);   /* kmod.h declares it (weak) for the loader */
volatile uint64_t g_ticks;
uint64_t arch_w32_counter(void) { assert(!"physical clock access"); return 0; }
unsigned settings_logs, gameport_records;
static char last_gameport_record[200];
void klog(const char *format, ...)
{
    if (!strncmp(format,"[joystick-settings]",19)) settings_logs++;
    if (!strncmp(format,"[gameport] port=",16)) {
        va_list a; va_start(a,format);
        vsnprintf(last_gameport_record,sizeof(last_gameport_record),format,a); va_end(a);
        gameport_records++;
    }
}
static bool entropy_ready;
int entropy_get(void *out,size_t bytes) { assert(!joystick_irq_depth && bytes==4);if (!entropy_ready) return -EAGAIN;*(uint32_t *)out=123456;return 0; }
static unsigned assertions;
#define CHECK(c) do { assertions++; if (!(c)) { fprintf(stderr,"FAIL %u: %s\n",__LINE__,#c); abort(); } } while (0)
static struct resource claims[4];
static unsigned claim_count, triggers, events, samples;
static bool conflict, activate_failure, valid=true;
int registry_claim(enum res_type t,uint32_t start,uint32_t end,const char *owner,bool share)
{
    CHECK(!share && ((t==RES_PORT && end==start+1 && !strcmp(owner,"gameport")) || (t==RES_MMIO && start==0xe1000000 && end==0xe1040000 && !strcmp(owner,"audiomore"))));
    if (conflict) return -EBUSY;
    unsigned i=claim_count++; CHECK(i<4);
    claims[i]=(struct resource){.type=t,.start=start,.end=end,.owner=owner,.generation=i+1,.state=RS_CLAIMED};
    return (int)i;
}
const struct resource *registry_get(unsigned i) { CHECK(i<claim_count); return &claims[i]; }
int registry_activate(int h,gen_t g) { CHECK(g==claims[h].generation && claims[h].state==RS_CLAIMED); if (activate_failure) return -EIO; claims[h].state=RS_ACTIVE; return 0; }
int registry_release(int h,gen_t g) { CHECK(g==claims[h].generation && claims[h].state==RS_CLAIMED); claims[h].state=RS_RELEASED; return 0; }
int registry_quarantine(int h,gen_t g) { CHECK(g==claims[h].generation); claims[h].state=RS_QUARANTINED; return 0; }
bool registry_valid(int h,gen_t g) { return valid && claims[h].generation==g && claims[h].state==RS_ACTIVE; }
/* fx-kstart: safe-point observer. While `active` is set, records the model
 * clock spacing between safe points, can inject a scheduler switch (clock gap)
 * and can run a hook, as another task would at that point. */
struct rc_model;
static struct rc_model *active;
static unsigned points;
static uint64_t last_point, max_interval, preempt_gap;
static void (*point_hook)(void);
static uint64_t model_now(const struct rc_model *m);
static void model_advance(struct rc_model *m, uint64_t clocks);
void kpreempt_point(void)
{
    CHECK(!joystick_irq_depth);
    if (!active) return;
    points++;
    uint64_t now=model_now(active);
    if (now-last_point>max_interval) max_interval=now-last_point;
    if (preempt_gap) { model_advance(active,preempt_gap); preempt_gap=0; }
    last_point=model_now(active);
    if (point_hook) point_hook();
}
void input_hid_event(uint16_t type,uint16_t code,int32_t value,uint32_t device,gen_t generation,uint64_t tick)
{
    (void)code;(void)value;(void)tick;
    CHECK(type>=INPUT_JOY_AXIS && type<=INPUT_DEVICE && device>=1 && device<=264 && generation);
    events++;
}
static struct usb_host usb;
static struct usb_hid_reports reports;
static struct hid_layout layout={.reports=1};
static uint64_t usb_now(void *arg) { (void)arg; return 100; }
unsigned usb_count(void) { return 1; }
const struct usb_host *usb_get(unsigned h) { return h ? 0 : &usb; }
struct rc_model {
    uint64_t clock, trigger;
    int32_t duration[4];
    uint8_t buttons;
    unsigned jitter, gap_at, gap, reads;
    bool frozen, absent, withdrawn;
};
static uint64_t model_now(const struct rc_model *m) { return m->clock; }
static void model_advance(struct rc_model *m, uint64_t clocks) { m->clock+=clocks; }
static uint8_t model_read(void *context,uint16_t base)
{
    struct rc_model *m=context; CHECK(!joystick_irq_depth && (base==0x201 || base==0x300));
    CHECK(!m->withdrawn); /* fx-kstart: no callback after withdrawal */
    m->reads++; uint8_t value=(uint8_t)(~(unsigned)m->buttons<<4)&0xf0;
    if (m->absent) return 0xff;
    for (unsigned a=0;a<4;a++) if (m->duration[a]<0 || m->clock-m->trigger<(unsigned)m->duration[a]) value|=1u<<a;
    return value;
}
static void model_trigger(void *context,uint16_t base)
{
    struct rc_model *m=context; CHECK(!joystick_irq_depth && !m->withdrawn);
    CHECK(base==0x201 || base==0x300);
    if (claim_count) CHECK(claims[0].state==RS_ACTIVE);
    m->trigger=m->clock; m->reads=0; triggers++;
}
static uint64_t model_clock(void *context)
{
    struct rc_model *m=context;
    if (!m->frozen) m->clock+=3+(m->jitter ? (m->reads*13)%m->jitter : 0);
    if (m->gap_at && m->reads>=m->gap_at) { m->clock+=m->gap; m->gap_at=0; }
    return m->clock;
}
static struct ciuki_joystick_control request(unsigned op,unsigned device,unsigned generation)
{ return (struct ciuki_joystick_control){.version=1,.size=100,.device=device,.generation=generation,.operation=op}; }
static struct ciuki_joystick_control query(unsigned device)
{
    struct ciuki_joystick_control c=request(CIUKI_JOY_QUERY,device,0);
    CHECK(!joystick_control(&c)); return c;
}
static void settings(void)
{
    struct ciuki_joystick_control c=request(CIUKI_JOY_ROUTE,257,42);
    CHECK(dosbox_joystick_save(1,&c)==-EAGAIN);
    c.second_device=1;c.second_generation=77;c.mode=1;c.session=123456;
    CHECK(!dosbox_joystick_save(1,&c));
    struct ciuki_dosvm_command command={0};command.launch.reserved[0]=1;
    dosbox_joystick_load(1,&command);
    CHECK(command.launch.reserved[0]==1 && command.launch.reserved[1]==257 && command.launch.reserved[2]==42 &&
        command.launch.reserved[3]==1 && command.launch.reserved[4]==77 && command.launch.reserved[5]==1 && command.launch.reserved[6]==123456);
    char path[256];CHECK(!dosbox_joystick_path(1,path,sizeof(path)));
    const char *bad[]={"257 42 1 77 1", "257 42 1 77 2 123456\n", "99999999999999999999999999999 42 1 77 1 123456\n", "0257 42 1 77 1 123456\n", "257 42 1 77 1 123456\ntrailing", "265 42 1 77 1 123456\n", "257 42 265 77 1 123456\n"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        FILE *f=fopen(path,"wb");CHECK(f);CHECK(fwrite(bad[i],1,strlen(bad[i]),f)==strlen(bad[i]));CHECK(!fclose(f));
        memset(&command,0,sizeof(command));dosbox_joystick_load(1,&command);CHECK(!command.launch.reserved[1]);
    }
    c=request(CIUKI_JOY_ROUTE,CIUKI_JOY_DISABLED,0);CHECK(!dosbox_joystick_save(1,&c));
    dosbox_joystick_load(1,&command);CHECK(command.launch.reserved[1]==CIUKI_JOY_DISABLED);
    c=request(CIUKI_JOY_ROUTE,0,0);CHECK(!dosbox_joystick_save(1,&c));
    dosbox_joystick_load(1,&command);CHECK(!command.launch.reserved[1]);
    CHECK(!unlink(path));CHECK(dosbox_joystick_path(0,path,sizeof(path))<0);
    puts("PASS per-game independent joystick preferences, default/off, exact parsing, overflow and malformed refusal");
}
static void borrowed_audio_port(void);
static void analog(void)
{
    struct rc_model m={.duration={100,500,900,1300},.buttons=5,.jitter=8};
    struct gameport_io io={model_read,model_trigger,model_clock,&m};
    struct gameport_sample sample;
    for (unsigned i=1;i<20;i++) {
        m.jitter=i;
        CHECK(!gameport_measure(&io,0x201,&sample) && sample.axes==15 && sample.buttons==5);
        for (unsigned a=0;a<4;a++) CHECK(sample.clocks[a]>=m.duration[a] && sample.clocks[a]<m.duration[a]+50);
    }
    m.reads=0; m.gap_at=2; m.gap=600; CHECK(gameport_measure(&io,0x201,&sample)==-EAGAIN);
    m.frozen=true; CHECK(gameport_measure(&io,0x201,&sample)==-ETIMEDOUT); m.frozen=false;
    m.absent=true; CHECK(!gameport_measure(&io,0x201,&sample) && !sample.axes); m.absent=false;
    conflict=true; unsigned before=triggers;
    CHECK(gameport_admit(0x201,0,&io)==-EBUSY && before==triggers); conflict=false;
    activate_failure=true;
    CHECK(gameport_admit(0x201,0,&io)==-EBUSY && before==triggers && claims[0].state==RS_RELEASED);
    activate_failure=false; claim_count=0;
    CHECK(!gameport_admit(0x201,0,&io)); CHECK(gameport_admit(0x201,0,&io)==-EBUSY);
    g_ticks+=1001;gameport_poll(); struct ciuki_joystick_control c=query(257);
    CHECK(c.session==joystick_session() && c.session==123456);
    CHECK(c.attached && c.axes==15 && c.buttons==5 && events);
    before=triggers;gameport_poll();CHECK(triggers==before);
    struct ciuki_joystick_control bad=request(CIUKI_JOY_QUERY,257,c.generation+1);
    CHECK(joystick_control(&bad)==-ENODEV);
    bad=request(CIUKI_JOY_QUERY,257,0); bad.reserved=1; CHECK(joystick_control(&bad)==-EINVAL);
    bad=request(CIUKI_JOY_QUERY,257,0); bad.raw[0]=1; CHECK(joystick_control(&bad)==-EINVAL);
    struct ciuki_hid_caps cap={.version=1,.size=sizeof(cap),.device=257};
    CHECK(!joystick_hid_query(INPUT_HID_GET_CAPS,&cap) && cap.axes==15 && cap.host==UINT32_MAX);
    c=request(CIUKI_JOY_CALIBRATE,257,c.generation); c.axis=0; c.minimum=50; c.centre=100; c.maximum=150;
    CHECK(!joystick_control(&c)); CHECK(query(257).position[0]>=0 && query(257).position[0]<10000);
    c.minimum=100; CHECK(joystick_control(&c)==-EINVAL);
    c.minimum=1; c.centre=2; c.maximum=4000; CHECK(joystick_control(&c)==-EINVAL);
    c=request(CIUKI_JOY_CONFIGURE,257,c.generation); c.mode=1; CHECK(!joystick_control(&c));
    g_ticks+=1001;gameport_poll(); c=query(257); struct ciuki_joystick_control second=query(258);
    CHECK(c.axes==3 && second.axes==3 && c.buttons==1 && second.buttons==1);
    struct joystick_route r={257,c.generation,258,second.generation,1};
    CHECK(!joystick_route_validate(&r)); int32_t axes[4];uint8_t mask,buttons;
    joystick_snapshot(&r,axes,&mask,&buttons); CHECK(mask==15 && buttons==5);
    c=request(CIUKI_JOY_ROUTE,257,r.generation); c.second_device=258;c.second_generation=r.second_generation;c.mode=1;
    CHECK(!joystick_control(&c));
    c.session=123455;CHECK(joystick_control(&c)==-ENODEV);c.session=123456;
    struct joystick_route saved; joystick_default_route(&saved);CHECK(!memcmp(&r,&saved,sizeof(r)));
    c.second_generation++; CHECK(joystick_control(&c)==-ENODEV);
    joystick_default_route(&saved);CHECK(!memcmp(&r,&saved,sizeof(r)));
    m.duration[2]=m.duration[3]=-1; g_ticks+=1001;gameport_poll();
    joystick_snapshot(&r,axes,&mask,&buttons); CHECK(mask==3 && buttons==1);
    CHECK(joystick_route_validate(&r)==-ENODEV);
    g_ticks+=21;gameport_poll();CHECK(m.reads<100);
    m.reads=0;m.gap_at=1;m.gap=5000;g_ticks+=1001;gameport_poll(); CHECK(query(257).attached);
    for (unsigned i=0;i<2;i++) { m.reads=0;m.gap_at=1;m.gap=5000;g_ticks+=1001;gameport_poll(); }
    cap=(struct ciuki_hid_caps){.version=1,.size=sizeof(cap),.device=257};
    CHECK(!gameport_hid_query(INPUT_HID_GET_CAPS,&cap) && !cap.attached);
    borrowed_audio_port();valid=false;before=triggers;g_ticks+=1001;gameport_poll(); CHECK(triggers==before);
    cap=(struct ciuki_hid_caps){.version=1,.size=sizeof(cap),.device=257};
    CHECK(!gameport_hid_query(INPUT_HID_GET_CAPS,&cap) && !cap.attached);
    samples=before;
    puts("PASS native RC jitter, clock fault/gap, absent/stuck axes, calibration, lease conflict/loss, 4-axis and dual-stick mapping");
}
static void pci(void)
{
    uint16_t base;
    struct pci_func p={.vendor=0x1102,.command=1,.bar={0x301}};
    for (unsigned id=0x7002;id<=0x7005;id++) { p.device=id;CHECK(!gameport_pci_base(&p,&base) && base==0x300); }
    p.command=0;CHECK(gameport_pci_base(&p,&base)==-ENODEV); p.command=1;
    p.bar[0]=0x10001;CHECK(gameport_pci_base(&p,&base)==-ENODEV);
    p.bar[0]=0x300;CHECK(gameport_pci_base(&p,&base)==-ENODEV);
    p=(struct pci_func){.vendor=0x1234,.class_code=9,.subclass=4,.prog_if=0x10,.command=1,.bar={0,0,0x301}};
    CHECK(!gameport_pci_base(&p,&base) && base==0x300);
    p.prog_if=0; CHECK(gameport_pci_base(&p,&base)==-ENODEV);
    puts("PASS Creative and PCI standard legacy programming interface, disabled/invalid/unknown resources refused");
}
static uint8_t poll_code[16]={0xee,0xec}; /* OUT DX,AL; IN AL,DX */
static void *poll_memory(void *arg,uint32_t linear,unsigned bytes,bool write)
{ (void)arg; (void)write;return linear<=sizeof(poll_code) && bytes<=sizeof(poll_code)-linear ? poll_code+linear : 0; }
static int poll_io(void *arg,uint16_t port,unsigned width,bool write,uint32_t *value)
{ return dosvm_joystick_port(arg,port,width,write,value,0); }
static void real_poll(struct dosvm *v)
{
    struct v86 monitor; struct v86_ops ops={.memory=poll_memory,.arg=v};
    v86_init(&monitor,&ops);monitor.io=poll_io;CHECK(!v86_begin(&monitor,0,500));
    struct v86_frame f={0};f.tf.edx=0x201;f.tf.eflags=V86_VM|V86_IF|2;
    CHECK(!v86_emulate(&monitor,&f) && f.tf.eip==1);
    unsigned count=0;
    do { f.tf.eip=1;CHECK(!v86_emulate(&monitor,&f) && f.tf.eip==2);count++; }
    while ((f.tf.eax&15) && count<2000);
    CHECK(count<2000 && count>1400 && (f.tf.eax&0xf0)==0x60);
    CHECK(monitor.stats.insn[V86_OUT]==1 && monitor.stats.insn[V86_IN]==count);
}
static void usb_and_vm(void)
{
    struct usb_device *d=&usb.devices[0];d->host=&usb;d->generation=77;d->hid[0].reports=&reports;
    reports.caps=(struct ciuki_hid_caps){.version=1,.size=sizeof(reports.caps),.device=1,.generation=77,.attached=1,.classes=CIUKI_HID_JOYSTICK,.axes=15,.buttons=15};
    reports.state=(struct ciuki_hid_state){.version=1,.size=sizeof(reports.state),.device=1,.generation=77,.attached=1};
    reports.layout=&layout;usb.io.now=usb_now;
    for (unsigned a=0;a<4;a++) {
        reports.calibration[a][0]=-32767;reports.calibration[a][1]=0;reports.calibration[a][2]=32767;
        reports.caps.axis[a]=(struct ciuki_hid_axis){.minimum=-32767,.centre=0,.maximum=32767};
    }
    struct hid_values value_report={.axes=15,.buttons=9,.axis={-32767,0,32767,16000}};
    usb_hid_publish(d,&d->hid[0],&value_report,0);
    struct ciuki_joystick_control c=query(1); CHECK(c.raw[0]==-32767 && c.position[0]==-32767);
    c=request(CIUKI_JOY_NEXT,0,0); CHECK(!joystick_control(&c) && c.device==1 && c.generation==77);
    struct dosvm *v=aligned_alloc(_Alignof(struct dosvm),sizeof(*v));CHECK(v);memset(v,0,sizeof(*v));
    v->joystick.route=(struct joystick_route){1,77,0,0,0};
    unsigned before=triggers;
    real_poll(v);
    uint32_t value=0;
    CHECK(!dosvm_joystick_port(v,0x201,1,true,&value,0));
    unsigned counts[4]={0}, loops=0;uint8_t pending=15;
    /* DOS polling-loop algorithm: OUT DX,AL; IN AL,DX; TEST AL,mask;
     * count loops while high; bound disconnected axes. Real decoder fixture
     * below executes the actual OUT/IN instructions through v86_emulate. */
    while (pending && loops<2000) {
        value=0;CHECK(!dosvm_joystick_port(v,0x201,1,false,&value,0));loops++;
        for (unsigned a=0;a<4;a++) if (value&(1u<<a)) counts[a]++;
        pending=(uint8_t)value&15;
    }
    CHECK(loops<2000 && counts[0]<counts[1] && counts[1]<counts[3] && counts[3]<counts[2]);
    CHECK((value&0xf0)==0x60 && triggers==before && samples==before);
    CHECK(dosvm_joystick_port(v,0x201,2,false,&value,0)==-V86_EPERM);
    CHECK(dosvm_joystick_port(v,0x200,1,false,&value,0)==-V86_EPERM);
    struct v86_frame f={0};f.tf.eax=0x12348499;f.tf.ebx=0x5678abcd;f.tf.edx=0;f.tf.eflags=V86_CF;
    CHECK(!dosvm_joystick_bios(v,&f) && !(f.tf.eflags&V86_CF) && f.tf.eax==0x12340060 && f.tf.ebx==0x5678abcd);
    f.tf.eax=0xabcd8400;f.tf.edx=1;CHECK(!dosvm_joystick_bios(v,&f));
    CHECK(f.tf.eax==0xabcd0000 && (uint16_t)f.tf.ebx==208 && f.tf.ecx==416 && f.tf.edx>208 && f.tf.edx<416);
    f.tf.eax=0x8400;f.tf.edx=2;CHECK(!dosvm_joystick_bios(v,&f) && (f.tf.eflags&V86_CF) && (uint16_t)f.tf.eax==0x8600);
    struct joystick_virtual other={0};CHECK(joystick_virtual_io(&other,0,true)==0xff);
    CHECK(v->joystick.route.device==1 && other.route.device==0);
    reports.caps.attached=reports.state.attached=0;
    CHECK(joystick_virtual_io(&v->joystick,0,false)==0xff);
    uint16_t regs[4];CHECK(joystick_virtual_bios(&v->joystick,1,regs)==-ENODEV);
    CHECK(!(regs[0]|regs[1]|regs[2]|regs[3]));
    f=(struct v86_frame){0};f.tf.eax=0x8400;f.tf.edx=1;
    CHECK(!dosvm_joystick_bios(v,&f) && (f.tf.eflags&V86_CF) && !(f.tf.eax|f.tf.ebx|f.tf.ecx|f.tf.edx));
    reports.caps.attached=reports.state.attached=1;reports.caps.generation=78;
    CHECK(joystick_virtual_io(&v->joystick,0,false)==0xff && triggers==before);
    free(v);
    puts("PASS real USB HID cache to virtual 201h, DOS polling-loop timing/order/buttons, isolated VMs, INT15/84 registers/errors, stale/detached sources");
}
static void borrowed_audio_port(void)
{
 struct rc_model m={.duration={400,700,-1,-1},.buttons=1};
 struct gameport_io io={model_read,model_trigger,model_clock,&m};
 int h=registry_claim(RES_MMIO,0xe1000000,0xe1040000,"audiomore",false);CHECK(h>=0);
 gen_t generation=registry_get(h)->generation;CHECK(!registry_activate(h,generation));
 uint32_t read_at=(uint32_t)(uintptr_t)model_read,ctx=(uint32_t)(uintptr_t)&m;
 unsigned all0=gameport_references(0,UINT32_MAX),read0=gameport_references(read_at,read_at+1);   /* ports other tests left */
 CHECK(!gameport_admit_borrowed(0x300,0,&io,h,generation));g_ticks+=1001;gameport_poll();
 struct ciuki_joystick_control old=query(259);CHECK(old.attached);
 /* fx-kmod KM10.7: gameport_references counts a borrowed port whose callbacks or
  * context lie in the module's range, and nothing once it is withdrawn. */
 {CHECK(gameport_references(read_at,read_at+1)==read0+1 && gameport_references(ctx,ctx+sizeof m)==1);
  CHECK(gameport_references(read_at+1,read_at+2)==0 && gameport_references(0,UINT32_MAX)==all0+1);}
 unsigned before=triggers;gameport_withdraw(0x300,&m); CHECK(gameport_references(0,UINT32_MAX)==all0);g_ticks+=1001;gameport_poll();CHECK(registry_valid(h,generation));
 struct ciuki_joystick_control stale=request(CIUKI_JOY_QUERY,259,old.generation);CHECK(joystick_control(&stale)==-ENODEV);
 CHECK(triggers>=before); /* the independent legacy port may still be sampled */
 CHECK(!gameport_admit_borrowed(0x300,0,&io,h,generation));
 g_ticks+=1001;gameport_poll();CHECK(query(259).generation!=old.generation);gameport_withdraw(0x300,&m);
 CHECK(gameport_references(0,UINT32_MAX)==all0);
 puts("PASS borrowed audio gameport lease, withdrawal and generation retirement");
}
/* fx-kstart: the sampler now runs (task_start). Safe point at least every
 * 1 ms of PIT input clocks or 512 reads; a switch at a safe point abandons
 * the sample (-EINTR) with no further port access and no timing fault. */
static void measure_safe_points(void)
{
    struct rc_model m={.duration={-1,-1,-1,-1}};
    struct gameport_io io={model_read,model_trigger,model_clock,&m};
    struct gameport_sample sample;
    active=&m; points=0; max_interval=0; last_point=m.clock;
    CHECK(!gameport_measure(&io,0x201,&sample) && !sample.axes);
    if (m.clock-last_point>max_interval) max_interval=m.clock-last_point;
    CHECK(points>=3 && max_interval<=1193); /* 3 ms timeout, <= 1 ms spacing */
    m.frozen=true; points=0;
    CHECK(gameport_measure(&io,0x201,&sample)==-ETIMEDOUT && points>=16384/512);
    m.frozen=false;
    struct rc_model j={.duration={1500,1600,1700,1800},.buttons=3};
    io.context=&j; active=&j; last_point=j.clock; points=0; preempt_gap=5000;
    CHECK(gameport_measure(&io,0x201,&sample)==-EINTR && points==1);
    unsigned reads=j.reads; CHECK(reads>=300 && reads<=340); /* stopped at the first read after the point */
    CHECK(!gameport_measure(&io,0x201,&sample) && sample.axes==15 && sample.buttons==3);
    active=0;
    puts("PASS fx-kstart RC safe points: <=1 ms of PIT clocks, 512-read bound, switch abandons the sample");
}
static struct rc_model *withdraw_target;
static void withdraw_at_point(void) { gameport_withdraw(0x300,withdraw_target); withdraw_target->withdrawn=true; point_hook=0; }
static void withdraw_during_sample(void)
{
    /* The legacy port of analog() kept a dead stack model: retire its lease. */
    claims[0].generation+=100; valid=true;
    struct rc_model m={.duration={-1,-1,-1,-1}};
    struct gameport_io io={model_read,model_trigger,model_clock,&m};
    CHECK(claims[1].type==RES_MMIO && claims[1].state==RS_ACTIVE);
    CHECK(!gameport_admit_borrowed(0x300,0,&io,1,claims[1].generation));
    withdraw_target=&m; point_hook=withdraw_at_point; active=&m; last_point=m.clock;
    g_ticks+=1001; gameport_poll(); /* withdrawn at the first safe point */
    CHECK(m.withdrawn && !point_hook && m.reads<400);
    g_ticks+=1001; gameport_poll(); /* nothing left to sample */
    active=0;
    puts("PASS fx-kstart borrowed port withdrawn at a sampler safe point: no callback afterwards");
}
static void empty_port_and_demand(void)
{
    struct rc_model m={.absent=true};
    struct gameport_io io={model_read,model_trigger,model_clock,&m};
    unsigned records=gameport_records;
    g_ticks+=6000; /* the earlier DOS VM fixture's client demand has expired */
    CHECK(!gameport_admit(0x300,0,&io));
    unsigned before=triggers; g_ticks+=1; gameport_poll();
    CHECK(triggers==before+1 && gameport_records==records+1);
    CHECK(strstr(last_gameport_record,"event=detect ") && strstr(last_gameport_record,"axes=0x0 ") &&
          strstr(last_gameport_record,"sampling=idle") && strstr(last_gameport_record,"source=legacy"));
    /* A floating or empty port costs nothing more without a client. */
    for (unsigned i=0;i<10;i++) { g_ticks+=1001; gameport_poll(); }
    CHECK(triggers==before+1);
    /* A client read (here the DOS VM's snapshot) asks for rediscovery. */
    struct joystick_route none={0}; int32_t axes[4]; uint8_t mask,buttons;
    joystick_snapshot(&none,axes,&mask,&buttons);
    g_ticks+=1001; gameport_poll(); CHECK(triggers==before+2);
    g_ticks+=1001; gameport_poll(); CHECK(triggers==before+3);
    g_ticks+=5000; gameport_poll(); CHECK(triggers==before+3); /* demand expired */
    /* Joystick plugged; Game Controllers asks; it is found and sampled at 20 ms. */
    m.absent=false; m.duration[0]=300; m.duration[1]=400; m.duration[2]=m.duration[3]=-1; m.buttons=1;
    gameport_demand(); g_ticks+=1001; gameport_poll();
    CHECK(triggers==before+4 && strstr(last_gameport_record,"event=attach ") && strstr(last_gameport_record,"axes=0x3 "));
    struct ciuki_joystick_control c=request(CIUKI_JOY_NEXT,258,0);
    CHECK(!joystick_control(&c) && c.device>=259);
    unsigned device=c.device;
    CHECK(query(device).attached && query(device).axes==3);
    g_ticks+=6000; gameport_poll(); g_ticks+=21; gameport_poll();
    CHECK(triggers==before+6); /* connected: sampled without demand */
    /* A switch at a safe point keeps the published state and retries. */
    m.duration[0]=1300; m.duration[1]=1400; active=&m; last_point=m.clock;
    unsigned failures_before=gameport_records;
    preempt_gap=5000; g_ticks+=21; gameport_poll();
    CHECK(query(device).attached && gameport_records==failures_before);
    preempt_gap=5000; gameport_poll(); preempt_gap=5000; gameport_poll(); /* third: back to the cadence */
    CHECK(query(device).attached && gameport_records==failures_before);
    unsigned t=triggers; gameport_poll(); CHECK(triggers==t); /* next sample 20 ms later */
    g_ticks+=21; gameport_poll(); CHECK(triggers==t+1 && query(device).attached);
    active=0;
    /* Unplugged: detach record, then idle without a client. */
    m.absent=true; for (unsigned i=0;i<3;i++) { g_ticks+=1001; gameport_poll(); }
    struct ciuki_joystick_control gone=request(CIUKI_JOY_QUERY,device,0);
    CHECK(strstr(last_gameport_record,"event=detach ") && joystick_control(&gone)==-ENODEV);
    t=triggers; for (unsigned i=0;i<5;i++) { g_ticks+=1001; gameport_poll(); } CHECK(triggers==t);
    puts("PASS fx-kstart empty/floating port: one detection, idle without a client, demand-driven rediscovery, attach/detach records");
}
#ifndef main /* persistence_test.c includes this file with the real settings service */
/* fx-kstart: gameport_init creates both workers and starts them. Before,
 * task_create_kernel's T_BLOCKED tasks were never queued (fx-hlblack3). */
static unsigned tasks_created, tasks_started, storage_starts, settings_passes;
static struct { const char *name; void (*fn)(void *); enum task_prio prio; bool started; } fake_task[4];
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)arg; CHECK(tasks_created<4);
    fake_task[tasks_created]=(__typeof__(fake_task[0])){name,fn,prio,false};
    return (struct task *)&fake_task[tasks_created++];
}
void task_start(struct task *t)
{
    CHECK((void *)t>=(void *)&fake_task[0] && (void *)t<(void *)&fake_task[tasks_created]);
    __typeof__(fake_task[0]) *f=(void *)t; CHECK(!f->started); f->started=true; tasks_started++;
}
void task_sleep_ms(uint32_t ms) { (void)ms; }
unsigned pci_count(void) { return 0; }
const struct pci_func *pci_get(unsigned i) { (void)i; return 0; }
void (*joystick_settings_pause)(uint32_t ms);
void joystick_storage_start(void) { storage_starts++; }
void joystick_settings_service(void) { settings_passes++; }
static void workers_started(void)
{
    gameport_init();
    CHECK(tasks_created==2 && tasks_started==2);
    CHECK(!strcmp(fake_task[0].name,"gameport") && fake_task[0].started && fake_task[0].prio==P_NORMAL);
    CHECK(!strcmp(fake_task[1].name,"joystick-settings") && fake_task[1].started && fake_task[1].prio==P_NORMAL);
    CHECK(!storage_starts && !settings_passes); /* the storage pass runs on the worker, not the caller */
    puts("PASS fx-kstart gameport_init starts the RC sampler and the joystick settings storage worker");
}
#define KSTART_WORKERS workers_started();
#else
#define KSTART_WORKERS
#endif
int main(void) { KSTART_WORKERS settings();pci();CHECK(!joystick_session());gameport_poll();CHECK(!joystick_session());entropy_ready=true;analog();usb_and_vm();measure_safe_points();withdraw_during_sample();empty_port_and_demand();printf("PASS joystick: %u assertions\n",assertions);fflush(stdout);return 0; }
