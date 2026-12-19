/* fx-win16beta: the Windows 3.x communications functions of USER (200-215, 245), ported from Wine 10.0
 * dlls/user.exe16/comm.c (OpenComm16 ... EnableCommNotification16; read only, the logic re-expressed here) onto
 * the CiukiOS KERNEL32 serial calls (sdk/win32/kernel32/comm.c). Wine keeps its own receive and transmit rings
 * filled by overlapped ReadFileEx/WriteFileEx completions; the COM driver here keeps those queues itself, so
 * ReadComm reads what the driver holds (read timeouts MAXDWORD/0/0: return at once), WriteComm writes through
 * it, and a native notifier thread per COM port waits in WaitCommEvent to record the events of the 16-bit event
 * word and to post WM_COMMNOTIFY (Windows 3.1 SDK: EnableCommNotification, SetCommEventMask, GetCommEventMask;
 * Microsoft KB Q101417 for the modem status byte at offset 35 of the event block).
 * Deviations, all measured against the Windows 3.1 SDK or Wine:
 *  - CN_RECEIVE is posted when the input queue reaches cbWriteNotify after a read re-armed it, as Wine does; the
 *    Windows 3.1 driver also posts it when fewer bytes sit for a while (a timeout Wine does not have either).
 *  - CN_TRANSMIT is posted when the output queue is below cbOutQueue after a write, or when it empties
 *    (EV_TXEMPTY is the only transmit event the driver reports).
 *  - XON/XOFF, hardware handshaking and 1.5 stop bits are refused by the COM driver ABI v1 (KERNEL32 SetCommState
 *    answers ERROR_NOT_SUPPORTED); SetCommState answers IE_DEFAULT for them instead of claiming them.
 *  - EV_PERR, EV_RX80FULL, EV_EVENT1 and EV_EVENT2 are never raised: the driver reports none of them.
 *  - In the break state (SetCommBreak) ReadComm, WriteComm, TransmitCommChar and UngetCommChar answer -1 with
 *    CE_MODE in the error word; Wine stores IE_HARDWARE (-10) there, which is no CE_* value.
 * SPDX-License-Identifier: MIT */
#include "internal.h"

#define NATIVE(dll,symbol,ret,params) \
    uintptr_t address=c->ops.resolve(c->opaque,dll,symbol); \
    if(!address)return w16ui_fail(c,127,"win16-native-export-missing"); \
    typedef ret (W32API *function) params; function call=(function)address

enum { PORTS=18, LPT_FLAG=0x80, EVENT_BLOCK=40, MSR_OFFSET=35, WM_COMMNOTIFY=0x44,
       CN_RECEIVE=1, CN_TRANSMIT=2, CN_EVENT=4, CE_IOE=0x400, CE_MODE=0x8000,
       IE_BADID=-1, IE_NOPEN=-3, IE_DEFAULT=-5, IE_HARDWARE=-10, IE_BYTESIZE=-11, IE_BAUDRATE=-12,
       EVENTS_ALL=0x1ff };   /* EV_RXCHAR .. EV_RING: the events the driver reports */

typedef int (W32API *clear_fn)(uintptr_t,uint32_t *,uint32_t *);
typedef int (W32API *wait_fn)(uintptr_t,uint32_t *,void *);
typedef int (W32API *post_fn)(uintptr_t,unsigned,uintptr_t,intptr_t);
struct port {
    struct w16ui *ui;
    uintptr_t handle,thread;
    uint8_t used,lpt,suspended,evtchar,saved_valid,saved[25];
    int16_t unget;
    uint16_t error,event_mask,event_block;
    uint32_t event_far,rx_seen,tx_seen,modem_seen;
    /* written by the notifier thread, read with __atomic by the bridge (and the other way for the settings) */
    uintptr_t window;
    int16_t notify_read,notify_write;
    uint32_t pending_errors,native_events;
    uint8_t receive_armed,transmit_armed,stop;
    clear_fn clear;wait_fn wait;post_fn post;
};
static struct port ports[PORTS];
static unsigned event_words;   /* ports with a 16-bit event block, for the pre-call poll */

