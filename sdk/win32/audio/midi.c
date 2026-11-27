/* GM device and MIDIEVENT sequencer. SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "audio.h"
#include <w32/kernel32.h>
#include <ciuki/abi.h>
extern void W32API GlobalMemoryStatus(MEMORYSTATUS *);
extern HANDLE W32API CreateFileMappingA(HANDLE, SECURITY_ATTRIBUTES *, DWORD,
                                        DWORD, DWORD, const char *);
extern void *W32API MapViewOfFile(HANDLE, DWORD, DWORD, DWORD, DWORD);
extern uint32_t wa_synth_load(const void *, uint32_t);
extern void wa_synth_render(void *, int32_t *, uint32_t, uint32_t);
extern uint32_t wa_synth_short(uint32_t);
extern uint32_t wa_synth_long(const uint8_t *, uint32_t);
extern void wa_synth_reset(void);
extern void wa_synth_volume(uint32_t);
extern uint32_t wa_bank_full(uint32_t, uint32_t);
extern struct wa_engine *wa_process_engine(void);
#pragma weak wa_output_acquire
static struct wa_engine *midi_output;
static struct wa_engine *midi_engine(void)
{ return midi_output ? midi_output : wa_process_engine(); }
struct midi_header {
  char *data;
  uint32_t bytes, recorded;
  uintptr_t user;
  uint32_t flags;
  struct midi_header *next;
  uintptr_t reserved;
  uint32_t offset;
  uintptr_t extra[8];
};
struct midi {
  struct wa_callback callback;
  uint32_t stream, paused, tempo, division, offset, queued, scheduled, pending;
  uint64_t deadline, remainder, next_deadline, next_remainder;
  struct midi_header *headers[32];
  struct midi_header *long_headers[32];
  uint32_t long_count;
  uint64_t retry_at;
  uint32_t id;
  /* fx-gap61 w32r4: stream position (Wine 10.0 winmm.c WINE_MIDIStream
   * dwPulses, dwElapsedMS, dwLastPositionMS) on the mixer clock: PLAYED
   * counts the frames rendered while the stream was not paused (CLOCK is
   * the last frame counted), PULSES the ticks of the events played,
   * LAST_PLAYED the value of PLAYED when the last of them played. */
  uint64_t played, clock, last_played;
  uint32_t pulses;
};
static struct midi *device;
static void mi_disconnect_output(uintptr_t);
static uint32_t midi_volume = 0xffffffffu;
#ifdef W32_HOST_MODEL
static const void *bank;
static HANDLE section;
#endif
/* Missing SoundFont: use the existing per-descriptor native FM renderer.
 * No synth implementation or SMF parser is duplicated here. */
