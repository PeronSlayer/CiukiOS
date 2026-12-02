/* Complete inert import graphs, never host stubs or guest execution. SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_binary.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct context { const char *mode; struct pp_binary_module *caller; unsigned calls; };
static struct pp_binary *open_binary(const char *path)
{
    FILE *f=fopen(path,"rb"); assert(f); assert(!fseek(f,0,SEEK_END)); long size=ftell(f); rewind(f);
    assert(size>0 && size<=PP_FILE_BYTES); void *data=malloc((size_t)size); assert(data);
    assert(fread(data,1,(size_t)size,f)==(size_t)size && !fclose(f));
    struct pp_binary *b=NULL; const char *reason; int e=pp_binary_open(data,(size_t)size,&b,&reason);
    if (e) { fprintf(stderr,"open graph %s: %d %s\n",path,e,reason); abort(); }
    memset(data,0,(size_t)size); free(data); return b;
}
static int host(void *ctx,enum pp_binary_kind kind,const char *module,const char *symbol,uint32_t ordinal)
{
    struct context *c=ctx; c->calls++;
    if (!strcmp(c->mode,"cancel")) return -ECANCELED;
    if (!strcmp(c->mode,"positive")) return 1;
    if (!strcmp(c->mode,"snapshot")) memset(c->caller,0,2*sizeof(*c->caller));
    assert(kind==PP_BINARY_PE || kind==PP_BINARY_NE);
    if (strcmp(module,"kernel32.dll") && strcmp(module,"kernel32") &&
        strcmp(module,"kernel") && strcmp(module,"empty.dll") && strcmp(module,"empty")) return -ENOENT;
    if (!symbol && !ordinal) return 0;
    if (!strcmp(c->mode,"missing-symbol")) return -ENOENT;
    return (symbol && (!strcmp(symbol,"GetVersion") || !strcmp(symbol,"Foo"))) ||
           (!symbol && ordinal==23) ? 0 : -ENOENT;
}
int main(int argc,char **argv)
{
    assert(argc==5); struct pp_binary *a=open_binary(argv[1]), *b=open_binary(argv[2]);
    struct pp_binary_module table[3]={0};
    strcpy(table[0].file,"driver.dll"); table[0].image=a;
    strcpy(table[1].file,"helper.dll"); table[1].image=b;
    unsigned count=2;
    if (!strcmp(argv[3],"missing-module")) count=1;
    if (!strcmp(argv[3],"duplicate")) strcpy(table[1].file,"driver.dll");
    if (!strcmp(argv[3],"core-shadow")) strcpy(table[1].file,"kernel32.dll");
    if (!strcmp(argv[3],"core-alias")) strcpy(table[1].file,"kernel.drv");
    if (!strcmp(argv[3],"noncanonical")) strcpy(table[1].file,"Helper.dll");
    if (!strcmp(argv[3],"path")) strcpy(table[1].file,"foo/helper.dll");
    if (!strcmp(argv[3],"ambiguous")) { table[2]=table[1]; strcpy(table[2].file,"helper.drv"); count=3; }
    struct context context={argv[3],table,0}; struct pp_binary_links out;
    memset(&out,0xa5,sizeof(out));
    int e=pp_binary_link(table,count,&context,!strcmp(argv[3],"no-host") ? NULL : host,&out);
    if (e!=atoi(argv[4])) { fprintf(stderr,"link got %d expected %s\n",e,argv[4]); abort(); }
    if (e) { const unsigned char *p=(const void *)&out; for (size_t i=0;i<sizeof(out);i++) assert(!p[i]); }
    else printf("LINKS %u %u %u\n",out.modules,out.imports,out.forwarders);
    pp_binary_close(a); pp_binary_close(b); return 0;
}
