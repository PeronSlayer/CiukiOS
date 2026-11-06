/* libgsm WAV49 interop is independently checked from Python too. */
#include "codec.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void) {
  uint32_t state[256], decode[256], used,written;
  uint8_t pcm[1280], encoded[130], result[1280];
  struct cc_wave p={.tag=1,.channels=1,.bits=16,.rate=8000,.align=2};
  uint32_t random=7;
  for(unsigned n=0;n<200;n++) {
    for(unsigned i=0;i<sizeof(pcm);i++) { random=random*1664525+1013904223;pcm[i]=(uint8_t)(random>>24); }
    cc_gsm_reset(state);cc_gsm_reset(decode);
    assert(!cc_gsm_convert(state,&p,pcm,sizeof(pcm),encoded,sizeof(encoded),&used,&written,0x30));
    assert(used==1280 && written==130);
    struct cc_wave g={.tag=49};
    assert(!cc_gsm_convert(decode,&g,encoded,sizeof(encoded),result,sizeof(result),&used,&written,0x30));
    assert(used==130 && written==1280);
    for(unsigned i=0;i<sizeof(encoded);i++)encoded[i]^=(uint8_t)(random>>16);
    assert(!cc_gsm_convert(decode,&g,encoded,sizeof(encoded),result,sizeof(result),&used,&written,0x30));
  }
  puts("PASS GSM WAV49 sanitizer encode/decode/random blocks");
}
