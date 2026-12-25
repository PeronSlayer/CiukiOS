/* SPDX-License-Identifier: MIT */
#include "fake.h"
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <signal.h>
struct fake_fd { int live, mapped, retained; struct ciuki_surface_info info; uint32_t *pixels; };
static struct fake_fd fds[FAKE_FDS];
unsigned fake_closed, fake_unmapped, fake_sent, fake_presents;
int fake_block, fake_fail_map, fake_fail_present;
int fake_closed_peer;
struct ciuki_message fake_messages[2048];
uint32_t fake_send_flags[2048];
unsigned fake_notify_sends, fake_request_sends; /* fx-nsresponsive round 4 */
int fake_destinations[2048];
struct ciuki_rect fake_rects[64];
int fake_present_surfaces[64];
void fake_reset(void)
{
    for (int i=0; i<FAKE_FDS; i++) { assert(!fds[i].live && !fds[i].mapped && !fds[i].retained); free(fds[i].pixels); }
    memset(fds,0,sizeof(fds));
    fake_closed=fake_unmapped=fake_sent=fake_presents=0;
    fake_block=fake_fail_map=fake_fail_present=0;
    fake_closed_peer=-1;
}
void fake_channel(int fd) { assert(!fds[fd].live); fds[fd].live=1; }
void fake_surface(int fd, uint32_t w, uint32_t h, uint32_t colour)
{
    assert(!fds[fd].live && !fds[fd].mapped && !fds[fd].retained);
    free(fds[fd].pixels);
    fake_channel(fd);
    fds[fd].info=(struct ciuki_surface_info){24,w,h,w*4,1,(w*h*4+4095)&~4095u};
    fds[fd].pixels=calloc(1,fds[fd].info.allocation_bytes);
    assert(fds[fd].pixels);
    for (unsigned i=0; i<w*h; i++) fds[fd].pixels[i]=colour;
}
/* fx-15b: a descriptor neither open nor mapped, which a long scenario may reuse. */
int fake_fd_free(int fd) { return fd>=0 && fd<FAKE_FDS && !fds[fd].live && !fds[fd].mapped && !fds[fd].retained; }
unsigned fake_live(void)
{
    unsigned n=0; for (int i=0; i<FAKE_FDS; i++) n+=(unsigned)fds[i].live+(unsigned)fds[i].mapped+(unsigned)fds[i].retained;
    return n;
}
static int fake_send(int fd, const struct ciuki_message *m, uint32_t flags)
{
    assert((flags & DONTWAIT) && !(flags & ~(DONTWAIT | CIUKI_CHANNEL_FOCUS | CIUKI_CHANNEL_UNFOCUS | CIUKI_CHANNEL_INPUT |
                                              CIUKI_CHANNEL_NOTIFY)));
    /* fx-nsresponsive round 4: every desktop send is a notification except
     * the four that await the program's answer (client.c desk_awaits_answer),
     * so the compositor's poll lends its level only for those. */
    {
        unsigned op = m->length >= 2 ? m->data[1] : 0;
        int request = op == DESK_QUERY_END_SESSION || op == DESK_END_SESSION || op == DESK_POWER_EVENT || op == DESK_CLOSE_REQUEST;
        assert(!!(flags & CIUKI_CHANNEL_NOTIFY) == !request);
        fake_notify_sends += !request; fake_request_sends += request;
    }
    if (fd==fake_closed_peer) { raise(SIGPIPE); errno=EPIPE; return -1; }
    if (!fds[fd].live) { errno=EPIPE; return -1; }
    if (fake_block) { errno=EAGAIN; return -1; }
    assert(fake_sent<2048 && !m->sender_pid);
    /* G18: the sole server attachment is a transferred immutable drop
     * snapshot. Delivery is recorded; the fake receiver does not read it. */
    assert(!m->fd_count || (m->fd_count==1 && m->data[0]==DESK_V3_VERSION && m->data[1]==DESK_DROP_FILES));
    if (m->fd_count) assert(m->fds[0]>=0 && m->fds[0]<FAKE_FDS && fds[m->fds[0]].live && fds[m->fds[0]].pixels);
    struct desk_packet p; assert(desk_parse(m,0,NULL,&p));
    fake_send_flags[fake_sent]=flags;
    fake_destinations[fake_sent]=fd; fake_messages[fake_sent++]=*m; return 0;
}
static int info(int fd, struct ciuki_surface_info *s)
{
    if (fd<0 || fd>=FAKE_FDS || !fds[fd].pixels || !fds[fd].live) { errno=EBADF; return -1; }
    *s=fds[fd].info; return 0;
}
int desk_trace_surface_dup(int fd)
{
    assert(fd>=0 && fd<FAKE_FDS && fds[fd].live);
    __atomic_add_fetch(&fds[fd].retained,1,__ATOMIC_RELAXED);
    return FAKE_FDS+fd;
}
static void *map(int fd, int prot)
{
    int retained=fd>=FAKE_FDS;
    if (retained) fd-=FAKE_FDS;
    assert(prot==PROT_READ);
    if (fake_fail_map) { errno=ENOMEM; return MAP_FAILED; }
    assert((fds[fd].live || retained) && fds[fd].pixels); __atomic_add_fetch(&fds[fd].mapped,1,__ATOMIC_RELAXED); return fds[fd].pixels;
}
static int unmap(void *p, size_t n)
{
    for (int fd=0; fd<FAKE_FDS; fd++) if (fds[fd].pixels==p) {
        assert(n==fds[fd].info.allocation_bytes);
        assert(__atomic_fetch_sub(&fds[fd].mapped,1,__ATOMIC_RELAXED)>0);
        __atomic_add_fetch(&fake_unmapped,1,__ATOMIC_RELAXED); return 0;
    }
    assert(0); return -1;
}
static int close_fd(int fd)
{
    if (fd>=FAKE_FDS) {
        fd-=FAKE_FDS; assert(fd<FAKE_FDS);
        assert(__atomic_fetch_sub(&fds[fd].retained,1,__ATOMIC_RELAXED)>0); return 0;
    }
    assert(fd>=0 && fd<FAKE_FDS && fds[fd].live); fds[fd].live=0; fake_closed++; return 0;
}
extern void fslife_desktop_frame(void) __attribute__((weak));
static int present(int display, int surface, const struct ciuki_rect *r)
{
    (void)display;
    if (fake_fail_present) { errno=EINTR; return -1; }
    if(fslife_desktop_frame)fslife_desktop_frame();
    assert(fake_presents<64); fake_present_surfaces[fake_presents]=surface; fake_rects[fake_presents++]=*r; return 0;
}
const struct desk_ops fake_ops={fake_send,info,map,unmap,close_fd,present};

/* Host shell discovery has no VM; fixtures can override this query. */
__attribute__((weak)) int ciuki_dosvm(uint32_t op,struct ciuki_dosvm_command *c)
{
    if(op==CIUKI_DOSVM_GAME_QUERY){c->state=1;return 0;}
    errno=ENOSYS;return -1;
}
/* fx-aboutui's About facts call the device inventory; the desktop replay has
 * none (weak: a test with its own inventory keeps it). */
__attribute__((weak)) int ciuki_devices(struct ciuki_devices_info *out) { (void)out; errno=ENOSYS; return -1; }
