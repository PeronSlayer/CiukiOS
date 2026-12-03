/* SPDX-License-Identifier: MIT. Real POSIX input, fake native output with faults. */
#include "../desktop/fake_vfs.h"
#include "../../../apps/files/zip.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int emit(void *ctx,const struct fm_shell_item *item)
{
    (void)ctx; printf("ITEM %u %s\n",item->folder,item->name); return 0;
}
static uint64_t streamed;
static int fail_buffer, output_error;
void *__real_malloc(size_t);
void *__wrap_malloc(size_t size)
{
    if (fail_buffer && size==65536) { fail_buffer=0; return NULL; }
    return __real_malloc(size);
}
static int failing_write(void *ctx,int fd,const void *bytes,unsigned len)
{ (void)ctx; (void)fd; (void)bytes; (void)len; return -output_error; }
static int discard_write(void *ctx,int fd,const void *bytes,unsigned len)
{
    (void)ctx; (void)fd; static const unsigned char zeros[FM_CHUNK];
    assert(len<=sizeof(zeros) && !memcmp(bytes,zeros,len)); streamed+=len;
    return (int)len;
}
int main(int argc,char **argv)
{
    assert(argc>=2); fake_reset();
    char location[FM_PATH]; assert(!files_zip_location(location,argv[1]));
    if (argc>2 && !strncmp(argv[2],"list=",5)) {
        size_t used=strlen(location); assert(strlen(argv[2]+5)<FM_PATH-used);
        strcpy(location+used,argv[2]+5);
        int error=files_zip_list(location,emit,NULL); printf("LIST %d\n",error); return 0;
    }
    int error=files_zip_list(location,emit,NULL); printf("LIST %d\n",error);
    if (argc>2) {
        if (!strcmp(argv[2],"exists")) { assert(fake_create("/stage",FM_DIR)>=0); assert(fake_file("/stage/keep",3,1)>=0); }
        else if (!strcmp(argv[2],"short")) fake_short_io=1;
        else if (!strncmp(argv[2],"fault=",6)) fake_countdown=atoi(argv[2]+6);
        struct fm_vfs output=fake_vfs;
        if (!strcmp(argv[2],"large")) output.write=discard_write;
        if (!strcmp(argv[2],"memfail")) fail_buffer=1;
        if (!strcmp(argv[2],"nospace")) { output_error=ENOSPC; output.write=failing_write; }
        if (!strcmp(argv[2],"filebig")) { output_error=EFBIG; output.write=failing_write; }
        error=files_zip_extract(&output,argv[1],"/stage");
        if (!strcmp(argv[2],"large")) printf("STREAMED %llu\n",(unsigned long long)streamed); printf("EXTRACT %d\n",error);
        for (unsigned i=0;i<FAKE_NODES;i++) if (fake_nodes[i].live) {
            struct fake_node *n=&fake_nodes[i];
            printf("NODE %u %s ",n->meta.type,n->path);
            if (n->meta.type==FM_FILE) for (uint64_t k=0;k<n->meta.size;k++) printf("%02x",n->data[k]);
            puts("");
        }
    }
    fake_assert_clean(); return 0;
}
