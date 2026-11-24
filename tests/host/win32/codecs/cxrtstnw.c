/* Exact runtime fixture over the production codecs; the surrounding suite
 * supplies its memory-file and allocation transport. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <string.h>
#include <w32/base.h>
static const char *mode_name;
static unsigned failed;
static int same(const void *a,const void *b,size_t n) { return !memcmp(a,b,n); }
static void report(unsigned bit,unsigned step) { if (step) failed|=1u<<bit; }
#define RTFM_MODE 7
#include "../../../../src/probes/win32_rtfm/cxrtstnw.inc"
unsigned cxrtstnw_run(void) { failed=0; run(); return failed | (!mode_name || strcmp(mode_name,"codecs") ? 0x80000000u : 0); }
