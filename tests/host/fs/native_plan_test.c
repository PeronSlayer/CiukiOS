/* fx-layout L4/L6: the kernel planner on a real FAT volume through the
 * production table code. argv: image, accounts ("uid old new" lines),
 * bundled (one legacy entry per line), "next" or "check". Read-only: the
 * Python oracle test applies each operation and asks again.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fake.h"
#include "vfs.h"
#include "native_plan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if(!(x)) { printf("FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
static struct fake disk; static struct block_cache cache; static struct fat_volume volume; static struct vfs vfs;
static struct vfs_table table;
static struct nl_plan_account accounts[NL_PLAN_ACCOUNTS];
static char bundled[NL_PLAN_BUNDLED][64];
int main(int argc,char **argv)
{
    CHECK(argc==5); setvbuf(stdout,0,_IONBF,0);
    struct nl_plan plan={0}; char line[512];
    FILE *in=fopen(argv[2],"r"); CHECK(in);
    while(fgets(line,sizeof(line),in)) {
        struct nl_plan_account *a=&accounts[plan.account_count]; CHECK(plan.account_count<NL_PLAN_ACCOUNTS);
        CHECK(sscanf(line,"%u %63s %63s",&a->uid,a->old_root,a->new_root)==3); plan.account_count++;
    }
    fclose(in); in=fopen(argv[3],"r"); CHECK(in);
    while(fgets(line,sizeof(line),in)) {
        size_t n=strlen(line); CHECK(n>1 && n<64 && line[n-1]=='\n' && plan.bundled_count<NL_PLAN_BUNDLED);
        memcpy(bundled[plan.bundled_count++],line,n-1);
    }
    fclose(in); plan.accounts=accounts; plan.bundled=bundled;
    CHECK(!fake_open(&disk,argv[1])); CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
    CHECK(!fat_mount(&volume,&cache,&disk.dev,0,disk.dev.capacity,true)); CHECK(!vfs_attach(&vfs,2,&volume));
    CHECK(!vfs_table_init(&vfs,&table,2));
    nl_plan_table_tree(&plan.tree,&table,2);
    if(!strcmp(argv[4],"next")) {
        static struct nl_plan_op op; int e=nl_plan_next(&plan,&op);
        if(e) printf("ERROR %d\n",e);
        else if(op.kind==NL_PLAN_DONE) puts("DONE");
        else if(op.kind==NL_PLAN_MOVE) printf("move\t%s\t%s\n",op.source,op.target);
        else printf("%s\t%s\n",op.kind==NL_PLAN_MKDIR ? "mkdir" : "rmdir",op.source);
    } else {
        struct nl_namespace *views=calloc(1,sizeof(*views)); CHECK(views);
        nl_namespace_init(views,1); CHECK(!nl_namespace_defaults(views));
        unsigned builtin=views->count,blocker=0; static char where[NL_PLAN_PATH];
        int e=nl_plan_check(&plan,views,&blocker,where);
        if(e) printf("ERROR %d\n",e);
        else if(blocker) printf("BLOCK\t%u\t%s\n",blocker,where);
        else for(unsigned i=builtin;i<views->count;i++) printf("ROW\t%s\t%s\n",views->views[i]->source,views->views[i]->target);
        nl_namespace_free(views); free(views);
    }
    vfs_table_destroy(&table);
    CHECK(!vfs_detach(&vfs,2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk);
    return 0;
}
