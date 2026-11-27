#include "../win32/media/mci_host.h"
#include "../win32/media/cd_model.h"
#include "../../../apps/mplayer/media.h"
static unsigned refuse_close,refuse_open;
static uint32_t command(void *ctx,uint32_t id,uint32_t msg,uint32_t flags,void *p)
{(void)ctx;if((msg==MCI_CLOSE && refuse_close) || (msg==MCI_OPEN && refuse_open))return MCIERR_DEVICE_NOT_READY;return mciSendCommandA(id,msg,flags,(uintptr_t)p);}
int main(int argc,char **argv)
{
    setbuf(stdout,NULL);assert(argc==2 && !hf_chdir(argv[1]));trace=tmpfile();assert(trace);cd_load("audio");
    struct mp_session s={.command=command};struct mp_reply r;
    struct mp_request q={.version=1,.operation=MP_OPEN,.kind=MP_CD};
    mp_session_command(&s,&q,&r);assert(!r.error && r.old_closed && r.start==2000 && r.tracks==2 && r.position==r.start && r.length>r.start);
    uint32_t original=s.device;refuse_close=1;mp_session_command(&s,&q,&r);assert(r.error && !r.old_closed && s.device==original);
    refuse_close=0;refuse_open=1;mp_session_command(&s,&q,&r);assert(r.error && r.old_closed && !s.device);
    refuse_open=0;mp_session_command(&s,&q,&r);assert(!r.error && r.old_closed && s.device);
    q.operation=MP_TRACK;q.position=2;mp_session_command(&s,&q,&r);assert(!r.error && r.track==2);
    q.operation=MP_PLAY;q.position=r.position;q.end=r.length;mp_session_command(&s,&q,&r);assert(!r.error && r.mode==MP_PLAYING);
    cd_tick();q.operation=MP_PAUSE;mp_session_command(&s,&q,&r);assert(!r.error && r.mode==MP_PAUSED);
    q.operation=MP_CLOSE;mp_session_command(&s,&q,&r);assert(!r.error);cd_tick();
    cd_model.present=0;q.operation=MP_OPEN;mp_session_command(&s,&q,&r);
    if(!r.error){q.operation=MP_PLAY;mp_session_command(&s,&q,&r);assert(r.error);q.operation=MP_CLOSE;mp_session_command(&s,&q,&r);}
    if(s.device){q.operation=MP_CLOSE;mp_session_command(&s,&q,&r);}
    cd_tick();cd_destroy();wa_close(&engine);fclose(trace);assert(!live_allocations && !cd_model.handles);
    puts("PASS CD session absolute start, track scale, pause and absent media");
}
