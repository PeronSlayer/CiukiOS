/* SPDX-License-Identifier: MIT */
#include "replay_base.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>

void *__real_calloc(size_t,size_t);
void *__wrap_calloc(size_t count,size_t bytes)
{
    if (getenv("ICONS_FAIL_MAILBOX")) return NULL;
    return __real_calloc(count,bytes);
}

static unsigned descriptors(void)
{
    unsigned count=0;
    for (int fd=0;fd<256;fd++) if (fcntl(fd,F_GETFD)>=0) count++;
    return count;
}

static uint32_t hash(const struct du_icon *icon)
{
    uint32_t h=0x811c9dc5u;
    for (unsigned i=0;i<icon->size*icon->size;i++) {
        uint32_t p=icon->argb[i];
        const uint8_t b[4]={p>>16,p>>8,p,p>>24};
        for (unsigned j=0;j<4;j++) h=(h^b[j])*0x01000193u;
    }
    return h;
}
int main(int argc,char **argv)
{
    assert(argc==3 || argc==4);
    unsigned initial_descriptors=descriptors();
    if (argc==4) assert(!du_icon_paths(DU_ICON_STORE_PATH,DU_ICON_PORTRAIT_PATH));
    unsigned size=(unsigned)strtoul(argv[2],NULL,10);
    const struct du_icon *icon=du_icon(argv[1],size); assert(icon);
    printf("%08x\n",hash(icon));
    struct du_icon_stats before,after;
    du_icon_snapshot(&before);
    for (unsigned i=0;i<100;i++) assert(du_icon(argv[1],size)==icon);
    du_icon_snapshot(&after); assert(!memcmp(&before,&after,sizeof(before)));
    if (getenv("ICONS_MAILBOX_FAILURE")) {
        assert(!setenv("ICONS_FAIL_MAILBOX","1",1));
        assert(du_icons_async_start(NULL,NULL)==-ENOMEM);
        assert(!unsetenv("ICONS_FAIL_MAILBOX"));
        assert(du_icon(argv[1],size)==icon);
        /* Atlas metadata alone does not publish an unloaded entry. */
        assert(!du_icon("folder",size==16 ? 22 : 16));
        assert(!du_icon("not-an-icon",size));
        du_icon_snapshot(&after); assert(!memcmp(&before,&after,sizeof(before)));
        du_icons_async_stop();
        puts("PASS fx-uiperf round 5 mailbox failure: warmed pixels retained, unchecked entries hidden, no I/O");
        return 0;
    }
    assert(du_icon_paths(DU_ICON_STORE_PATH,NULL)==-1);
    printf("reads=%llu bytes=%llu portrait=%llu decoded=%u heap=%u fds=%u\n",
        (unsigned long long)before.read_requests,(unsigned long long)before.store_bytes,
        (unsigned long long)before.portrait_bytes,before.decoded,before.heap_bytes,descriptors()-initial_descriptors);
    if (getenv("ICONS_NEXT_HIT")) {
        /* A cold miss retains only metadata; the later hit loads pixels once. */
        if (getenv("ICONS_REMOVE_ATLAS")) assert(!unlink(DU_ICON_STARTUP_PATH));
        const struct du_icon *next=du_icon("ciuki",16); assert(next);
        du_icon_snapshot(&after);
        printf("next=%08x reads=%llu bytes=%llu portrait=%llu decoded=%u heap=%u\n",hash(next),
            (unsigned long long)after.read_requests,(unsigned long long)after.store_bytes,
            (unsigned long long)after.portrait_bytes,after.decoded,after.heap_bytes);
    }
    return 0;
}
