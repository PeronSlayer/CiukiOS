/* Production capture COM and native driver fixture. LGPL-2.1-or-later. */
#include "../../../../sdk/win32/audio/dscapture.c"
#include "../../../../sdk/win32/audio/dsound.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct wa_engine engine;
static unsigned available = 1, reserved, running, fd_next = 10, open_count,
                allocated;
static unsigned frames, sample_at, signals[5], enumeration, fail_read;
static unsigned fail_allocate, fail_acquire, acquisitions;
static int16_t left(unsigned i) { return (int16_t)(i * 997u + 123u); }
static int16_t right(unsigned i) { return (int16_t)(i * 313u + 791u); }
void W32API CiukiAudioNotify(uint32_t kind, uintptr_t hwnd) {
  (void)kind; (void)hwnd;
}
void W32API CiukiAudioLock(void) {}
void W32API CiukiAudioUnlock(void) {}
void W32API CiukiAudioUnlockQuiet(void) {}
struct wa_engine *W32API CiukiAudioAcquire(uint32_t rate, uint32_t *error) {
  (void)rate;
  acquisitions++;
  *error = fail_acquire ? WA_ALLOCATED : 0;
  return fail_acquire ? 0 : &engine;
}
void *wa_alloc(uint32_t bytes) {
  if (fail_allocate) return 0;
  void *p = calloc(1, bytes);
  if (p)
    allocated++;
  return p;
}
void wa_free(void *p) {
  if (p) {
    assert(allocated);
    allocated--;
    free(p);
  }
}
/* fx-dsnotify: handles from WIDE up are positions of the 100000-entry
 * table; each must be the next one of the sequence. */