static int fm_fd=-1;
static int fm_external;
static uint8_t short_status;
static uint32_t fm_count;
static const uint8_t *native_long_data;
static uint32_t native_long_bytes,native_long_at;
#if !defined(W32_HOST_MODEL) || defined(MPLAYER_TEST_FM)
static uint32_t fm_sent;
static uint8_t fm_pending[128];
extern int wa_capture_native(uint32_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
static uint32_t fm_bytes(const uint8_t *p,uint32_t n) {
  if(n>CIUKI_MIDI_BYTES)return 11;
  if(fm_count){
    if(n!=fm_count)return WA_BUSY;
    for(uint32_t i=0;i<n;i++)if(p[i]!=fm_pending[i])return WA_BUSY;
  }else{w32_copy(fm_pending,p,n);fm_count=n;fm_sent=0;}
  struct ciuki_midi_data b={.version=1,.size=sizeof(b),.bytes=fm_count-fm_sent};
  w32_copy(b.data,fm_pending+fm_sent,b.bytes);
  int e=wa_capture_native(CIUKI_SYS_DEVCTL,fm_fd,AUDIO_MIDI_WRITE,(uintptr_t)&b,sizeof(b));
  if(e==-EAGAIN)return WA_BUSY;
  if(e<0 || b.accepted>b.bytes){fm_count=fm_sent=0;return 6;}
  fm_sent+=b.accepted;
  if(fm_sent<fm_count)return WA_BUSY;
  fm_count=fm_sent=0;return 0;
}
/* A saved native MIDI endpoint selects the same FM port as native opens.
 * Automatic keeps the existing SoundFont renderer and its qualified budget.
 * Resolve once at open; changing preferences never interrupts a busy synth. */
static int preferred_fm(void) {
  int fd=wa_capture_native(CIUKI_SYS_OPEN,(uintptr_t)"/dev/mixer",O_RDONLY|O_CLOEXEC,0,0);
  if(fd<0)return 0;
  struct ciuki_audio_defaults defaults={.version=1,.size=sizeof(defaults)};
  int error=wa_capture_native(CIUKI_SYS_DEVCTL,fd,MIXER_GET_DEFAULTS,(uintptr_t)&defaults,sizeof(defaults));
  wa_capture_native(CIUKI_SYS_CLOSE,fd,0,0,0);
  return !error ? (int)defaults.midi : 0;
}
static uint32_t native_endpoint(uint32_t index) {
  int fd=wa_capture_native(CIUKI_SYS_OPEN,(uintptr_t)"/dev/mixer",O_RDONLY|O_CLOEXEC,0,0);
  if(fd<0)return 0;
  struct ciuki_audio_endpoint q={.version=1,.size=sizeof(q),.role=CIUKI_ENDPOINT_MIDI,.index=index};
  int e=wa_capture_native(CIUKI_SYS_DEVCTL,fd,MIXER_ENUM_ENDPOINT,(uintptr_t)&q,sizeof(q));
  wa_capture_native(CIUKI_SYS_CLOSE,fd,0,0,0);return e ? 0 : q.identity;
}
static void fm_close(void);
static uint32_t fm_volume(uint32_t v) {
  struct ciuki_audio_gain gain={.version=1,.size=sizeof(gain),.left=(v&65535u)*100u/65535u,.right=(v>>16)*100u/65535u};
  return wa_capture_native(CIUKI_SYS_DEVCTL,fm_fd,AUDIO_SET_GAIN,(uintptr_t)&gain,sizeof(gain)) ? 6 : 0;
}
static uint32_t fm_open(uint32_t identity) {
  fm_fd=wa_capture_native(CIUKI_SYS_OPEN,(uintptr_t)"/dev/audio",O_WRONLY|O_CLOEXEC,0,0);
  if(fm_fd<0){fm_close();return 6;}
  fm_external=0;uint32_t chosen=identity ? identity : (uint32_t)preferred_fm();
  for(unsigned n=1;n<=3;n++){uint32_t external=native_endpoint(n);if(external && chosen==external){fm_external=(int)n;break;}}
  if(identity) {
    struct ciuki_audio_endpoint q={.version=1,.size=sizeof(q),.role=CIUKI_ENDPOINT_MIDI,.identity=identity};
    if(wa_capture_native(CIUKI_SYS_DEVCTL,fm_fd,AUDIO_MIDI_SELECT,(uintptr_t)&q,sizeof(q))) {
      fm_close();return 2;
    }
  }
  if(!fm_external && fm_volume(midi_volume)){fm_close();return 6;}
  const uint8_t stop[]={0xb0,120,0};uint32_t e=fm_bytes(stop,sizeof(stop));
  if(e)fm_close();
  return e;
}
static void fm_close(void) {
  if(fm_fd>=0)wa_capture_native(CIUKI_SYS_CLOSE,fm_fd,0,0,0);
  fm_fd=-1;fm_external=0;fm_count=fm_sent=0;native_long_data=0;native_long_bytes=native_long_at=0;
}
#else
static uint32_t fm_bytes(const uint8_t *p,uint32_t n) {(void)p;(void)n;return 6;}
static int preferred_fm(void) {return 0;}
static uint32_t native_endpoint(uint32_t index) {(void)index;return 0;}
static uint32_t fm_open(uint32_t identity) {(void)identity;return 6;}
static void fm_close(void) {fm_fd=-1;}
#endif
static uint32_t synth_short(uint32_t msg) {
  if(native_long_data)return WA_BUSY;
  if((msg&255)<0x80) {
    if(!short_status || (device && device->stream))return 11;
    msg=(msg<<8)|short_status;
  }
  unsigned status=msg&255,count;
  if(status<0x80 || status==0xf0 || status==0xf4 || status==0xf5 || status==0xf7 || status==0xf9 || status==0xfd)return 11;
  if(status<0xf0)count=(status&0xe0)==0xc0 ? 2 : 3;
  else count=status==0xf2 ? 3 : status==0xf1 || status==0xf3 ? 2 : 1;
  if((count>1 && ((msg>>8)&0x80)) || (count>2 && ((msg>>16)&0x80)))return 11;
  uint8_t b[]={(uint8_t)msg,(uint8_t)(msg>>8),(uint8_t)(msg>>16)};
  uint32_t error=fm_fd<0 ? wa_synth_short(msg) : fm_bytes(b,count);
  if(!error) {
    if(status<0xf0)short_status=status;
    else if(status<0xf8)short_status=0;
  }
  return error;
}
static void synth_reset(void);
static uint32_t synth_long(const uint8_t *p,uint32_t n) {
  if(fm_fd<0){uint32_t e=wa_synth_long(p,n);if(!e)short_status=0;return e;}
  if(!p || !n)return 11;
  if(!native_long_data && fm_count)return WA_BUSY;
  if(native_long_data && (native_long_data!=p || native_long_bytes!=n))return WA_BUSY;
  native_long_data=p;native_long_bytes=n;
  short_status=0;
  for(unsigned quota=0;quota<8 && native_long_at<n;quota++) {
    uint32_t take=n-native_long_at;if(take>CIUKI_MIDI_BYTES)take=CIUKI_MIDI_BYTES;
    uint32_t e=fm_bytes(p+native_long_at,take);
    if(e==WA_BUSY)return e;
    if(e){native_long_data=0;native_long_at=native_long_bytes=0;return e;}
    native_long_at+=take;
  }
  if(native_long_at<n)return WA_BUSY;
  native_long_data=0;native_long_at=native_long_bytes=0;return 0;
}
static void synth_reset(void) {
  short_status=0;
  native_long_data=0;native_long_at=native_long_bytes=0;
  if(fm_fd<0){wa_synth_reset();return;}
#if !defined(W32_HOST_MODEL) || defined(MPLAYER_TEST_FM)
  fm_count=fm_sent=0;
  struct ciuki_audio_command reset={.version=1,.size=sizeof(reset)};
  (void)wa_capture_native(CIUKI_SYS_DEVCTL,fm_fd,AUDIO_RESET,(uintptr_t)&reset,sizeof(reset));
#endif
}
static uint32_t load_bank(uint32_t id) {
  if(id && id!=UINT32_MAX){uint32_t identity=native_endpoint(id);return identity ? fm_open(identity) : 2;}
#ifndef W32_HOST_MODEL
  /* All production clients use the system service. The native endpoint
   * supplies FM when its desktop SoundFont renderer is unavailable. */
  return fm_open(id==UINT32_MAX ? 0 : native_endpoint(0));
#else
  if (id==UINT32_MAX && preferred_fm()) return fm_open(0);
  if (bank)
    return 0;
  MEMORYSTATUS memory = {.length = sizeof(memory)};
  GlobalMemoryStatus(&memory);
  int full = wa_bank_full(memory.total_phys >> 20, memory.avail_phys >> 20);
  const char *path = full ? "C:\\WINDOWS\\SYSTEM\\FluidR3_GM.sf2"
                          : "C:\\WINDOWS\\SYSTEM\\FluidR3_Ciuki.sf2";
  HANDLE file = CreateFileA(path, 0x80000000, 1, 0, 3, 0, 0);
  if (file == K32_INVALID)
    return fm_open(native_endpoint(0));
  uint32_t hi = 0, size = GetFileSize(file, &hi);
  if (hi || size > 192 * 1024 * 1024) {
    CloseHandle(file);
    return 7;
  }
  section = CreateFileMappingA(file, 0, 2, 0, 0,
                               full ? "Ciuki.FluidR3.Full.v1"
                                    : "Ciuki.FluidR3.Reduced.v1");
  CloseHandle(file);
  if (!section)
    return 7;
  bank = MapViewOfFile(section, 4, 0, 0, 0);
  if (!bank) {
    CloseHandle(section);
    section = 0;
    return 7;
  }
  uint32_t r = wa_synth_load(bank, size);
  if (r)
    return r;
  w32_diag("audio-bank", "winmm.dll",
           full ? "v=1 bank=FluidR3_GM threshold_mib=384 cache=0 voices=64"
                : "v=1 bank=FluidR3_Ciuki threshold_mib=384 cache=0 voices=64");
  return 0;
#endif
}
static struct midi *get(uintptr_t h) {
  return h == (uintptr_t)device ? device : 0;
}
static uint32_t callback(struct midi *d, uint32_t message, uintptr_t p1) {
  struct wa_engine *e = midi_engine();
  struct wa_event v = {.due = e->consumed,
                       .callback = d->callback,
                       .handle = (uintptr_t)d,
                       .message = message,
                       .p1 = p1};
  return wa_event(e, &v);
}
static uint32_t midi_done(struct midi *d, struct midi_header *p, uint64_t due) {
  struct wa_event v = {.due = due,
                       .callback = d->callback,
                       .handle = (uintptr_t)d,
                       .message = 0x3c9,
                       .p1 = (uintptr_t)p,
                       .completion_flags = &p->flags,
                       .completion_clear = 4,
                       .completion_set = 1,
                       .completion_count = &d->pending};
  uint32_t r = wa_event(midi_engine(), &v);
  if (!r)
    d->pending++;
  return r;
}
void wa_midi_tick(void);
static void midi_render(void *context, int32_t *sum, uint32_t n,
                        uint32_t rate) {
  wa_midi_tick();
  if(fm_fd<0)wa_synth_render(context, sum, n, rate);
}
uint32_t W32API midiOutGetNumDevs(void) { unsigned n=1;while(n<=3 && native_endpoint(n))n++;return n; }
static uint32_t caps(uintptr_t id, void *out, uint32_t n, int wide) {
  CiukiAudioLock();struct midi *opened=get(id);uint32_t resolved=opened?opened->id:(uint32_t)id;CiukiAudioUnlock();
  int valid=opened || id==UINT32_MAX || !id || (id<=3 && native_endpoint((uint32_t)id));
  int external=resolved && resolved!=UINT32_MAX;
  if (!valid)
    return 2;
  if (!out)
    return 11;
  uint8_t p[84] = {0};
  w32_put16(p, 1);
  w32_put16(p + 2, 1);
  w32_put32(p + 4, 0x100);
  const char *s = external ? "AudioPCI external MIDI port" : "CiukiOS Wavetable Synth";
  for (unsigned i = 0; s[i]; i++)
    if (wide)
      w32_put16(p + 8 + i * 2, s[i]);
    else
      p[8 + i] = (uint8_t)s[i];
  unsigned at = wide ? 72 : 40;
  w32_put16(p + at, external ? 1 : 7); /* MOD_SWSYNTH */
  w32_put16(p + at + 2, external ? 0 : 32);
  w32_put16(p + at + 4, external ? 0 : 32);
  w32_put16(p + at + 6, 65535);
  w32_put32(p + at + 8, external ? 0 : 3);
  uint32_t size = wide ? 84 : 52;
  w32_copy(out, p, n < size ? n : size);
  return 0;
}
uint32_t W32API midiOutGetDevCapsA(uintptr_t id, void *p, uint32_t n) {
  return caps(id, p, n, 0);
}
uint32_t W32API midiOutGetDevCapsW(uintptr_t id, void *p, uint32_t n) {
  return caps(id, p, n, 1);
}
/* fx-wormsw16: midiOutGetErrorText/midiInGetErrorText (Wine 10.0
 * dlls/winmm/winmm.c: one text table for both directions, NULL text 11
 * MMSYSERR_INVALPARAM, size 0 succeeds without writing, MMSYSERR 0-11 and
 * MIDIERR 64-69 from the English string table of dlls/winmm/winmm.rc,
 * any other number 9 MMSYSERR_BADERRNUM). Win16 MMSYSTEM.203/303 bind
 * here; the production WinMM had neither export. */
static uint32_t midi_error_text(uint32_t code, void *out, uint32_t cap, int wide) {
  static const char *const system[] = {
    "The specified command was carried out.",
    "Undefined external error.",
    "A device ID has been used that is out of range for your system.",
    "The driver was not enabled.",
    "The specified device is already in use. Wait until it is free, and then try again.",
    "The specified device handle is invalid.",
    "There is no driver installed on your system!",
    "Not enough memory available for this task. Quit one or more applications to increase available memory, and then try again.",
    "This function is not supported. Use the Capabilities function to determine which functions and messages the driver supports.",
    "An error number was specified that is not defined in the system.",
    "An invalid flag was passed to a system function.",
    "An invalid parameter was passed to a system function."};
  static const char *const midi[] = {
    "The MIDI header was not prepared. Use the Prepare function to prepare the header, and then try again.",
    "Cannot perform this operation while media data is still playing. Reset the device, or wait until the data is finished playing.",
    "A MIDI map was not found. There may be a problem with the driver, or the MIDIMAP.CFG file may be corrupt or missing.",
    "The port is transmitting data to the device. Wait until the data has been transmitted, and then try again.",
    "The current MIDI Mapper setup refers to a MIDI device that is not installed on the system.",
    "The current MIDI setup is damaged. Copy the original MIDIMAP.CFG file to the Windows SYSTEM directory, and then try again."};
  if (!out)
    return 11;
  if (!cap)
    return 0;
  const char *text = code < 12 ? system[code] : code >= 64 && code < 70 ? midi[code - 64] : 0;
  if (!text)
    return 9;
  uint32_t i = 0;
  for (; i + 1 < cap && text[i]; i++) {
    if (wide) w32_put16((uint8_t *)out + i * 2, (uint8_t)text[i]);
    else ((char *)out)[i] = text[i];
  }
  if (wide) w32_put16((uint8_t *)out + i * 2, 0);
  else ((char *)out)[i] = 0;
  return 0;
}
uint32_t W32API midiOutGetErrorTextA(uint32_t code, char *out, uint32_t cap) { return midi_error_text(code, out, cap, 0); }
uint32_t W32API midiOutGetErrorTextW(uint32_t code, uint16_t *out, uint32_t cap) { return midi_error_text(code, out, cap, 1); }
uint32_t W32API midiInGetErrorTextA(uint32_t code, char *out, uint32_t cap) { return midi_error_text(code, out, cap, 0); }
uint32_t W32API midiInGetErrorTextW(uint32_t code, uint16_t *out, uint32_t cap) { return midi_error_text(code, out, cap, 1); }
uint32_t W32API midiOutOpen(uintptr_t *out, uint32_t id, uintptr_t cb,
                            uintptr_t user, uint32_t flags) {
  if (!out)
    return 11;
  *out = 0;
  if (id>=midiOutGetNumDevs() && id != UINT32_MAX)
    return 2;
  uint32_t error;
  struct wa_engine *e = wa_output_acquire ? wa_output_acquire(UINT32_MAX,44100,&error) : CiukiAudioAcquire(44100, &error);
  if (!e)
    return error;
  CiukiAudioLock();
  if (device) {
    CiukiAudioUnlock();
    return 4;
  }
  midi_output=e;error = load_bank(id);
  if (!error) {
    device = wa_alloc(sizeof(*device));
    if (!device) {
      fm_close();
      error = 7;
    }
    else {
      device->callback = (struct wa_callback){cb, user, flags};
      device->tempo = 500000;
      device->division = 480;
      device->id=fm_fd>=0 ? (uint32_t)fm_external : 0;
      e->synth = midi_render;
      device->deadline = e->rendered;
      *out = (uintptr_t)device;
      callback(device, 0x3c7, 0);
    }
  }
  if(error)midi_output=NULL;
  CiukiAudioUnlock();
  return error;
}
uint32_t W32API midiOutClose(uintptr_t h) {
  CiukiAudioLock();
  struct midi *d = get(h);
  uint32_t r = !d ? 5 : (d->queued || d->pending || d->long_count) ? 65 : 0;
  if (!r) {
    r = callback(d, 0x3c8, 0);
    if (!r) {
      mi_disconnect_output(h);
      synth_reset();
      fm_close();
      midi_engine()->synth=NULL;wa_free(d);
      device = 0;midi_output=NULL;
    }
  }
  CiukiAudioUnlock();
  return r;
}
uint32_t W32API midiOutPrepareHeader(uintptr_t h, struct midi_header *p,
                                     uint32_t n) {
  if (!get(h))
    return 5;
  if (!p || n < sizeof(*p) || !p->data)
    return 11;
  if (p->flags & 4)
    return 65;
  p->flags |= 2;
  return 0;
}
uint32_t W32API midiOutUnprepareHeader(uintptr_t h, struct midi_header *p,
                                       uint32_t n) {
  if (!get(h))
    return 5;
  if (!p || n < sizeof(*p))
    return 11;
  if (p->flags & 4)
    return 65;
  p->flags &= ~2u;
  return 0;
}
uint32_t W32API midiOutShortMsg(uintptr_t h, uint32_t msg) {
  CiukiAudioLock();
  struct midi *d=get(h);
  uint32_t r = !d ? 5 : d->long_count ? WA_BUSY : synth_short(msg);
  CiukiAudioUnlock();
  return r==WA_BUSY ? 67 : r; /* MIDIERR_NOTREADY */
}
uint32_t W32API midiOutLongMsg(uintptr_t h, struct midi_header *p, uint32_t n) {
  if (!get(h))
    return 5;
  if (!p || n < sizeof(*p) || !p->data || !p->bytes)
    return 11;
  if (!(p->flags & 2))
    return 64;
  if (p->flags & 4)
    return 65;
  CiukiAudioLock();
  struct midi *d=get(h);
  if(!d){CiukiAudioUnlock();return 5;}
  if(fm_fd>=0) {
    if(d->long_count==32){CiukiAudioUnlock();return 67;}
    /* The caller retains a prepared header until MOM_DONE. Queue the whole
     * ownership transaction before sending any byte; a temporary full
     * native FIFO must never return an error after consuming a prefix. */
    p->flags=(p->flags&~1u)|4;d->long_headers[d->long_count++]=p;
    CiukiAudioUnlock();return 0;
  }
  struct wa_engine *e = midi_engine();
  uint32_t r = e->callback_count == WA_CALLBACKS
                   ? 4
                   : synth_long((const void *)p->data, p->bytes);
  if (!r) {
    p->flags = (p->flags & ~1u) | 4;
    midi_done(device, p, e->consumed);
  }
  CiukiAudioUnlock();
  return r;
}
uint32_t W32API midiOutReset(uintptr_t h) {
  CiukiAudioLock();
  struct midi *d = get(h);
  uint32_t r = !d ? 5 : 0;
  if (d) {
    if (d->queued+d->long_count > WA_CALLBACKS - midi_engine()->callback_count)
      r = 4;
    else {
      for (unsigned i = 0; i < d->queued; i++) {
        midi_done(d, d->headers[i], midi_engine()->consumed);
      }
      for(unsigned i=0;i<d->long_count;i++)midi_done(d,d->long_headers[i],midi_engine()->consumed);
      d->long_count=0;d->retry_at=0;
      for (unsigned i = 0; i < midi_engine()->callback_count; i++) {
        struct wa_event *v = &midi_engine()->events[i];
        if (v->handle == h && v->message == 0x3c9) {
          v->due = midi_engine()->consumed;
          if (v->completion_flags) {
            *v->completion_flags = (*v->completion_flags & ~4u) | 1;
            v->completion_flags = 0;
          }
        }
      }
      d->queued = d->offset = d->scheduled = 0;
      d->deadline = midi_engine()->rendered;
      d->remainder = 0;
      synth_reset();
    }
  }
  CiukiAudioUnlock();
  return r;
}
uint32_t W32API midiOutSetVolume(uintptr_t h, uint32_t v) {
  CiukiAudioLock();
  struct midi *d=get(h);
  if(h && h!=UINT32_MAX && !d){CiukiAudioUnlock();return 5;}
  if(d && d->id){CiukiAudioUnlock();return 8;}
#if !defined(W32_HOST_MODEL) || defined(MPLAYER_TEST_FM)
  if(fm_fd>=0 && fm_volume(v)){CiukiAudioUnlock();return 6;}
#endif
  midi_volume = v;
  wa_synth_volume(v);
  CiukiAudioUnlock();
  return 0;
}
uint32_t W32API midiOutGetVolume(uintptr_t h, uint32_t *v) {
  if (!v)
    return 11;
  CiukiAudioLock();struct midi *d=get(h);
  if(h && h!=UINT32_MAX && !d){CiukiAudioUnlock();return 5;}
  if(d && d->id){CiukiAudioUnlock();return 8;}
  *v = midi_volume;
  CiukiAudioUnlock();
  return 0;
}
uint32_t W32API midiOutGetID(uintptr_t h, uint32_t *id) {
  if (!id)
    return 11;
  CiukiAudioLock();struct midi *d=get(h);
  if(!d){CiukiAudioUnlock();return 5;}
  *id = d->id;CiukiAudioUnlock();
  return 0;
}
/* Counts the frames rendered since the last call while the stream plays. */
static void stream_clock(struct midi *d, uint64_t now) {
  if (d->stream && !d->paused && now > d->clock)
    d->played += now - d->clock;
  d->clock = now;
}
uint32_t W32API midiStreamOpen(uintptr_t *out, uint32_t *id, uint32_t count,
                               uintptr_t cb, uintptr_t user, uint32_t flags) {
  if (!id || count != 1)
    return 11;
  uint32_t r = midiOutOpen(out, *id, cb, user, flags);
  if (!r) {
    device->stream = 1;
    device->paused = 1;
    device->clock = midi_engine()->rendered;
  }
  return r;
}
uint32_t W32API midiStreamClose(uintptr_t h) { return midiOutClose(h); }
uint32_t W32API midiStreamProperty(uintptr_t h, uint32_t *p, uint32_t flags) {
  struct midi *d = get(h);
  if (!d)
    return 5;
  if (!p || p[0] != 8 || !(flags & 0xc0000000) ||
      (flags & 0xc0000000) == 0xc0000000 || !(flags & 3) || (flags & 3) == 3)
    return 11;
  uint32_t *v = flags & 2 ? &d->tempo : &d->division;
  if (flags & 0x80000000) {
    if (!p[1] || ((flags & 2) && p[1] > 0xffffff))
      return 11;
    if (flags & 1) {
      if (p[1] > 65535)
        return 11;
      if (p[1] & 0x8000) {
        int fps = -(int8_t)(p[1] >> 8);
        if (!(p[1] & 255) || (fps != 24 && fps != 25 && fps != 29 && fps != 30))
          return 11;
      }
    }
    *v = p[1];
  } else
    p[1] = *v;
  return 0;
}
static int valid_events(const struct midi_header *p) {
  uint32_t at = 0;
  while (at < p->bytes) {
    if (p->bytes - at < 12)
      return 0;
    const uint8_t *b = (const void *)p->data;
    uint32_t event = w32_u32(b + at + 8), step = 12;
    if (((event >> 24 & 0xbf) == 1 && !(event & 0xffffff)) ||
        w32_u32(b + at + 4))
      return 0;
    if (event & 0x80000000) {
      uint32_t n = event & 0xffffff;
      step += (n + 3) & ~3u;
    }
    if (step > p->bytes - at)
      return 0;
    at += step;
  }
  return 1;
}
uint32_t W32API midiStreamOut(uintptr_t h, struct midi_header *p, uint32_t n) {
  struct midi *d = get(h);
  if (!d || !d->stream)
    return 5;
  if (!p || n < sizeof(*p) || !p->data || p->bytes >= 65536 || !valid_events(p))
    return 11;
  if (!(p->flags & 2))
    return 64;
  if (p->flags & 4)
    return 65;
  CiukiAudioLock();
  if (d->queued == 32) {
    CiukiAudioUnlock();
    return 4;
  }
  p->flags = (p->flags & ~1u) | 4;
  d->headers[d->queued++] = p;
  CiukiAudioUnlock();
  return 0;
}
uint32_t W32API midiStreamRestart(uintptr_t h) {
  struct midi *d = get(h);
  if (!d || !d->stream)
    return 5;
  CiukiAudioLock();
  stream_clock(d, midi_engine()->rendered);
  d->paused = 0;
  CiukiAudioUnlock();
  return 0;
}
uint32_t W32API midiStreamPause(uintptr_t h) {
  struct midi *d = get(h);
  if (!d || !d->stream)
    return 5;
  CiukiAudioLock();
  stream_clock(d, midi_engine()->rendered);
  d->paused = 1;
  CiukiAudioUnlock();
  return 0;
}
uint32_t W32API midiStreamStop(uintptr_t h) {
  uint32_t r = midiOutReset(h);
  if (!r) {
    CiukiAudioLock();
    /* WINE_MSM_STOP: the position returns to zero. */
    device->paused = 1;
    device->played = device->last_played = 0;
    device->pulses = 0;
    device->clock = midi_engine()->rendered;
    CiukiAudioUnlock();
  }
  return r;
}
/* fx-gap61 w32r4: midiStreamPosition (Wine 10.0 dlls/winmm/winmm.c,
 * midistream_get_playing_position and midistream_get_current_pulse) on the
 * mixer clock. TIME_MIDI is a song position (sixteenth notes) for a
 * PPQN time division; TIME_SMPTE, TIME_BYTES, TIME_SAMPLES and unknown
 * types answer TIME_MS, as Wine does. */
#define MIDI_TIME_MS 1u
#define MIDI_TIME_MIDI 0x10u
#define MIDI_TIME_TICKS 0x20u
static uint32_t stream_ms(uint64_t frames) {
  uint32_t rate = midi_engine()->rate;
  return rate ? (uint32_t)(frames * 1000u / rate) : 0;
}
static uint32_t stream_pulse(const struct midi *d) {
  uint32_t delta = stream_ms(d->played) - stream_ms(d->last_played), pulses = 0;
  if (d->division > 0x8000) { /* SMPTE: frames per second times ticks per frame */
    uint32_t fps = 256u - (d->division >> 8 & 255u), sub = d->division & 255u;
    pulses = delta * fps * sub / 1000u;
  } else if (d->division && d->tempo)
    pulses = (uint32_t)((uint64_t)delta * d->division * 1000u / d->tempo);
  return d->pulses + pulses;
}
uint32_t W32API midiStreamPosition(uintptr_t h, uint32_t *time, uint32_t bytes) {
  CiukiAudioLock();
  struct midi *d = get(h);
  uint32_t r = 0;
  if (!d || !d->stream)
    r = 5;
  else if (!time || bytes != 12) /* sizeof(MMTIME) */
    r = 11;
  else {
    stream_clock(d, midi_engine()->rendered);
    switch (time[0]) {
    case MIDI_TIME_MIDI:
      if (d->division < 0x8000) {
        uint32_t division = d->division > 24 ? d->division : 24, pulses = stream_pulse(d);
        time[1] = (pulses + division / 8) / (division / 4);
        if (!time[1] && pulses)
          time[1]++;
        break;
      }
      /* fall through */
    default:
      time[0] = MIDI_TIME_MS;
      /* fall through */
    case MIDI_TIME_MS:
      time[1] = stream_ms(d->played);
      break;
    case MIDI_TIME_TICKS:
      time[1] = stream_pulse(d);
      break;
    }
  }
  CiukiAudioUnlock();
  return r;
}
/* fx-gap61 w32r4: midiOutMessage (Wine 10.0 dlls/winmm/winmm.c). An open
 * handle passes the message to its driver, which in CiukiOS is this file:
 * the MODM_* messages map onto the functions above, as a Windows 98 MIDI
 * driver's modMessage answers them; MODM_OPEN and MODM_CLOSE are refused
 * (Wine: "can't handle OPEN or CLOSE message"), an unknown message gets
 * the driver answer MMSYSERR_NOTSUPPORTED. A device ID (or MIDI_MAPPER)
 * receives the physical-feature queries of MMDRV_PhysicalFeatures. */
static uint32_t physical_features(uint32_t message, uintptr_t p1, uintptr_t p2) {
  switch (message) {
  case 0x801: { /* DRV_QUERYDRVENTRY: the driver file, winmm.dll itself */
    static const char name[] = "winmm.dll";
    char *out = (char *)p1;
    uint32_t cap = p2 & 0xffffu;
    if (out && cap) {
      uint32_t i = 0;
      for (; name[i] && i + 1 < cap; i++)
        out[i] = name[i];
      out[i] = 0;
    }
    return 0;
  }
  case 0x802: /* DRV_QUERYDEVNODE */
    *(uint32_t *)p1 = 0;
    return 0;
  case 0x803: /* DRV_QUERYNAME */
  case 0x804: /* DRV_QUERYDRIVERIDS */
    return 0;
  case 0x805: /* DRV_QUERYMAPPABLE: no separate mapper driver */
    return 0;
  case 0x2015: { /* DRVM_MAPPER_PREFERRED_GET: the saved MIDI endpoint, else none */
    uint32_t preferred = (uint32_t)preferred_fm(), chosen = UINT32_MAX;
    for (uint32_t n = 1; preferred && n <= 3; n++)
      if (native_endpoint(n) == preferred)
        chosen = n;
    *(uint32_t *)p1 = chosen;
    *(uint32_t *)p2 = 0;
    return 0;
  }
  case 0x80c: /* DRV_QUERYDEVICEINTERFACE */
  case 0x80d: /* DRV_QUERYDEVICEINTERFACESIZE: no device interface */
    return 8;
  default:
    return 11;
  }
}
uint32_t W32API midiOutMessage(uintptr_t h, uint32_t message, uintptr_t p1, uintptr_t p2) {
  CiukiAudioLock();
  struct midi *d = get(h);
  CiukiAudioUnlock();
  if (!d) {
    if (message == 1) { /* MODM_GETNUMDEVS without a handle (Wine's special case) */
      *(uint32_t *)p1 = midiOutGetNumDevs();
      return 0;
    }
    if (h < midiOutGetNumDevs() || h == UINT32_MAX || h == 0xffffu)
      return physical_features(message, p1, p2);
    return 5;
  }
  switch (message) {
  case 1: /* MODM_GETNUMDEVS */
    return midiOutGetNumDevs();
  case 2: /* MODM_GETDEVCAPS (MIDIOUTCAPS of Windows 98 drivers: ANSI) */
    return midiOutGetDevCapsA(h, (void *)p1, (uint32_t)p2);
  case 3: /* MODM_OPEN */
  case 4: /* MODM_CLOSE */
    return 8;
  case 5:
    return midiOutPrepareHeader(h, (struct midi_header *)p1, (uint32_t)p2);
  case 6:
    return midiOutUnprepareHeader(h, (struct midi_header *)p1, (uint32_t)p2);
  case 7: /* MODM_DATA */
    return midiOutShortMsg(h, (uint32_t)p1);
  case 8: /* MODM_LONGDATA */
    return midiOutLongMsg(h, (struct midi_header *)p1, (uint32_t)p2);
  case 9:
    return midiOutReset(h);
  case 10:
    return midiOutGetVolume(h, (uint32_t *)p1);
  case 11:
    return midiOutSetVolume(h, (uint32_t)p1);
  default: /* MODM_CACHEPATCHES/CACHEDRUMPATCHES (no patch cache) and the rest */
    return 8;
  }
}
void wa_midi_tick(void) {
  struct midi *d = device;
  if (!d)
    return;
  struct wa_engine *e = midi_engine();
  uint64_t now = e->rendered;
  stream_clock(d, now);
  if(now<d->retry_at)return;
  while(d->long_count && (!native_long_data ||
        native_long_data==(const uint8_t *)d->long_headers[0]->data)) {
    if(e->callback_count==WA_CALLBACKS)return;
    struct midi_header *p=d->long_headers[0];
    uint32_t r=synth_long((const uint8_t *)p->data,p->bytes);
    if(r==WA_BUSY){d->retry_at=now+(e->rate+999)/1000;return;}
    if(midi_done(d,p,now+1))return;
    for(unsigned i=1;i<d->long_count;i++)d->long_headers[i-1]=d->long_headers[i];
    d->long_count--;
  }
  if(!d->stream)return;
  if (d->paused) {
    d->deadline++;
    if (d->scheduled)
      d->next_deadline++;
    return;
  }
  if (!d->queued) {
    d->deadline = now;
    return;
  }
  for (unsigned quota = 0; quota < 64 && d->queued; quota++) {
    struct midi_header *p = d->headers[0];
    if (d->offset == p->bytes) {
      if (midi_done(d, p, now + 1))
        return;
      for (unsigned i = 0; i + 1 < d->queued; i++)
        d->headers[i] = d->headers[i + 1];
      d->queued--;
      d->offset = d->scheduled = 0;
      continue;
    }
    const uint8_t *b = (const void *)p->data;
    uint32_t event = w32_u32(b + d->offset + 8);
    if (!d->scheduled) {
      uint32_t delta = w32_u32(b + d->offset);
      uint64_t duration = (uint64_t)delta * d->tempo,
               denom = (uint64_t)d->division * 1000000;
      if (d->division & 0x8000) {
        unsigned fps = (unsigned)-(int8_t)(d->division >> 8);
        duration = (uint64_t)delta * (fps == 29 ? 1001 : 1);
        denom = (fps == 29 ? 30000 : fps) * (d->division & 255);
      }
      uint64_t rem = (duration % denom) * e->rate + d->remainder;
      d->next_deadline =
          d->deadline + (duration / denom) * e->rate + rem / denom;
      d->next_remainder = rem % denom;
      d->scheduled = 1;
    }
    if (now < d->next_deadline)
      return;
    if (e->callback_count + 2 >= WA_CALLBACKS)
      return;
    uint32_t type = event >> 24 & 0xbf, result=0;
    if(type==0)result=synth_short(event&0xffffff);
    else if(type==0x80)result=synth_long(b+d->offset+12,event&0xffffff);
    /* Preserve both the scheduled delta and byte cursor across a partial
     * native FM write. Retrying must neither duplicate nor discard bytes. */
    if(result==WA_BUSY){d->retry_at=now+(e->rate+999)/1000;return;}
    d->deadline = d->next_deadline;
    d->remainder = d->next_remainder;
    d->scheduled = 0;
    if (w32_u32(b + d->offset)) { /* the event's delta has elapsed */
      d->pulses += w32_u32(b + d->offset);
      d->last_played = d->played;
    }
    if (event & 0x40000000) {
      struct wa_event v = {.due = now + 1,
                           .callback = d->callback,
                           .handle = (uintptr_t)d,
                           .message = 0x3ca,
                           .p1 = (uintptr_t)p};
      wa_event(e, &v);
    }
    d->offset += 12;
    if (type == 1)
      d->tempo = event & 0xffffff;
    if (event & 0x80000000)
      d->offset += ((event & 0xffffff) + 3) & ~3u;
  }
}

#include "midi_input.inc"
/* Windows permits one output for an input. Output-only devices do not
 * become thru sources merely because they use a UART. */
uint32_t W32API midiConnect(uintptr_t from, uintptr_t to, void *reserved) {
  CiukiAudioLock();
  struct midi_input *in=mi_get(from);
  uint32_t error=(!in && !get(from)) || !get(to) ? 5 : reserved ? 11 : !in ? 8 : in->output ? 67 : 0;
  if(!error)in->output=to;
  CiukiAudioUnlock();
  return error;
}
uint32_t W32API midiDisconnect(uintptr_t from, uintptr_t to, void *reserved) {
  CiukiAudioLock();struct midi_input *in=mi_get(from);
  uint32_t error=(!in && !get(from)) || !get(to) ? 5 : reserved ? 11 : !in ? 8 : 0;
  if(!error && in->output==to)in->output=0;
  CiukiAudioUnlock();return error;
}
static uint32_t cache_patches(uintptr_t h, uint16_t *patches, uint32_t flags) {
  CiukiAudioLock();
  uint32_t error=!get(h) ? 5 : !patches ? 11 : flags<1 || flags>4 ? 10 : 8;
  CiukiAudioUnlock();
  return error;
}
uint32_t W32API midiOutCachePatches(uintptr_t h, uint32_t bank_id, uint16_t *patches, uint32_t flags) {
  (void)bank_id;
  return cache_patches(h,patches,flags);
}
uint32_t W32API midiOutCacheDrumPatches(uintptr_t h, uint32_t patch, uint16_t *keys, uint32_t flags) {
  (void)patch;
  return cache_patches(h,keys,flags);
}
