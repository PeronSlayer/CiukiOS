/* Read the production SYSTEM job's exact state with the production SFC.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../../apps/sysrecovery/recovery.h"
#include <ciuki/sha256.h>
#include "../../../src/kernel/fs/component_journal.h"
static void put(const char *root,const char *name,const void *data,size_t bytes)
{
    char path[512]; snprintf(path,sizeof(path),"%s%s",root,name);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(data,1,bytes,f)==bytes && !fclose(f));
}
static void check(const char *catalog,const uint8_t *state,bool removed,const struct component_pending *pending)
{
    const char *base=getenv("TMPDIR"); assert(base);
    char root[512]; assert(snprintf(root,sizeof(root),"%s/component-sfc-XXXXXX",base)<(int)sizeof(root));
    assert(mkdtemp(root)); char path[600];
    snprintf(path,sizeof(path),"%s/System",root); assert(!mkdir(path,0700));
    /* Native lookup folds case; host lookup needs both catalogue spellings. */
    snprintf(path,sizeof(path),"%s/system",root); assert(!symlink("System",path));
    snprintf(path,sizeof(path),"%s/Programs",root); assert(!mkdir(path,0700));
    put(root,"/System/SETUP.LST",catalog,strlen(catalog)); put(root,"/System/SFC.CMP",state,2080);
    if (pending) {
        put(root,"/System/SFC.CMP","torn",4);
        put(root,COMPONENT_PENDING,pending,sizeof(*pending));
    }
    uint8_t digest[32]; char hex[65],list[256]; sha256("test",4,digest); sha256_hex(digest,hex);
    int n=snprintf(list,sizeof(list),"%s 4 /Programs/mines\n",hex); put(root,SFC_LIST,list,(size_t)n);
    if (!removed) put(root,"/Programs/mines","test",4);
    struct sfc_result r; assert(!sfc_scan(root,&r));
    assert(r.checked==1 && !r.changed && !r.deleted && r.removed==(unsigned)removed && r.count==(unsigned)removed);
    if (removed) assert(r.problems[0].state==SFC_REMOVED_COMPONENT && !strcmp(r.problems[0].component,"Games"));
    sfc_free(&r);
    const char *files[]={"/System/SETUP.LST","/System/SFC.CMP",COMPONENT_PENDING,SFC_LIST,"/Programs/mines","/system"};
    for (unsigned i=0;i<sizeof(files)/sizeof(*files);i++) { snprintf(path,sizeof(path),"%s%s",root,files[i]); unlink(path); }
    snprintf(path,sizeof(path),"%s/Programs",root); assert(!rmdir(path));
    snprintf(path,sizeof(path),"%s/System",root); assert(!rmdir(path)); assert(!rmdir(root));
}
void component_sfc_check(const char *catalog,const uint8_t *state,bool removed)
{ check(catalog,state,removed,NULL); }
void component_pending_sfc_check(const char *catalog,const struct component_pending *pending,bool present)
{ check(catalog,pending->state,!present,pending); }
