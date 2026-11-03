/* Generated edition shortcut through production Add/Remove Programs. */
#include "../../../apps/control/programs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int present=1,removed;
static int titles(void *ctx,char *text,unsigned size)
{
    (void)ctx;
    if(!present)return 0;
    snprintf(text,size,"FIX0\t1\n");return 1;
}
static int remove_title(void *ctx,const char *name,uint32_t *bytes)
{
    (void)ctx;assert(!strcmp(name,"FIX0"));*bytes=1;present=0;removed++;return 0;
}
int main(int argc,char **argv)
{
    assert(argc==2);
    struct cp_program_store store={.root=argv[1],.dos_titles=titles,.dos_remove=remove_title};
    struct desk_uninstall_entry rows[32];
    int n=cp_program_list(&store,rows,32);assert(n>0);
    int at=-1;for(int i=0;i<n;i++)if(rows[i].kind==DESK_PROGRAM_DOSC){assert(at<0);at=i;}
    assert(at>=0 && !rows[at].no_remove);
    assert(!strcmp(rows[at].key,"DOSC/FIX0"));
    assert(!strcmp(rows[at].location,"dosc:C:\\GAME\\FIX0"));
    assert(cp_program_remove(&store,rows+at)==0 && removed==1);
    n=cp_program_list(&store,rows,32);assert(n>=0);
    for(int i=0;i<n;i++)assert(rows[i].kind!=DESK_PROGRAM_DOSC);
    char link[1024];snprintf(link,sizeof(link),"%s/Windows/Start Menu/Programs/Games/FIX0.lnk",argv[1]);
    assert(access(link,F_OK));
    puts("PASS: seeded DOS title inventory, removal callback and Games shortcut cleanup");
    return 0;
}
