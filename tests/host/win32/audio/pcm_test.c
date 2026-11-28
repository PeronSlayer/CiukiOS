/* Authored arithmetic oracle over production renderer and COM implementation.
 */
#include "../../../../sdk/win32/audio/audio.h"
#include "../../../../sdk/win32/audio/dsound.c"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct wa_engine engine;
static uint64_t consumed;
static uint32_t generation = 7;
static int refuse, partial;
static int16_t captured[32768];
static uint32_t capture_frames;
static uintptr_t events[1024];
static unsigned event_count;
static uint32_t allocated;
int wa_capture_native(uint32_t n,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d) {
  (void)n; (void)a; (void)b; (void)c; (void)d; return -19;
}
int W32API SetEvent(void *event) { (void)event; return 1; }
/* fx-wormsupd12u: the production budget of wa_alloc (runtime.c) when set. */
static int private_cap;
void *wa_alloc(uint32_t n) {
  if (private_cap && allocated + n > WA_PRIVATE_LIMIT - sizeof(struct wa_engine))
    return 0;
  uint32_t *p = calloc(1, n + 16);
  assert(p);
  *p = n;
  allocated += n;
  return p + 4;
}
void wa_free(void *p) {
  if (p) {
    uint32_t *q = (uint32_t *)p - 4;
    allocated -= *q;
    free(q);
  }
}
uint32_t wa_private_bytes(void) { return allocated + sizeof(engine); }
/* fx-wormsupd12u: DirectSound's buffer memory (dsound.c title_alloc), the
 * program's own, counted apart from the personality's private budget. */
