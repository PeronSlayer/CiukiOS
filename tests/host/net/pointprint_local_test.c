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
#include <strings.h>
#include <sys/stat.h>

struct fixture {
    struct pp_stage stage;
    const char *fault,*original,*model;
    char *selected;
    uint64_t clock;
    unsigned polls,stop,armed,dead,changed,discoveries;
    struct pp_local_disk disks[PP_FILES+1];
    unsigned disk_count;
    const char *tag;
    /* password-flow scenario peer */
    unsigned granted,exists,refusals,source_opens,source_denials,level,probes,probe_error;
    char calls[16][24];
    unsigned call_count;
    char last_user[128];
    unsigned last_flags;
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
    if (!strcmp(f->fault,"maps-mutate") || !strcmp(f->fault,"direct-maps-mutate"))
        memset(f->disks,0,sizeof(f->disks));
    if (f->tag && !f->changed && f->stage.count &&
        (!strcmp(f->fault,"tag-mutate") || !strcmp(f->fault,"tag-remove") ||
         !strcmp(f->fault,"tag-root-shadow") || !strcmp(f->fault,"tag-same-generation"))) {
        if (!strcmp(f->fault,"tag-remove")) assert(!unlink(f->tag));
        else if (!strcmp(f->fault,"tag-same-generation")) {
            struct stat st; assert(!stat(f->tag,&st));
            struct timespec times[2]={st.st_atim,st.st_mtim};
            int fd=open(f->tag,O_WRONLY); assert(fd>=0);
            assert(pwrite(fd,"XX",2,0)==2 && !futimens(fd,times) && !close(fd));
        }
        else {
            int fd=open(f->tag,O_WRONLY|O_CREAT|O_TRUNC,0600); assert(fd>=0);
            assert(write(fd,"replaced",8)==8 && !close(fd));
        }
        f->changed=1;
    }
    if (!strcmp(f->fault,"root-rename") && !f->changed && f->stage.owned) {
        char held[PP_PATH+16]; snprintf(held,sizeof(held),"%s-held",f->disks[0].root);
        assert(!rename(f->disks[0].root,held) && !mkdir(f->disks[0].root,0700)); f->changed=1;
    }
    if (!strcmp(f->fault,"inf-mutate") && !f->changed && f->stage.count) {
        int fd=open(f->original,O_WRONLY|O_APPEND); assert(fd>=0);
        assert(write(fd,"\n",1)==1 && !close(fd)); f->changed=1;
    }
    return -(int)f->dead;
}
static int password_control(struct fixture *f,unsigned op,void *data,unsigned bytes)
{
    if (op==NET_PROVIDER_CONTROL) {
        assert(bytes==sizeof(struct ciuki_network_mapping));
        struct ciuki_network_mapping *q=data;
        assert(q->version==CIUKI_NETWORK_VERSION && q->size==sizeof(*q) && !q->letter && !(q->flags&CIUKI_NETWORK_PRINT));
        assert(!strcmp(q->target,"\\\\server\\print$") || !strcmp(q->target,"\\\\server\\LASER"));
        assert(f->call_count<16);
        if (q->operation==CIUKI_NETWORK_SECURITY) {
            /* Negotiate-only: no credential, nothing kept. */
            assert(!q->user[0] && !q->password[0] && !q->flags && !q->index);
            f->probes++; if (f->probe_error) return -(int)f->probe_error;
            q->index=f->level; return 0;
        }
        if (q->operation==CIUKI_NETWORK_MAP) {
            snprintf(f->calls[f->call_count++],24,"MAP:%s",q->flags&CIUKI_NETWORK_SAVE_PASSWORD ? "save" : "plain");
            snprintf(f->last_user,sizeof(f->last_user),"%s",q->user); f->last_flags=q->flags;
            if (f->exists) return -EEXIST;
            if (!strcmp(q->password,"good")) { f->granted=1; return 0; }
            f->refusals++; return -EACCES;
        }
        assert(q->operation==CIUKI_NETWORK_DISCONNECT && q->flags==CIUKI_NETWORK_FORCE && !q->password[0]);
        snprintf(f->calls[f->call_count++],24,"DISCONNECT"); f->exists=0; return 0;
    }
    if (op==NET_PRINT_SOURCE) {
        struct ciuki_print_source *q=data; assert(bytes==sizeof(*q) && q->operation==CIUKI_PRINT_SOURCE_OPEN);
        f->source_opens++;
        if (!f->granted) { f->source_denials++; return -EACCES; }
        return -ENOENT;
    }
    assert(op==NET_PRINT_DISCOVER && bytes==sizeof(struct ciuki_print_discovery));
    if (!f->granted) { f->discoveries++; return -EACCES; }
    return 1;
}
static int control(void *v,unsigned op,void *data,unsigned bytes)
{
    struct fixture *f=v;
    if (!strncmp(f->fault,"password",8)) {
        int e=password_control(f,op,data,bytes);
        if (e!=1) return e;
    }
    f->discoveries++;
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
    assert(argc>=7 && argc<=10);
    struct fixture *f=calloc(1,sizeof(*f)); assert(f);
    f->fault=argv[4]; f->original=argv[1]; f->model=argv[2]; f->clock=1000;
    if (argc>=8) {
        FILE *map=fopen(argv[7],"r"); assert(map);
        char line[PP_PATH+64];
        while (fgets(line,sizeof(line),map)) {
            assert(f->disk_count<PP_FILES+1); struct pp_local_disk *d=&f->disks[f->disk_count++];
            int off=0; assert(sscanf(line,"%u %u %n",&d->disk,&d->flags,&off)==2);
            line[strcspn(line,"\n")]=0; assert(strlen(line+off)<sizeof(d->root)); strcpy(d->root,line+off);
        }
        assert(!fclose(map));
    }
    if (argc>=9) f->tag=argv[8];
    const char *browse=argc==10 ? argv[9] : NULL;
    if (!strcmp(f->fault,"browse-api")) {
        /* Pure answer logic: map completion, replacement, bounds and refusals. */
        struct pp_local_need n; memset(&n,0,sizeof(n));
        struct pp_local_disk map[4]; unsigned count=0;
        assert(pp_local_need_browse(&n,"/d","/n",0,map,&count,4)==-EINVAL); /* no active need */
        n.reason=PP_NEED_FILE; n.disk=2; n.disk_count=3; n.disks[0]=1; n.disks[1]=2; n.disks[2]=5;
        assert(pp_local_need_browse(&n,"/d","/n",2,map,&count,4)==-EINVAL);       /* flag */
        assert(pp_local_need_browse(&n,"/d","rel",0,map,&count,4)==-EINVAL);      /* relative root */
        assert(pp_local_need_browse(&n,"rel","/n",0,map,&count,4)==-EINVAL);
        assert(pp_local_need_browse(&n,"/d","/n",0,map,&count,2)==-E2BIG && !count);
        n.disk=3; assert(pp_local_need_browse(&n,"/d","/n",0,map,&count,4)==-EINVAL); /* not a plan disk */
        n.disk=2;
        assert(!pp_local_need_browse(&n,"/d","/n",PP_LOCAL_REMOVABLE,map,&count,4) && count==3);
        assert(map[0].disk==1 && !map[0].flags && !strcmp(map[0].root,"/d"));
        assert(map[1].disk==2 && map[1].flags==PP_LOCAL_REMOVABLE && !strcmp(map[1].root,"/n"));
        assert(map[2].disk==5 && !strcmp(map[2].root,"/d"));
        assert(!pp_local_need_browse(&n,"/d","/m",0,map,&count,4) && count==3 && !strcmp(map[1].root,"/m") && !map[1].flags);
        n.disk=5; n.disks[1]=2;
        count=2; assert(!pp_local_need_browse(&n,"/d","/z",0,map,&count,4) && count==3 && map[2].disk==5); /* added */
        count=3; n.disk=1; assert(!pp_local_need_browse(&n,"/d","/y",0,map,&count,3) && !strcmp(map[0].root,"/y"));
        puts("PASS browse api"); free(f); return 0;
    }
    if (!strcmp(f->fault,"password-flow")) {
        /* Source-password flow through the shared controller (peer: this fixture). */
        struct pp_native_ops ops={f,now,poll,control,source_close};
        struct pp_connect_view *v=calloc(1,sizeof(*v)); assert(v);
        struct pp_connect *c=NULL; uint8_t nonce[16]={2};
        f->armed=1; f->level=1;
        /* 1. Discovery refused: PASSWORD names the exact share, nothing else is possible. */
        assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
        assert(pp_connect_discover(c)==-EACCES && !pp_connect_view(c,v));
        assert(v->state==PP_CONNECT_PASSWORD && !strcmp(v->denied,"\\\\server\\LASER") &&
               v->resume==PP_CONNECT_SELECTED && v->error==-EACCES);
        uint64_t ticket=v->ticket;
        assert(pp_connect_confirm(c,ticket,1)==-EINVAL && pp_connect_copy(c,ticket,&f->stage)==-EINVAL);
        assert(pp_connect_password(c,ticket+1,"alice","good",0)==-ESTALE);
        assert(pp_connect_password(c,ticket,NULL,"x",0)==-EINVAL);
        /* 2. Two refusals keep asking; the correct one resumes, with the account and save flag. */
        assert(pp_connect_password(c,ticket,"alice","bad",0)==-EACCES && !pp_connect_view(c,v) && v->state==PP_CONNECT_PASSWORD);
        assert(pp_connect_password(c,ticket,"alice","worse",PP_PASSWORD_SAVE)==-EACCES && !pp_connect_view(c,v) &&
               v->state==PP_CONNECT_PASSWORD);
        assert(!pp_connect_password(c,ticket,"alice","good",PP_PASSWORD_SAVE) && !pp_connect_view(c,v));
        assert(v->state==PP_CONNECT_SELECTED && !v->denied[0] && !v->error);
        assert(f->last_flags==CIUKI_NETWORK_SAVE_PASSWORD && !strcmp(f->last_user,"alice") && f->refusals==2);
        assert(pp_connect_password(c,ticket,"alice","good",0)==-EINVAL); /* not asking any more */
        assert(!pp_connect_discover(c) && !pp_connect_view(c,v) && v->state==PP_CONNECT_CONFIRM);
        pp_connect_close(c);
        /* 3. Windows keeps prompting until the user cancels: no attempt limit. */
        f->granted=0; f->refusals=0; f->call_count=0; c=NULL;
        assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
        assert(pp_connect_discover(c)==-EACCES && !pp_connect_view(c,v)); ticket=v->ticket;
        for (unsigned i=0;i<12;i++) {
            assert(pp_connect_password(c,ticket,"","bad",0)==-EACCES && !pp_connect_view(c,v));
            assert(v->state==PP_CONNECT_PASSWORD && !strcmp(v->denied,"\\\\server\\LASER") && v->error==-EACCES);
        }
        assert(f->refusals==12);
        assert(!pp_connect_password(c,ticket,"","good",0) && !pp_connect_view(c,v) && v->state==PP_CONNECT_SELECTED);
        pp_connect_close(c);
        /* 3b. The server's security mode picks the fields: user level asks a user name, share level only a password. */
        f->granted=0; f->probes=0; f->level=1; c=NULL;
        assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
        assert(pp_connect_discover(c)==-EACCES && !pp_connect_view(c,v) && f->probes==1 && v->user_level==1);
        pp_connect_close(c);
        f->granted=0; f->probes=0; f->level=0; c=NULL;
        assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
        assert(pp_connect_discover(c)==-EACCES && !pp_connect_view(c,v) && f->probes==1 && !v->user_level &&
               v->state==PP_CONNECT_PASSWORD); ticket=v->ticket;
        f->call_count=0;
        assert(pp_connect_password(c,ticket,"alice","good",0)==-EINVAL && !f->call_count && !f->granted); /* no user name */
        assert(pp_connect_password(c,ticket,"","bad",0)==-EACCES && !pp_connect_view(c,v) && !v->user_level &&
               v->state==PP_CONNECT_PASSWORD);
        assert(!pp_connect_password(c,ticket,"","good",PP_PASSWORD_SAVE) && !pp_connect_view(c,v) &&
               v->state==PP_CONNECT_SELECTED && !v->user_level && !f->last_user[0]);
        pp_connect_close(c);
        /* A server whose mode cannot be learned gets the full form; a probe never turns into a failure. */
        static const unsigned probe_errors[]={EOPNOTSUPP,ENODEV,EPROTO,ETIMEDOUT,EIO};
        for (unsigned i=0;i<sizeof(probe_errors)/sizeof(probe_errors[0]);i++) {
            f->granted=0; f->probes=0; f->level=0; f->probe_error=probe_errors[i]; c=NULL;
            assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
            assert(pp_connect_discover(c)==-EACCES && !pp_connect_view(c,v) && f->probes==1);
            assert(v->state==PP_CONNECT_PASSWORD && v->user_level==1); ticket=v->ticket;
            assert(!pp_connect_password(c,ticket,"alice","good",0) && !strcmp(f->last_user,"alice"));
            pp_connect_close(c);
        }
        f->probe_error=0; f->level=1;
        /* 4. A connection made earlier with another password is replaced; without a password it is kept. */
        f->granted=0; f->call_count=0; f->exists=1; c=NULL;
        assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
        assert(pp_connect_discover(c)==-EACCES && !pp_connect_view(c,v)); ticket=v->ticket;
        assert(!pp_connect_password(c,ticket,"","",0) && f->call_count==1 && !strcmp(f->calls[0],"MAP:plain"));
        assert(!pp_connect_view(c,v) && v->state==PP_CONNECT_SELECTED);
        assert(pp_connect_discover(c)==-EACCES && !pp_connect_view(c,v)); ticket=v->ticket;
        f->call_count=0; f->exists=1; f->granted=0;
        /* EEXIST then forced disconnect, then a MAP that the (now empty) peer judges. */
        assert(!pp_connect_password(c,ticket,"bob","good",0) || f->call_count==3);
        assert(f->call_count==3 && !strcmp(f->calls[0],"MAP:plain") && !strcmp(f->calls[1],"DISCONNECT") &&
               !strcmp(f->calls[2],"MAP:plain") && f->granted);
        pp_connect_close(c);
        /* 5. Logoff/cancel are never a password prompt. */
        f->granted=0; f->exists=0; f->dead=EACCES; c=NULL;
        assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
        assert(pp_connect_discover(c)==-EACCES && !pp_connect_view(c,v) && v->state==PP_CONNECT_FAILED && !v->denied[0]);
        pp_connect_close(c); f->dead=0; c=NULL;
        assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
        assert(pp_connect_discover(c)==-EACCES && !pp_connect_view(c,v) && v->state==PP_CONNECT_PASSWORD); ticket=v->ticket;
        pp_connect_cancel(c);
        assert(pp_connect_password(c,ticket,"alice","good",0)==-ECANCELED && !pp_connect_view(c,v) &&
               v->state==PP_CONNECT_CANCELLED && !f->granted);
        pp_connect_close(c);
        /* 6. Network media read: the share root is the denied resource and consent survives. */
        f->granted=1; c=NULL;
        assert(!pp_connect_open("\\\\server\\LASER",PP_CONNECT_NT,&ops,&c));
        assert(!pp_connect_discover(c) && !pp_connect_view(c,v)); ticket=v->ticket;
        assert(!pp_connect_confirm(c,ticket,1) && !pp_connect_view(c,v) && v->state==PP_CONNECT_SOURCE);
        f->granted=0; f->exists=0; f->call_count=0; f->source_opens=0;
        static const char inf[]="[Version]\nSignature=\"$Chicago$\"\nClass=Printer\n[Manufacturer]\nAuthored=Models\n"
            "[Models]\n\"Authored Printer\"=Install\n[Install]\nDriverFile=MODEL.DRV\nDataFile=MODEL.DRV\nConfigFile=MODEL.DRV\n"
            "CopyFiles=Files\n[Files]\nMODEL.DRV,SOURCE.DLL,,0\n[DestinationDirs]\nDefaultDestDir=11\n"
            "[SourceDisksFiles]\nSOURCE.DLL=1\n[SourceDisksNames]\n1=\"Authored disk\",,,disk\n";
        struct pp_inf_input input={inf,sizeof(inf)-1,"printer.inf"};
        assert(!pp_stage_init(&f->stage,argv[3],nonce));
        int e=pp_connect_media(c,ticket,&input,NULL,"\\\\server\\print$\\win40\\0",&f->stage);
        assert(e==-EACCES && !pp_connect_view(c,v) && v->state==PP_CONNECT_PASSWORD &&
               !strcmp(v->denied,"\\\\server\\print$") && v->resume==PP_CONNECT_SOURCE && f->source_denials==1);
        assert(!pp_connect_password(c,ticket,"alice","good",0) && !pp_connect_view(c,v) && v->state==PP_CONNECT_SOURCE);
        e=pp_connect_media(c,ticket,&input,NULL,"\\\\server\\print$\\win40\\0",&f->stage);
        assert(e==-ENOENT && f->source_opens==2 && !pp_connect_view(c,v) && !v->denied[0]);
        assert(!f->stage.owned); pp_connect_close(c);
        printf("PASS source password flow\n"); free(v); free(f); return 0;
    }
    if (!strcmp(f->fault,"server-less")) {
        /* Continuation 21: the Have Disk / AddPrinterDriver preparation without a server: find the INF of a directory for a model, then the same consented
         * local media path as for a model-only server, from a controller that never discovers anything. */
        struct pp_native_ops ops={f,now,poll,control,source_close};
        char dir[PP_PATH],found[PP_PATH]; strcpy(dir,argv[1]); char *slash=strrchr(dir,'/'); assert(slash); *slash=0;
        assert(!pp_local_find_inf(dir,f->model,found) && !strcasecmp(strrchr(found,'/')+1,"Printer.INF") && !strncmp(found,dir,strlen(dir)));
        char good[PP_PATH]; strcpy(good,found);
        /* Continuation 22: the Have Disk page's model list of the directory */
        {
            struct pp_local_model models[8]; unsigned count=99;
            assert(!pp_local_list_models(dir,models,8,&count) && count>=1);
            unsigned at=count; for (unsigned i=0;i<count;i++) if (!strcmp(models[i].model,f->model)) at=i;
            assert(at<count && !strcasecmp(models[at].inf,"Printer.INF") && models[at].manufacturer[0]);
            assert(pp_local_list_models(dir,models,0,&count)==-EINVAL && !count && pp_local_list_models("relative",models,8,&count)==-EINVAL &&
                   pp_local_list_models(NULL,models,8,&count)==-EINVAL && pp_local_list_models(dir,NULL,8,&count)==-EINVAL);
            assert(pp_local_list_models("/does-not-exist-pp",models,8,&count)<0 && !count && !models[0].model[0]);
            if (count==0) {}
            struct pp_local_model one[1]; unsigned c1=0;
            int e1=pp_local_list_models(dir,one,1,&c1);                       /* a cap smaller than the list: -E2BIG and nothing half-filled */
            assert(e1==0 ? c1==1 : (e1==-E2BIG && !one[0].model[0] && !c1));
        }
        assert(pp_local_find_inf(dir,"No Such Model",found)==-ENOENT && !found[0]);
        assert(pp_local_find_inf("/does-not-exist-pp",f->model,found)==-ENOENT || pp_local_find_inf("/does-not-exist-pp",f->model,found)<0);
        assert(pp_local_find_inf("relative",f->model,found)==-EINVAL && pp_local_find_inf(dir,"",found)==-EINVAL && pp_local_find_inf(NULL,f->model,found)==-EINVAL);
        struct pp_connect *c=NULL; struct pp_connect_view *v=calloc(1,sizeof(*v)); assert(v);
        assert(pp_connect_open_local(NULL,&ops,&c)==-EINVAL && pp_connect_open_local("",&ops,&c)==-EINVAL && pp_connect_open_local("a\\b",&ops,&c)==-EINVAL &&
               pp_connect_open_local("tab\there",&ops,&c)==-EINVAL && !c);
        char longname[200]; memset(longname,'M',sizeof(longname)-1); longname[sizeof(longname)-1]=0; assert(pp_connect_open_local(longname,&ops,&c)==-EINVAL);
        struct pp_native_ops bad={f,NULL,poll,control,source_close}; assert(pp_connect_open_local(f->model,&bad,&c)==-EINVAL);
        assert(!pp_connect_open_local(f->model,&ops,&c) && c && !pp_connect_view(c,v));
        assert(v->state==PP_CONNECT_CONFIRM && v->ticket && !strcmp(v->target,PP_LOCAL_TARGET) && !strcmp(v->metadata.model,f->model) && !v->metadata.count);
        uint64_t ticket=v->ticket; uint8_t nonce[16]={7}; assert(!pp_stage_init(&f->stage,argv[3],nonce));
        f->armed=1;
        /* no discovery, no network copy, and no source before the user's confirmation */
        assert(pp_connect_discover(c)==-EINVAL && pp_connect_copy(c,ticket,&f->stage)==-EINVAL && pp_connect_local_media(c,ticket,good,&f->stage)==-EINVAL);
        { struct pp_inf_input in={"x",1,"x.inf"}; assert(pp_connect_media(c,ticket,&in,NULL,"/r",&f->stage)==-EINVAL); }
        assert(pp_connect_confirm(c,ticket+1,1)==-ESTALE && pp_connect_confirm(c,ticket,2)==-EINVAL);
        assert(!pp_connect_confirm(c,ticket,1) && !pp_connect_view(c,v) && v->state==PP_CONNECT_SOURCE);
        assert(!pp_connect_local_media_disks(c,ticket,good,NULL,0,&f->stage));
        assert(!pp_connect_view(c,v) && v->state==PP_CONNECT_PACKAGE);
        struct pp_package *p=NULL; assert(!pp_connect_package(c,ticket,&p) && p);
        struct pp_metadata *m=calloc(1,sizeof(*m)); struct pp_manifest *manifest=calloc(1,sizeof(*manifest)); assert(m && manifest);
        assert(!pp_package_records(p,m,manifest) && m->peer==PP_LOCAL && m->count>=1 && !strcmp(m->model,f->model) && m->source[0]=='/');
        FILE *out=fopen(argv[6],"wb"); assert(out);
        for (unsigned i=0;i<m->count;i++) {
            uint8_t buffer[4096]; unsigned offset=0;
            for (;;) { int n=pp_package_read(p,i,offset,buffer,sizeof(buffer)); assert(n>=0); if (!n) break; assert(fwrite(buffer,1,(unsigned)n,out)==(unsigned)n); offset+=(unsigned)n; }
            assert(offset==manifest->files[i].bytes);
        }
        assert(!fclose(out)); free(m); free(manifest); pp_package_close(p); pp_connect_close(c);
        /* declining ends it, and a model the INF does not carry fails as media without ever asking a server */
        c=NULL; assert(!pp_connect_open_local(f->model,&ops,&c) && !pp_connect_view(c,v)); ticket=v->ticket;
        assert(!pp_connect_confirm(c,ticket,0) && !pp_connect_view(c,v) && v->state==PP_CONNECT_CANCELLED); pp_connect_close(c);
        assert(!pp_stage_init(&f->stage,argv[3],nonce)); c=NULL;
        assert(!pp_connect_open_local("No Such Model",&ops,&c) && !pp_connect_view(c,v)); ticket=v->ticket; assert(!pp_connect_confirm(c,ticket,1));
        assert(pp_connect_local_media_disks(c,ticket,good,NULL,0,&f->stage)<0 && !f->stage.owned); pp_connect_close(c);
        assert(f->discoveries==0);
        printf("PASS server-less preparation: INF found for the model, consent, local media, package; no discovery polls=%u\n",f->polls); free(v); free(f); return 0;
    }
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
    unsigned direct=!strncmp(f->fault,"direct",6);
    if (direct) e=pp_local_media_package_disks(selected,f->model,f->disks,f->disk_count,&ops,&f->stage,&p);
    else {
        e=pp_connect_local_media_disks(c,ticket,selected,f->disks,f->disk_count,&f->stage);
        if (!strcmp(f->fault,"retry")) {
            assert(e==-ENOENT && !pp_connect_view(c,view) && view->state==PP_CONNECT_SOURCE);
            assert(view->need.reason==PP_NEED_FILE && view->need.disk==1 && !strncmp(view->need.file,"disk\\source.dll",15));
            char root[PP_PATH],from[PP_PATH+32],to[PP_PATH+32]; strcpy(root,argv[1]);
            char *slash=strrchr(root,'/'); assert(slash); *slash=0;
            snprintf(from,sizeof(from),"%s/disk/saved",root); snprintf(to,sizeof(to),"%s/disk/SOURCE.DLL",root);
            assert(!rename(from,to));
            assert(pp_connect_local_media(c,ticket+1,selected,&f->stage)==-ESTALE);
            e=pp_connect_local_media_disks(c,ticket,selected,f->disks,f->disk_count,&f->stage);
        }
        if (!strncmp(f->fault,"prompt",6)) {
            /* Windows 98 "Insert Disk": the wizard shows view.need, the user answers
             * Retry (media now present), Browse (another root) or Cancel. */
            assert(e==-ENOENT && !pp_connect_view(c,view) && view->state==PP_CONNECT_SOURCE);
            const struct pp_local_need *n=&view->need;
            assert(n->reason && n->disk && n->disk_count && n->disk_count<=PP_INF_DISKS);
            printf("NEED:%u:%u:%s:%s:%s:%s\n",n->reason,n->disk,n->description,n->tag,n->disk_path,n->file);
            if (!strcmp(f->fault,"prompt-retry")) {
                FILE *tag=fopen(f->tag,"wb"); assert(tag && fputs("Authored disk tag",tag)>=0 && !fclose(tag));
            } else if (!strcmp(f->fault,"prompt-cancel")) pp_connect_cancel(c);
            else {
                char dir[PP_PATH]; strcpy(dir,selected); char *slash=strrchr(dir,'/'); assert(slash); *slash=0;
                unsigned fixed=!strcmp(f->fault,"prompt-browse-fixed");
                assert(browse && !pp_local_need_browse(n,dir,browse,fixed ? 0 : PP_LOCAL_REMOVABLE,
                                                       f->disks,&f->disk_count,PP_FILES+1));
            }
            e=pp_connect_local_media_disks(c,ticket,selected,f->disks,f->disk_count,&f->stage);
            if (!e) assert(!pp_connect_view(c,view) && !view->need.reason);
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
        printf("BINDING:"); for (unsigned i=0;i<32;i++) printf("%02x",manifest->metadata[i]); printf("\n");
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
        if (!direct) {
            assert(!pp_connect_view(c,view));
            if (f->dead) assert(view->state==((f->dead==ECANCELED) ? PP_CONNECT_CANCELLED : PP_CONNECT_FAILED));
            else if (e==-ETIMEDOUT) assert(view->state==PP_CONNECT_FAILED);
            else if (e==-ECANCELED) assert(view->state==PP_CONNECT_CANCELLED);
            else { assert(view->state==PP_CONNECT_SOURCE && view->error==e); if (e!=-ENOENT) assert(!view->need.reason); }
        }
    }
    if (!strcmp(f->fault,"foreign")) { assert(f->stage.owned); pp_stage_abort(&f->stage); }
    assert(!f->stage.owned); pp_package_close(p); pp_connect_close(c);
    assert(before==descriptors() && f->discoveries==1);
    printf("PASS local media %s polls=%u result=%d\n",f->fault,f->polls,e);
    free(view); free(f); return 0;
}
