/* Authored media provider with real private staging; no vendor bytes or H1.
 * Independent input/output oracle is Python. SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_media.h"
#include "../../../apps/libprint/pointprint_stage.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct fixture {
    struct pp_inf_plan plan;
    const char *inf,*layout,*model,*fault;
    int root,fd;
    uint64_t clock;
    unsigned opens,closed,snapshots,reads,inspects;
};
static int fault(struct fixture *c,const char *s) { return !strcmp(c->fault,s); }
static void *load(const char *path,size_t *size)
{
    FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long n=ftell(f);assert(n>=0 && n<=65536);
    rewind(f);void *p=malloc((size_t)n+1);assert(p);assert(fread(p,1,(size_t)n,f)==(size_t)n);
    assert(!fclose(f));*size=(size_t)n;return p;
}
static int resolve(struct fixture *c,struct pp_inf_plan *out)
{
    struct pp_inf_input a={.name="printer.inf"},b={.name="layout.inf"};
    a.bytes=load(c->inf,&a.size);if(strcmp(c->layout,"-"))b.bytes=load(c->layout,&b.size);
    int e=pp_inf_resolve(&a,b.bytes ? &b : NULL,c->model,out);
    free((void *)a.bytes);free((void *)b.bytes);return e;
}
static uint64_t now(void *v) { return ((struct fixture *)v)->clock; }
static int poll(void *v)
{
    struct fixture *c=v;
    if(fault(c,"cancel") && c->reads>=4)return -ECANCELED;
    if(fault(c,"logoff") && c->reads>=4)return -EACCES;
    if(fault(c,"cancel-sealed") && c->snapshots==2)return -ECANCELED;
    return 0;
}
static int snapshot(void *v,uint64_t end,struct pp_inf_plan *out)
{
    struct fixture *c=v;assert(end>c->clock);c->snapshots++;
    int e=resolve(c,out);
    if(!e && (fault(c,"initial-stale") || (fault(c,"stale") && c->snapshots==2)))out->inf_digest[0]^=1;
    if(!e && fault(c,"layout-stale") && c->snapshots==2)out->layout_digest[0]^=1;
    if(!e && ((fault(c,"registry-stale") && c->snapshots==2) || fault(c,"registry-initial-stale")))
        out->registry[0].data[0]^=1;
    if(!e && fault(c,"registry-flags-stale") && c->snapshots==2)out->registry[0].flags^=2;
    if(!e && fault(c,"cab-snapshot-mutate") && c->snapshots==2) {
        strcpy(out->files[0].tag,"other.cab");
        snprintf(out->files[0].cabinet,sizeof(out->files[0].cabinet),"%s%sother.cab",
            out->files[0].disk_path,out->files[0].disk_path[0] ? "\\" : "");
        /* A consistent forged snapshot: the disk table follows the file record. */
        for(unsigned i=0;i<out->disk_count;i++)if(out->disks[i].id==out->files[0].disk){
            strcpy(out->disks[i].tag,out->files[0].tag);strcpy(out->disks[i].cabinet,out->files[0].cabinet);}
    }
    if(!e && fault(c,"table-forged") && c->snapshots==2 && out->disk_count)out->disks[0].description[0]^=1;
    if(!e && fault(c,"table-extra") && c->snapshots==2 && out->disk_count<PP_INF_DISKS) {
        struct pp_inf_disk *d=&out->disks[out->disk_count++];memset(d,0,sizeof(*d));
        d->id=out->disks[out->disk_count-2].id+1;strcpy(d->description,"x");strcpy(d->tag,"x.cab");strcpy(d->cabinet,"x.cab");
    }
    if(!e && fault(c,"table-unsorted") && c->snapshots==2 && out->disk_count) {
        struct pp_inf_disk *d=&out->disks[out->disk_count++];*d=out->disks[0];
    }
    if(fault(c,"caller-mutate"))strcpy(c->plan.files[0].subdir,"evil");
    return fault(c,"snapshot") ? -EACCES : e;
}
static int source_open(void *v,const char *path,uint64_t end,uint32_t *handle,uint32_t *size,uint64_t *gen)
{
    struct fixture *c=v;assert(c->fd<0 && end>c->clock);c->opens++;
    if(fault(c,"denied"))return -EACCES;
    if(fault(c,"cab-denied") && strstr(path,".cab"))return -EACCES;
    char unix_path[512];assert(strlen(path)<sizeof(unix_path));strcpy(unix_path,path);
    for(char *s=unix_path;*s;s++)if(*s=='\\')*s='/';
    int fd=openat(c->root,unix_path,O_RDONLY|O_NOFOLLOW);if(fd<0)return -errno;
    struct stat st;assert(!fstat(fd,&st));assert(S_ISREG(st.st_mode));
    c->fd=fd;*handle=(uint32_t)fd;*size=(uint32_t)st.st_size;*gen=42;
    if(fault(c,"oversize"))*size=PP_FILE_BYTES+1;
    if(fault(c,"open-timeout"))c->clock+=PP_OPERATION_MS;
    if(fault(c,"clock-back"))c->clock--;
    return 0;
}
static int source_read(void *v,uint32_t handle,uint32_t off,void *p,unsigned n,uint64_t end)
{
    struct fixture *c=v;assert(c->fd==(int)handle && end>c->clock);c->reads++;
    if(fault(c,"read-error"))return -EIO;
    if(fault(c,"overread"))return (int)n+1;
    if(fault(c,"short-positive") && n>3)n=3;
    if(fault(c,"short-file")) {if(off>=3)return 0;if(n>3-off)n=3-off;}
    if(fault(c,"read-timeout"))c->clock+=PP_OPERATION_MS;
    ssize_t got=pread(c->fd,p,n,off);assert(got>=0);return (int)got;
}
static int inspect(void *v,uint32_t handle,uint64_t end,uint32_t *size,uint64_t *gen)
{
    struct fixture *c=v;assert(c->fd==(int)handle && end>c->clock);c->inspects++;
    struct stat st;assert(!fstat(c->fd,&st));*size=(uint32_t)st.st_size;*gen=42;
    if(fault(c,"generation"))*gen=43;
    if(fault(c,"size-change"))(*size)++;
    if(fault(c,"inspect"))return -EIO;
    /* Changing the ignored SZDD name byte preserves decoded bytes: only the
     * raw/header consistency check can catch this with a coarse timestamp. */
    if(fault(c,"raw-mutate") && c->inspects==1) {
        int fd=openat(c->root,"disk/source.dl_",O_WRONLY);assert(fd>=0);
        assert(pwrite(fd,"X",1,9)==1);assert(!close(fd));
    }
    if(fault(c,"cab-raw-mutate") && c->inspects==1) {
        int fd=openat(c->root,"disk/drivers.cab",O_WRONLY);assert(fd>=0);
        assert(pwrite(fd,"X",1,54)==1);assert(!close(fd));
    }
    return 0;
}
static int source_close(void *v,uint32_t handle)
{
    struct fixture *c=v;assert(c->fd==(int)handle);assert(!close(c->fd));c->fd=-1;c->closed++;
    if(fault(c,"cab-between") && c->closed==1) {
        int fd=openat(c->root,"disk/drivers.cab",O_WRONLY);assert(fd>=0);
        assert(pwrite(fd,"X",1,54)==1);assert(!close(fd));
    }
    if(fault(c,"part-between") && c->closed==3) {
        int fd=openat(c->root,"disk/drivers2.cab",O_WRONLY);if(fd<0)fd=openat(c->root,"disk2/drivers2.cab",O_WRONLY);
        assert(fd>=0);assert(pwrite(fd,"X",1,54)==1);assert(!close(fd));
    }
    return fault(c,"close") ? -EIO : 0;
}
static int select_disk(void *v,const struct pp_inf_file *file,uint64_t end)
{
    struct fixture *c=v; assert(c->fd<0 && end>c->clock);
    if (fault(c,"select-denied")) return -EACCES;
    if (fault(c,"select-positive")) return 1;
    if (fault(c,"select-timeout")) c->clock+=PP_OPERATION_MS;
    if (fault(c,"select-mutate")) {
        strcpy(((struct pp_inf_file *)file)->source,"evil.dll");
        strcpy(c->plan.files[0].source,"evil.dll");
    }
    return 0;
}
int main(int argc,char **argv)
{
    assert(argc==8);
    struct fixture *c=calloc(1,sizeof(*c));struct pp_stage *s=calloc(1,sizeof(*s));
    struct pp_manifest *m=malloc(sizeof(*m));assert(c && s && m);
    c->inf=argv[1];c->layout=argv[2];c->model="Authored Printer";c->fault=argv[5];c->clock=1000;c->fd=-1;
    c->root=open(argv[3],O_RDONLY|O_DIRECTORY);assert(c->root>=0);assert(!resolve(c,&c->plan));
    uint8_t nonce[16]={5};assert(!pp_stage_init(s,argv[4],nonce));
    const char *root=argv[7];
    if(fault(c,"bad-subdir"))strcpy(c->plan.files[0].subdir,"disk\\..\\evil");
    if(fault(c,"alias"))strcpy(c->plan.files[0].source,"source~1.dll");
    if(fault(c,"bad-flags"))c->plan.files[0].flags=8;
    if(fault(c,"bad-count"))c->plan.count=PP_FILES+1;
    if(fault(c,"unterminated"))memset(c->plan.files[0].source,'x',PP_NAME);
    if(fault(c,"disk-path-unterminated"))memset(c->plan.files[0].disk_path,'x',sizeof(c->plan.files[0].disk_path));
    if(fault(c,"disk-path-traversal"))strcpy(c->plan.files[0].disk_path,"..\\evil");
    if(fault(c,"disk-path-parent"))strcpy(c->plan.files[0].disk_path,"other");
    if(fault(c,"zero-disk"))c->plan.files[0].disk=0;
    if(fault(c,"disk-conflict")) {
        c->plan.files[1]=c->plan.files[0];c->plan.count=2;
        strcpy(c->plan.files[1].destination,"extra.dat");strcpy(c->plan.files[1].tag,"other.tag");
    }
    if(fault(c,"duplicate")) {c->plan.files[1]=c->plan.files[0];c->plan.count=2;}
    if(fault(c,"registry-invalid"))c->plan.registry[0].bytes=3;
    if(fault(c,"registry-count"))c->plan.registry_count=PP_INF_REGS+1;
    if(fault(c,"registry-duplicate")) {
        c->plan.registry[2]=c->plan.registry[0];c->plan.registry_count=3;
    }
    if(fault(c,"registry-flags"))c->plan.registry[0].flags|=0x1000;
    if(fault(c,"registry-bytes"))c->plan.registry[0].bytes=PP_INF_REG_DATA+1;
    if(fault(c,"registry-type"))c->plan.registry[0].type=7;
    if(fault(c,"registry-name"))memset(c->plan.registry[0].name,'x',sizeof(c->plan.registry[0].name));
    if(fault(c,"registry-key"))strcpy(c->plan.registry[0].subkey,"options\\..\\evil");
    if(fault(c,"registry-uppercase"))strcpy(c->plan.registry[0].subkey,"Options");
    if(fault(c,"registry-string-size"))c->plan.registry[1].bytes=0;
    if(fault(c,"registry-string-end"))c->plan.registry[1].data[c->plan.registry[1].bytes-1]='X';
    if(fault(c,"registry-string-nul"))c->plan.registry[1].data[2]=0;
    if(fault(c,"registry-string-high"))c->plan.registry[1].data[2]=0xff;
    if(fault(c,"registry-string-control"))c->plan.registry[1].data[2]=1;
    if(fault(c,"registry-key-data")) {c->plan.registry[0].type=PP_INF_KEY;c->plan.registry[0].flags=16;}
    if(fault(c,"registry-key-root")) {
        memset(&c->plan.registry[0],0,sizeof(c->plan.registry[0]));c->plan.registry[0].flags=16;
    }
    if(fault(c,"registry-total")) {
        c->plan.registry_count=33;
        for(unsigned i=0;i<33;i++) {
            struct pp_inf_reg *v=&c->plan.registry[i];memset(v,0,sizeof(*v));
            snprintf(v->name,sizeof(v->name),"value%u",i);v->type=PP_INF_SZ;v->bytes=i==32 ? 1 : 512;
            memset(v->data,'x',v->bytes);v->data[v->bytes-1]=0;
        }
    }
    if(fault(c,"registry-unused")) {
        memset(c->plan.registry[2].data,0xa5,sizeof(c->plan.registry[2].data));
        memset(c->plan.registry[0].data+4,0xa5,sizeof(c->plan.registry[0].data)-4);
    }
    if(fault(c,"collision"))assert(!mkdir(s->path,0700));
    if(fault(c,"fuzz")) {
        const struct pp_media_ops o={c,now,poll,snapshot,source_open,source_read,inspect,source_close,select_disk};
        uint32_t random=0x98f00du;
        for(unsigned round=0;round<4096;round++) {
            unsigned char input[256];unsigned length=14+(round%243);
            memcpy(input,"SZDD\x88\xf0\x27\x33" "Al",10);
            input[10]=(unsigned char)(round%65);input[11]=input[12]=input[13]=0;
            for(unsigned i=14;i<length;i++) {random=random*1664525u+1013904223u;input[i]=(unsigned char)(random>>24);}
            if(!(round%11))length=round%14;
            int fd=openat(c->root,"disk/source.dl_",O_WRONLY|O_CREAT|O_TRUNC,0600);assert(fd>=0);
            assert(write(fd,input,length)==(ssize_t)length);assert(!close(fd));
            memset(m,0xa5,sizeof(*m));
            int result=pp_media_copy(&c->plan,PP_WIN98,root,&o,s,m);
            assert(result<=0 && c->fd<0);
            if(!result) {assert(s->owned && s->sealed && m->count==1 && m->bytes<=64);pp_stage_abort(s);}
            else {const uint8_t *p=(const void *)m;for(unsigned i=0;i<sizeof(*m);i++)assert(!p[i]);}
            assert(!s->owned && access(s->path,F_OK)<0 && errno==ENOENT);
        }
        assert(!close(c->root));free(m);free(s);free(c);puts("PASS 4096 deterministic malformed SZDD streams");return 0;
    }
    uint8_t digest[32];int e=pp_media_digest(&c->plan,PP_WIN98,root,digest);
    {
        const struct pp_media_ops o={c,now,poll,snapshot,source_open,source_read,inspect,source_close,select_disk};
        memset(m,0xa5,sizeof(*m));e=pp_media_copy(&c->plan,PP_WIN98,root,&o,s,m);
    }
    if(e!=atoi(argv[6]))fprintf(stderr,"got %d expected %s\n",e,argv[6]);
    assert(e==atoi(argv[6]));assert(c->fd<0);
    if(e) {
        const uint8_t *p=(const void *)m;for(unsigned i=0;i<sizeof(*m);i++)assert(!p[i]);
        assert(!s->owned);
        if(fault(c,"collision"))assert(!rmdir(s->path));
        else assert(access(s->path,F_OK)<0 && errno==ENOENT);
        if(fault(c,"denied"))assert(c->opens==1 && !c->closed);
    } else {
        assert(s->owned && s->sealed && m->count==c->plan.count);
        printf("STAGED:%s\n",s->path);
        printf("PLAN:");for(unsigned i=0;i<32;i++)printf("%02x",digest[i]);printf("\n");
    }
    assert(!close(c->root));free(m);free(s);free(c);return 0;
}