static struct port *port_of(struct w16ui *c,uint16_t cid,unsigned *index) {
    unsigned i=cid&LPT_FLAG?9u+(cid&0x7fu):cid;
    if((cid&0x7fu)>=9u || i>=PORTS || !ports[i].used || ports[i].ui!=c)return 0;
    if(index)*index=i;
    return &ports[i];
}
static uint16_t cid_of(const struct port *p){unsigned i=(unsigned)(p-ports);return (uint16_t)(i>=9?((i-9u)|LPT_FLAG):i);}

/* ------------------------------------------------------------------ the notifier thread */
/* It never touches 16-bit state: it records the driver's events and errors for the bridge and posts
 * WM_COMMNOTIFY with the natives resolved before it started. SetCommMask(handle, 0) ends its wait. */
static uint32_t W32API notifier(void *parameter) {
    struct port *p=parameter;
    for(;;) {
        uint32_t events=0;
        if(!p->wait(p->handle,&events,0) || __atomic_load_n(&p->stop,__ATOMIC_ACQUIRE))break;
        if(!events)continue;
        uint32_t errors=0,stat[3]={0};
        if(p->clear(p->handle,&errors,stat) && errors)__atomic_fetch_or(&p->pending_errors,errors,__ATOMIC_ACQ_REL);
        __atomic_fetch_or(&p->native_events,events,__ATOMIC_ACQ_REL);
        uintptr_t window=__atomic_load_n(&p->window,__ATOMIC_ACQUIRE);
        if(!window)continue;
        unsigned flags=0;
        if(events&__atomic_load_n(&p->event_mask,__ATOMIC_ACQUIRE))flags|=CN_EVENT;
        int16_t want=__atomic_load_n(&p->notify_read,__ATOMIC_ACQUIRE),room=__atomic_load_n(&p->notify_write,__ATOMIC_ACQUIRE);
        if(want>0 && stat[1]>=(uint32_t)want && __atomic_exchange_n(&p->receive_armed,0,__ATOMIC_ACQ_REL))flags|=CN_RECEIVE;
        if(room>0 && stat[2]<(uint32_t)room && __atomic_exchange_n(&p->transmit_armed,0,__ATOMIC_ACQ_REL))flags|=CN_TRANSMIT;
        if(flags)p->post(window,WM_COMMNOTIFY,cid_of(p),(intptr_t)flags);
    }
    return 0;
}
static void stop_notifier(struct w16ui *c,struct port *p) {
    if(!p->thread)return;
    __atomic_store_n(&p->stop,1,__ATOMIC_RELEASE);
    uintptr_t mask=c->ops.resolve(c->opaque,"kernel32.dll","SetCommMask"),wait=c->ops.resolve(c->opaque,"kernel32.dll","WaitForSingleObject"),
              close=c->ops.resolve(c->opaque,"kernel32.dll","CloseHandle");
    if(mask)((int (W32API *)(uintptr_t,uint32_t))mask)(p->handle,0);
    if(wait)((uint32_t (W32API *)(uintptr_t,uint32_t))wait)(p->thread,5000);
    if(close)((int (W32API *)(uintptr_t))close)(p->thread);
    p->thread=0;
}
static int start_notifier(struct w16ui *c,struct port *p) {
    p->clear=(clear_fn)c->ops.resolve(c->opaque,"kernel32.dll","ClearCommError");
    p->wait=(wait_fn)c->ops.resolve(c->opaque,"kernel32.dll","WaitCommEvent");
    p->post=(post_fn)c->ops.resolve(c->opaque,"user32.dll","PostMessageA");
    if(!p->clear || !p->wait || !p->post)return w16ui_fail(c,127,"win16-native-export-missing");
    {NATIVE("kernel32.dll","SetCommMask",int,(uintptr_t,uint32_t));if(!call(p->handle,EVENTS_ALL))return 1;}   /* no events: no thread */
    p->stop=0;p->receive_armed=1;p->transmit_armed=0;
    NATIVE("kernel32.dll","CreateThread",uintptr_t,(void *,uint32_t,uint32_t (W32API *)(void *),void *,uint32_t,uint32_t *));
    uint32_t id;p->thread=call(0,0,notifier,p,0,&id);
    return 1;
}

