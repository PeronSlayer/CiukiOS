/* Production reversible device transaction; failure at every boundary. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
static char order[32];
static unsigned used, missing;
static int fail, resume_fail;
static int step(char c, int stage) { order[used++]=c; order[used]=0; return fail==stage ? -EIO : 0; }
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
int net_power_quiesce(void) { return quiesce_fail==1 ? -16 : 0; }
int audio_power_quiesce(void) { return quiesce_fail==2 ? -EIO : 0; }
int usb_power_quiesce(void) { return quiesce_fail==3 ? -EIO : 0; }
static unsigned ata_fences;   /* review 4, finding 5: the terminal ATA fence never runs on the suspend path */
int ata_power_quiesce(void) { ata_fences++; return quiesce_fail==4 ? -16 : 0; }
uint32_t ata_power_refused_channel(const char **cause) { if (cause) *cause="stopped_disk"; return 1; }
int net_power_quiesce_blocked(void) { predictions++; return predict==1 ? -5 : 0; }
int audio_power_quiesce_blocked(void) { predictions++; return predict==2 ? -5 : 0; }
int usb_power_quiesce_blocked(void) { predictions++; return predict==3 ? -5 : 0; }
int ata_power_quiesce_blocked(uint32_t *channel) { predictions++; if (predict==4) { *channel=1; return -16; } return 0; }
#include "../../src/kernel/core/power_quiesce.c"
int dosvm_fullscreen_prepare_power(void) { display_returns++; return display_error; }
void dosvm_fullscreen_finish_power(void) { display_finishes++; }
int main(void)
{
    display_error=-EBUSY;
    assert(power_devices_quiesce()==-EBUSY && !ata_fences);
    assert(power_devices_quiesce_terminal()==-EBUSY && !ata_fences);
    assert(power_devices_suspend()==-EBUSY && !used);
    assert(display_returns==3);
    display_error=0;
    /* The platform's quiesce step (APM critical suspend) leaves the disks
     * reversible: suspend/resume still goes through ata_power_suspend /
     * ata_power_resume; only call 73's terminal barrier fences ATA. */
    assert(!power_devices_quiesce() && !ata_fences);
    used=0; assert(!power_devices_suspend() && !strcmp(order,"NAUD") && !ata_fences);
    used=0; assert(!power_devices_resume() && !strcmp(order,"duan") && !ata_fences);
    assert(!power_devices_quiesce_terminal() && ata_fences==1);
    puts("PASS power sleep: the suspend stop and the suspend/resume transaction never fence storage; the terminal barrier does");
    used=0; order[0]=0;
    for (missing=1;missing<=4;missing++) {
        assert(!power_devices_resume_ready());
        assert(power_devices_suspend()==-ENOTSUP && !used);
    }
    missing=0;
    unsigned returned=display_returns,finished=display_finishes;
    assert(!power_devices_display_prepare() && display_returns==returned+1);
    assert(power_devices_display_prepare()==-EBUSY);
    used=0;assert(!power_devices_suspend() && display_returns==returned+1);
    assert(!power_devices_resume() && display_finishes==finished);
    power_devices_display_finish();assert(display_finishes==finished+1);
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
    assert(power_devices_resume()==-EIO && !strcmp(order,"NAUDduan"));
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
    return 0;
}
