/* Every parser allocation failure releases all scoped line buffers and INFs.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned calls,fail_at,live;
static void *tracked_malloc(size_t bytes)
{ if(++calls==fail_at) return NULL;void *p=malloc(bytes);if(p) live++;return p; }
static void *tracked_calloc(size_t count,size_t bytes)
{ if(++calls==fail_at) return NULL;void *p=calloc(count,bytes);if(p) live++;return p; }
static void tracked_free(void *p) { if(p) { assert(live);live--; }free(p); }
/* fx-ndis round 15: the INF row table grows with realloc. */
static void *tracked_realloc(void *p,size_t bytes)
{ if(++calls==fail_at) return NULL;void *q=realloc(p,bytes);if(q && !p) live++;return q; }
#define realloc tracked_realloc
#define malloc tracked_malloc
#define calloc tracked_calloc
#define free tracked_free
#include "apps/control/driver_pack.c"
#undef realloc
#undef free
#undef calloc
#undef malloc
static const char input[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=%vendor%\nDriverVer=1,1\n"
    "[Manufacturer]\n%vendor%=Models,NTx86\n[Models.NTx86]\n%label%=Card,PCI\\VEN_1234&DEV_5678\n"
    "[Card.NTx86]\nCopyFiles=files\nInclude=shared.inf\nNeeds=shared\nDelReg=cleanup\n"
    "[cleanup]\nHKR,,Count\n"
    "[files]\nmini.sys\n[Card.NTx86.Services]\nAddService=Synthetic,2,service\n"
    "[service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n"
    "[Strings]\nvendor=Test\nlabel=%nested%\nnested=Synthetic adapter\n";
static const char shared[]="[shared]\nAddReg=values\n[values]\nHKR,,Count,0x10001,8\n"
    "HKR,,WideNumber,0xb0001,0x8899aabbccddeeff\n"
    "HKLM,Software\\Parser,Opaque,0x380001,00,ff,12\n";
static int fetch_input(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;const char *text=!strcmp(name,"synthetic.inf")?input:shared;
    *bytes=strlen(text);*out=tracked_malloc(*bytes);if(!*out) return -ENOMEM;
    memcpy(*out,text,*bytes);return 0;
}
/* fx-ndis round 16 (lead decision 2): no INF size cap; the media adapter
 * reports a failed INF allocation as -ENOMEM, which must refuse cleanly. */
static int fetch_no_memory(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{ (void)ctx;(void)name;*out=NULL;*bytes=0;return -ENOMEM; }
int main(void)
{
    struct dp_plan *plan=malloc(sizeof(*plan));assert(plan);
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};char reason[160];
    assert(!dp_parse(plan,"synthetic.inf",&d,2,fetch_input,NULL,reason) && !live);
    unsigned total=calls;assert(total>20);
    for(unsigned at=1;at<=total;at++) {
        fail_at=at;calls=0;
        assert(dp_parse(plan,"synthetic.inf",&d,2,fetch_input,NULL,reason));
        assert(!live);
    }
    fail_at=0;calls=0;assert(!dp_parse(plan,"synthetic.inf",&d,2,fetch_input,NULL,reason) && !live);
    assert(dp_parse(plan,"synthetic.inf",&d,2,fetch_no_memory,NULL,reason)==-ENOMEM && !live);
    assert(!strcmp(reason,"Not enough memory for INF parser."));
    free(plan);printf("PASS parser scoped buffers: %u allocation failure points, nested strings and Include/Needs, no retained allocations\n",total);
}