/* ------------------------------------------------------------------ the 16-bit event word */
static int fold(struct w16ui *c,struct port *p) {
    if(p->lpt)return 1;
    uint32_t events=__atomic_exchange_n(&p->native_events,0,__ATOMIC_ACQ_REL),modem=0;
    if(!p->thread) {   /* no notifier: the queues and lines now against the last look */
        uint32_t errors=0,stat[3]={0};
        NATIVE("kernel32.dll","ClearCommError",int,(uintptr_t,uint32_t *,uint32_t *));
        if(call(p->handle,&errors,stat)) {
            if(stat[1]>p->rx_seen)events|=0x001;            /* EV_RXCHAR */
            if(!stat[2] && p->tx_seen)events|=0x004;         /* EV_TXEMPTY */
            p->rx_seen=stat[1];p->tx_seen=stat[2];
            if(errors){p->error|=(uint16_t)errors;events|=errors&0x10u?0x040u:0x080u;}   /* EV_BREAK, EV_ERR */
        }
    }
    {NATIVE("kernel32.dll","GetCommModemStatus",int,(uintptr_t,uint32_t *));if(!call(p->handle,&modem))modem=p->modem_seen;}
    if(!p->thread) {
        uint32_t changed=(modem^p->modem_seen)&0xf0u;
        events|=(changed&0x10u?0x008u:0)|(changed&0x20u?0x010u:0)|(changed&0x80u?0x020u:0)|(changed&modem&0x40u?0x100u:0);
    }
    p->modem_seen=modem;
    if(!p->event_far)return 1;
    uint8_t block[EVENT_BLOCK];
    if(!w16ui_read(c,p->event_far,block,EVENT_BLOCK))return 0;
    uint16_t word=(uint16_t)(block[0]|block[1]<<8)|(uint16_t)(events&__atomic_load_n(&p->event_mask,__ATOMIC_ACQUIRE));
    block[0]=(uint8_t)word;block[1]=(uint8_t)(word>>8);
    block[MSR_OFFSET]=(uint8_t)((block[MSR_OFFSET]&0x0fu)|(modem&0xf0u));   /* CTS 10h, DSR 20h, RI 40h, RLSD 80h */
    return w16ui_write(c,p->event_far,block,EVENT_BLOCK);
}
int w16ui_comm_poll(struct w16ui *c) {
    if(!event_words)return 1;
    for(unsigned i=0;i<PORTS;i++)if(ports[i].used && ports[i].ui==c && ports[i].event_far && !fold(c,&ports[i]))return 0;
    return 1;
}

/* ------------------------------------------------------------------ DCB16 <-> DCB */
/* DCB16 (25 bytes): Id, BaudRate, ByteSize, Parity, StopBits, Rls/Cts/DsrTimeout, two flag bytes (fBinary,
 * fRtsDisable, fParity, fOutxCtsFlow, fOutxDsrFlow, -, -, fDtrDisable; fOutX, fInX, fPeChar, fNull, fChEvt,
 * fDtrflow, fRtsflow, -), XonChar, XoffChar, XonLim, XoffLim, PeChar, EofChar, EvtChar, TxDelay. DCB (28 bytes). */
