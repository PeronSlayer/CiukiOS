/* Included by the existing AVI window/audio host harness, with its real
 * codec and GDI model. No downloaded media. */
#include "../../../apps/mplayer/media.h"
static uint32_t mp_avi_command(void *ctx,uint32_t id,uint32_t msg,uint32_t flags,void *p)
{
    (void)ctx;
    if(msg==MCI_OPEN){struct mci_open *o=p;const char *path=(void *)o->element;assert(!strncmp(path,"C:\\",3));o->element=(uintptr_t)(path+3);}
    return mciSendCommandA(id,msg,flags,(uintptr_t)p);
}
static void mp_avi_cases(void)
{
    setbuf(stdout,NULL);
    const char *files[]={"/mp-rle.avi","/mp-dib.avi","/mp-cvid.avi"};
    for(unsigned kind=0;kind<3;kind++){
        struct mp_session s={.command=mp_avi_command};
        struct mp_request q={.version=1,.serial=1,.operation=MP_OPEN,.kind=MP_AVI};
        strcpy(q.path,files[kind]);struct mp_reply r;mp_session_command(&s,&q,&r);
        if(r.error || r.length!=6)fprintf(stderr,"MP AVI open kind=%u error=%u length=%u\n",kind,r.error,r.length);
        assert(!r.error && r.length==6);
        q.operation=MP_SEEK;q.position=3;mp_session_command(&s,&q,&r);
        assert(!r.error && r.position==3 && r.milliseconds==200);
        struct mci_status where={.item=MCI_DGV_STATUS_HWND};
        assert(!mciSendCommandA(s.device,MCI_STATUS,MCI_STATUS_ITEM,(uintptr_t)&where));
        struct window *v=win(where.value);assert(v && v->w==4 && v->h==4);
        if(kind<2){
            uint32_t c=20+3*20;assert(v->pixels[0]==(c|c<<8|c<<16));
        }
        q.operation=MP_PLAY;q.position=0;q.end=5;oracle_begin();uint64_t audio_start=engine.rendered;mp_session_command(&s,&q,&r);assert(!r.error);
        for(unsigned step=0;step<50;step++){
            run(5);q.operation=MP_STATUS;mp_session_command(&s,&q,&r);assert(!r.error);
            /* Audible mixer clock is the media master's clock. Each displayed
             * frame must lie within one 15 fps frame of that clock. */
            uint32_t audio=engine.consumed>audio_start?(uint32_t)((engine.consumed-audio_start)*1000/engine.rate):0;
            int delta=(int)r.milliseconds+33-(int)audio;assert(delta>=-34 && delta<=34);
            assert(r.position<=5 && r.milliseconds==r.position*1000/15);
        }
        q.operation=MP_PAUSE;mp_session_command(&s,&q,&r);assert(!r.error && r.mode==MP_PAUSED);
        uint32_t paused=r.position;run(200);q.operation=MP_STATUS;mp_session_command(&s,&q,&r);assert(r.position==paused);
        q.operation=MP_PLAY;q.position=0;q.end=5;mp_session_command(&s,&q,&r);assert(!r.error);
        run(800);oracle_end("mp-audio.pcm");
        q.operation=MP_CLOSE;mp_session_command(&s,&q,&r);assert(!r.error);
        out("MPLAYER codec=%u frame_seek=3 pause=stable av_sync=bounded audio=exact\n",kind);
    }
    const char *bad[]={"/mp-bad-planes.avi","/mp-bad-width.avi","/mp-bad-height.avi","/mp-bad-frame.avi"};
    for(unsigned i=0;i<4;i++){
        struct mp_session s={.command=mp_avi_command};
        struct mp_request q={.version=1,.operation=MP_OPEN,.kind=MP_AVI};struct mp_reply r;
        strcpy(q.path,bad[i]);mp_session_command(&s,&q,&r);assert(r.error && !s.device);
    }
    fflush(stdout);
    puts("PASS Media Player generated MSRLE/DIB/Cinepak A/V and frame seek");
}
