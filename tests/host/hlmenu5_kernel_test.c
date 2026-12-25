/* Black is a mode transition within the holder, not an input handover. */
#define MODESEAM_TEST_MAIN hlmenu5_unused_main
#include "modeseam_test.c"
static unsigned input_disarms;
void lease_input_disarm(const char *reason) { assert(reason);input_disarms++; }
int main(void)
{
    initialize();tuple=(struct ciuki_w32_display_args){0};
    request(0x111);input_disarms=0;
    control(W32_DISPLAY_COMPOSE,W32_DISPLAY_BLACK);
    assert(!input_disarms);
    control(W32_DISPLAY_COMPOSE,0);assert(!input_disarms);
    control(W32_DISPLAY_COMPOSE,1);assert(input_disarms==1);
    control(W32_DISPLAY_COMPOSE,0);assert(input_disarms==1);
    control(W32_DISPLAY_REVOKE,0);assert(input_disarms==2);
    puts("PASS fx-hlmenu5 kernel: black/resume disarms=0, desktop compose/revoke disarm once each");
    return 0;
}
