#include "../win32/media/mci_host.h"
#include "../../../apps/mplayer/media.h"
void *mp_bank;unsigned mp_bank_bytes;
void mp_test_synth_close(void);
static uint32_t command(void *ctx,uint32_t id,uint32_t msg,uint32_t flags,void *p)
{
    (void)ctx;
    if(msg==MCI_OPEN){
        struct mci_open *o=p;const char *win=(void *)o->element;
        assert(!strncmp(win,"C:\\",3));
        o->element=(uintptr_t)(win+3);
    }
    return mciSendCommandA(id,msg,flags,(uintptr_t)p);
}
int main(int argc,char **argv)
{
    setbuf(stdout,NULL);
    assert(argc==2 && !hf_chdir(argv[1]));trace=tmpfile();assert(trace);
    FILE *f=fopen("authored.sf2","rb");assert(f);fseek(f,0,SEEK_END);mp_bank_bytes=(unsigned)ftell(f);rewind(f);
    mp_bank=malloc(mp_bank_bytes);assert(mp_bank && fread(mp_bank,1,mp_bank_bytes,f)==mp_bank_bytes);fclose(f);
    struct mp_session s={.command=command};
    for(unsigned rmi=0;rmi<2;rmi++){
        struct mp_request q={.version=1,.serial=1,.operation=MP_OPEN,.kind=MP_MIDI};
        strcpy(q.path,rmi?"/song.rmi":"/song.mid");struct mp_reply r;mp_session_command(&s,&q,&r);
        assert(!r.error && r.length==1000);
        q.operation=MP_PLAY;q.position=0;q.end=999;capture=malloc(4);assert(capture);capture_frames=capture_cap=0;
        mp_session_command(&s,&q,&r);assert(!r.error && r.mode==MP_PLAYING);
        for(unsigned i=0;i<30;i++){advance(5);mci_service_pass();}
        q.operation=MP_STATUS;mp_session_command(&s,&q,&r);assert(!r.error && r.position>=100 && r.position<=170);
        unsigned nonzero=0;for(size_t i=0;i<capture_frames*2;i++)nonzero+=capture[i]!=0;assert(nonzero>100);
        q.operation=MP_PAUSE;mp_session_command(&s,&q,&r);assert(!r.error && r.mode==MP_PAUSED);
        unsigned paused=r.position;advance(200);mci_service_pass();q.operation=MP_STATUS;mp_session_command(&s,&q,&r);assert(r.position==paused);
        q.operation=MP_SEEK;q.position=500;mp_session_command(&s,&q,&r);assert(!r.error && r.position==500 && r.mode==MP_STOPPED);
        q.operation=MP_PLAY;q.position=500;mp_session_command(&s,&q,&r);assert(!r.error);
        advance(80);mci_service_pass();q.operation=MP_STOP;mp_session_command(&s,&q,&r);assert(!r.error);
        q.operation=MP_CLOSE;mp_session_command(&s,&q,&r);assert(!r.error && !s.device);
        for(unsigned i=0;i<10;i++){advance(5);mci_service_pass();}
        free(capture);capture=0;
    }
    wa_close(&engine);mp_test_synth_close();free(mp_bank);fclose(trace);
    assert(live_allocations==0 && hf_open_handles()==0);
    puts("PASS generated SMF/RMID actual SoundFont PCM, pause position and seek");
}
