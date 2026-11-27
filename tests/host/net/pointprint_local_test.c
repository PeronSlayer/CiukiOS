/* Real local/removable source descriptors and shared preparation controller.
 * Independently authored inputs live in Python. SPDX-License-Identifier: MIT */
#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <ciuki/abi.h>
#include "../../../apps/libprint/pointprint_connect.h"
#include "../../../apps/libprint/pointprint_local.h"
#include "../../../apps/libprint/pointprint_package.h"
#include "../../../apps/libprint/pointprint_stage.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct fixture {
    struct pp_stage stage;
    const char *fault,*original,*model;
    char *selected;
    uint64_t clock;
    unsigned polls,stop,armed,dead,changed,discoveries;
};
static uint64_t now(void *v) { return ((struct fixture *)v)->clock; }
static int poll(void *v)
{
    struct fixture *f=v; f->polls++;
    if (!f->armed) return 0;
    if (f->stop && f->polls==f->stop) f->dead=ECANCELED;
    if (!strcmp(f->fault,"cancel-sealed") && f->stage.sealed) f->dead=ECANCELED;
    if (!strcmp(f->fault,"logoff-sealed") && f->stage.sealed) f->dead=EACCES;
    if (!strcmp(f->fault,"clock-back") && f->stage.owned) f->clock=0;
    if (!strcmp(f->fault,"timeout") && f->stage.owned) f->clock+=PP_WORK_MS;
    if (!strcmp(f->fault,"positive") && f->stage.owned) return 1;
    if (!strcmp(f->fault,"caller-mutate")) strcpy(f->selected,"/does-not-exist/evil.inf");
    if (!strcmp(f->fault,"inf-mutate") && !f->changed && f->stage.count) {
        int fd=open(f->original,O_WRONLY|O_APPEND); assert(fd>=0);
        assert(write(fd,"\n",1)==1 && !close(fd)); f->changed=1;
    }
    return -(int)f->dead;
}
static int control(void *v,unsigned op,void *data,unsigned bytes)
{
    struct fixture *f=v; f->discoveries++;
    assert(op==NET_PRINT_DISCOVER && bytes==sizeof(struct ciuki_print_discovery));
    struct ciuki_print_discovery *q=data;
    q->result=CIUKI_PRINT_DISCOVERY_MODEL_ONLY;
    snprintf(q->model,sizeof(q->model),"%s",f->model); strcpy(q->environment,PP_ENVIRONMENT);
    return 0;
}
static int source_close(void *v,int fd) { (void)v; (void)fd; assert(0); return -EBADF; }
static unsigned descriptors(void)
{
    DIR *d=opendir("/proc/self/fd"); assert(d); unsigned n=0;
    while (readdir(d)) n++; assert(!closedir(d)); return n;
}
int main(int argc,char **argv)
{
    assert(argc==7);
    struct fixture *f=calloc(1,sizeof(*f)); assert(f);
    f->fault=argv[4]; f->original=argv[1]; f->model=argv[2]; f->clock=1000;
    char selected[PP_PATH]; assert(strlen(argv[1])<sizeof(selected)); strcpy(selected,argv[1]); f->selected=selected;
    struct pp_native_ops ops={f,now,poll,control,source_close};
    uint8_t nonce[16]={1}; assert(!pp_stage_init(&f->stage,argv[3],nonce));
    unsigned before=descriptors(); struct pp_connect *c=NULL; struct pp_connect_view *view=calloc(1,sizeof(*view)); assert(view);
    assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
    assert(!pp_connect_discover(c) && !pp_connect_view(c,view)); uint64_t ticket=view->ticket;
    /* No source file is touched by stale or unconsented selection. */
    assert(pp_connect_local_media(c,ticket,selected,&f->stage)==-EINVAL);
    assert(pp_connect_local_media(c,ticket+1,selected,&f->stage)==-ESTALE);
    assert(!pp_connect_confirm(c,ticket,1));
    f->armed=1; f->polls=0;
    if (!strncmp(f->fault,"stop=",5)) f->stop=(unsigned)strtoul(f->fault+5,NULL,10);
    if (!strcmp(f->fault,"foreign")) assert(!pp_stage_begin(&f->stage));
    struct pp_package *p=(void *)1; int e;
    if (!strcmp(f->fault,"direct")) e=pp_local_media_package(selected,f->model,&ops,&f->stage,&p);
    else {
        e=pp_connect_local_media(c,ticket,selected,&f->stage);
        if (!strcmp(f->fault,"retry")) {
            assert(e==-ENOENT && !pp_connect_view(c,view) && view->state==PP_CONNECT_SOURCE);
            char root[PP_PATH],from[PP_PATH+32],to[PP_PATH+32]; strcpy(root,argv[1]);
            char *slash=strrchr(root,'/'); assert(slash); *slash=0;
            snprintf(from,sizeof(from),"%s/disk/saved",root); snprintf(to,sizeof(to),"%s/disk/SOURCE.DLL",root);
            assert(!rename(from,to));
            assert(pp_connect_local_media(c,ticket+1,selected,&f->stage)==-ESTALE);
            e=pp_connect_local_media(c,ticket,selected,&f->stage);
        }
        p=NULL; if (!e) e=pp_connect_package(c,ticket,&p);
    }
    int expected=atoi(argv[5]);
    if (e!=expected) fprintf(stderr,"local source %s returned %d expected %d\n",f->fault,e,expected);
    assert(e==expected);
    if (!e) {
        assert(p); struct pp_metadata *m=calloc(1,sizeof(*m)); struct pp_manifest *manifest=calloc(1,sizeof(*manifest)); assert(m && manifest);
        assert(!pp_package_records(p,m,manifest)); assert(m->peer==PP_LOCAL && m->count>=1);
        assert(!strcmp(m->model,argv[2]) && m->source[0]=='/');
        FILE *out=fopen(argv[6],"wb"); assert(out);
        for (unsigned i=0;i<m->count;i++) {
            uint8_t buffer[4096]; unsigned offset=0;
            for (;;) {
                int n=pp_package_read(p,i,offset,buffer,sizeof(buffer)); assert(n>=0);
                if (!n) break; assert(fwrite(buffer,1,(unsigned)n,out)==(unsigned)n); offset+=(unsigned)n;
            }
            assert(offset==manifest->files[i].bytes);
        }
        assert(!fclose(out)); free(m); free(manifest);
    } else {
        assert(!p);
        if (strcmp(f->fault,"direct")) {
            assert(!pp_connect_view(c,view));
            if (f->dead) assert(view->state==((f->dead==ECANCELED) ? PP_CONNECT_CANCELLED : PP_CONNECT_FAILED));
            else if (e==-ETIMEDOUT) assert(view->state==PP_CONNECT_FAILED);
            else assert(view->state==PP_CONNECT_SOURCE && view->error==e);
        }
    }
    if (!strcmp(f->fault,"foreign")) { assert(f->stage.owned); pp_stage_abort(&f->stage); }
    assert(!f->stage.owned); pp_package_close(p); pp_connect_close(c);
    assert(before==descriptors() && f->discoveries==1);
    printf("PASS local media %s polls=%u result=%d\n",f->fault,f->polls,e);
    free(view); free(f); return 0;
}