static void dcb_to16(const uint8_t *d,uint8_t *o,uint16_t cid,uint8_t evtchar) {
    for(unsigned i=0;i<25;i++)o[i]=0;
    uint32_t baud=(uint32_t)d[4]|(uint32_t)d[5]<<8|(uint32_t)d[6]<<16|(uint32_t)d[7]<<24,f=(uint32_t)d[8]|(uint32_t)d[9]<<8;
    uint16_t rate=baud<0x10000u?(uint16_t)baud:57601u;   /* Wine COMM16_DCBtoDCB16: 115200 and more as 57601 */
    unsigned dtr=(f>>4)&3u,rts=(f>>12)&3u;
    o[0]=(uint8_t)cid;o[1]=(uint8_t)rate;o[2]=(uint8_t)(rate>>8);o[3]=d[18];o[4]=d[19];o[5]=d[20];
    o[6]=o[8]=o[10]=50;   /* Rls/Cts/DsrTimeout as Wine */
    o[12]=(uint8_t)(0x01u|(rts==0?0x02u:0)|(f&2u?0x04u:0)|(f&4u?0x08u:0)|(f&8u?0x10u:0)|(dtr==0?0x80u:0));
    o[13]=(uint8_t)((f&0x100u?0x01u:0)|(f&0x200u?0x02u:0)|(f&0x800u?0x08u:0)|(dtr==2?0x20u:0)|(rts==2?0x40u:0));
    o[14]=d[21];o[15]=d[22];o[16]=10;o[18]=10;o[21]=d[24];o[22]=evtchar;
}
static void dcb_from16(const uint8_t *o,uint8_t *d) {
    for(unsigned i=0;i<28;i++)d[i]=0;
    uint16_t rate=(uint16_t)(o[1]|o[2]<<8);uint32_t baud;
    static const uint16_t cbr[]={0xff10,0xff11,0xff12,0xff13,0xff14,0xff15,0xff16,0xff17,0xff18,0xff1b,0xff1f,0xff23,0xff27};
    static const uint32_t rates[]={110,300,600,1200,2400,4800,9600,14400,19200,38400,56000,128000,256000};
    baud=rate>57600u?115200u:rate;   /* Wine SetCommState16: a rate past 57600 is 115200 */
    for(unsigned i=0;i<sizeof(cbr)/sizeof(*cbr);i++)if(rate==cbr[i])baud=rates[i];
    unsigned dtr=o[13]&0x20u?2u:o[12]&0x80u?0u:1u,rts=o[13]&0x40u?2u:o[12]&0x02u?0u:1u;
    uint32_t f=0x01u|(o[12]&0x04u?0x02u:0)|(o[12]&0x08u?0x04u:0)|(o[12]&0x10u?0x08u:0)|dtr<<4|
               (o[13]&0x01u?0x100u:0)|(o[13]&0x02u?0x200u:0)|(o[13]&0x08u?0x800u:0)|rts<<12;
    d[0]=28;d[4]=(uint8_t)baud;d[5]=(uint8_t)(baud>>8);d[6]=(uint8_t)(baud>>16);d[8]=(uint8_t)f;d[9]=(uint8_t)(f>>8);
    d[14]=o[16];d[15]=o[17];d[16]=o[18];d[17]=o[19];d[18]=o[3];d[19]=o[4];d[20]=o[5];
    d[21]=o[14];d[22]=o[15];if(!d[21] && !d[22]){d[21]=0x11;d[22]=0x13;}   /* unset XON/XOFF: DC1/DC3, COMM.DRV's */
    d[24]=o[21];d[25]=o[22];
}
static int get_state(struct w16ui *c,struct port *p,uint8_t *dcb16,int16_t *answer) {
    uint8_t d[28]={28};
    NATIVE("kernel32.dll","GetCommState",int,(uintptr_t,void *));
    if(!call(p->handle,d)){p->error|=CE_IOE;*answer=IE_HARDWARE;return 1;}
    dcb_to16(d,dcb16,cid_of(p),p->evtchar);p->error=0;*answer=0;return 1;
}
static int set_state(struct w16ui *c,struct port *p,const uint8_t *dcb16,int16_t *answer) {
    uint8_t d[28];dcb_from16(dcb16,d);
    if(dcb16[3]<4 || dcb16[3]>8){*answer=IE_BYTESIZE;return 1;}
    if(!(dcb16[1]|dcb16[2])){*answer=IE_BAUDRATE;return 1;}
    NATIVE("kernel32.dll","SetCommState",int,(uintptr_t,const void *));
    if(!call(p->handle,d)) {
        uintptr_t last=c->ops.resolve(c->opaque,"kernel32.dll","GetLastError");
        uint32_t e=last?((uint32_t (W32API *)(void))last)():0;
        *answer=e==50 || e==87?IE_DEFAULT:IE_HARDWARE;p->error|=CE_MODE;return 1;
    }
    p->evtchar=dcb16[22];p->error=0;*answer=0;return 1;
}

