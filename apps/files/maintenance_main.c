/* SPDX-License-Identifier: MIT -- /Programs/diskmaint, no window/channel. */
#include "maintenance_job.h"
#include "cleanup.h"
#include <ciuki/media.h>
#include <ciuki/recovery.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int media_fd;
static int defrag(void *ctx,int step,struct ciuki_media_defrag *r)
{ (void)ctx; return ciuki_devctl(media_fd,step ? MEDIA_DEFRAG_STEP : MEDIA_DEFRAG_ANALYZE,r,sizeof(*r)) ? -errno : 0; }
static int scan(void *ctx,unsigned drive,uint32_t flags,struct ciuki_scandisk *r)
{ (void)ctx; return ciuki_scandisk(drive,flags,r) ? -errno : 0; }
static void report(void *ctx,unsigned drive,int error)
{ (void)ctx; printf("diskmaint: drive=%c result=%d\n",'A'+drive,error); }  /* l10n-ignore */
int main(int argc,char **argv)
{
    int tool=0,drive=-1,all=0;
    for (int i=1;i<argc;i++) {
        int selected=!strcmp(argv[i],"--defrag") ? FM_MAINT_DEFRAG : !strcmp(argv[i],"--scandisk") ? FM_MAINT_SCANDISK :
            !strcmp(argv[i],"--cleanup") ? FM_MAINT_CLEANUP : 0;
        if (selected && !tool) tool=selected;
        else if (!strcmp(argv[i],"--all") && !all && drive<0) all=1;
        else if (!strncmp(argv[i],"--drive=",8) && !all && drive<0 && argv[i][8]>='C' && argv[i][8]<='Z' && !argv[i][9]) drive=argv[i][8]-'A';
        else return 2;
    }
    if (!tool) {
        fprintf(stderr,"Usage: diskmaint --defrag|--scandisk|--cleanup --all|--drive=C\n"); return 2;
    }
    if (drive<0) all=1;
    media_fd=open("/dev/media",O_RDWR); if (media_fd<0) return 1;
    struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
    if (ciuki_devctl(media_fd,MEDIA_GET_STATE,&state,sizeof(state))) { close(media_fd); return 1; }
    uint32_t mask=0;
    for (unsigned d=2;d<26;d++) {
        if ((!all && (int)d!=drive) || (state.removable_mask&(1u<<d)) || state.type[d]!=CIUKI_MEDIA_NONE) continue;
        struct ciuki_media_space space={.version=CIUKI_MEDIA_VERSION,.size=sizeof(space),.drive=d};
        if (!ciuki_devctl(media_fd,MEDIA_GET_SPACE,&space,sizeof(space)) && space.cluster_bytes &&
            !(space.flags&CIUKI_MEDIA_SPACE_COUNTING)) mask|=1u<<d;
    }
    struct fm_maintenance_host host={.defrag=defrag,.scandisk=scan,.report=report};
    int e=fm_maintenance_job(&host,fm_native_cleanup_vfs(),tool,mask,state.generation,(int64_t)time(NULL));
    close(media_fd); return e ? 1 : 0;
}
