/* fx-resize: the Briefcase (apps/accessories/briefcase*) at its minimum (440x240, briefcase_main.c
 * du_window_open_resizable), default (700x440, BC_W x BC_H) and maximised sizes, with seven documents synchronised from
 * C:\My Documents, two of them changed since (Needs updating). The mapped native file system is briefcase_test.c's.
 * SPDX-License-Identifier: MIT */
#include <unistd.h>
#include <fcntl.h>
#include "../../../apps/accessories/briefcase.h"
#include "../../../apps/files/backup.h"
#include "../../../apps/files/operations.h"
#include "resize_audit.h"
#include <assert.h>
#include <errno.h>
#include <sys/stat.h>

static const struct fm_vfs *native;
static char root[1024];
static char real[2][4096]; static unsigned slot;
static const char *mapped(const char *p) { char *s=real[slot++%2]; snprintf(s,4096,"%s%s",root,p); return s; }
static int statp(void *c,const char *p,struct fm_meta *m) { (void)c; return native->stat_path(NULL,mapped(p),m); }
static int mk(void *c,const char *p) { (void)c; return native->mkdir(NULL,mapped(p)); }
static int rm(void *c,const char *p) { (void)c; return native->unlink(NULL,mapped(p)); }
static int rmd(void *c,const char *p) { (void)c; return native->rmdir(NULL,mapped(p)); }
static int ls(void *c,const char *p,unsigned flags,fm_emit emit,void *arg) { (void)c; return native->list(NULL,mapped(p),flags,emit,arg); }
static int rd(void *c,int fd,void *p,unsigned n) { (void)c; return native->read(NULL,fd,p,n); }
static int wr(void *c,int fd,const void *p,unsigned n) { (void)c; return native->write(NULL,fd,p,n); }
static int syn(void *c,int fd) { (void)c; (void)fd; return 0; }
static int cls(void *c,int fd) { (void)c; return native->close(NULL,fd); }
static int op(void *c,const char *p,int create) { (void)c; return native->open(NULL,mapped(p),create); }
static int ren(void *c,const char *a,const char *b) { (void)c; const char *x=mapped(a),*y=mapped(b); return native->rename(NULL,x,y); }
static const struct fm_vfs fs={.list=ls,.stat_path=statp,.mkdir=mk,.rename=ren,.unlink=rm,.rmdir=rmd,.open=op,.read=rd,.write=wr,.sync=syn,.close=cls};
static void put(const char *path,const char *s)
{ FILE *f=fopen(mapped(path),"wb"); assert(f); assert(fwrite(s,1,strlen(s),f)==strlen(s)); assert(!fclose(f)); }

int main(int argc,char **argv)
{
    const char *tmp=getenv("TMPDIR"); snprintf(root,sizeof(root),"%s/disk",tmp?tmp:".");
    assert(!mkdir(root,0755)); native=fm_native_backup_vfs();
    assert(!mk(NULL,"/My Documents")); assert(!mk(NULL,"/Briefcase"));
    static const char *files[]={"Quarterly report.doc","Kennel club budget 2027.xls","Vet appointments.txt","Ciuki in the snow.jpg",
                                "Meeting minutes - December.rtf","Address book.csv","Holiday plan.txt"};
    char path[512];
    for(unsigned i=0;i<7;i++){ snprintf(path,sizeof(path),"/My Documents/%s",files[i]); put(path,files[i]); }
    struct bc_app *a=calloc(1,sizeof(*a)); struct du_ui *u=calloc(1,sizeof(*u)); uint32_t *px=calloc(BC_W*BC_H,4); assert(a && u && px);
    du_init(u,px,BC_W,BC_H); assert(!bc_attach(a,u,&fs));
    assert(!bc_app_open(a,"/Briefcase",1));
    for(unsigned i=0;i<7;i++){
        snprintf(path,sizeof(path),"/My Documents/%s",files[i]);
        struct du_event e={.type=DU_EV_DIALOG,.id=BC_D_ADD,.text=path}; bc_event(u,&e,a);
    }
    assert(a->model.count==7);
    sleep(1); /* a later modification time for the two originals edited on the desktop */
    put("/My Documents/Vet appointments.txt","Vet appointments: 14 January, booster");
    put("/My Documents/Holiday plan.txt","Holiday plan: the mountains, with Ciuki");
    struct du_event refresh={.type=DU_EV_ACTIVATE,.id=BC_REFRESH}; bc_event(u,&refresh,a);
    du_render(u);
    struct ra_case c={.name="briefcase-documents",.default_w=BC_W,.default_h=BC_H,.min_w=440,.min_h=240,.folder=argc>1?argv[1]:NULL};
    int failures=ra_run(&c,u,&px);
    bc_detach(a); du_release(u); free(a); free(u); free(px);
    return failures?1:0;
}
