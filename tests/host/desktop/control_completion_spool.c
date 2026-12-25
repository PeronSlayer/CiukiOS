/* SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/print.h"
#include <assert.h>
#include <ciuki/spawn.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
void cpc_spool_init(const char *folder)
{
    /* Fixed absolute port resolved through the cwd at spool time: the pinned Print dialog frame must not show the worktree path. */
    (void)folder;
    assert(!cp_init(NULL)); unsigned index;
    assert(!cp_add_printer(NULL,"Host text printer","/proc/self/cwd/output.txt",CP_TEXT,&index));
    assert(!cp_set_default(NULL,index));
}
void cpc_spool_check(const char *folder,const char *title,const char *needle)
{
    unsigned ids[CP_JOBS]; assert(cp_job_ids(NULL,ids)==1);
    struct cp_job job; assert(!cp_job_read(NULL,ids[0],&job) && !strcmp(job.title,title));
    char cwd[512]; assert(getcwd(cwd,sizeof(cwd)) && !chdir(folder));
    for(unsigned i=0;i<256 && cp_job_ids(NULL,ids)>0;i++) assert(cp_service_step(NULL)>=0);
    assert(!chdir(cwd) && cp_job_ids(NULL,ids)==0);
    char path[512],text[128u*1024u]; snprintf(path,sizeof(path),"%s/output.txt",folder);
    FILE *f=fopen(path,"rb"); assert(f);
    size_t n=fread(text,1,sizeof(text)-1,f); assert(!ferror(f));fclose(f);text[n]=0;
    assert(strstr(text,needle));
}

/* This fixture uses only its local text printer; a driver-renderer spawn is an unexpected side effect. */
ciuki_pid_t ciuki_spawn_cwd(const char *path,char *const argv[],char *const env[],const struct ciuki_spawn_fd *mapping,uint32_t count,uint32_t flags,const char *cwd)
{
    (void)path;(void)argv;(void)env;(void)mapping;(void)count;(void)flags;(void)cwd;
    assert(!"unexpected renderer spawn in text-only printing fixture");errno=ENOSYS;return -1;
}
