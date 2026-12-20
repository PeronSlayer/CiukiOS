/* Production reversible device transaction; failure at every boundary. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#define CIUKI_CPU_H
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static char order[32];
static unsigned used, missing;
static int fail, resume_fail;
static bool probe_terminal;
int power_devices_quiesce(void);
int power_devices_quiesce_terminal(void);
static int step(char c, int stage) {
    if(probe_terminal) {assert(power_devices_quiesce()==-EBUSY);assert(power_devices_quiesce_terminal()==-EBUSY);}
    order[used++]=c; order[used]=0; return fail==stage ? -EIO : 0; }
bool net_power_resume_ready(void) { return missing!=1; }
bool audio_power_resume_ready(void) { return missing!=2; }
bool usb_power_resume_ready(void) { return missing!=3; }
bool ata_power_resume_ready(void) { return missing!=4; }
int net_power_suspend(void) { return step('N',1); }
int audio_power_suspend(void) { return step('A',2); }
int usb_power_suspend(void) { return step('U',3); }
int ata_power_suspend(void) { return step('D',4); }
int net_power_resume(void) { step('n',0); return resume_fail==1 ? -EIO : 0; }
int audio_power_resume(void) { step('a',0); return resume_fail==2 ? -EIO : 0; }
int usb_power_resume(void) { step('u',0); return resume_fail==3 ? -EIO : 0; }
int ata_power_resume(void) { step('d',0); return resume_fail==4 ? -EIO : 0; }
/* fx-hlautorun: which terminal step refuses (1 net, 2 audio, 3 USB, 4 ATA)
 * and which one the read-only preflight predicts. */
static int quiesce_fail, predict;
static unsigned predictions;
static int display_error;
static unsigned display_returns;
static unsigned display_finishes;
static unsigned ndis_shutdowns, net_fences;
void ndis_native_system_shutdown(void) __attribute__((weak));
void ndis_native_system_shutdown(void) { ndis_shutdowns++; }
int net_power_quiesce(void) {
    assert(ndis_shutdowns==++net_fences); /* callback before every terminal fence */
    return quiesce_fail==1 ? -16 : 0;
}
int audio_power_quiesce(void) { return quiesce_fail==2 ? -EIO : 0; }
int usb_power_quiesce(void) { return quiesce_fail==3 ? -EIO : 0; }
static unsigned ata_fences;   /* review 4, finding 5: the terminal ATA fence never runs on the suspend path */
int ata_power_quiesce(void) { ata_fences++; return quiesce_fail==4 ? -16 : 0; }
uint32_t ata_power_refused_channel(const char **cause) { if (cause) *cause="stopped_disk"; return 1; }
int net_power_quiesce_blocked(void) { predictions++; return predict==1 ? -5 : 0; }
int audio_power_quiesce_blocked(void) { predictions++; return predict==2 ? -5 : 0; }
int usb_power_quiesce_blocked(void) { predictions++; return predict==3 ? -5 : 0; }
int ata_power_quiesce_blocked(uint32_t *channel) { predictions++; if (predict==4) { *channel=1; return -16; } return 0; }
/* fx-t34-reboot: each terminal step's stage record before it runs (the
 * last durable one, "disk", before the ATA fence) and the display stop
 * after the DOS owner returned; core/power.c in the kernel. */
