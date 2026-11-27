/* SPDX-License-Identifier: MIT
 * Actual WordPad activation and toolkit tx ownership, with only the native
 * channel boundary modeled. A delivered object belongs to desktop/MPlayer. */
#include <signal.h>
#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include "../../../apps/libdeskui/deskui.h"
/* Restore the host signal-handler types after loading native ABI constants. */
#undef SIG_IGN
#undef SIG_ERR
#define SIG_IGN ((void (*)(int))1)
#define SIG_ERR ((void (*)(int))-1)
#include "../../../apps/libdeskui/client.c"
#define main wordpad_process_main
#include "../../../apps/wordpad/main.c"
#undef main
#include <assert.h>
static int blocked;
static unsigned sent;
static struct ciuki_message delivered[16];
int ciuki_channel_send(int channel,const struct ciuki_message *q,uint32_t flags)
{
    assert(channel==9 && flags==DONTWAIT);
    if(blocked){errno=EAGAIN;return -1;}
    assert(sent<16);delivered[sent++]=*q;return 0;
}
static unsigned stage_count(const struct pad_main *m)
{
    unsigned n=0;for(const struct media_stage *s=m->media_stages;s;s=s->next)n++;
    return n;
}
static void new_host(struct pad_main *m)
{
    memset(m,0,sizeof(*m));m->window.channel=9;blocked=1;sent=0;
}
int main(void)
{
    static struct pad_main m;
    const uint8_t wave[]={'R','I','F','F',4,0,0,0,'W','A','V','E'};
    void *object=NULL;uint32_t bytes=0;
    assert(!du_media_pack(0,0,1,0,"independent.wav",wave,sizeof(wave),&object,&bytes));
    /* Blocked send: both ordinary and forced teardown retire only locally
     * owned files, with no launched child capable of reading them. */
    for(unsigned forced=0;forced<2;forced++){
        new_host(&m);assert(!host_activate_media(&m,object,bytes));
        assert(stage_count(&m)==1 && m.window.count==1);
        char path[DESK_ARG_MAX+1];strcpy(path,m.media_stages->path);
        assert(!flush(&m.window) && !sent && m.window.count==1);
        assert(!access(path,F_OK));m.window.closed=(int)forced;
        media_stages_cleanup(&m,1);assert(!m.media_stages && access(path,F_OK)<0 && errno==ENOENT);
    }
    /* Real toolkit flush confirms transfer. Either teardown must leave the
     * child's stage intact; idle also releases the success bookkeeping node. */
    for(unsigned forced=0;forced<2;forced++){
        new_host(&m);assert(!host_activate_media(&m,object,bytes));
        char path[DESK_ARG_MAX+1];strcpy(path,m.media_stages->path);uint32_t serial=m.media_stages->serial;
        blocked=0;assert(!flush(&m.window) && sent==1 && !m.window.count);
        struct desk_packet packet;assert(desk_parse(&delivered[0],1,NULL,&packet));
        assert(packet.opcode==DESK_LAUNCH && packet.serial==serial && !strcmp(packet.title,"mplayer"));
        assert(!strncmp(packet.argument,"--embedded=",11) && !strcmp(packet.argument+11,path));
        m.window.closed=(int)forced;media_stages_cleanup(&m,1);
        assert(!m.media_stages && !access(path,F_OK));
        void *copied=NULL;uint32_t copied_bytes=0;
        assert(!du_media_read(path,&copied,&copied_bytes) && copied_bytes==bytes && !memcmp(copied,object,bytes));
        free(copied);assert(!unlink(path)); /* the successful child's consume */
    }
    new_host(&m);
    for(unsigned turn=0;turn<64;turn++){
        assert(!host_activate_media(&m,object,bytes) && stage_count(&m)==1);
        char path[DESK_ARG_MAX+1];strcpy(path,m.media_stages->path);
        blocked=0;sent=0;assert(!flush(&m.window));media_stages_cleanup(&m,0);
        assert(!m.media_stages && !access(path,F_OK));assert(!unlink(path));
    }
    /* The bound is the existing transport capacity, including wraparound.
     * A seventeenth activation cannot allocate an untracked orphan stage. */
    new_host(&m);m.window.head=13;char paths[16][DESK_ARG_MAX+1];
    for(unsigned i=0;i<16;i++){
        assert(!host_activate_media(&m,object,bytes));strcpy(paths[i],m.media_stages->path);
        assert(stage_count(&m)==i+1 && m.window.count==i+1);
    }
    assert(host_activate_media(&m,object,bytes)==-EAGAIN && stage_count(&m)==16);
    media_stages_cleanup(&m,1);assert(!m.media_stages);
    for(unsigned i=0;i<16;i++)assert(access(paths[i],F_OK)<0 && errno==ENOENT);
    free(object);
    puts("PASS WordPad media staging: actual activation/flush, blocked and delivered close ownership, source-independent bytes, bounded idle cleanup");
    return 0;
}
