/* fx-isosata: exercise the real SDK raw-node name builder.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <libdisk.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>

const struct disk_backend *disk_native_backend(void);
static char opened[32];
static int open_flags;
static unsigned opens;
int capture_open(const char *path, int flags, ...)
{
    snprintf(opened,sizeof(opened),"%s",path);
    open_flags=flags;opens++;return 42;
}
int ciuki_devctl(int fd,uint32_t op,void *record,uint32_t bytes)
{ (void)fd;(void)op;(void)record;(void)bytes;return 0; }
int ciuki_getentropy_wait(void *p,size_t n) { memset(p,0,n);return 0; }
int main(void)
{
    const struct disk_backend *b=disk_native_backend();
    for(unsigned d=0;d<DISK_SLOTS;d++)for(unsigned write=0;write<2;write++) {
        char expected[32];snprintf(expected,sizeof(expected),"/dev/ata%u",d);
        assert(b->open(NULL,d,write)==42 && !strcmp(opened,expected));
        assert((open_flags&O_ACCMODE)==(write ? O_RDWR : O_RDONLY));
        assert(open_flags&O_CLOEXEC);
    }
    unsigned before=opens;
    assert(b->open(NULL,DISK_SLOTS,true)==-ENXIO && opens==before);
    puts("PASS libdisk native names: ata0..ata15, access modes, out-of-range refused before open");
}
