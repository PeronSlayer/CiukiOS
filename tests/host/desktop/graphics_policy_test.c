/* SPDX-License-Identifier: MIT */
#define main framebuffer_regression_main
#include "../fbdev_test.c"
#undef main
#include <ciuki/system_settings.h>
static struct system_perf policy={0,3,1,0,16384,1048576,2};
const struct system_perf *system_performance(void) { return &policy; }
static unsigned all_commands(void *ctx) { (void)ctx;return 0xffffffffu; }
int main(void)
{
    int result=framebuffer_regression_main();if(result)return result;
    struct accel_ops ops={.capabilities=copy_capabilities,.command_bits=all_commands};
    acceleration=&ops;copy_caps=3;
    const unsigned expected[]={0,3,0,1};
    for(unsigned level=0;level<4;level++) {
        policy.graphics=level;
        CHECK(policy_capabilities()==expected[level]);
        unsigned cursor=(1u<<CIUKI_CMD_CURSOR_MONO_SET)|(1u<<CIUKI_CMD_CURSOR_ARGB_SET)|
            (1u<<CIUKI_CMD_CURSOR_MOVE)|(1u<<CIUKI_CMD_CURSOR_SHOW);
        CHECK((policy_commands()&cursor)==(level==1 ? cursor : 0));
        CHECK(!!(policy_commands()&(1u<<CIUKI_CMD_FILL))==(level==1 || level==3));
        if(level!=1) {
            struct ciuki_batch_record record={.opcode=CIUKI_CMD_CURSOR_MONO_SET};
            struct swdib_command command={.record=&record};
            CHECK(batch_native(NULL,&command)==-EOPNOTSUPP);
        }
    }
    acceleration=NULL;
    puts("PASS four acceleration levels: actual presenter capabilities, native command masks and batch cursor refusal");
    return failures ? 1 : 0;
}