/* ------------------------------------------------------------------ open and close */
static int open_comm(struct w16ui *c,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    const char *device=a[0]?w16ui_scope_string(c,s,a[0],0):0;if(a[0] && !device)return 0;
    *out=(uint16_t)IE_BADID;
    if(!device)return 1;
    unsigned n=0;while(device[n])n++;
    if(n<4 || device[3]<'1' || device[3]>'9' || (n>4 && device[4]!=':'))return 1;
    int lpt=(device[0]|32)=='l' && (device[1]|32)=='p' && (device[2]|32)=='t';
    int com=(device[0]|32)=='c' && (device[1]|32)=='o' && (device[2]|32)=='m';
    if(!lpt && !com)return 1;
    unsigned index=lpt?9u+(unsigned)(device[3]-'1'):(unsigned)(device[3]-'1');
    if(ports[index].used){*out=(uint16_t)-2;return 1;}   /* IE_OPEN */
    char name[5]={(char)(device[0]&~0x20),(char)(device[1]&~0x20),(char)(device[2]&~0x20),device[3],0};   /* "COMn", "LPTn" */
    uintptr_t handle;
    {NATIVE("kernel32.dll","CreateFileA",uintptr_t,(const char *,uint32_t,uint32_t,void *,uint32_t,uint32_t,uintptr_t));
     handle=call(name,0xc0000000u,3,0,3,0,0);}   /* GENERIC_READ|WRITE, shared, OPEN_EXISTING */
    if(!handle || (uint32_t)handle==0xffffffffu){*out=(uint16_t)IE_HARDWARE;return 1;}
    struct port *p=&ports[index];
    *p=(struct port){.ui=c,.handle=handle,.used=1,.lpt=(uint8_t)lpt,.unget=-1};
    if(com) {
        {NATIVE("kernel32.dll","SetupComm",int,(uintptr_t,uint32_t,uint32_t));call(handle,(uint16_t)a[1],(uint16_t)a[2]);}
        uint32_t timeouts[5]={0xffffffffu,0,0,0,0};   /* ReadComm answers with what the driver holds */
        {NATIVE("kernel32.dll","SetCommTimeouts",int,(uintptr_t,const void *));call(handle,timeouts);}
        int16_t answer;if(!get_state(c,p,p->saved,&answer))return 0;
        p->saved_valid=answer==0;
        {NATIVE("kernel32.dll","GetCommModemStatus",int,(uintptr_t,uint32_t *));if(!call(handle,&p->modem_seen))p->modem_seen=0;}
        if(!start_notifier(c,p)) {
            NATIVE("kernel32.dll","CloseHandle",int,(uintptr_t));call(handle);p->used=0;return 0;
        }
    }
    *out=lpt?(index-9u)|LPT_FLAG:index;return 1;
}
static void release_port(struct w16ui *c,struct port *p,int dying) {
    stop_notifier(c,p);
    if(p->event_far){event_words--;if(!dying && p->event_block)w16ui_guest_free(c,p->event_block);}
    if(!p->lpt && p->saved_valid && !dying) {   /* the line as it was found (Wine restores it too) */
        uint8_t d[28];dcb_from16(p->saved,d);
        uintptr_t set=c->ops.resolve(c->opaque,"kernel32.dll","SetCommState");
        if(set)((int (W32API *)(uintptr_t,const void *))set)(p->handle,d);
    }
    uintptr_t close=c->ops.resolve(c->opaque,"kernel32.dll","CloseHandle");
    if(close)((int (W32API *)(uintptr_t))close)(p->handle);
    p->used=0;p->ui=0;
}
void w16ui_comm_shutdown(struct w16ui *c) {
    for(unsigned i=0;i<PORTS;i++)if(ports[i].used && ports[i].ui==c)release_port(c,&ports[i],1);
}

