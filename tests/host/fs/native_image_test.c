/* fx-layout L4: a layout-1 tree placed by scripts/native_layout_image.py is
 * selected by the production boot probe, and every logical (legacy) builder
 * path reaches its placed file through the production table resolver.
 * argv: image, list of logical paths (each file's content is its own path).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fake.h"
#include "vfs.h"
#include "native_namespace.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if(!(x)) { printf("FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
static struct fake disk; static struct block_cache cache; static struct fat_volume volume; static struct vfs vfs;
static struct vfs_table table;
static void same(const char *logical)
{
    char path[FS_PATH_BYTES],data[512]; size_t n=0;
    snprintf(path,sizeof(path),"C:%s",logical);
    int fd=vfs_open(&table,path,VFS_READ,VFS_DENY_NONE,0);
    if(fd<0) { printf("open %s = %d\n",path,fd); exit(1); }
    CHECK(!vfs_read(&table,fd,data,sizeof(data)-1,&n)); data[n]=0;
    if(strcmp(data,logical)) { printf("%s holds '%s'\n",logical,data); exit(1); }
    CHECK(!vfs_close(&table,fd));
}
int main(int argc,char **argv)
{
    CHECK(argc==3); setvbuf(stdout,0,_IONBF,0);
    CHECK(!fake_open(&disk,argv[1])); CHECK(!cache_init(&cache,0)); vfs_init(&vfs);
    CHECK(!fat_mount(&volume,&cache,&disk.dev,0,disk.dev.capacity,true)); CHECK(!vfs_attach(&vfs,2,&volume));
    /* The physical root is the native shape: no Windows, no Program Files, no Documents. */
    struct fat_entry e; uint32_t root=volume.root;
    static const char *const absent[]={"Windows","Program Files","Documents","tmp"};
    for(unsigned i=0;i<4;i++) CHECK(fat_lookup(&volume,root,absent[i],&e)==-FS_ENOENT);
    static const char *const present[]={"CiukiOS","Programs","System"};
    for(unsigned i=0;i<3;i++) CHECK(!fat_lookup(&volume,root,present[i],&e) && (e.attr&FAT_ATTR_DIR));
    CHECK((e.attr&(FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM))==(FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM)); /* the anchor */
    /* Only loader inputs, Update and Rollback live in the anchor. */
    static const char *const anchor[]={"VMM.ELF","BOOT.CFG","HWPROF.CFG","DOSBOOT.CFG","DOS","Update","Rollback"};
    CHECK(native_layout_probe(&vfs,2)==1 && native_layout_active());
    CHECK(!vfs_table_init(&vfs,&table,2));
    FILE *list=fopen(argv[2],"r"); CHECK(list); char line[FS_PATH_BYTES]; unsigned files=0;
    while(fgets(line,sizeof(line),list)) {
        size_t n=strlen(line); CHECK(n>1 && line[n-1]=='\n'); line[n-1]=0;
        same(line); files++;
    }
    fclose(list); CHECK(files>=20);
    /* Each anchor entry is reached by both spellings and is the same object. */
    for(unsigned i=0;i<7;i++) {
        char a[80],b[80]; struct fat_entry x,y;
        snprintf(a,sizeof(a),"C:/System/%s",anchor[i]); snprintf(b,sizeof(b),"C:/CiukiOS/System/%s",anchor[i]);
        int ra=vfs_stat(&table,a,&x),rb=vfs_stat(&table,b,&y);
        CHECK(ra==rb && (ra==0 || ra==-FS_ENOENT));
        if(!ra) CHECK(x.first==y.first && x.parent==y.parent && x.index==y.index);
    }
    CHECK(!vfs_stat(&table,"C:/System/VMM.ELF",&e) && !vfs_stat(&table,"C:/System/Update/NATIVE.LAY",&e));
    vfs_table_destroy(&table);
    native_layout_release(&vfs); CHECK(!native_layout_active());
    CHECK(!vfs_detach(&vfs,2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk);
    printf("L4 native image: %u logical builder paths reach their placed files; anchor sealed shape PASS\n",files);
    return 0;
}