static char stages[128];
static unsigned display_stops;
void power_shutdown_stage(const char *) __attribute__((weak));
void power_shutdown_stage(const char *name)
{ size_t n=strlen(stages); snprintf(stages+n,sizeof(stages)-n,"%s%s",n ? "," : "",name); }
void power_shutdown_display(void) __attribute__((weak));
void power_shutdown_display(void) { display_stops++; power_shutdown_stage("display"); }
/* standby: the per-owner restore record. */
static int record_ata=99, record_usb=99, record_audio=99, record_net=99, record_result=99;
static unsigned resume_records;
void power_resume_record(int ata, int usb, int audio, int net, int result) __attribute__((weak));
void power_resume_record(int ata, int usb, int audio, int net, int result)
{ resume_records++; record_ata=ata; record_usb=usb; record_audio=audio; record_net=net; record_result=result; }
#include "../../src/kernel/core/power_quiesce.c"
int dosvm_fullscreen_prepare_power(void) {
    display_returns++;
    if(probe_terminal) {assert(power_devices_quiesce()==-EBUSY);assert(power_devices_quiesce_terminal()==-EBUSY);}
    return display_error;
}
void dosvm_fullscreen_finish_power(void) { display_finishes++; }
int main(void)
{
    display_error=-EBUSY;
    assert(power_devices_quiesce()==-EBUSY && !ata_fences);
    assert(power_devices_quiesce_terminal()==-EBUSY && !ata_fences);
    assert(power_devices_suspend()==-ENOTSUP && !used);
    assert(display_returns==2);
    /* A fresh boot for the independent reversible transaction. */
    display_terminal=false;display_error=0;
    used=0; assert(!power_devices_suspend() && !strcmp(order,"NAUD") && !ata_fences);
    used=0; assert(!power_devices_resume() && !strcmp(order,"duan") && !ata_fences);
    assert(!ndis_shutdowns); /* standby must leave shutdown registration armed */
    assert(!power_devices_quiesce() && !ata_fences);
    assert(power_devices_display_prepare()==-EBUSY && display_terminal && !power_devices_resume_ready());
    assert(!power_devices_quiesce_terminal() && ata_fences==1);
    assert(ndis_shutdowns==2 && net_fences==2);
    puts("PASS NDIS shutdown: both terminal paths call before the NIC fence; standby does not");
    puts("PASS power sleep: reversible sleep never fences storage; terminal preparation cannot be reused as sleep");
    /* Another independent boot for device fault matrices. */
    display_terminal=false;
    used=0; order[0]=0;
    for (missing=1;missing<=4;missing++) {
        assert(!power_devices_resume_ready());
        assert(power_devices_suspend()==-ENOTSUP && !used);
    }
    missing=0;
    unsigned returned=display_returns,finished=display_finishes;
    probe_terminal=true;
    assert(!power_devices_display_prepare() && display_returns==returned+1);
    assert(power_devices_display_prepare()==-EBUSY);
    used=0;assert(!power_devices_suspend() && display_returns==returned+1);
    assert(!power_devices_resume() && display_finishes==finished);
    power_devices_display_finish();assert(display_finishes==finished+1);
    probe_terminal=false;
    power_devices_resume_failed();assert(!power_devices_resume_ready());sleep_failed=false;
    const char *failed[]={"", "N", "NAn", "NAUan", "NAUDuan"};
    for (fail=1;fail<=4;fail++) {
        used=0; assert(power_devices_suspend()==-EIO && !strcmp(order,failed[fail]));
        assert(power_devices_resume_ready());
    }
    fail=0; used=0;
    assert(!power_devices_suspend() && !strcmp(order,"NAUD"));
    assert(power_devices_suspend()==-EBUSY);
    assert(!power_devices_resume() && !strcmp(order,"NAUDduan"));
    used=0; assert(!power_devices_suspend()); resume_fail=3;
    unsigned records=resume_records;
    assert(power_devices_resume()==-EIO && !strcmp(order,"NAUDduan"));
    assert(resume_records==records+1 && !record_ata && record_usb==-EIO && !record_audio && !record_net && record_result==-EIO);
    assert(!power_devices_resume_ready() && power_devices_suspend()==-ENOTSUP);
    puts("PASS G11B device transaction: all owners required, reverse rollback at every boundary, no double suspend, failed resume disables sleep");
    /* fx-hlautorun: the terminal barrier names its refusing step; the ATA
     * step carries the refusing channel; a completed barrier clears it. */
    const uint32_t components[]={0,CIUKI_POWER_COMPONENT_NETWORK,CIUKI_POWER_COMPONENT_AUDIO,
                                 CIUKI_POWER_COMPONENT_USB,CIUKI_POWER_COMPONENT_DISK};
    struct power_refusal r;
    for (quiesce_fail=1;quiesce_fail<=4;quiesce_fail++) {
        assert(power_devices_quiesce_terminal());
        power_devices_refusal(&r);
        assert(r.component==components[quiesce_fail] && r.error<0);
        assert(r.instance==(quiesce_fail==4 ? 1u : 0u));
    }
    quiesce_fail=0; assert(!power_devices_quiesce_terminal());
    power_devices_refusal(&r); assert(!r.component && !r.instance && !r.error);
    /* The read-only preflight: nothing predicted, then each owner in order. */
    assert(!power_devices_quiesce_preflight(&r) && !r.component && predictions==4);
    for (predict=1;predict<=4;predict++) {
        assert(power_devices_quiesce_preflight(&r) && r.component==components[predict] && r.error<0);
        assert(r.instance==(predict==4 ? 1u : 0u));
    }
    predict=0;
    puts("PASS fx-hlautorun refusal: terminal quiesce names network/audio/USB/ATA (with channel), clears on success; preflight predicts each owner read-only");
    assert(power_devices_display_prepare()==-EBUSY && display_terminal && !power_devices_resume_ready());
    puts("PASS terminal sleep refusal: critical preparation cannot clear the shutdown display latch");
    /* fx-t34-reboot: a completed barrier leaves one record per step, in
     * order, the display stop after the DOS owner; a refusing step leaves
     * no record of a later one; the suspend path writes none. */
    stages[0]=0; display_stops=0; quiesce_fail=0;
    assert(!power_devices_quiesce_terminal());
    assert(!strcmp(stages,"dos-display,display,network,audio,usb,disk") && display_stops==1);
    stages[0]=0; quiesce_fail=2;
    assert(power_devices_quiesce_terminal()==-EIO && !strcmp(stages,"dos-display,display,network,audio"));
    stages[0]=0; quiesce_fail=0; display_error=-EBUSY; display_stops=0;
    assert(power_devices_quiesce_terminal()==-EBUSY && !strcmp(stages,"dos-display") && !display_stops);
    display_error=0; stages[0]=0;
    (void)power_devices_quiesce(); assert(!stages[0]);
    puts("PASS fx-t34-reboot stage records: one per terminal step in order, display stop after the DOS owner, none after a refusal or on the forced/suspend path");
    return 0;
}