/* ------------------------------------------------------------------ the exports */
static int comm_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    if(e->ordinal==200)return open_comm(c,a,s,out);
    if(e->ordinal==213) {   /* BuildCommDCB16: an old-style "COMn:baud,parity,data,stop" string; 0 or -1 (ECMA-234) */
        const char *device=a[0]?w16ui_scope_string(c,s,a[0],0):0;if(a[0] && !device)return 0;
        *out=(uint16_t)-1;
        if(!device || (device[0]|32)!='c' || (device[1]|32)!='o' || (device[2]|32)!='m' || device[3]<'1' || device[3]>'9')return 1;
        for(unsigned i=0;device[i];i++)if(device[i]=='=')return 1;   /* the new style is refused, as Wine */
        uint8_t d[28]={28},dcb16[25];
        NATIVE("kernel32.dll","BuildCommDCBA",int,(const char *,void *));
        if(!call(device,d))return 1;
        dcb_to16(d,dcb16,(uint16_t)(device[3]-'1'),0);
        if(!w16ui_write(c,a[1],dcb16,25))return 0;
        *out=0;return 1;
    }
    if(e->ordinal==214) {   /* EscapeCommFunction16: LONG */
        uint16_t cid=(uint16_t)a[0],action=(uint16_t)a[1];
        /* Windows 98 SE COMM.DRV CEXTFCN (disassembled): GETMAXCOM 3 (COM4), GETMAXLPT 82h (LPT3), DX 0 */
        if(action==9){*out=3;return 1;}
        if(action==8){*out=LPT_FLAG+2;return 1;}
        if(action==10) {                                 /* GETBASEIRQ: base port (LOWORD) and IRQ (HIWORD) */
            static const uint16_t com_base[4]={0x3f8,0x2f8,0x3e8,0x2e8},lpt_base[3]={0x378,0x278,0x3bc},lpt_irq[3]={7,5,7};
            unsigned n=cid&0x7fu;
            if(cid&LPT_FLAG)*out=n<3?(uint32_t)lpt_irq[n]<<16|lpt_base[n]:0xffffffffu;
            else *out=n<4?(uint32_t)(4u-(n&1u))<<16|com_base[n]:0xffffffffu;
            return 1;
        }
        struct port *p=port_of(c,cid,0);*out=0xffffffffu;
        if(!p)return 1;
        if(action==7){*out=p->lpt?0xffffffffu:0;return 1;}   /* RESETDEV: a printer reset the driver cannot do */
        if(action<1 || action>6)return 1;
        NATIVE("kernel32.dll","EscapeCommFunction",int,(uintptr_t,uint32_t));
        if(call(p->handle,action)){p->error=0;*out=0;}else p->error|=CE_MODE;
        return 1;
    }
    struct port *p=e->ordinal==201?0:port_of(c,(uint16_t)a[0],0);
    int16_t answer=-1;
    switch(e->ordinal) {
    case 201: {   /* SetCommState16(LPDCB16): the port is the record's Id */
        uint8_t dcb16[25];if(!w16ui_read(c,a[0],dcb16,25))return 0;
        uint16_t id=dcb16[0];   /* a COM index, or 80h|n for LPTn+1 */
        if(!(p=port_of(c,id,0))){*out=(uint16_t)((id&0x7fu)<9u?IE_NOPEN:IE_BADID);return 1;}
        if(p->lpt){*out=0;return 1;}   /* a parallel port has no line settings */
        if(!set_state(c,p,dcb16,&answer))return 0;
        break;
    }
    case 202: {   /* GetCommState16 */
        if(!p){*out=(uint16_t)IE_BADID;return 1;}
        uint8_t dcb16[25];
        if(p->lpt){for(unsigned i=0;i<25;i++)dcb16[i]=0;dcb16[0]=(uint8_t)(uint16_t)a[0];answer=0;}
        else if(!get_state(c,p,dcb16,&answer))return 0;
        if(!answer && !w16ui_write(c,a[1],dcb16,25))return 0;
        break;
    }
    case 203: {   /* GetCommError16: the errors since the last call; COMSTAT16 {status, cbInQue, cbOutQue} */
        if(!p)break;
        if(p->lpt){answer=(int16_t)CE_MODE;break;}
        if(!fold(c,p))return 0;
        uint32_t errors=0,stat[3]={0};
        {NATIVE("kernel32.dll","ClearCommError",int,(uintptr_t,uint32_t *,uint32_t *));if(!call(p->handle,&errors,stat))p->error|=CE_IOE;}
        p->rx_seen=stat[1];p->tx_seen=stat[2];
        errors|=__atomic_exchange_n(&p->pending_errors,0,__ATOMIC_ACQ_REL);
        answer=(int16_t)(p->error|(uint16_t)errors);p->error=0;
        if(a[1]) {
            uint32_t in=stat[1]+(p->unget>=0);
            uint8_t comstat[5]={0,(uint8_t)(in>65535u?65535u:in),(uint8_t)((in>65535u?65535u:in)>>8),
                                (uint8_t)(stat[2]>65535u?65535u:stat[2]),(uint8_t)((stat[2]>65535u?65535u:stat[2])>>8)};
            if(!w16ui_write(c,a[1],comstat,5))return 0;
        }
        break;
    }
    case 204: case 205: {   /* ReadComm16 / WriteComm16: the count, negative after an error */
        if(!p)break;
        if(p->suspended){p->error|=CE_MODE;break;}
        int16_t n=(int16_t)a[2];
        if(n<=0 || (e->ordinal==204 && p->lpt)){answer=0;break;}
        if((uint32_t)n>65536u-(a[1]&65535u))return w16ui_fail(c,487,"win16-comm-buffer-range");
        uint8_t *data=w16ui_scope_block(c,s,(uint32_t)n);if(!data)return 0;
        uint32_t done=0,first=0;int ok;
        if(e->ordinal==204) {
            if(p->unget>=0){data[0]=(uint8_t)p->unget;p->unget=-1;first=1;}
            NATIVE("kernel32.dll","ReadFile",int,(uintptr_t,void *,uint32_t,uint32_t *,void *));
            ok=first==(uint32_t)n || call(p->handle,data+first,(uint32_t)n-first,&done,0);
            done+=first;
            if(done && !w16ui_write(c,a[1],data,done))return 0;
            p->rx_seen=p->rx_seen>done?p->rx_seen-done:0;
            __atomic_store_n(&p->receive_armed,1,__ATOMIC_RELEASE);
        } else {
            if(!w16ui_read(c,a[1],data,(uint32_t)n))return 0;
            NATIVE("kernel32.dll","WriteFile",int,(uintptr_t,const void *,uint32_t,uint32_t *,void *));
            ok=call(p->handle,data,(uint32_t)n,&done,0);
            if(ok && p->thread) {   /* below cbOutQueue already: CN_TRANSMIT now, else when the notifier sees it */
                uintptr_t window=__atomic_load_n(&p->window,__ATOMIC_ACQUIRE);int16_t room=__atomic_load_n(&p->notify_write,__ATOMIC_ACQUIRE);
                uint32_t errors=0,stat[3]={0};
                if(window && room>0 && p->clear(p->handle,&errors,stat)) {
                    if(errors)__atomic_fetch_or(&p->pending_errors,errors,__ATOMIC_ACQ_REL);
                    if(stat[2]<(uint32_t)room)p->post(window,WM_COMMNOTIFY,cid_of(p),CN_TRANSMIT);
                    else __atomic_store_n(&p->transmit_armed,1,__ATOMIC_RELEASE);
                }
            }
        }
        if(!ok)p->error|=CE_IOE;
        if(done>32767u)done=32767u;
        answer=ok?(int16_t)done:(int16_t)-(int16_t)done;
        break;
    }
    case 206:   /* TransmitCommChar16: ahead of the queued bytes */
        if(!p)break;
        if(p->suspended){p->error|=CE_MODE;break;}
        {NATIVE("kernel32.dll","TransmitCommChar",int,(uintptr_t,char));
         if(call(p->handle,(char)(uint8_t)a[1])){p->error=0;answer=0;}else p->error|=0x100;}   /* CE_TXFULL */
        break;
    case 207:   /* CloseComm16 */
        if(!p)break;
        release_port(c,p,0);answer=0;break;
    case 208: {   /* SetCommEventMask16: the far address of the event block (event word at 0, MSR at 35) */
        if(!p){*out=0;return 1;}
        __atomic_store_n(&p->event_mask,(uint16_t)a[1],__ATOMIC_RELEASE);
        if(p->lpt){*out=0;return 1;}
        if(!p->event_far) {
            uint8_t zero[EVENT_BLOCK]={0};uint16_t block;uint32_t far,bytes;
            if(!w16ui_guest_alloc(c,0x0040,zero,EVENT_BLOCK,&block))return 0;
            if(!c->ops.global_lock(c->opaque,block,&far,&bytes)){w16ui_guest_free(c,block);return w16ui_fail(c,6,"win16-comm-event-block");}
            c->ops.global_unlock(c->opaque,block);
            p->event_block=block;p->event_far=far;event_words++;w16ui_comm_poll_hook=w16ui_comm_poll;
        }
        if(!fold(c,p))return 0;
        *out=p->event_far;return 1;
    }
    case 209: {   /* GetCommEventMask16: the events of fnEvtClear, cleared */
        if(!p || p->lpt){*out=0;return 1;}
        if(!fold(c,p))return 0;
        uint16_t word=0;
        if(p->event_far) {
            if(!w16ui_read(c,p->event_far,&word,2))return 0;
            uint16_t left=(uint16_t)(word&~(uint16_t)a[1]);
            if(!w16ui_write(c,p->event_far,&left,2))return 0;
        }
        *out=word&(uint16_t)a[1];return 1;
    }
    case 210: case 211: {   /* SetCommBreak16 / ClearCommBreak16: the break state, and transmission suspended */
        if(!p)break;
        if(!p->lpt) {
            NATIVE("kernel32.dll",e->ordinal==210?"SetCommBreak":"ClearCommBreak",int,(uintptr_t));
            if(!call(p->handle)){p->error|=CE_MODE;break;}
        }
        p->suspended=e->ordinal==210;p->error=0;answer=0;break;
    }
    case 212:   /* UngetCommChar16: one character back in front of the input */
        if(!p)break;
        if(p->suspended){p->error|=CE_MODE;break;}
        if(p->unget>=0){p->error|=0x0001;break;}   /* CE_RXOVER, Wine's */
        p->unget=(int16_t)(uint8_t)a[1];p->error=0;answer=0;break;
    case 215: {   /* FlushComm16: 0 the transmit queue, 1 the receive queue */
        if(!p)break;
        uint16_t queue=(uint16_t)a[1];if(queue>1)break;
        if(queue==1)p->unget=-1;
        NATIVE("kernel32.dll","PurgeComm",int,(uintptr_t,uint32_t));
        if(call(p->handle,queue?0x0au:0x05u)){p->error=0;answer=0;if(queue)p->rx_seen=0;else p->tx_seen=0;}
        else p->error|=CE_IOE;
        break;
    }
    case 245: {   /* EnableCommNotification16(cid, hwnd, cbWriteNotify, cbOutQueue): hwnd 0 stops the messages */
        if(!p || p->lpt){*out=0;return 1;}
        uintptr_t window=0;
        if((uint16_t)a[1] && !w16ui_window32(c,(uint16_t)a[1],&window)){*out=0;return 1;}
        if(window && !p->thread){*out=0;return 1;}   /* the driver gave no events to wait on */
        __atomic_store_n(&p->notify_read,(int16_t)a[2],__ATOMIC_RELEASE);
        __atomic_store_n(&p->notify_write,(int16_t)a[3],__ATOMIC_RELEASE);
        __atomic_store_n(&p->receive_armed,1,__ATOMIC_RELEASE);
        __atomic_store_n(&p->window,window,__ATOMIC_RELEASE);
        *out=1;return 1;
    }
    default:return w16ui_fail(c,50,"win16-comm-export");
    }
    *out=(uint16_t)answer;return 1;
}

int w16ui_comm_owned(const struct w16ui_export *e) {
    return e->module[0]=='U' && e->module[1]=='S' && ((e->ordinal>=200 && e->ordinal<=215) || e->ordinal==245);
}
int w16ui_comm_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *out) {
    w16ui_comm_shutdown_hook=w16ui_comm_shutdown;
    return comm_export(c,e,a,s,out);
}
