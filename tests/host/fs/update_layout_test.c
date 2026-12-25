/* fx-updlayout: real signed packages through FAT/VFS stage/apply/rollback.
 * Each invocation mounts afresh, including the production layout boot probe.
 * Only the signing public key is substituted, through the verifier's key API.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fake.h"
#include "vfs.h"
#include "native_namespace.h"
#include <ciuki/update.h>
#include <ciuki/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
#define OK(x) do { int e_=(x); if(e_) { fprintf(stderr,"%s returned %d\n",#x,e_); exit(1); } } while (0)
static struct fake disk;
static struct block_cache cache;
static struct fat_volume volume;
static struct vfs vfs;
static struct vfs_table table;
static uint8_t public_key[65];

int __wrap_update_verify_signature(const uint8_t *m,size_t n,const uint8_t *s,size_t sn)
{ return update_verify_signature_key(m,n,s,sn,public_key,sizeof(public_key)); }

static int read_package(void *ctx,uint32_t off,void *data,uint32_t bytes)
{
    FILE *f=ctx;
    return fseek(f,off,SEEK_SET) || fread(data,1,bytes,f)!=bytes ? -FS_EIO : 0;
}

/* An independent inventory checks logical lookup and every SFC digest after
 * a cold mount. The Python caller also checks raw physical paths with mtools. */
static void inventory(const char *name)
{
    FILE *f=fopen(name,"r"); CHECK(f);
    char line[1024],hex[65],expected[65],logical[768],full[FS_PATH_BYTES];
    unsigned size;
    while(fgets(line,sizeof(line),f)) {
        if(line[0]==';' || line[0]=='\n') continue;
        CHECK(sscanf(line,"%64s %u %767[^\n]",expected,&size,logical)==3);
        CHECK(snprintf(full,sizeof(full),"C:%s",logical)<(int)sizeof(full));
        int fd=vfs_open(&table,full,VFS_READ,VFS_DENY_WRITE,0);
        if(fd<0) fprintf(stderr,"inventory open %s = %d\n",full,fd);
        CHECK(fd>=0);
        struct sha256_ctx sha; sha256_init(&sha);
        unsigned total=0; uint8_t data[4096];
        for(;;) {
            size_t got=0; OK(vfs_read(&table,fd,data,sizeof(data),&got));
            if(!got) break;
            sha256_update(&sha,data,got); total+=(unsigned)got;
        }
        uint8_t digest[32]; sha256_final(&sha,digest);
        OK(update_hex(digest,32,hex,sizeof(hex))); OK(vfs_close(&table,fd));
        CHECK(total==size && !strcmp(hex,expected));
    }
    CHECK(!ferror(f)); fclose(f);
}

int main(int argc,char **argv)
{
    CHECK(argc==7); setvbuf(stdout,0,_IONBF,0);
    OK(update_unhex(argv[5],public_key,sizeof(public_key)));
    OK(fake_open(&disk,argv[1])); OK(cache_init(&cache,0)); vfs_init(&vfs);
    OK(fat_mount(&volume,&cache,&disk.dev,0,disk.dev.capacity,true));
    OK(vfs_attach(&vfs,2,&volume));
    CHECK(native_layout_probe(&vfs,2)==atoi(argv[2]));
    OK(vfs_table_init(&vfs,&table,2));
    CHECK(!volume.readonly);
    if(!strcmp(argv[3],"stage") || !strcmp(argv[3],"reject")) {
        FILE *f=fopen(argv[4],"rb"); CHECK(f);
        CHECK(!fseek(f,0,SEEK_END)); long n=ftell(f); CHECK(n>0 && (uint64_t)n<=UINT32_MAX);
        struct update_source src={f,(uint32_t)n,read_package};
        char identity[UPDATE_HEX],reason[96]; OK(update_identity(&table,2,identity));
        int e=update_stage(&table,2,&src,identity,false,reason);
        bool reject=!strcmp(argv[3],"reject");
        if(reject) CHECK(e==-FS_EILSEQ);
        else { if(e) fprintf(stderr,"stage: %d %s\n",e,reason); OK(e); }
        fclose(f);
        struct update_status st; OK(update_status(&table,2,&st)); CHECK(st.pending==!reject);
    } else if(!strcmp(argv[3],"apply") || !strcmp(argv[3],"rollback")) {
        struct update_result r;
        int e=!strcmp(argv[3],"apply") ? update_boot_apply(&table,2,&r) : update_boot_rollback(&table,2,&r);
        OK(e); CHECK(r.applied || r.skipped);
    } else CHECK(!strcmp(argv[3],"check"));
    inventory(argv[6]);
    OK(vfs_flush_drive(&table,2)); vfs_table_destroy(&table);
    native_layout_release(&vfs); OK(vfs_detach(&vfs,2));
    OK(fat_unmount(&volume)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk);
    puts("PASS fx-updlayout: signed package, native views, SFC inventory");
    return 0;
}