#define WIDE 0x100000u
static uint32_t wide_next, wide_count, wide_seen;
int W32API SetEvent(void *h) {
  uintptr_t i = (uintptr_t)h;
  if (i >= WIDE) {
    assert(i - WIDE == wide_next);
    wide_next = (wide_next + 1) % wide_count;
    wide_seen++;
    return 1;
  }
  assert(i >= 1 && i <= 4);
  signals[i]++;
  return 1;
}
int wa_capture_native(uint32_t call, uintptr_t a, uintptr_t b, uintptr_t c,
                      uintptr_t size) {
  if (call == CIUKI_SYS_OPEN) {
    assert(!strcmp((const char *)a, "/dev/audio"));
    open_count++;
    return (int)fd_next++;
  }
  if (call == CIUKI_SYS_CLOSE) {
    assert(open_count);
    open_count--;
    if (reserved == a) {
      reserved = running = 0;
    }
    return 0;
  }
  assert(call == CIUKI_SYS_DEVCTL);
  if (b == AUDIO_CAPTURE_READ) {
    assert(size == sizeof(struct ciuki_audio_capture_data));
    struct ciuki_audio_capture_data *p = (void *)c;
    assert(reserved == a && running && p->frames == 128);
    if (fail_read)
      return -EIO;
    if (!frames)
      return -EAGAIN;
    p->captured = frames < 128 ? frames : 128;
    frames -= p->captured;
    for (unsigned i = 0; i < p->captured; i++, sample_at++) {
      p->pcm[i * 2] = left(sample_at);
      p->pcm[i * 2 + 1] = right(sample_at);
    }
    return 0;
  }
  assert(size == sizeof(struct ciuki_audio_capture));
  struct ciuki_audio_capture *p = (void *)c;
  if (b == AUDIO_CAPTURE_CAPS) {
    p->available = available;
    p->source = CIUKI_CAPTURE_LINE;
    return 0;
  }
  if (b == AUDIO_CAPTURE_ACQUIRE) {
    if (reserved)
      return -EBUSY;
    reserved = (unsigned)a;
    return 0;
  }
  if (b == AUDIO_CAPTURE_START) {
    assert(reserved == a && p->rate == 48000 && p->channels == 2 &&
           p->format == CIUKI_AUDIO_S16LE && p->source == CIUKI_CAPTURE_LINE);
    running = 1;
    return 0;
  }
  assert(b == AUDIO_CAPTURE_STOP && reserved == a);
  running = 0;
  return 0;
}
static int W32API enum_a(const void *id, const char *name, const char *driver,
                         void *ctx) {
  assert(!id && strstr(name, "capture") && !strcmp(driver, "CiukiOS") &&
         ctx == (void *)9);
  enumeration++;
  return 1;
}
static int W32API enum_w(const void *id, const WCHAR *name, const WCHAR *driver,
                         void *ctx) {
  assert(!id && name[0] == 'C' && driver[0] == 'C' && ctx == (void *)9);
  enumeration++;
  return 1;
}
static void check_formats(void) {
  const unsigned rates[] = {4000, 11025, 22050, 44100, 48000};
  for (unsigned ri = 0; ri < 5; ri++)
    for (unsigned channels = 1; channels <= 2; channels++)
      for (unsigned bits = 8; bits <= 16; bits += 8) {
        struct dc_com *device, *buffer;
        assert(!CiukiCaptureCreate(0, (void **)&device, 0, 1));
        struct wa_format f = {1,
                              channels,
                              rates[ri],
                              rates[ri] * channels * bits / 8,
                              channels * bits / 8,
                              bits,
                              0};
        struct dc_desc desc = {
            .size = sizeof(desc), .bytes = 8 * f.align, .format = &f};
        assert(!dc_create_buffer(device, &desc, (void **)&buffer, 0));
        struct dc_buffer *b = buffer->owner;
        struct wa_notify points[] = {
            {0, 1}, {3 * f.align, 2}, {8 * f.align - 1, 3}, {WA_STOP, 4}};
        memset(signals, 0, sizeof(signals));
        assert(!dc_notifications(&b->notify, 4, points));
        sample_at = 0;
        frames = 128;
        assert(!dc_start(buffer, 0));
        assert(dc_notifications(&b->notify, 4, points) == DC_CALL);
        wa_capture_tick();
        assert(!running && !b->running && !b->cursor);
        uint32_t status = 99, read = 99, capture = 99;
        assert(!dc_status(buffer, &status) && !status);
        assert(!dc_position(buffer, &capture, &read) && capture == 0 &&
               read == 0);
        unsigned phase = 0, out = 0;
        for (unsigned i = 0; out < 8; i++) {
          phase += f.rate;
          if (phase < 48000)
            continue;
          phase -= 48000;
          int32_t l = left(i), r = right(i);
          if (channels == 1)
            l = (l + r) / 2;
          for (unsigned ch = 0; ch < channels; ch++) {
            int32_t expected = ch ? r : l;
            unsigned at = out * f.align + ch * bits / 8;
            if (bits == 16)
              assert((int16_t)w32_u16(b->data + at) == expected);
            else
              assert(b->data[at] == (expected + 32768) / 256);
          }
          out++;
        }
        for (unsigned i = 1; i <= 4; i++)
          assert(signals[i] == 1);
        void *p1, *p2;
        uint32_t n1, n2;
        assert(!dc_lock(buffer, b->bytes - 1, 3, &p1, &n1, &p2, &n2, 0) &&
               n1 == 1 && n2 == 2);
        assert(dc_unlock(buffer, p1, 2, p2, n2) == DC_INVALID);
        assert(!dc_unlock(buffer, p1, n1, p2, n2));
        assert(!dc_lock(buffer, 0, 1, &p1, &n1, 0, 0, 1) && n1 == b->bytes);
        assert(!dc_unlock(buffer, p1, n1, 0, 0));
        void *view = 0;
        assert(!dc_query(buffer, &dc_notification, &view));
        dc_release(view);
        assert(!dc_query(buffer, &dc_capture_buffer8, &view));
        dc_release(view);
        assert(dc_release(device) == 1);
        assert(!dc_release(buffer));
        assert(!allocated && !open_count && !reserved && !dc_active);
      }
}
static void lifecycle(void) {
  struct dc_com *d, *b;
  void *out = (void *)1;
  available = 0;
  assert(CiukiCaptureCreate(0, &out, 0, 0) == DC_DRIVER && !out);
  assert(!CiukiCaptureEnumerate((void *)enum_a, (void *)9, 0) && !enumeration);
  available = 1;
  assert(!CiukiCaptureEnumerate((void *)enum_a, (void *)9, 0));
  assert(!CiukiCaptureEnumerate((void *)enum_w, (void *)9, 1));
  assert(enumeration == 2);
  assert(CiukiCaptureEnumerate(0, 0, 0) == DC_INVALID);
  assert(!CiukiCaptureCreate(0, (void **)&d, 0, 0));
  struct wa_format f = {1, 2, 48000, 192000, 4, 16, 0};
  struct dc_desc desc = {
      .size = offsetof(struct dc_desc, effects), .bytes = 32, .format = &f};
  reserved = 99;
  assert(dc_create_buffer(d, &desc, &out, 0) == DC_ALLOCATED && !out);
  reserved = 0;
  assert(!dc_create_buffer(d, &desc, (void **)&b, 0));
  assert(dc_query(b, &dc_capture_buffer8, &out) == DC_INTERFACE && !out);
  assert(dc_create_buffer(d, &desc, &out, 0) == DC_ALLOCATED && !out);
  struct dc_buffer *raw = b->owner;
  struct wa_notify points[] = {{0, 1}, {WA_STOP, 4}};
  memset(signals, 0, sizeof(signals));
  assert(!dc_notifications(&raw->notify, 2, points));
  sample_at = 0;
  frames = 24;
  assert(!dc_start(b, 1));
  assert(wa_capture_wait()==5);
  wa_capture_tick();
  assert(raw->running && raw->cursor == 0 && signals[1] == 3 && !signals[4]);
  frames = 3;
  wa_capture_tick();
  assert(raw->cursor == 12);
  assert(!dc_stop(b) && signals[4] == 1 && !running);
  assert(wa_capture_wait()==UINT32_MAX);
  assert(!dc_stop(b) && signals[4] == 1);
  frames = 1;
  assert(!dc_start(b, 1));
  assert(wa_capture_wait()==5);
  wa_capture_tick();
  assert(raw->cursor == 16);
  fail_read = 1;
  wa_capture_tick();
  assert(raw->failed && !raw->running && signals[4] == 2);
  assert(dc_start(b, 0) == DC_DRIVER);
  fail_read = 0;
  dc_release(b);
  dc_release(d);
  assert(!allocated && !open_count && !reserved);
  /* The native fixture reserves ownership just as waveIn does. */
  assert(!CiukiCaptureCreate(0, (void **)&d, 0, 0));
  assert(!dc_create_buffer(d, &desc, (void **)&b, 0));
  frames = 1000;
  assert(!dc_start(b, 1));
  assert(wa_capture_wait()==5);
  sample_at = 0;
  wa_capture_tick();
  assert(sample_at == 512 && frames == 488); /* per-worker bound */
  dc_release(b);
  dc_release(d);
  assert(!allocated && !open_count && !reserved);
}
static void com_activation(void) {
  const struct guid unknown_class = {0x1234, 0, 0, {0}};
  void *out = (void *)1;
  assert(!DllCanUnloadNow());
  assert(DllGetClassObject(&unknown_class, &iid_factory, &out) ==
         (int32_t)0x80040111 && !out);
  assert(DllGetClassObject(&factories[0].clsid, &iid_ds, &out) ==
         E_NOINTERFACE && !out);
  assert(DllGetClassObject(&factories[0].clsid, &iid_factory, 0) ==
         DSERR_INVALIDPARAM);
  struct ds_factory *locked;
  assert(!DllGetClassObject(&factories[0].clsid, &iid_factory, (void **)&locked));
  assert(!factory_lock(locked, 1));
  assert(!factory_release(locked));
  assert(DllCanUnloadNow() == 1); /* LockServer alone prevents unload */
  assert(!factory_lock(locked, 0) && !DllCanUnloadNow());
  for (unsigned i = 0; i < 4; i++) {
    struct ds_factory *f = 0;
    assert(!DllGetClassObject(&factories[i].clsid, &iid_factory, (void **)&f));
    assert(DllCanUnloadNow() == 1);
    assert(!factory_query(f, &iid_unknown, &out) && out == f);
    factory_release(out);
    assert(!factory_lock(f, 1));
    assert(factory_create(f, f, &iid_unknown, &out) == (int32_t)0x80040110 && !out);
    assert(factory_create(f, 0, &unknown_class, &out) == E_NOINTERFACE && !out);
    assert(!allocated && !open_count);
    unsigned before = acquisitions;
    fail_allocate = 1;
    assert(factory_create(f, 0, &iid_unknown, &out) == E_OUTOFMEMORY && !out);
    fail_allocate = 0;
    assert(acquisitions == before && !allocated && !open_count);
    if (!f->capture) {
      struct com *d = 0, *b = 0;
      if (!f->version8)
        assert(factory_create(f, 0, &iid_ds8, &out) == E_NOINTERFACE && !out);
      assert(!factory_create(f, 0, f->version8 ? &iid_ds8 : &iid_ds, (void **)&d));
      uint32_t caps[24] = {96};
      struct wa_format format = {1, 1, 22050, 44100, 2, 16, 0};
      struct desc desc = {sizeof(desc), 0x80, 128, 0, &format, {0}};
      assert(ds_caps(d, caps) == DSERR_UNINITIALIZED);
      assert(create_buffer(d, &desc, &b, 0) == DSERR_UNINITIALIZED && !b);
      assert(cooperative(d, 0, 1) == DSERR_UNINITIALIZED);
      assert(compact(d) == DSERR_UNINITIALIZED);
      assert(get_speaker(d, caps) == DSERR_UNINITIALIZED);
      assert(set_speaker(d, 4) == DSERR_UNINITIALIZED);
      assert(certify(d, caps) == DSERR_UNINITIALIZED);
      assert(ds_initialize(d, &unknown_class) == DSERR_NODRIVER);
      fail_acquire = 1;
      assert(ds_initialize(d, 0) == DSERR_ALLOCATED);
      assert(ds_caps(d, caps) == DSERR_UNINITIALIZED);
      fail_acquire = 0;
      assert(!ds_initialize(d, 0));
      assert(ds_initialize(d, 0) == DSERR_ALREADYINITIALIZED);
      assert(!ds_caps(d, caps));
      assert(!create_buffer(d, &desc, &b, 0));
      assert(!play(b, 0, 0, 1));
      assert(release(d) == 1); /* buffer keeps the device/server alive */
      factory_release(f);
      factory_lock(f, 0);
      assert(DllCanUnloadNow() == 1);
      assert(!release(b)); /* active playback release unregisters its source */
      assert(!engine.source_count);
    } else {
      struct dc_com *d = 0, *b = 0;
      assert(!factory_create(f, 0, (const void *)&dc_capture, (void **)&d));
      uint32_t caps[4] = {16};
      struct wa_format format = {1, 1, 22050, 44100, 2, 16, 0};
      struct dc_desc desc = {sizeof(desc), 0, 128, 0, &format, 0, 0};
      assert(dc_caps(d, caps) == DSERR_UNINITIALIZED);
      assert(dc_create_buffer(d, &desc, (void **)&b, 0) == DSERR_UNINITIALIZED);
      assert(dc_initialize(d, &unknown_class) == DC_DRIVER);
      available = 0;
      assert(dc_initialize(d, 0) == DC_DRIVER && !open_count);
      available = 1;
      fail_acquire = 1;
      assert(dc_initialize(d, 0) == DC_ALLOCATED && !open_count);
      assert(dc_caps(d, caps) == DSERR_UNINITIALIZED);
      fail_acquire = 0;
      assert(!dc_initialize(d, 0));
      assert(dc_initialize(d, 0) == DSERR_ALREADYINITIALIZED);
      assert(!dc_create_buffer(d, &desc, (void **)&b, 0));
      assert(dc_query(b, &dc_capture_buffer8, &out) ==
             (f->version8 ? 0 : DC_INTERFACE));
      if (out) dc_release(out);
      assert(!dc_start(b, 1));
      assert(dc_release(d) == 1);
      factory_release(f);
      factory_lock(f, 0);
      assert(DllCanUnloadNow() == 1);
      assert(!dc_release(b)); /* closes native capture even while running */
      assert(!running && !reserved && !open_count && !dc_active);
    }
    assert(!allocated && !DllCanUnloadNow());
  }
  assert(!DirectSoundCreate8(0, (struct com **)&out, 0));
  assert(!release(out));
  out = (void *)1;
  assert(DirectSoundCreate(&unknown_class, (struct com **)&out, 0) == DSERR_NODRIVER && !out);
  assert(!allocated && !DllCanUnloadNow());
  puts("PASS DirectSound COM four classes, initialization retry, versions, aggregation and unload lifetime");
}
/* fx-dsnotify: a capture buffer takes DSBNOTIFICATIONS_MAX positions in a
 * table of its own (sorted; signalled in offset order as capture crosses
 * them) and frees it on release. */