static uint64_t title_allocated;
void *wa_title_alloc(uint32_t n) {
  uint32_t *p = calloc(1, (size_t)n + 16);
  assert(p);
  *p = n;
  title_allocated += n;
  return p + 4;
}
void wa_title_free(void *p) {
  if (p) {
    uint32_t *q = (uint32_t *)p - 4;
    title_allocated -= *q;
    free(q);
  }
}
static char ds_records[32][200];
static unsigned ds_record_count;
void wa_dsound_record(const char *text) {
  if (ds_record_count < 32)
    snprintf(ds_records[ds_record_count], sizeof(ds_records[0]), "%s", text);
  ds_record_count++;
}
void W32API CiukiAudioLock(void) {}
static unsigned signals, quiet;
void W32API CiukiAudioUnlock(void) { signals++; }
void W32API CiukiAudioUnlockQuiet(void) { quiet++; }
static unsigned sound_notices;
static uintptr_t sound_hwnd;
void W32API CiukiAudioNotify(uint32_t kind,uintptr_t hwnd) {
  assert(kind==CIUKI_SOUND_DSOUND); sound_notices++; sound_hwnd=hwnd;
}
struct wa_engine *W32API CiukiAudioAcquire(uint32_t r, uint32_t *error) {
  *error = wa_open(&engine, r);
  return *error ? 0 : &engine;
}
struct wa_engine *wa_process_engine(void) { return &engine; }
static int open_mock(void *p, uint32_t rate) {
  (void)p;
  (void)rate;
  return refuse ? -12 : 0;
}
static int status_mock(void *p, uint64_t *n, uint32_t *g) {
  (void)p;
  *n = consumed;
  *g = generation;
  return 0;
}
static int write_mock(void *p, const int16_t *v, uint32_t n) {
  (void)p;
  if (partial && (uint32_t)partial < n)
    n = (uint32_t)partial;
  assert(capture_frames + n <= 16384);
  memcpy(captured + capture_frames * 2, v, n * 4);
  capture_frames += n;
  return (int)n;
}
static void close_mock(void *p) { (void)p; }
static void dispatch_mock(void *p, const struct wa_event *v) {
  (void)p;
  assert(event_count < 1024);
  events[event_count++] = v->message == 0x3bd ? v->p1 : v->callback.target;
}
static void reset_engine(unsigned rate) {
  assert(engine.source_count == 0);
  struct wa_transport t = {0,          open_mock,  status_mock,
                           write_mock, close_mock, dispatch_mock};
  wa_init(&engine, &t);
  consumed = 0;
  capture_frames = event_count = 0;
  partial = refuse = 0;
  assert(wa_open(&engine, rate) == 0);
}
static struct wa_format format(unsigned bits, unsigned channels,
                               unsigned rate) {
  struct wa_format f = {
      1,    channels, rate, rate * channels * bits / 8, channels * bits / 8,
      bits, 0};
  return f;
}
static int oracle_sample(const uint8_t *p, unsigned bits) {
  return bits == 8 ? ((int)*p - 128) * 256 : (int16_t)(p[0] | p[1] << 8);
}
static void exact_pcm(void) {
  unsigned rates[] = {11025, 22050, 44100, 48000},
           outputs[] = {22050, 44100, 48000};
  for (unsigned oi = 0; oi < 3; oi++)
    for (unsigned ri = 0; ri < 4; ri++)
      for (unsigned bits = 8; bits <= 16; bits += 8)
        for (unsigned channels = 1; channels <= 2; channels++) {
          reset_engine(outputs[oi]);
          struct wa_format f = format(bits, channels, rates[ri]);
          struct wa_source s;
          wa_source_init(&s, &f);
          struct wa_samples *m = wa_alloc(sizeof(*m) + 997 * f.align);
          m->refs = 1;
          m->bytes = 997 * f.align;
          for (unsigned i = 0; i < m->bytes; i++)
            m->data[i] = (uint8_t)(i * 97 + 13);
          s.samples = m;
          s.looping = s.playing = 1;
          s.flags = WA_GLOBAL;
          assert(!wa_register(&engine, &s));
          uint64_t phase = 0;
          unsigned produced = 0;
          int16_t out[512];
          while (produced < 2048) {
            unsigned batch = produced % 3 == 0   ? 1
                             : produced % 3 == 1 ? 17
                                                 : 256;
            if (batch > 2048 - produced)
              batch = 2048 - produced;
            if (produced > 400 && produced < 800) {
              s.volume = -600;
              s.pan = 3000;
              s.frequency = 33075;
            } else {
              s.volume = 0;
              s.pan = -1000;
              s.frequency = f.rate;
            }
            wa_source_gain(&s);
            unsigned n = wa_render(&engine, out, batch);
            assert(n == batch);
            for (unsigned i = 0; i < n; i++) {
              uint32_t frame = (uint32_t)(phase / engine.rate) % 997,
                       rem = (uint32_t)(phase % engine.rate),
                       next = (frame + 1) % 997;
              for (unsigned c = 0; c < 2; c++) {
                unsigned channel = channels == 1 ? 0 : c;
                int a = oracle_sample(
                        m->data + frame * f.align + channel * bits / 8, bits),
                    b = oracle_sample(
                        m->data + next * f.align + channel * bits / 8, bits);
                int64_t v = a + (int64_t)(b - a) * rem / engine.rate;
                v = v * s.gain[c] / 32768;
                assert(out[i * 2 + c] == v);
              }
              phase += s.frequency;
            }
            engine.accepted += n;
            wa_consumed(&engine, engine.accepted);
            assert(s.heard == (phase / engine.rate) % 997);
            assert(s.heard_fraction == phase % engine.rate);
            produced += n;
          }
          wa_unregister(&engine, &s);
          wa_free(m);
        }
}
static void transport_and_epochs(void) {
  for (unsigned r = 22050; r <= 48000; r = r == 22050   ? 44100
                                           : r == 44100 ? 48000
                                                        : 48001) {
    reset_engine(r);
    struct wa_source s;
    struct wa_format f = format(16, 2, r);
    wa_source_init(&s, &f);
    struct wa_samples *m = wa_alloc(sizeof(*m) + 4096);
    m->bytes = 4096;
    m->refs = 1;
    for (unsigned i = 0; i < 4096; i++)
      m->data[i] = (uint8_t)i;
    s.samples = m;
    s.playing = s.looping = 1;
    wa_register(&engine, &s);
    partial = 37;
    for (unsigned i = 0; i < 40; i++) {
      assert(!wa_pump(&engine));
      assert(engine.accepted - engine.consumed <= 512);
    }
    assert(engine.accepted == 512);
    assert(!s.heard);
    consumed = 193;
    assert(!wa_pump(&engine));
    assert(s.heard == 193);
    assert(wa_write_cursor(&engine, &s) == ((193 + 512) % 1024) * 4);
    wa_position(&s, 80);
    consumed = 400;
    assert(!wa_pump(&engine));
    assert(s.heard == 20);
    wa_unregister(&engine, &s);
    wa_free(m);
  }
}
static void notifications_and_wave(void) {
  reset_engine(44100);
  struct wa_format f = format(16, 1, 44100);
  struct wa_source s;
  wa_source_init(&s, &f);
  struct wa_samples *m = wa_alloc(sizeof(*m) + 16);
  m->bytes = 16;
  m->refs = 1;
  s.samples = m;
  s.playing = 1;
  s.notifications = 3;
  s.notify[0] = (struct wa_notify){4, 41};
  s.notify[1] = (struct wa_notify){12, 42};
  s.notify[2] = (struct wa_notify){WA_STOP, 43};
  wa_register(&engine, &s);
  wa_pump(&engine);
  assert(!event_count);
  consumed = 8;
  wa_pump(&engine);
  wa_dispatch(&engine);
  assert(event_count == 3 && events[0] == 41 && events[1] == 42 &&
         events[2] == 43);
  wa_unregister(&engine, &s);
  wa_free(m);
  reset_engine(44100);
  struct wa_source w;
  wa_source_init(&w, &f);
  w.wave = 1;
  w.handle = 123;
  wa_register(&engine, &w);
  int16_t a[3] = {1, 2, 3}, b[2] = {4, 5};
  struct wa_header h[2] = {
      {.data = (void *)a, .bytes = 6, .flags = WA_PREPARED},
      {.data = (void *)b, .bytes = 4, .flags = WA_PREPARED}};
  assert(!wa_write(&engine, &w, h));
  assert(!wa_write(&engine, &w, h + 1));
  wa_pump(&engine);
  assert(!(h[0].flags & WA_DONE));
  consumed = 3;
  wa_pump(&engine);
  wa_dispatch(&engine);
  assert(event_count == 1 && events[0] == (uintptr_t)h);
  assert(h[0].flags & WA_DONE);
  assert(h[1].flags & WA_QUEUED);
  assert(!wa_reset(&engine, &w));
  wa_dispatch(&engine);
  assert(event_count == 2 && events[1] == (uintptr_t)(h + 1));
  assert(h[1].flags & WA_DONE);
  assert(!w.heard_samples && !engine.header_count);
  wa_unregister(&engine, &w);
  reset_engine(44100);
  wa_source_init(&w, &f);
  w.wave = 1;
  w.handle = 124;
  wa_register(&engine, &w);
  struct wa_header quota[65];
  for (unsigned i = 0; i < 65; i++) {
    quota[i] =
        (struct wa_header){.data = (void *)a, .bytes = 6, .flags = WA_PREPARED};
    assert(wa_write(&engine, &w, &quota[i]) == (i == 64 ? 4 : 0));
  }
  assert(!wa_reset(&engine, &w));
  wa_dispatch(&engine);
  assert(!engine.header_count);
  wa_unregister(&engine, &w);
}
static void com_buffers(void) {
  reset_engine(44100);
  struct com *d, *b, *copy;
  assert(!DirectSoundCreate(0, &d, 0));
  struct wa_format f = format(16, 1, 22050);
  struct desc desc = {sizeof(desc), 0x80 | 0x40 | 0x20 | 0x100, 20, 0, &f, {0}};
  assert(!create_buffer(d, &desc, &b, 0));
  void *p, *q;
  uint32_t n, m;
  assert(!lock_buffer(b, 18, 6, &p, &n, &q, &m, 0) && n == 2 && m == 4);
  memset(p, 17, n);
  memset(q, 23, m);
  assert(!unlock_buffer(b, p, n, q, m));
  assert(!duplicate(d, b, &copy));
  assert(buf(copy)->source.samples == buf(b)->source.samples);
  assert(!set_volume(b, -600));
  assert(!set_pan(b, 10000));
  assert(!set_frequency(b, 11025));
  assert(!cooperative(d,(void *)0x1234,1));
  /* fx-q3mesa: a game frame's cursor read, Lock and Unlock do not wake the
   * mixer worker; Play does. */
  unsigned signalled = signals, quieted = quiet;
  uint32_t played, written;
  for (unsigned i = 0; i < 3; i++) {
    assert(!position(b, &played, &written));
    assert(!lock_buffer(b, 0, 8, &p, &n, &q, &m, 0) && n == 8 && !m);
    assert(!unlock_buffer(b, p, n, q, m));
  }
  assert(signals == signalled && quiet == quieted + 9);
  assert(!play(b, 0, 0, 1));
  assert(signals == signalled + 1);
  assert(sound_notices==1 && sound_hwnd==0x1234);
  wa_pump(&engine);
  assert(!stop(b));
  assert(!restore(b));
  assert(!release(copy));
  assert(!release(b));
  struct desc primary = {sizeof(primary), 1, 0, 0, 0, {0}};
  assert(!create_buffer(d, &primary, &b, 0));
  /* fx-wormsupd12u: Windows answers DSERR_PRIOLEVELNEEDED (Wine 10.0
   * primary.c PrimaryBufferImpl_Lock). */
  assert(lock_buffer(b, 0, 4, &p, &n, &q, &m, 0) == DSERR_PRIOLEVELNEEDED);
  assert(!cooperative(d, 0, 4));
  assert(!lock_buffer(b, 0, 4, &p, &n, &q, &m, 0));
  assert(!unlock_buffer(b, p, n, q, m));
  release(b);
  desc.flags = 0x10 | 0x80 | 0x20;
  assert(!create_buffer(d, &desc, &b, 0));
  struct buffer *spatial = buf(b);
  assert(!s_set_pos(&spatial->spatial, 2, 0, 0, 1));
  assert(spatial->source.gain[1] == 32768);
  assert(!commit(&dev(d)->listener));
  assert(spatial->source.gain[0] == 0 && spatial->source.gain[1] == 16384);
  assert(!s_set_mode(&spatial->spatial, 2, 0));
  assert(spatial->source.gain[0] == 32768 && spatial->source.gain[1] == 32768);
  release(b);
  release(d);
  assert(!allocated);
}
static void gain_and_saturation(void){
 for(int db=0;db>-10000;db--)assert(wa_db_gain(db)==(uint32_t)llround(32768*pow(10,db/2000.0)));
 assert(!wa_db_gain(-10000));reset_engine(44100);
 struct wa_format f=format(16,1,44100);struct wa_source a,b;wa_source_init(&a,&f);wa_source_init(&b,&f);
 struct wa_samples *m=wa_alloc(sizeof(*m)+2);m->refs=2;m->bytes=2;w32_put16(m->data,32767);
 a.samples=b.samples=m;a.playing=b.playing=a.looping=b.looping=1;
 a.flags=WA_GLOBAL;wa_register(&engine,&a);wa_register(&engine,&b);int16_t out[2];
 engine.volume[0]=engine.volume[1]=32767;assert(wa_render(&engine,out,1)==1);assert(out[0]==32766&&out[1]==32766);
 engine.accepted++;wa_consumed(&engine,engine.accepted);engine.focused=0;engine.volume[0]=engine.volume[1]=65535;
 assert(wa_render(&engine,out,1)==1&&out[0]==32767&&out[1]==32767);
 engine.accepted++;wa_consumed(&engine,engine.accepted);engine.focused=1;
 assert(wa_render(&engine,out,1)==1&&out[0]==32767&&out[1]==32767);
 wa_unregister(&engine,&a);wa_unregister(&engine,&b);wa_free(m);
}
static void spatial_numerics(void) {
  reset_engine(44100);
  struct com *d,*b,*primary;
  assert(!DirectSoundCreate(0,&d,0));
  struct wa_format f=format(16,1,22050);
  struct desc desc={sizeof(desc),0x10|0x20|0x80,64,0,&f,{0}};
  desc.algorithm.a=1;
  assert(create_buffer(d,&desc,&b,0)==DSERR_CONTROLUNAVAIL && !b);
  desc.algorithm.a=0;
  desc.flags|=0x40;
  assert(create_buffer(d,&desc,&b,0)==DSERR_INVALIDPARAM && !b);
  desc.flags&=~0x40u;
  assert(!create_buffer(d,&desc,&b,0));
  struct buffer *s=buf(b); struct com *sc=&s->spatial,*lc;
  void *view=0;
  assert(query(d,&iid_listener,&view)==E_NOINTERFACE && !view);
  struct desc pd={sizeof(pd),0x11,0,0,0,{0}};
  assert(!create_buffer(d,&pd,&primary,0));
  lc=&buf(primary)->listener;
  assert(!query(primary,&iid_listener,&view) && view==lc); release(view);
  assert(!query(lc,&iid_unknown,&view) && view==primary); release(view);
  assert(query(primary,&iid_spatial,&view)==E_NOINTERFACE);
  const struct {float x,y,z,rolloff,maximum; double left,right;} rows[]={
    {0,0,0,1,1e9,1,1}, {0,0,2,1,1e9,.5,.5},
    {2,0,0,1,1e9,0,.5}, {-2,0,0,1,1e9,.5,0},
    {0,2,0,1,1e9,.5,.5}, {0,0,8,1,4,.25,.25},
    {0,0,3,2,1e9,.2,.2}, {0,0,50,0,1e9,1,1}};
  for (unsigned i=0;i<sizeof(rows)/sizeof(*rows);i++) {
    assert(!s_set_max(sc,rows[i].maximum,0));
    assert(!l_set_rolloff(lc,rows[i].rolloff,0));
    assert(!s_set_pos(sc,rows[i].x,rows[i].y,rows[i].z,0));
    assert(abs((int)s->source.gain[0]-(int)(32768*rows[i].left))<=1);
    assert(abs((int)s->source.gain[1]-(int)(32768*rows[i].right))<=1);
  }
  assert(!l_set_rolloff(lc,1,0)); assert(!l_set_pos(lc,0,0,1,0));
  assert(!s_set_pos(sc,0,0,2,0)); assert(s->source.gain[0]==32768);
  assert(!l_set_pos(lc,0,0,0,0));
  assert(!l_set_orientation(lc,1,0,0,0,1,0,0));
  assert(s->source.gain[0]==16384 && s->source.gain[1]==0);
  assert(!l_set_orientation(lc,0,0,1,0,1,0,0));
  s->source.flags|=0x20000;
  assert(!s_set_max(sc,2,0)); assert(!s_set_pos(sc,0,0,3,0));
  assert(!s->source.gain[0] && !s->source.gain[1]);
  s->source.flags&=~0x20000u; assert(!s_set_max(sc,1e9f,0));
  for (int i=-1000;i<=1000;i++) {
    float cosine=i/1000.0f;
    assert(fabs(angle_degrees(cosine)-acos((double)cosine)*180/3.141592653589793)<.0041);
  }
  assert(!l_set_rolloff(lc,1,0)); assert(!s_set_pos(sc,0,0,1,0));
  assert(!s_set_cones(sc,60,120,0)); assert(!s_set_conevol(sc,-6000,0));
  /* Source points directly towards, 45 degrees from, or away from listener. */
  assert(!s_set_cone(sc,0,0,-1,0)); assert(s->source.gain[0]==32768);
  assert(!s_set_cone(sc,1,0,-1,0));
  assert(abs((int)s->source.gain[0]-(int)llround(32768*pow(10,-3000/2000.0)))<=2);
  assert(!s_set_cone(sc,0,0,1,0)); assert(s->source.gain[0]==wa_db_gain(-6000));
  assert(s_set_cones(sc,200,100,0)==DSERR_INVALIDPARAM);
  assert(!s_set_conevol(sc,0,0));
  assert(!s_set_vel(sc,0,0,-36,0));
  assert(abs((int)s->source.frequency-24500)<=1); /* 22050*360/324 */
  assert(!l_set_vel(lc,0,0,36,0)); assert(abs((int)s->source.frequency-26950)<=1);
  assert(!l_set_distance(lc,.5f,0));
  assert(abs((int)s->source.frequency-(int)(22050.0*378/342))<=1);
  assert(!l_set_doppler(lc,0,0)); assert(s->source.frequency==22050);
  assert(!set_frequency(b,11025)); assert(s->source.frequency==11025);
  uint32_t hz; assert(!get_frequency(b,&hz) && hz==11025);
  assert(!l_set_doppler(lc,1,0));
  assert(!s_set_vel(sc,0,0,-100000,0)); assert(s->source.frequency==200000);
  assert(!s_set_mode(sc,2,0)); assert(s->source.frequency==11025 && s->source.gain[0]==32768);
  assert(!s_set_mode(sc,1,0)); assert(!s_set_vel(sc,0,0,0,0));
  assert(s->source.frequency==11025); /* head relative ignores listener velocity */
  assert(!s_set_pos(sc,2,0,0,1)); assert(!s_set_vel(sc,1,2,3,0));
  assert(s->live.position.z==1 && s->deferred.position.x==2);
  struct vector requested;
  assert(!s_get_pos(sc,&requested) && requested.x==2);
  assert(!l_set_rolloff(lc,2,1)); assert(!l_set_distance(lc,1,0));
  assert(dev(d)->live.rolloff==1 && dev(d)->deferred.rolloff==2);
  float requested_rolloff;
  assert(!l_get_rolloff(lc,&requested_rolloff) && requested_rolloff==2);
  assert(!commit(lc)); assert(s->live.position.x==2 && s->live.velocity.y==2);
  assert(dev(d)->live.rolloff==2 && dev(d)->live.distance==1);
  assert(s_set_pos(sc,NAN,0,0,0)==DSERR_INVALIDPARAM);
  assert(l_set_orientation(lc,0,0,0,0,1,0,0)==DSERR_INVALIDPARAM);
  assert(!l_set_orientation(lc,0,0,1e15f,0,1e15f,0,0));
  assert(!s_set_cone(sc,1e15f,1e15f,1e15f,0));
  assert(!s_set_pos(sc,1e15f,1e15f,1e15f,0));
  assert(s->source.gain[0]<=32768 && s->source.gain[1]<=32768);
  assert(!s_set_max(sc,10,1));
  assert(s_set_min(sc,20,0)==DSERR_INVALIDPARAM); /* pending state stays valid */
  assert(!s_set_pos(sc,5,0,0,1)); assert(!s_set_pos(sc,7,0,0,0));
  assert(!commit(lc) && s->live.position.x==7); /* same-field immediate wins */
  release(primary); release(b); release(d); assert(!allocated);
  puts("PASS 3D numerical pan/distance/cone/Doppler/orientation/head-relative/deferred oracles");
}
/* fx-wormsupd12u: Worms Armageddon 3.0 on trial upd12u (boot 84) was silent.
 * Its front end's DirectSound.dll (aeAudioOpenAudio, 0x100010A0) and its
 * match (wa.exe 0x4960C0/0x4961D0) both set DSSCL_PRIORITY, create the
 * primary buffer, SetFormat 22050 Hz 16-bit stereo and Play it with
 * DSBPLAY_LOOPING, and give up their sound when that Play fails; the match
 * then loads every effect and speech sample into its own buffer (flags
 * 0xE8, up to 499, about 6 MiB), the front end its 28 FESfx samples (0xE2). */
