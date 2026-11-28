/* MPU-401 byte-stream input and WinMM buffer/callback ownership. */
extern int wa_capture_native(uint32_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
struct midi_input {
  struct wa_callback callback;
  struct midi_header *prepared[32], *queue[32];
  uint32_t id, port, started, start_tick, pending, queued;
  uint32_t status, have, message, sysex;
  uint8_t bytes[128];
  uint32_t count, at;
  uintptr_t output;
  int fd;
};
static struct midi_input *midi_inputs[3];
static struct midi_input *mi_get(uintptr_t h) {
  for(unsigned i=0;i<3;i++)if(h && h==(uintptr_t)midi_inputs[i])return midi_inputs[i];
  return 0;
}
static int mi_ctl(int fd,uint32_t action,uint32_t *port,struct ciuki_midi_input *result) {
  struct ciuki_midi_input q={.version=1,.size=sizeof(q),.action=action,.device=*port};
  int e=wa_capture_native(CIUKI_SYS_DEVCTL,fd,MIXER_MIDI_INPUT,(uintptr_t)&q,sizeof(q));
  if(!e){*port=q.device;if(result)*result=q;}
  return e;
}
static int mi_open_fd(void) {
  return wa_capture_native(CIUKI_SYS_OPEN,(uintptr_t)"/dev/mixer",O_RDONLY|O_CLOEXEC,0,0);
}
static void mi_close_fd(int fd) {wa_capture_native(CIUKI_SYS_CLOSE,fd,0,0,0);}
static uint32_t mi_port(uint32_t id) {
  int fd=mi_open_fd();if(fd<0)return 0;
  uint32_t port=id;int e=mi_ctl(fd,CIUKI_MIDI_INPUT_ENUM,&port,0);mi_close_fd(fd);return e ? 0 : port;
}
uint32_t W32API midiInGetNumDevs(void) {
  uint32_t n=0;while(n<3 && mi_port(n))n++;return n;
}
static uint32_t mi_caps(uintptr_t id,void *out,uint32_t bytes,int wide) {
  struct midi_input *in=mi_get(id);if(in)id=in->id;
  if(!mi_port((uint32_t)id))return 2;
  if(!out)return 11;
  uint8_t caps[76]={0};w32_put16(caps,1);w32_put16(caps+2,1);w32_put32(caps+4,0x100);
  const char *name="MPU-401 MIDI input";
  for(unsigned i=0;name[i];i++)if(wide)w32_put16(caps+8+2*i,(uint8_t)name[i]);else caps[8+i]=name[i];
  unsigned size=wide ? 76 : 44;if(bytes>size)bytes=size;w32_copy(out,caps,bytes);return 0;
}
uint32_t W32API midiInGetDevCapsA(uintptr_t id,void *p,uint32_t n) {return mi_caps(id,p,n,0);}
uint32_t W32API midiInGetDevCapsW(uintptr_t id,void *p,uint32_t n) {return mi_caps(id,p,n,1);}
static uint32_t mi_event(struct midi_input *in,unsigned message,uintptr_t data,struct midi_header *header) {
  struct wa_engine *e=wa_process_engine();
  struct wa_event v={.due=e->consumed,.callback=in->callback,.handle=(uintptr_t)in,
      .message=message,.p1=data,.p2=message>=0x3c3 && message<=0x3c6 ? GetTickCount()-in->start_tick : 0};
  if(header) {
    v.completion_flags=&header->flags;v.completion_clear=4;v.completion_set=1;
    v.completion_count=&in->pending;
  }
  uint32_t error=wa_event(e,&v);if(!error && header)in->pending++;return error;
}
uint32_t W32API midiInOpen(uintptr_t *out,uint32_t id,uintptr_t cb,uintptr_t user,uint32_t flags) {
  if(!out)return 11;*out=0;
  uint32_t kind=flags&0x70000;
  if((flags&~0x70020u) || (kind && kind!=WA_CALLBACK_WINDOW && kind!=WA_CALLBACK_THREAD &&
       kind!=WA_CALLBACK_FUNCTION && kind!=WA_CALLBACK_EVENT))return 10;
  uint32_t port=mi_port(id);if(!port || id>=3)return 2;
  uint32_t error=0;if(!CiukiAudioAcquire(0,&error))return error;
  CiukiAudioLock();
  if(midi_inputs[id]){CiukiAudioUnlock();return 4;}
  struct midi_input *in=wa_alloc(sizeof(*in));
  if(!in){CiukiAudioUnlock();return 7;}
  w32_fill(in,0,sizeof(*in));in->fd=mi_open_fd();in->port=port;in->id=id;
  int e=in->fd<0 ? in->fd : mi_ctl(in->fd,CIUKI_MIDI_INPUT_OPEN,&in->port,0);
  if(e){if(in->fd>=0)mi_close_fd(in->fd);wa_free(in);CiukiAudioUnlock();return e==-EBUSY ? 4 : 6;}
  in->callback=(struct wa_callback){cb,user,flags};midi_inputs[id]=in;
  error=mi_event(in,0x3c1,0,0);
  if(error){mi_ctl(in->fd,CIUKI_MIDI_INPUT_CLOSE,&in->port,0);mi_close_fd(in->fd);midi_inputs[id]=0;wa_free(in);}
  else *out=(uintptr_t)in;
  CiukiAudioUnlock();return error;
}
uint32_t W32API midiInGetID(uintptr_t h,uint32_t *out) {
  CiukiAudioLock();struct midi_input *in=mi_get(h);uint32_t e=!in ? 5 : !out ? 11 : 0;
  if(!e)*out=in->id;CiukiAudioUnlock();return e;
}
uint32_t W32API midiInMessage(uintptr_t h,uint32_t message,uintptr_t a,uintptr_t b) {
  (void)message;(void)a;(void)b;CiukiAudioLock();uint32_t e=mi_get(h) ? 8 : 5;CiukiAudioUnlock();return e;
}
uint32_t W32API midiInPrepareHeader(uintptr_t h,void *p,uint32_t bytes) {
  CiukiAudioLock();struct midi_input *in=mi_get(h);struct midi_header *header=p;
  uint32_t e=!in ? 5 : !header || bytes<sizeof(*header) || !header->data || !header->bytes ? 11 : 0;
  if(!e) {
    unsigned i=0;while(i<32 && in->prepared[i] && in->prepared[i]!=header)i++;
    if(i==32)e=7;else {in->prepared[i]=header;header->flags|=2;}
  }
  CiukiAudioUnlock();return e;
}
uint32_t W32API midiInUnprepareHeader(uintptr_t h,void *p,uint32_t bytes) {
  CiukiAudioLock();struct midi_input *in=mi_get(h);struct midi_header *header=p;
  uint32_t e=!in ? 5 : !header || bytes<sizeof(*header) ? 11 : header->flags&4 ? 65 : 0;
  if(!e){for(unsigned i=0;i<32;i++)if(in->prepared[i]==header)in->prepared[i]=0;header->flags&=~2u;}
  CiukiAudioUnlock();return e;
}
uint32_t W32API midiInAddBuffer(uintptr_t h,void *p,uint32_t bytes) {
  CiukiAudioLock();struct midi_input *in=mi_get(h);struct midi_header *header=p;
  uint32_t e=!in ? 5 : !header || bytes<sizeof(*header) ? 11 : 0;
  if(!e) {
    unsigned i=0;while(i<32 && in->prepared[i]!=header)i++;
    e=i==32 ? 64 : header->flags&4 ? 65 : in->queued==32 ? 7 : 0;
    if(!e){header->recorded=0;header->flags=(header->flags&~1u)|4;in->queue[in->queued++]=header;}
  }
  CiukiAudioUnlock();return e;
}
static uint32_t mi_done(struct midi_input *in,unsigned message) {
  struct midi_header *h=in->queue[0];uint32_t e=mi_event(in,message,(uintptr_t)h,h);
  if(!e){for(unsigned i=1;i<in->queued;i++)in->queue[i-1]=in->queue[i];in->queued--;}
  return e;
}
uint32_t W32API midiInStart(uintptr_t h) {
  CiukiAudioLock();struct midi_input *in=mi_get(h);uint32_t e=!in ? 5 : 0;
  if(in && !in->started) {
    e=mi_ctl(in->fd,CIUKI_MIDI_INPUT_START,&in->port,0) ? 6 : 0;
    if(!e){in->started=1;in->start_tick=GetTickCount();in->status=in->have=in->message=in->sysex=in->count=in->at=0;}
  }
  CiukiAudioUnlock();return e;
}
static uint32_t mi_stop(struct midi_input *in,int reset) {
  if(in->started && mi_ctl(in->fd,CIUKI_MIDI_INPUT_STOP,&in->port,0))return 6;
  in->started=0;in->status=in->have=in->message=in->sysex=in->count=in->at=0;
  while(in->queued && (reset || in->queue[0]->recorded)) {
    uint32_t e=mi_done(in,0x3c4);if(e)return e;
  }
  return 0;
}
uint32_t W32API midiInStop(uintptr_t h) {
  CiukiAudioLock();struct midi_input *in=mi_get(h);uint32_t e=in ? mi_stop(in,0) : 5;CiukiAudioUnlock();return e;
}
uint32_t W32API midiInReset(uintptr_t h) {
  CiukiAudioLock();struct midi_input *in=mi_get(h);uint32_t e=in ? mi_stop(in,1) : 5;CiukiAudioUnlock();return e;
}
uint32_t W32API midiInClose(uintptr_t h) {
  CiukiAudioLock();struct midi_input *in=mi_get(h);uint32_t e=!in ? 5 : in->queued || in->pending ? 65 : 0;
  if(!e) {
    e=mi_event(in,0x3c2,0,0);
    if(!e){mi_ctl(in->fd,CIUKI_MIDI_INPUT_CLOSE,&in->port,0);mi_close_fd(in->fd);midi_inputs[in->id]=0;wa_free(in);}
  }
  CiukiAudioUnlock();return e;
}
static unsigned mi_length(unsigned status) {
  if(status<0xf0)return (status&0xe0)==0xc0 ? 2 : 3;
  return status==0xf2 ? 3 : status==0xf1 || status==0xf3 ? 2 : 1;
}
static int mi_short(struct midi_input *in,unsigned message,unsigned data) {
  if(in->output && message==0x3c3 && get(in->output) && synth_short(data))return 0;
  return !mi_event(in,message,data,0);
}
static int mi_byte(struct midi_input *in,unsigned byte) {
  if(byte>=0xf8)return mi_short(in,byte==0xf9 || byte==0xfd ? 0x3c5 : 0x3c3,byte);
  if(in->sysex) {
    if(byte<0x80 || byte==0xf7) {
      if(in->queued) {
        struct midi_header *h=in->queue[0];h->data[h->recorded++]=(char)byte;
        if(h->recorded==h->bytes || byte==0xf7) {
          if(mi_done(in,0x3c4)){h->recorded--;return 0;}
        }
      }
      if(byte==0xf7)in->sysex=0;
      return 1;
    }
    if(in->queued && in->queue[0]->recorded && mi_done(in,0x3c6))return 0;
    in->sysex=0;
  }
  if(byte==0xf0) {
    in->status=in->have=0;in->sysex=1;
    if(in->queued)in->queue[0]->data[in->queue[0]->recorded++]=(char)byte;
    if(in->queued && in->queue[0]->recorded==in->queue[0]->bytes)return !mi_done(in,0x3c4);
    return 1;
  }
  if(byte&128) {
    if(mi_length(byte)==1) {
      if(!mi_short(in,byte==0xf4 || byte==0xf5 || byte==0xf7 ? 0x3c5 : 0x3c3,byte))return 0;
      in->status=in->have=0;return 1;
    }
    in->status=byte;in->message=byte;in->have=1;return 1;
  }
  if(!in->status)return mi_short(in,0x3c5,byte);
  unsigned message=in->message | (byte<<(8*in->have));
  if(in->have+1==mi_length(in->status)) {
    if(!mi_short(in,0x3c3,message))return 0;
    if(in->status>=0xf0)in->status=0;
    in->message=in->status;in->have=in->status ? 1 : 0;
  } else {in->message=message;in->have++;}
  return 1;
}
void wa_midi_input_tick(void) {
  for(unsigned i=0;i<3;i++) {
    struct midi_input *in=midi_inputs[i];if(!in)continue;
    if(in->at==in->count) {
      struct ciuki_midi_input q;
      if(mi_ctl(in->fd,CIUKI_MIDI_INPUT_READ,&in->port,&q) || q.count>sizeof(in->bytes))continue;
      in->at=0;in->count=q.count;w32_copy(in->bytes,q.data,q.count);
    }
    if(!in->started){in->count=in->at=0;continue;}
    while(in->at<in->count && wa_process_engine()->callback_count<WA_CALLBACKS) {
      if(!mi_byte(in,in->bytes[in->at]))break;
      in->at++;
    }
  }
}
uint32_t wa_midi_input_wait(void) {
  for(unsigned i=0;i<3;i++)if(midi_inputs[i])return 2;
  return UINT32_MAX;
}
static void mi_disconnect_output(uintptr_t h) {
  for(unsigned i=0;i<3;i++)if(midi_inputs[i] && midi_inputs[i]->output==h)midi_inputs[i]->output=0;
}