static void wide_positions(void) {
  struct dc_com *d, *b;
  assert(!CiukiCaptureCreate(0, (void **)&d, 0, 0));
  struct wa_format f = {1, 2, 48000, 192000, 4, 16, 0};
  struct dc_desc desc = {.size = sizeof(desc), .bytes = 100000 * 4, .format = &f};
  assert(!dc_create_buffer(d, &desc, (void **)&b, 0));
  struct dc_buffer *raw = b->owner;
  static struct wa_notify table[100001];
  for (unsigned i = 0; i < 100001; i++) {
    unsigned k = 99999 - i % 100000; /* declared in descending order */
    table[i] = (struct wa_notify){k * 4, WIDE + k};
  }
  assert(dc_notifications(&raw->notify, 100001, table) == DC_INVALID);
  assert(dc_notifications(&raw->notify, 1, 0) == DC_INVALID);
  assert(!dc_notifications(&raw->notify, 100000, table));
  wide_next = 0;
  wide_count = 100000;
  wide_seen = 0;
  sample_at = 0;
  frames = 100000 + 300; /* one full pass and 300 frames into the next */
  assert(!dc_start(b, 1));
  for (unsigned tick = 0; frames && tick < 4096; tick++)
    wa_capture_tick();
  assert(!frames && wide_seen == 100300 && wide_next == 300);
  assert(raw->running && raw->cursor == 300 * 4);
  assert(!dc_stop(b));
  assert(!dc_notifications(&raw->notify, 0, 0) && !raw->positions);
  assert(!dc_notifications(&raw->notify, 100000, table));
  dc_release(b);
  dc_release(d);
  assert(!allocated && !open_count && !reserved);
  puts("PASS fx-dsnotify capture: 100000 positions per buffer, sorted, signalled in order");
}
int main(void) {
  setvbuf(stdout, 0, _IONBF, 0);
  check_formats();
  lifecycle();
  wide_positions();
  com_activation();
  puts("PASS capture PCM oracle, formats, notifications, wrap, COM identity, "
       "ownership, errors and 512-frame bound");
}
