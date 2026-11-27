/* SPDX-License-Identifier: MIT -- production system-disk transaction. */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/files/system_disk.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <errno.h>
#include <sys/stat.h>
static const char *source_root,*disk_path;
static unsigned reads,writes,checks;
static int mode;
static void source_path(char *out,const char *path)
{ assert(!strncmp(path,"/system/dos/sys/",16)); assert(snprintf(out,2048,"%s/%s",source_root,path+16)<2048); }
static int source_stat(void *ctx,const char *path,struct fm_meta *out)
{
    (void)ctx; char p[2048]; source_path(p,path); struct stat st;
    if (stat(p,&st)) return -errno;
    *out=(struct fm_meta){.type=S_ISREG(st.st_mode)?FM_FILE:FM_DIR,.size=(uint64_t)st.st_size}; return 0;
}
static FILE *handles[8];
static int source_open(void *ctx,const char *path,int create)
{
    (void)ctx; assert(!create); char p[2048]; source_path(p,path);
    for (unsigned i=0;i<8;i++) if (!handles[i]) { handles[i]=fopen(p,"rb"); return handles[i] ? (int)i : -errno; }
    return -EMFILE;
}
static int source_read(void *ctx,int fd,void *out,unsigned n)
{ (void)ctx; size_t got=fread(out,1,n,handles[fd]); return ferror(handles[fd]) ? -EIO : (int)got; }
static int source_close(void *ctx,int fd)
{ (void)ctx; int e=fclose(handles[fd]); handles[fd]=NULL; return e ? -EIO : 0; }
static int cancelled(void *ctx) { (void)ctx; checks++; return mode==1 && checks>=4; }
static int image(int write,struct ciuki_floppy_image *r,void *data)
{
    assert(r->drive==0 && r->generation==17 && r->sectors==2880);
    if (write) {
        writes++;
        if (mode==2) return -ESTALE;
        FILE *f=fopen(disk_path,"r+b"); assert(f);
        assert(r->flags==CIUKI_FLOPPY_COMPARE);
        size_t bytes=(size_t)r->sectors*512;
        if(mode==5) { assert(!fseek(f,(long)bytes-1,SEEK_SET));int c=fgetc(f);assert(c!=EOF && !fseek(f,-1,SEEK_CUR));assert(fputc(c^1,f)!=EOF && !fflush(f)); }
        assert(!fseek(f,0,SEEK_SET));
        uint8_t block[512];
        for(unsigned i=0;i<r->sectors;i++) {
            assert(fread(block,512,1,f)==1);
            if(memcmp(block,(uint8_t *)data+bytes+i*512,512)) { assert(!fclose(f));return -EAGAIN; }
        }
        assert(!fseek(f,0,SEEK_SET));
        assert(fwrite(data,512,r->sectors,f)==r->sectors && !fflush(f) && !fclose(f));
    } else {
        reads++; FILE *f=fopen(disk_path,"rb"); assert(f);
        assert(fread(data,512,r->sectors,f)==r->sectors && !fclose(f));
    }
    return 0;
}
int main(int argc,char **argv)
{
    assert(argc==4); source_root=argv[1]; disk_path=argv[2]; mode=atoi(argv[3]);
    const struct fm_vfs fs={.stat_path=source_stat,.open=source_open,.read=source_read,.close=source_close};
    const struct fm_system_disk request={.drive=0,.generation=17,.sectors=2880,.image=image,.cancel=cancelled};
    int e=fm_system_disk_install(&fs,&request);
    if (mode==1) assert(e==-ECANCELED && reads==1 && !writes);
    else if (mode==2) assert(e==-ESTALE && reads==1 && writes==1);
    else if (mode==3) assert(e==-EIO && reads==1 && !writes);
    else if (mode==4) assert(e==-ENOSPC && reads==1 && !writes);
    else if (mode==5) assert(e==-EAGAIN && reads==1 && writes==1);
    else if (mode>=6) assert(e==-EIO && reads==1 && !writes);
    else { if(e) fprintf(stderr,"install=%d\n",e); assert(!e && reads==1 && writes==1); }
    puts("PASS system disk: production FAT12 transaction, preserved files/config, generation/cancel/error boundary");
    return 0;
}
