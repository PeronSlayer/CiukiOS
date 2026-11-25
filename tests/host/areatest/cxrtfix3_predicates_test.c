/* Actual manifest predicates through the production log-slice evaluator.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/model.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct at_manifest manifest;
static struct at_slice slice;
static void line(const char *text)
{ at_slice_line(&slice,&manifest,text,strlen(text)); }
static void evaluate(unsigned index,const char *records[],unsigned n,const char *extra,int pass)
{
    struct at_check *c=&manifest.checks[index];
    c->status=AT_PASS;c->reason[0]=c->figures[0]=0;
    at_slice_begin(&slice,"1234abcd");
    char mark[160];snprintf(mark,sizeof(mark),"[areatest] begin %s run=1234abcd",c->id);line(mark);
    for(unsigned i=0;i<n;i++)line(records[i]);
    if(extra)line(extra);
    snprintf(mark,sizeof(mark),"[areatest] end %s run=1234abcd",c->id);line(mark);
    at_slice_apply(&slice,&manifest);
    assert(c->status==(pass ? AT_PASS:AT_FAIL));
    c->status=AT_UNCHECKED;
}
int main(int argc,char **argv)
{
    assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);
    assert(!fseek(f,0,SEEK_END));long length=ftell(f);assert(length>0);
    rewind(f);char *text=malloc((size_t)length+1);assert(text);
    assert(fread(text,1,(size_t)length,f)==(size_t)length);fclose(f);text[length]=0;
    char error[128];assert(!at_manifest_parse(&manifest,text,(size_t)length,error,sizeof(error)));free(text);
    const char *ids[]={"cx5.dos_idle","cx5.dos_input","cx5.dos_lfn_cd","cx5.drag_move","cx5.drag_copy","cx5.replace_cancel"};
    const char *records[][2]={
        {"[dosarea] vm=3 gen=7 result=pass background_ticks=2 idle16=16 sensitivity=50","[dosproof] vm=3 gen=7 fixture=AREAIDLE result=pass"},
        {"[dosproof] vm=3 gen=7 fixture=AREAIN result=pass",NULL},
        {"[dosproof] vm=3 gen=7 fixture=AREALFN result=pass",NULL},
        {"[files] job=move done ms=1 bytes=6 rate_kbs=6 errors=0",NULL},
        {"[files] job=copy done ms=1 bytes=6 rate_kbs=6 errors=0",NULL},
        {"[files] job=copy cancel",NULL}};
    const char *rejected[]={"[dosarea] vm=3 gen=7 result=fail", "[dosproof] vm=3 gen=7 fixture=AREAIN result=fail",
        "[dosproof] vm=3 gen=7 fixture=AREALFN result=fail", "[files] job=move cancel", "[files] job=copy cancel",NULL};
    for(unsigned k=0;k<sizeof(ids)/sizeof(*ids);k++) {
        int index=at_manifest_check_index(&manifest,ids[k]);assert(index>=0);
        unsigned n=records[k][1] ? 2:1;
        evaluate((unsigned)index,records[k],n,NULL,1);
        evaluate((unsigned)index,records[k],n-1,NULL,0); /* no positive proof */
        if(rejected[k])evaluate((unsigned)index,records[k],n,rejected[k],0);
        char bad[200];snprintf(bad,sizeof(bad),"%s",records[k][0]);
        char *p=strstr(bad,"errors=0");if(p)p[7]='1';
        else if((p=strstr(bad,"idle16=16")))memcpy(p,"idle16=0 ",9);
        else continue;
        const char *mutated[]={bad,records[k][1]};evaluate((unsigned)index,mutated,n,NULL,0);
    }
    puts("PASS cx5 production log predicates: positive, missing, rejected and corrupt records");
}
