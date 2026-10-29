/* The actual already-vendored synth, with explicit test teardown. */
#include "../../../sdk/win32/audio/synth.c"
void mp_test_synth_close(void){if(synth){tsf_close(synth);synth=0;}}
