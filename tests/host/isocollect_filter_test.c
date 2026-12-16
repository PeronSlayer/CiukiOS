/* SPDX-License-Identifier: MIT
 * Exercise the production matcher's numeric work budget and linear space
 * scans through the real builder. No alternate matcher or builder. */
#include "../../apps/hwreport/scrub.c"
#include <assert.h>
#include <stdlib.h>
static const char build[]="schema=1\n";
static int input(void *ctx,const char *source,uint64_t at,void *out,size_t cap,size_t *got)
{
    (void)ctx;assert(!strcmp(source,"file:/System/BUILD.TXT") && at<=sizeof(build)-1);
    *got=sizeof(build)-1-(size_t)at;if(*got>cap)*got=cap;
    memcpy(out,build+at,*got);return 0;
}
static int output(void *ctx,const void *data,size_t bytes)
{ (void)data;*(size_t *)ctx+=bytes;return 0; }
static int complete_input,finalising;
static void progress(void *ctx,unsigned item,unsigned items,uint64_t done,uint64_t total)
{
    (void)ctx;assert(items==1);
    if(item==HR_PROGRESS_FINALISING) { assert(complete_input);finalising=1; }
    else { assert(item==0);if(done==total)complete_input=1; }
}
int main(void)
{
    uint32_t selected=UINT32_MAX;
    for (uint32_t i=0;i<sizeof(ls_patterns)/sizeof(ls_patterns[0]);i++) {
        const struct ls_pattern *p=&ls_patterns[i];
        unsigned cls=ls_part_meta[p->first]>>12;
        if (p->count>=2 && (cls==LS_DEC || cls==LS_HEX) &&
            !(ls_part_meta[p->first+1]>>12) && (ls_part_meta[p->first+1]&0xfffu)) { selected=i;break; }
    }
    assert(selected!=UINT32_MAX);
    size_t n=256u*1024u;char *text=malloc(n);assert(text);
    memset(text,'9',n);text[n-1]=1; /* no literal in the schema can match this suffix */
    struct match m={0};
    assert(!pattern_match(&m,selected,text,n));
    assert(m.steps<=LS_STEPS);
    free(text);
    /* The real builder reaches 100% on BUILD.TXT, then filters an extra
     * hardware report. Its production "Family %u model %u stepping %u"
     * schema must reject this malformed field within the same work budget. */
    text=malloc(n+8);assert(text);memcpy(text,"Family ",7);memset(text+7,'9',n);text[n+6]=1;
    struct hr_bundle_plan *plan=calloc(1,sizeof(*plan));assert(plan);
    plan->count=1;plan->raw=sizeof(build)-1;
    struct hr_bundle_item *it=&plan->items[0];
    strcpy(it->source,"file:/System/BUILD.TXT");strcpy(it->zip_name,"SYSTEM/BUILD.TXT");
    it->size=it->head=sizeof(build)-1;it->boot=255;it->kind=HR_ITEM_TEXT;
    struct hr_bundle_io io={.read=input};size_t bytes=0;
    struct hr_zip_sink sink={&bytes,output};struct hr_bundle_result result;
    struct hr_bundle_extra extra={"HARDWARE/CIUKIREP.TXT",text,n+7,0};
    struct hr_bundle_progress p={NULL,progress,NULL};
    assert(!hr_bundle_write(plan,&io,NULL,&extra,1,&sink,0,&p,&result));
    assert(complete_input && finalising && bytes==result.bytes && bytes>22);
    free(text);
    /* fx-isocollect R2 P1: a generated line is not split into bounded input
     * chunks. A wide key value followed by spaces and prose used to rescan
     * that same space run from every position, before LS_STEPS applied. */
    static const char prefix[]="[win32] exe=hl.exe";
    static const char suffix[]="ordinary diagnostic prose";
    size_t length=sizeof(prefix)-1+n+sizeof(suffix)-1;
    text=malloc(length);assert(text);
    memcpy(text,prefix,sizeof(prefix)-1);memset(text+sizeof(prefix)-1,' ',n);
    memcpy(text+sizeof(prefix)-1+n,suffix,sizeof(suffix)-1);
    extra=(struct hr_bundle_extra){"HARDWARE/CIUKIREP.TXT",text,length,0};
    complete_input=finalising=0;bytes=0;
    assert(!hr_bundle_write(plan,&io,NULL,&extra,1,&sink,0,&p,&result));
    assert(complete_input && finalising && bytes==result.bytes && bytes>22);
    /* Keep the first space as the boundary, including quoted values,
     * consecutive keys and trailing spaces. */
    assert(wide_extent("x   prose   key=1",17)==9);
    assert(wide_extent("'x y'   key=1",13)==5);
    assert(wide_extent("x   key=1",9)==1);
    assert(wide_extent("x   ",4)==1);
    assert(wide_extent("x   prose",9)==9);
    free(plan);free(text);
    puts("PASS collector numeric finalisation: malformed numeric prefixes cannot outlive the matcher work budget");
    puts("PASS collector space finalisation: generated entries scan each space run once before ordinary prose");
    return 0;
}
