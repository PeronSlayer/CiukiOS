/* Shared MCI client, no parsers or synthesizers. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "media.h"
#include "../../sdk/win32/audio/mci.h"
static uint32_t call(struct mp_session *s,uint32_t msg,uint32_t flags,void *p)
{ return s->command(s->context,s->device,msg,flags,p)&65535; }
static uint32_t status(struct mp_session *s,uint32_t item,uint32_t flags,uint32_t track,uint32_t *out)
{
    struct mci_status p={.item=item,.track=track};uint32_t e=call(s,MCI_STATUS,MCI_STATUS_ITEM|flags,&p);
    if(!e)*out=(uint32_t)p.value;return e;
}
static uint32_t mp_milliseconds(uint32_t frame,uint32_t fps)
{
    uint64_t value=(uint64_t)frame*1000000,rem=0,result=0;
    for(int bit=63;bit>=0;bit--){rem=rem*2+((value>>bit)&1);result<<=1;if(rem>=fps){rem-=fps;result|=1;}}
    return result>0xffffffffu?0xffffffffu:(uint32_t)result;
}
void mp_session_command(struct mp_session *s,const struct mp_request *q,struct mp_reply *r)
{
    *r=(struct mp_reply){.version=1,.serial=q->serial,.kind=s->kind};
    if(q->version!=1 || q->reserved[0] || q->reserved[1] || q->operation<MP_OPEN || q->operation>MP_TRACK){r->error=MCIERR_BAD_CONSTANT;return;}
    uint32_t e=0;
    if(q->operation==MP_OPEN){
        if(q->kind>MP_CD || q->path[MP_PATH-1] || (q->kind!=MP_CD && q->path[0]!='/')){r->error=MCIERR_PARAM_OVERFLOW;return;}
        if(s->device){e=call(s,MCI_CLOSE,0,0);if(e){r->error=e;return;}s->device=0;}
        r->old_closed=1;
        const char *types[]={"waveaudio","sequencer","avivideo","cdaudio"};
        char windows[MP_PATH+4];unsigned n=0;const char *path=q->path;
        windows[n++]='C';windows[n++]=':';
        if(path[0]=='/' && path[1]=='m' && path[2]=='n' && path[3]=='t' && path[4]=='/' &&
           path[5]>='a' && path[5]<='z' && path[6]=='/') {windows[0]=(char)(path[5]-'a'+'A');path+=6;}
        for(;*path;path++)windows[n++]=*path=='/'?'\\':*path;
        windows[n]=0;
        struct mci_open p={.type=(uintptr_t)types[q->kind],.element=(uintptr_t)windows};
        e=call(s,MCI_OPEN,MCI_OPEN_TYPE|(q->kind==MP_CD?0:MCI_OPEN_ELEMENT),&p);
        if(!e){
            s->device=p.device;s->kind=q->kind;s->has_video=0;
            if(q->kind==MP_AVI){struct mci_caps c={.item=MCI_GETDEVCAPS_HAS_VIDEO};
                e=call(s,MCI_GETDEVCAPS,MCI_GETDEVCAPS_ITEM,&c);if(!e)s->has_video=!!c.value;}
            struct mci_set f={.time_format=s->has_video?MCI_FORMAT_FRAMES:MCI_FORMAT_MILLISECONDS};
            if(!e)e=call(s,MCI_SET,MCI_SET_TIME_FORMAT,&f);
            if(e){call(s,MCI_CLOSE,0,0);s->device=0;}
        }
    }else if(!s->device)e=MCIERR_INVALID_DEVICE_ID;
    else switch(q->operation){
    case MP_PLAY:{struct mci_play p={.from=q->position,.to=q->end};e=call(s,MCI_PLAY,MCI_FROM|MCI_TO,&p);break;}
    case MP_PAUSE:e=call(s,MCI_PAUSE,0,0);break;
    case MP_STOP:e=call(s,MCI_STOP,0,0);break;
    case MP_TRACK:
    case MP_SEEK:{
        struct mci_seek p={.to=q->position};
        if(q->operation==MP_TRACK)e=status(s,MCI_STATUS_POSITION,MCI_TRACK,q->position,&p.to);
        if(!e)e=call(s,MCI_SEEK,MCI_TO,&p);break;
    }
    case MP_CLOSE:e=call(s,MCI_CLOSE,0,0);if(!e)s->device=0;break;
    default:break;
    }
    r->kind=s->kind;r->has_video=s->has_video;r->error=e;
    if(!s->device)return;
    uint32_t mode=0;
    if(!e)e=status(s,MCI_STATUS_MODE,0,0,&mode);
    r->mode=mode==MCI_MODE_PLAY?MP_PLAYING:mode==MCI_MODE_PAUSE?MP_PAUSED:MP_STOPPED;
    if(!e)e=status(s,MCI_STATUS_LENGTH,0,0,&r->length);
    if(!e)e=status(s,MCI_STATUS_POSITION,0,0,&r->position);
    if(!e && s->kind==MP_CD){e=status(s,MCI_STATUS_POSITION,MCI_STATUS_START,0,&r->start);r->length+=r->start;}
    if(!e && r->length>0x7fffffffu)e=MCIERR_OUTOFRANGE;
    if(!e)e=status(s,MCI_STATUS_NUMBER_OF_TRACKS,0,0,&r->tracks);
    if(s->kind==MP_CD && !e)e=status(s,MCI_STATUS_CURRENT_TRACK,0,0,&r->track);
    r->milliseconds=r->position;
    if(s->has_video){
        uint32_t fps=0;
        if(!status(s,MCI_DGV_STATUS_FRAME_RATE,0,0,&fps) && fps)
            r->milliseconds=mp_milliseconds(r->position,fps);
    }
    r->error=e;
}
