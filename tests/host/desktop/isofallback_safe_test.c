/* The recovery notice names an existing working disable control.
 * SPDX-License-Identifier: MIT */
#define main daily_regression_main
#include "recovery_daily_test.c"
#undef main
#include "../../../apps/accessories/msconfig.h"
int main(void)
{
    struct desktop *d=calloc(1,sizeof(*d)); assert(d);
    desk_recovery_init(d,1,0); desk_recovery_start(d);
    assert(queued==2 && !strcmp(queue[1].title,"Display problem") && queue[1].dialog);
    assert(strstr(queue[1].text,"System Configuration") && strstr(queue[1].text,"Selective startup"));
    assert(strstr(queue[1].text,msconfig_class_label(0)) && strstr(queue[1].text,"restart"));
    struct msconfig_state choice={.mode=MC_SELECTIVE,.enabled=CIUKI_RECOVERY_CLASS_MASK & ~1u};
    uint8_t disabled=0, request=0;
    msconfig_to_request(&choice,CIUKI_RECOVERY_REQ_SCANDISK,&disabled,&request);
    assert(disabled==1 && request==CIUKI_RECOVERY_REQ_SCANDISK);
    free(d);
    puts("PASS Safe mode Display problem: instructions name the real disable control; selective startup disables only acceleration");
    return 0;
}
