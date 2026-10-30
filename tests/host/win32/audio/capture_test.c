/* Production capture COM and native driver fixture. LGPL-2.1-or-later. */
#include "../../../../sdk/win32/audio/dscapture.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct wa_engine engine;
static unsigned available = 1, reserved, running, fd_next = 10, open_count,
                allocated;
static unsigned frames, sample_at, signals[5], enumeration, fail_read;
static int16_t left(unsigned i) { return (int16_t)(i * 997u + 123u); }
static int16_t right(unsigned i) { return (int16_t)(i * 313u + 791u); }
void W32API CiukiAudioLock(void) {}
void W32API CiukiAudioUnlock(void) {}
struct wa_engine *W32API CiukiAudioAcquire(uint32_t rate, uint32_t *error) {
  (void)rate;
  *error = 0;
  return &engine;
}
void *wa_alloc(uint32_t bytes) {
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
int W32API SetEvent(void *h) {
  uintptr_t i = (uintptr_t)h;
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
int main(void) {
  setvbuf(stdout, 0, _IONBF, 0);
  check_formats();
  lifecycle();
  puts("PASS capture PCM oracle, formats, notifications, wrap, COM identity, "
       "ownership, errors and 512-frame bound");
}