static int32_t render_peak;
static void advance(uint32_t frames) {
  int16_t out[512];
  while (frames) {
    uint32_t n = wa_render(&engine, out, frames < 256 ? frames : 256);
    assert(n);
    for (uint32_t i = 0; i < n * 2; i++)
      if (abs(out[i]) > render_peak)
        render_peak = abs(out[i]);
    engine.accepted += n;
    consumed = engine.accepted;
    wa_consumed(&engine, engine.accepted);
    wa_dispatch(&engine);
    frames -= n;
  }
}
static struct com *loaded(struct com *d, uint32_t flags, struct wa_format *f,
                          uint32_t bytes, int16_t value) {
  struct desc desc = {20, flags, bytes, 0, f, {0}}; /* the 20-byte DirectX 5 DSBUFFERDESC */
  struct com *b = 0;
  assert(!create_buffer(d, &desc, &b, 0) && b);
  void *p1 = 0, *p2 = 0;
  uint32_t n1 = 0, n2 = 0;
  assert(!lock_buffer(b, 0, bytes, &p1, &n1, &p2, &n2, 0) && n1 == bytes && !n2);
  for (uint32_t i = 0; i + 1 < n1; i += 2) {
    ((uint8_t *)p1)[i] = (uint8_t)value;
    ((uint8_t *)p1)[i + 1] = (uint8_t)((uint16_t)value >> 8);
  }
  assert(!unlock_buffer(b, p1, n1, p2, n2));
  return b;
}
static int recorded(const char *text) {
  for (unsigned i = 0; i < ds_record_count && i < 32; i++)
    if (strstr(ds_records[i], text))
      return 1;
  return 0;
}
static void wormsupd12u(void) {
  reset_engine(44100);
  private_cap = 1;
  ds_record_count = 0;
  /* Front end: DirectSound.dll aeAudioOpenAudio(2, 22050, 16-bit). */
  struct com *d, *primary;
  assert(!DirectSoundCreate(0, &d, 0));
  assert(!cooperative(d, (void *)0x9ca7, 2)); /* DSSCL_PRIORITY */
  struct desc pd = {20, 1, 0, 0, 0, {0}};
  assert(!create_buffer(d, &pd, &primary, 0));
  struct wa_format fmt = format(16, 2, 22050);
  assert(!set_format(primary, &fmt));
  assert(play(primary, 0, 0, 0) == DSERR_INVALIDPARAM); /* looping is required */
  unsigned notices = sound_notices;
  int32_t r = play(primary, 0, 0, 1);
  printf("TRACE fx-wormsupd12u primary Play(DSBPLAY_LOOPING) at DSSCL_PRIORITY: %08x\n", (unsigned)r);
  assert(!r);
  assert(sound_notices == notices); /* the silent primary is no sound for SoundSentry */
  uint32_t state;
  assert(!status(primary, &state) && state == 5);
  void *p1 = 0, *p2 = 0;
  uint32_t n1 = 0, n2 = 0;
  assert(lock_buffer(primary, 0, 4, &p1, &n1, &p2, &n2, 0) == DSERR_PRIOLEVELNEEDED);
  assert(unlock_buffer(primary, p1, 0, 0, 0) == DSERR_PRIOLEVELNEEDED);
  assert(set_position(primary, 0) == DSERR_INVALIDCALL);
  uint32_t caps[24] = {96};
  assert(!ds_caps(d, caps));
  /* The 28 FESfx samples (the formats of the owner's files). */
  static const struct { unsigned rate, channels, bytes; } fe[] = {
      {22050, 2, 18860}, {22050, 2, 31600}, {22050, 1, 15070}, {11025, 1, 4092},
      {22050, 2, 136688}, {22050, 1, 32672}, {22050, 2, 96000}, {22050, 2, 18860},
      {22050, 1, 9742}, {22050, 1, 20224}, {11025, 1, 25182}, {22050, 2, 96000},
      {11025, 2, 18476}, {22050, 1, 1656}, {22050, 1, 1380}, {18000, 1, 30720},
      {16000, 1, 34180}, {22050, 2, 31600}, {22050, 2, 103164}, {16000, 1, 17600},
      {11025, 1, 25182}, {11025, 1, 1146}, {22050, 2, 14248}, {22050, 1, 1380},
      {11025, 2, 333312}, {22050, 2, 18860}, {22050, 2, 54080}, {11025, 2, 10792}};
  struct com *front[28];
  struct wa_format ff[28];
  for (unsigned i = 0; i < 28; i++) {
    ff[i] = format(16, fe[i].channels, fe[i].rate);
    front[i] = loaded(d, 0xe2, &ff[i], fe[i].bytes, 9000);
  }
  /* A hover click: softclick.wav (entry 23), SetCurrentPosition(0), Play. */
  render_peak = 0;
  assert(!set_position(front[23], 0) && !play(front[23], 0, 0, 0));
  advance(4096);
  printf("TRACE fx-wormsupd12u front end: 28 samples loaded, softclick peak %d\n", (int)render_peak);
  assert(render_peak > 4000);
  /* aeAudioCloseAudio before the match: the samples go first (0x489920). */
  for (unsigned i = 0; i < 28; i++)
    assert(!release(front[i]));
  assert(!stop(primary) && !release(primary) && !release(d));
  assert(recorded("[dsound] close level=2 primary_plays=1 created=29"));
  /* The match: wa.exe's own engine. */
  assert(!DirectSoundCreate(0, &d, 0));
  assert(!cooperative(d, (void *)0x9cce, 2));
  assert(!create_buffer(d, &pd, &primary, 0));
  assert(!set_format(primary, &fmt) && !play(primary, 0, 0, 1));
  struct wa_format mono = format(16, 1, 22050);
  enum { SAMPLES = 300, BYTES = 28672 }; /* 8.2 MiB of samples, twice the private budget */
  static struct com *sample[SAMPLES];
  for (unsigned i = 0; i < SAMPLES; i++)
    sample[i] = loaded(d, 0xe8, &mono, BYTES, (int16_t)(1000 + i * 30));
  printf("TRACE fx-wormsupd12u match: %u buffers, %llu KiB of samples, private %u KiB, voices %u\n",
         SAMPLES, (unsigned long long)(title_allocated / 1024), allocated / 1024, engine.source_count);
  assert(title_allocated >= (uint64_t)SAMPLES * BYTES && engine.source_count == 1);
  /* More distinct buffers than mixer slots, one after another, each heard. */
  for (unsigned i = 0; i < 120; i++) {
    render_peak = 0;
    assert(!set_volume(sample[i], -300) && !set_pan(sample[i], (int32_t)(i % 3) * 1000 - 1000));
    assert(!set_position(sample[i], BYTES - 400));
    assert(!play(sample[i], 0, 0, 0));
    advance(1024);
    assert(render_peak > 300);
    assert(engine.source_count <= 3);
    assert(!status(sample[i], &state) && !state);
  }
  /* 63 loops and the primary fill the 64 voices: the next Play is refused
   * (DSERR_ALLOCATED, recorded). A stopped loop gives its voice at once; a
   * one-shot rendered to its end gives it when its end has been heard. */
  for (unsigned i = 0; i < 63; i++)
    assert(!play(sample[i], 0, 0, 1));
  assert(engine.source_count == WA_SOURCES);
  assert(play(sample[200], 0, 0, 0) == DSERR_ALLOCATED);
  assert(recorded("[dsound] refuse op=play"));
  assert(!stop(sample[5]));
  assert(!play(sample[200], 0, 0, 0));
  assert(!stop(sample[6]));
  assert(!set_position(sample[201], BYTES - 400) && !play(sample[201], 0, 0, 0));
  int16_t out[512];
  for (unsigned k = 0; k < 2; k++)
    engine.accepted += wa_render(&engine, out, 256); /* past its end, not yet consumed */
  assert(!status(sample[201], &state) && state == 1 && !buf(sample[201])->source.playing);
  assert(play(sample[202], 0, 0, 0) == DSERR_ALLOCATED);
  consumed = engine.accepted;
  wa_consumed(&engine, engine.accepted);
  wa_dispatch(&engine);
  assert(!status(sample[201], &state) && !state);
  assert(!play(sample[202], 0, 0, 0));
  assert(!get_frequency(sample[5], &state) && state == 22050);
  uint32_t played = 0;
  assert(!position(sample[5], &played, 0) && played % 2 == 0);
  /* A 40-second buffer: DSBSIZE_MAX, not a 30-second bound. */
  struct desc longer = {20, 0xe8, 22050 * 2 * 40, 0, &mono, {0}};
  struct com *music = 0;
  assert(!create_buffer(d, &longer, &music, 0) && music);
  longer.bytes = DSBSIZE_MAX + 1;
  struct com *none = 0;
  assert(create_buffer(d, &longer, &none, 0) == DSERR_INVALIDPARAM && !none);
  assert(!release(music));
  for (unsigned i = 0; i < SAMPLES; i++)
    assert(!release(sample[i]));
  assert(!release(primary) && !release(d));
  assert(!engine.source_count && !title_allocated && !allocated);
  assert(recorded("[dsound] close level=2 primary_plays=1 created=302 peak_live=302 peak_voices=64"));
  for (unsigned i = 0; i < ds_record_count && i < 32; i++)
    printf("TRACE fx-wormsupd12u %s\n", ds_records[i]);
  /* DSSCL_NORMAL: the primary's format needs DSSCL_PRIORITY; Play does not. */
  assert(!DirectSoundCreate(0, &d, 0));
  assert(!cooperative(d, (void *)0x1234, 1));
  assert(!create_buffer(d, &pd, &primary, 0));
  assert(set_format(primary, &fmt) == DSERR_PRIOLEVELNEEDED);
  assert(!play(primary, 0, 0, 1));
  assert(!release(primary) && !release(d));
  private_cap = 0;
  puts("PASS fx-wormsupd12u DirectSound: primary Play at DSSCL_PRIORITY, primary level rules, "
       "302 buffers beyond the private budget, voices only while heard");
}
int main(void) {
  gain_and_saturation();exact_pcm();
  transport_and_epochs();
  notifications_and_wave();
  com_buffers();
  spatial_numerics();
  wormsupd12u();
  puts("PASS PCM exact: "
       "formats/rates/split/gain/pan/frequency/cursors/notifications/wave/"
       "reset/quotas/COM/duplicates/primary");
  return 0;
}
