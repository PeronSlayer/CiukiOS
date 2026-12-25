/* Original DirectSound software device. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#include "audio.h"
#include <ciuki/abi.h>
#ifndef W32_HOST_MODEL
#include <w32/kernel32.h> /* fx-wormsupd12u: buffer memory from the process heap */
#endif
#define API W32API
#define DSERR_INVALIDPARAM ((int32_t)0x80070057)
#define DSERR_INVALIDCALL ((int32_t)0x88780032)
#define DSERR_ALLOCATED ((int32_t)0x8878000a)
#define DSERR_CONTROLUNAVAIL ((int32_t)0x8878001e)
#define DSERR_NODRIVER ((int32_t)0x88780078)
#define E_NOINTERFACE ((int32_t)0x80004002)
#define DSERR_UNINITIALIZED ((int32_t)0x887800aa)
#define DSERR_ALREADYINITIALIZED ((int32_t)0x88780082)
#define DSERR_PRIOLEVELNEEDED ((int32_t)0x88780046)
#define DSERR_UNSUPPORTED ((int32_t)0x80004001)
#define E_OUTOFMEMORY ((int32_t)0x8007000e)
/* fx-wormsupd12u: DirectX SDK dsound.h, DSBSIZE_MIN/DSBSIZE_MAX. */
#define DSBSIZE_MIN 4u
#define DSBSIZE_MAX 0x0fffffffu
struct guid {
  uint32_t a;
  uint16_t b, c;
  uint8_t d[8];
};
struct com {
  const void *const *vt;
  void *owner;
  uint32_t kind;
};
struct vector {
  float x, y, z;
};
struct spatial {
  uint32_t size;
  struct vector position, velocity;
  uint32_t inside, outside;
  struct vector cone;
  int32_t cone_volume;
  float minimum, maximum;
  uint32_t mode;
};
struct listener {
  uint32_t size;
  struct vector position, velocity, front, top;
  float distance, rolloff, doppler;
};
struct device {
  struct com com, listener;
  uint32_t refs, coop, speakers, version8;
  uint32_t serial, startup_seen;
  struct buffer *primary; /* Weak. The last buffer Release clears it. */
  uintptr_t hwnd;
  struct wa_engine *engine;
  struct listener live, deferred;
  uint32_t dirty;
};
struct buffer {
  struct com com, notify, spatial, ks, listener;
  uint32_t refs;
  struct device *device;
  struct buffer *next, *prev; /* fx-wormsupd12u: every live buffer */
  struct wa_source source;
  struct spatial live, deferred;
  uint32_t dirty, locked, frequency;
  void *lock1, *lock2;
  uint32_t bytes1, bytes2;
};
struct desc {
  uint32_t size, flags, bytes, reserved;
  struct wa_format *format;
  struct guid algorithm;
};
static const void *const device_vt[];
static const void *const buffer_vt[];
static const void *const notify_vt[];
static const void *const spatial_vt[];
static const void *const listener_vt[];
static const void *const ks_vt[];

/* fx-wormsupd12u: every live buffer of the process, newest first. Software
 * buffers are mixed by Windows 98's system-wide software mixer (Windows 98
 * Resource Kit, chapter 12, "Overview of Multimedia": "A kernel-mode
 * system-wide software mixer, which supports DirectSound ... clients"), with
 * no count but memory (Wine 10.0 dlls/dsound/dsound.c
 * DirectSoundDevice_AddBuffer grows the device's buffer array with realloc):
 * Worms Armageddon creates one buffer per sample, up to 499 (wa.exe
 * 0x496340, the 0x1F4-slot table at +0xD4). The old table of WA_SOURCES (64)
 * buffers refused the 65th with DSERR_ALLOCATED. */
static struct buffer *buffer_list;
static uint32_t live_devices, factory_refs, server_locks;
/* fx-wormsupd12u: a buffer's samples and the buffer object are the
 * program's own memory, as a Windows 98 software buffer is (its size is
 * bounded by DSBSIZE_MAX and by the memory available, DirectX SDK
 * DSBUFFERDESC.dwBufferBytes), not the personality's private data that
 * the 4 MiB budget of docs/design/win32-personality-contract.md ("Memory
 * budget at 128 MiB") covers: the game's process heap holds them, as it
 * holds the game's own allocations, and they are counted for the record.
 * wa_alloc's budget refused Worms' in-game samples (about 6 MiB). */
#ifdef W32_HOST_MODEL
void *wa_title_alloc(uint32_t) __attribute__((weak));
void wa_title_free(void *) __attribute__((weak));
void wa_dsound_record(const char *) __attribute__((weak));
static void *raw_alloc(uint32_t n) { return wa_title_alloc ? wa_title_alloc(n) : wa_alloc(n); }
static void raw_free(void *p) { if (wa_title_free) wa_title_free(p); else wa_free(p); }
static void record_line(const char *text, uint32_t n) {
  (void)n;
  if (wa_dsound_record)
    wa_dsound_record(text);
}
#else
static void *raw_alloc(uint32_t n) {
  return HeapAlloc(GetProcessHeap(), 8 /* HEAP_ZERO_MEMORY */, n);
}
static void raw_free(void *p) { HeapFree(GetProcessHeap(), 0, p); }
static void record_line(const char *text, uint32_t n) {
  int r;
  __asm__ volatile("int $0x80"
                   : "=a"(r)
                   : "a"(CIUKI_SYS_DEBUG_WRITE), "b"(text), "c"(n), "d"(0)
                   : "memory", "cc");
  (void)r;
}
#endif
static uint32_t title_bytes, title_peak;
static void *title_alloc(uint32_t n) {
  if (n > UINT32_MAX - 16)
    return 0;
  uint32_t *p = raw_alloc(n + 16);
  if (!p)
    return 0;
  p[0] = n;
  title_bytes += n;
  if (title_bytes > title_peak)
    title_peak = title_bytes;
  return p + 4;
}
static void title_free(void *v) {
  if (v) {
    uint32_t *p = (uint32_t *)v - 4;
    title_bytes -= p[0];
    raw_free(p);
  }
}
/* fx-wormsupd12u: what a trial log needs to tell a silent game apart: one
 * "[dsound] close" record when the process's last DirectSound object goes
 * (the cooperative level, primary Play calls, buffers created, the peak of
 * live buffers, of mixing voices and of buffer memory, refusals), and the
 * first refusals of a buffer or a voice. Bounded per process; never per
 * frame. */
static uint32_t stat_created, stat_live, stat_peak, stat_voices, stat_voices_peak,
    stat_primary_plays, stat_refused, stat_records;
static char *put_text(char *at, char *end, const char *text) {
  while (*text && at < end)
    *at++ = *text++;
  return at;
}
static char *put_number(char *at, char *end, uint32_t value, unsigned base) {
  char digits[10];
  unsigned n = 0;
  do {
    unsigned d = value % base;
    digits[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    value /= base;
  } while (value && n < sizeof(digits));
  while (n && at < end)
    *at++ = digits[--n];
  return at;
}
/* PREFIX, then NAMES[i] and VALUES[i]; a name starting with '#' is followed
 * by a hexadecimal value. */
static void write_record(const char *prefix, const char *const *names, const uint32_t *values,
                         unsigned count) {
  char line[200], *at = line, *end = line + sizeof(line) - 1;
  at = put_text(at, end, prefix);
  for (unsigned i = 0; i < count; i++) {
    unsigned base = names[i][0] == '#' ? 16 : 10;
    at = put_text(at, end, names[i] + (base == 16));
    at = put_number(at, end, values[i], base);
  }
  *at = 0;
  record_line(line, (uint32_t)(at - line));
}
static void record(const char *prefix, const char *const *names, const uint32_t *values,
                   unsigned count) {
  if (stat_records < 24) {
    stat_records++;
    write_record(prefix, names, values, count);
  }
}
/* fx-gtamenu2. A probe that opens only a primary can precede a second
 * device for mixing. Keep the first success and first failure of each
 * step per device, with a separate process limit for startup records. */
enum startup_step {
  DS_OPEN, DS_CAPS, DS_LEVEL1, DS_LEVEL2, DS_LEVEL3, DS_LEVEL4, DS_PRIMARY, DS_SECONDARY,
  DS_BUFFER_CAPS, DS_GET_FORMAT, DS_SET_FORMAT, DS_PLAY_PRIMARY, DS_PLAY_SECONDARY,
  DS_QUERY
};
static uint32_t next_serial, startup_records;
static int32_t startup(struct device *d, enum startup_step step, int32_t hr,
                       uint32_t flags, uint32_t bytes, const struct wa_format *f) {
  static const char *const labels[] = {
      "[dsound] Initialize", "[dsound] GetCaps", "[dsound] SetCooperativeLevel",
      "[dsound] SetCooperativeLevel", "[dsound] SetCooperativeLevel",
      "[dsound] SetCooperativeLevel", "[dsound] CreatePrimary", "[dsound] CreateSecondary",
      "[dsound] BufferCaps", "[dsound] GetFormat", "[dsound] SetFormat",
      "[dsound] PlayPrimary", "[dsound] PlaySecondary", "[dsound] QueryInterface"};
  uint32_t bit = 1u << (step + (hr < 0 ? 16 : 0));
  if (__atomic_load_n(&d->startup_seen, __ATOMIC_RELAXED) & bit)
    return hr;
  CiukiAudioLock();
  if (!(__atomic_fetch_or(&d->startup_seen, bit, __ATOMIC_RELAXED) & bit) && startup_records < 32) {
    startup_records++;
    const char *const names[] = {" device=", "# hr=", " level=", "# flags=", " bytes=",
                                 " rate=", " channels=", " bits="};
    const uint32_t values[] = {d->serial, (uint32_t)hr, d->coop, flags, bytes,
                               f ? f->rate : 0, f ? f->channels : 0, f ? f->bits : 0};
    write_record(labels[step], names, values, f ? 8 : 5);
  }
  CiukiAudioUnlockQuiet();
  return hr;
}
static void ds_refuse(const char *op, uint32_t flags, uint32_t bytes, int32_t error) {
  if (++stat_refused > 8)
    return;
  char prefix[48], *at = prefix, *end = prefix + sizeof(prefix) - 1;
  at = put_text(put_text(at, end, "[dsound] refuse op="), end, op);
  *at = 0;
  const char *const names[] = {"# flags=", " bytes=", "# error=", " live=", " voices=", " kib="};
  const uint32_t values[] = {flags, bytes, (uint32_t)error, stat_live, stat_voices,
                             title_bytes / 1024};
  record(prefix, names, values, 6);
}
static const struct guid iid_unknown = {
    0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const struct guid iid_ds = {
    0x279afa83, 0x4981, 0x11ce, {0xa5, 0x21, 0, 0x20, 0xaf, 0x0b, 0xe5, 0x60}};
static const struct guid iid_ds8 = {
    0xc50a7e93, 0xf395, 0x4834, {0x9e, 0xf6, 0x7f, 0xa9, 0x9d, 0xe5, 9, 0x66}};
static const struct guid iid_buf = {
    0x279afa85, 0x4981, 0x11ce, {0xa5, 0x21, 0, 0x20, 0xaf, 0x0b, 0xe5, 0x60}};
static const struct guid iid_buf8 = {
    0x6825a449,
    0x7524,
    0x4d82,
    {0x92, 0x0f, 0x50, 0xe3, 0x6a, 0xb3, 0xab, 0x1e}};
static const struct guid iid_notify = {
    0xb0210783, 0x89cd, 0x11d0, {0xaf, 8, 0, 0xa0, 0xc9, 0x25, 0xcd, 0x16}};
static const struct guid iid_spatial = {
    0x279afa86, 0x4981, 0x11ce, {0xa5, 0x21, 0, 0x20, 0xaf, 0x0b, 0xe5, 0x60}};
static const struct guid iid_listener = {
    0x279afa84, 0x4981, 0x11ce, {0xa5, 0x21, 0, 0x20, 0xaf, 0x0b, 0xe5, 0x60}};
static const struct guid iid_ks = {
    0x31efac30, 0x515c, 0x11d0, {0xa9, 0xaa, 0, 0xaa, 0, 0x61, 0xbe, 0x93}};
static int equal(const struct guid *a, const struct guid *b) {
  if (!a)
    return 0;
  const uint8_t *p = (const void *)a, *q = (const void *)b;
  for (unsigned i = 0; i < 16; i++)
    if (p[i] != q[i])
      return 0;
  return 1;
}
static struct buffer *buf(struct com *c) { return c ? c->owner : 0; }
static struct device *dev(struct com *c) {
  return c ? c->kind == 7 ? buf(c)->device : c->owner : 0;
}
static uint32_t API add(struct com *c) {
  CiukiAudioLock();
  uint32_t r = c->kind == 1 || c->kind == 2 ? ++dev(c)->refs : ++buf(c)->refs;
  CiukiAudioUnlock();
  return r;
}
/* fx-wormsupd12u: a buffer holds one of its engine's WA_SOURCES mixer slots
 * (a voice) only while it can be heard. DirectSound mixes the buffers that
 * play, however many a program has created (Wine 10.0 dlls/dsound/mixer.c
 * DSOUND_MixToPrimary walks the device's buffers and mixes those whose
 * state is playing or stopping). A buffer registers at Play;
 * at a Play that needs a slot, every other buffer that has stopped, has been
 * heard to its end and has no notification queued gives its slot back and
 * keeps its position (wa_unregister: a new epoch, frame and heard unchanged),
 * so the sources the renderer walks each frame are those that sound or are
 * still being heard. */
static int registered(const struct buffer *b) {
  const struct wa_engine *e = b->device->engine;
  const struct wa_source *s = &b->source;
  return e && s->active && s->slot < WA_SOURCES && e->sources[s->slot] == s;
}
static int voice_idle(const struct buffer *b) {
  const struct wa_engine *e = b->device->engine;
  const struct wa_source *s = &b->source;
  if (s->playing || s->end_frame > e->consumed)
    return 0;
  for (unsigned i = 0; i < e->callback_count; i++)
    if (e->events[(e->callback_head + i) % WA_CALLBACKS].handle == s->handle)
      return 0;
  return 1;
}
static void voice_drop(struct buffer *b) {
  if (!registered(b))
    return;
  wa_unregister(b->device->engine, &b->source);
  stat_voices--;
}
/* Caller holds the audio guard. 0 or wa_register's WA_ALLOCATED: every slot
 * of the engine holds a source that sounds or is being heard. */
static uint32_t voice_take(struct buffer *b) {
  if (registered(b))
    return 0;
  for (struct buffer *o = buffer_list; o; o = o->next)
    if (o != b && o->device->engine == b->device->engine && registered(o) && voice_idle(o))
      voice_drop(o);
  uint32_t r = wa_register(b->device->engine, &b->source);
  if (!r && ++stat_voices > stat_voices_peak)
    stat_voices_peak = stat_voices;
  return r;
}
static void device_closed(uint32_t level) {
  const char *const names[] = {" level=", " primary_plays=", " created=", " peak_live=",
                               " peak_voices=", " peak_kib=", " refused="};
  const uint32_t values[] = {level, stat_primary_plays, stat_created, stat_peak,
                             stat_voices_peak, title_peak / 1024, stat_refused};
  record("[dsound] close", names, values, 7);
  /* One record per DirectSound session (a game's front end, its match). */
  stat_primary_plays = stat_created = stat_refused = 0;
  stat_peak = stat_live;
  stat_voices_peak = stat_voices;
  title_peak = title_bytes;
}
static uint32_t API release(struct com *c) {
  CiukiAudioLock();
  uint32_t r;
  if (c->kind == 1 || c->kind == 2) {
    struct device *d = dev(c);
    r = --d->refs;
    if (!r) {
      uint32_t level = d->coop;
      live_devices--;
      wa_free(d);
      if (!live_devices)
        device_closed(level);
    }
  } else {
    struct buffer *b = buf(c);
    r = --b->refs;
    if (!r) {
      voice_drop(b);
      if (b == b->device->primary)
        b->device->primary = 0;
      if (b->prev)
        b->prev->next = b->next;
      else
        buffer_list = b->next;
      if (b->next)
        b->next->prev = b->prev;
      stat_live--;
      if (b->source.samples && !--b->source.samples->refs)
        title_free(b->source.samples);
      title_free((void *)b->source.notify); /* fx-dsnotify */
      release(&b->device->com);
      title_free(b);
    }
  }
  CiukiAudioUnlock();
  return r;
}
static int32_t API query(struct com *c, const struct guid *id, void **out) {
  if (!out)
    return DSERR_INVALIDPARAM;
  *out = 0;
  if (!c || !id)
    return DSERR_INVALIDPARAM;
  if (c->kind <= 2) {
    struct device *d = dev(c);
    if (equal(id, &iid_unknown) || equal(id, &iid_ds) ||
        (d->version8 && equal(id, &iid_ds8)))
      *out = &d->com;
  } else {
    struct buffer *b = buf(c);
    if (equal(id, &iid_unknown) || equal(id, &iid_buf) ||
        (!(b->source.flags & 1) && equal(id, &iid_buf8)))
      *out = &b->com;
    else if (equal(id, &iid_notify) && (b->source.flags & 0x100))
      *out = &b->notify;
    else if (equal(id, &iid_spatial) && (b->source.flags & 0x10) &&
             !(b->source.flags & 1))
      *out = &b->spatial;
    /* Wine 9 dlls/dsound/primary.c:1110-1114 grants the listener on any
     * primary: the shared primary keeps its first creation's flags
     * (review r1 finding 1). */
    else if (equal(id, &iid_listener) && (b->source.flags & 1))
      *out = &b->listener;
    else if (equal(id, &iid_ks))
      *out = &b->ks;
  }
  if (!*out)
    return startup(c->kind <= 2 ? dev(c) : buf(c)->device, DS_QUERY, E_NOINTERFACE,
                   id->a, 0, 0);
  add(*out);
  return 0;
}
static float square_root(float x) {
  if (x <= 0)
    return 0;
  union {
    float f;
    uint32_t u;
  } v = {.f = x};
  v.u = (v.u >> 1) + 0x1fc00000u;
  float r = v.f;
  for (unsigned i = 0; i < 6; i++)
    r = (r + x / r) * 0.5f;
  return r;
}
static float dot(struct vector a, struct vector b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}
static struct vector cross(struct vector a, struct vector b) {
  return (struct vector){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                         a.x * b.y - a.y * b.x};
}
static float clamp(float n, float low, float high) {
  return n < low ? low : n > high ? high : n;
}
static struct vector unit(struct vector v) {
  float ax = v.x < 0 ? -v.x : v.x, ay = v.y < 0 ? -v.y : v.y,
        az = v.z < 0 ? -v.z : v.z;
  float scale = ax > ay ? ax : ay;
  if (az > scale)
    scale = az;
  if (!scale)
    return (struct vector){0};
  v.x /= scale;
  v.y /= scale;
  v.z /= scale;
  float length = square_root(dot(v, v));
  return (struct vector){v.x / length, v.y / length, v.z / length};
}
/* acos approximation, maximum error <0.004 degrees; bounded work only on a
 * parameter change, no libm dependency on the Pentium Pro PE32 baseline. */
static float angle_degrees(float cosine) {
  float x = clamp(cosine, -1, 1), a = x < 0 ? -x : x;
  float r =
      (((-0.0187293f * a + 0.0742610f) * a - 0.2121144f) * a + 1.5707288f) *
      square_root(1 - a) * 57.295779513f;
  return x < 0 ? 180 - r : r;
}
static void spatial_gain(struct buffer *b) {
  struct wa_source *s = &b->source;
  s->frequency = b->frequency;
  wa_source_gain(s);
  if (!(s->flags & 0x10) || (s->flags & 1) || b->live.mode == 2)
    return;
  struct listener *l = &b->device->live;
  float x = b->live.position.x, y = b->live.position.y, z = b->live.position.z;
  if (!b->live.mode) {
    x -= l->position.x;
    y -= l->position.y;
    z -= l->position.z;
  }
  float d2 = x * x + y * y + z * z;
  float distance = square_root(d2);
  float d = distance;
  if (d > b->live.maximum)
    d = b->live.maximum;
  float gain = 1;
  if (d > b->live.minimum)
    gain = b->live.minimum /
           (b->live.minimum + l->rolloff * (d - b->live.minimum));
  if ((s->flags & 0x20000) && distance >= b->live.maximum)
    gain = 0;
  struct vector relative = {x, y, z};
  struct vector direction = unit(relative), cone = unit(b->live.cone);
  if (distance && dot(cone, cone) && b->live.cone_volume) {
    float angle = angle_degrees(-dot(direction, cone));
    float inner = b->live.inside * 0.5f, outer = b->live.outside * 0.5f;
    float fraction = angle <= inner   ? 0
                     : angle >= outer ? 1
                                      : (angle - inner) / (outer - inner);
    gain *= wa_db_gain((int32_t)(b->live.cone_volume * fraction)) / 32768.0f;
  }
  float right_x = 1, right_y = 0, right_z = 0;
  if (!b->live.mode) {
    struct vector right = cross(unit(l->top), unit(l->front));
    right_x = right.x;
    right_y = right.y;
    right_z = right.z;
  }
  float length =
      square_root(right_x * right_x + right_y * right_y + right_z * right_z);
  struct vector front =
      b->live.mode ? (struct vector){0, 0, 1} : unit(l->front);
  float front_length = square_root(dot(front, front));
  float side = length ? (x * right_x + y * right_y + z * right_z) / length : 0;
  float forward = front_length ? dot(relative, front) / front_length : 0;
  float horizontal = square_root(side * side + forward * forward);
  float pan = horizontal ? side / horizontal : 0;
  if (pan > 1)
    pan = 1;
  if (pan < -1)
    pan = -1;
  for (unsigned c = 0; c < 2; c++) {
    float g = gain * (c ? (pan < 0 ? 1 + pan : 1) : (pan > 0 ? 1 - pan : 1));
    s->gain[c] = (uint32_t)(s->gain[c] * g);
  }
  if (distance && l->doppler) {
    struct vector velocity = b->live.velocity;
    float scale = l->distance * l->doppler;
    float source = clamp(dot(direction, velocity) * scale, -356.4f, 356.4f);
    float listener = b->live.mode ? 0
                                  : clamp(dot(direction, l->velocity) * scale,
                                          -356.4f, 356.4f);
    float frequency = b->frequency * (360 + listener) / (360 + source);
    s->frequency = (uint32_t)clamp(frequency, 100, 200000);
  }
}
/* PCM callers may supply PCMWAVEFORMAT, without WAVEFORMATEX.cbSize. */
static void copy_pcm(struct wa_format *to, const struct wa_format *from) {
  w32_copy(to, from, sizeof(*to) - sizeof(to->extra));
  to->extra = 0;
}
static int32_t allocate_buffer(struct com *c, const struct desc *a,
                               struct com **out, void *outer,
                               struct wa_samples *shared) {
  if (!out)
    return DSERR_INVALIDPARAM;
  *out = 0;
  if (!dev(c)->engine)
    return DSERR_UNINITIALIZED;
  if (!a || a->size < 20 || outer)
    return DSERR_INVALIDPARAM;
  struct device *d = dev(c);
  struct wa_format f = {1, 2, 44100, 176400, 4, 16, 0};
  uint32_t bytes = a->bytes;
  if (a->flags & 1) {
    if (bytes || a->format || (a->flags & 0x200)) /* DSBCAPS_CTRLFX */
      return DSERR_INVALIDPARAM;
    bytes = 8192;
  } else {
    /* No hardware mixing slots (GetCaps). A forced hardware request
     * must fail so the provider can choose software mixing. */
    if (a->flags & 0x4) /* DSBCAPS_LOCHARDWARE */
      return DSERR_UNSUPPORTED;
    /* fx-wormsupd12u: DSBSIZE_MIN..DSBSIZE_MAX bytes (DirectX SDK
     * DSBUFFERDESC.dwBufferBytes; Wine 10.0 dlls/dsound/buffer.c
     * secondarybuffer_create); the former 30-second bound has
     * no Windows counterpart. Memory decides beyond that. */
    if (!wa_valid_format(a->format) || bytes < DSBSIZE_MIN || bytes > DSBSIZE_MAX ||
        bytes % a->format->align)
      return DSERR_INVALIDPARAM;
    copy_pcm(&f, a->format);
  }
  if ((a->flags & 0x10) && f.channels != 1)
    if (!(a->flags & 1))
      return DSERR_INVALIDPARAM;
  if ((a->flags & 0x10) && (a->flags & 0x40))
    return DSERR_INVALIDPARAM;
  if ((a->flags & 0x10) && a->size >= sizeof(*a)) {
    static const struct guid no_virtualization = {
        0xc241333f,
        0x1c1b,
        0x11d2,
        {0x94, 0xf5, 0, 0xc0, 0x4f, 0xc2, 0x8a, 0xca}};
    static const struct guid default_algorithm = {0};
    if (!equal(&a->algorithm, &default_algorithm) &&
        !equal(&a->algorithm, &no_virtualization))
      return DSERR_CONTROLUNAVAIL;
  }
  CiukiAudioLock();
  if ((a->flags & 1) && d->primary) {
    *out = &d->primary->com;
    add(*out);
    CiukiAudioUnlock();
    return 0;
  }
  struct buffer *b = title_alloc(sizeof(*b));
  struct wa_samples *m = shared ? shared : title_alloc(sizeof(*m) + bytes);
  if (!b || !m) {
    title_free(b);
    if (!shared)
      title_free(m);
    ds_refuse("create", a->flags, bytes, E_OUTOFMEMORY);
    CiukiAudioUnlock();
    return E_OUTOFMEMORY; /* DSERR_OUTOFMEMORY */
  }
  if (!shared) {
    m->refs = 1;
    m->bytes = bytes;
    w32_fill(m->data, f.bits == 8 ? 128 : 0, bytes);
  }
  b->com = (struct com){buffer_vt, b, 3};
  b->notify = (struct com){notify_vt, b, 4};
  b->spatial = (struct com){spatial_vt, b, 5};
  b->ks = (struct com){ks_vt, b, 6};
  b->listener = (struct com){listener_vt, b, 7};
  b->refs = 1;
  b->device = d;
  wa_source_init(&b->source, &f);
  b->frequency = f.rate;
  b->source.samples = m;
  b->source.flags = (a->flags & ~0x4u) | 0x8; /* DSBCAPS_LOCSOFTWARE */
  if (a->flags & 1)
    d->primary = b;
  b->source.handle = (uintptr_t)b;
  b->live.size = sizeof(b->live);
  b->live.minimum = 1;
  b->live.inside = b->live.outside = 360;
  b->live.cone.z = 1;
  b->live.maximum = 1e9f;
  b->deferred = b->live;
  spatial_gain(b);
  /* fx-wormsupd12u: no mixer slot until Play (voice_take). */
  if (shared)
    m->refs++;
  b->next = buffer_list;
  if (buffer_list)
    buffer_list->prev = b;
  buffer_list = b;
  stat_created++;
  if (++stat_live > stat_peak)
    stat_peak = stat_live;
  add(c);
  *out = &b->com;
  CiukiAudioUnlock();
  return 0;
}
static int32_t API create_buffer(struct com *c, const struct desc *a,
                                 struct com **out, void *outer) {
  int32_t hr = allocate_buffer(c, a, out, outer, 0);
  int described = out && dev(c)->engine && a && a->size >= 20;
  uint32_t flags = described ? a->flags : 0;
  return startup(dev(c), flags & 1 ? DS_PRIMARY : DS_SECONDARY, hr, flags,
                 !hr ? buf(*out)->source.samples->bytes : described ? a->bytes : 0,
                 !hr ? &buf(*out)->source.format : 0);
}
static int32_t API duplicate(struct com *c, struct com *original,
                             struct com **out) {
  if (!dev(c)->engine)
    return DSERR_UNINITIALIZED;
  if (!out || !original || original->vt != buffer_vt)
    return DSERR_INVALIDPARAM;
  struct buffer *a = buf(original);
  if (a->source.flags & 1)
    return DSERR_INVALIDCALL;
  struct desc desc = {sizeof(desc),
                      a->source.flags,
                      a->source.samples->bytes,
                      0,
                      &a->source.format,
                      {0}};
  int32_t r = allocate_buffer(c, &desc, out, 0, a->source.samples);
  if (r)
    return r;
  CiukiAudioLock();
  struct buffer *b = buf(*out);
  b->source.volume = a->source.volume;
  b->source.pan = a->source.pan;
  b->frequency = a->frequency;
  w32_copy(&b->live, &a->live, sizeof(b->live));
  w32_copy(&b->deferred, &b->live, sizeof(b->live));
  spatial_gain(b);
  CiukiAudioUnlock();
  return 0;
}
static int32_t API cooperative(struct com *c, void *hwnd, uint32_t level) {
  struct device *d = dev(c);
  int32_t hr = !d->engine ? DSERR_UNINITIALIZED :
               level < 1 || level > 4 ? DSERR_INVALIDPARAM : 0;
  if (!hr) {
    d->coop = level;
    d->hwnd = (uintptr_t)hwnd;
  }
  /* One record per valid level (review r1 finding 4): PRIORITY then
   * WRITEPRIMARY on one device must both appear. */
  enum startup_step step = level >= 1 && level <= 4 ?
                           (enum startup_step)(DS_LEVEL1 + level - 1) : DS_LEVEL1;
  return startup(d, step, hr, level, 0, 0);
}
static int32_t API ds_caps(struct com *c, uint32_t *p) {
  if (!dev(c)->engine)
    return startup(dev(c), DS_CAPS, DSERR_UNINITIALIZED, 0, 0, 0);
  if (!p || p[0] < 96)
    return startup(dev(c), DS_CAPS, DSERR_INVALIDPARAM, 0, p ? p[0] : 0, 0);
  uint32_t size = p[0];
  w32_fill(p, 0, 96);
  p[0] = size;
  p[1] = 0xf1f; /* primary/secondary mono/stereo 8/16-bit, continuous rates */
  p[2] = 4000;
  p[3] = 48000;
  p[4] = 1;
  return startup(dev(c), DS_CAPS, 0, p[1], size, 0);
}
static int32_t API compact(struct com *c) {
  if (!dev(c)->engine)
    return DSERR_UNINITIALIZED;
  (void)c;
  return 0;
}
static int32_t API get_speaker(struct com *c, uint32_t *p) {
  if (!dev(c)->engine)
    return DSERR_UNINITIALIZED;
  if (!p)
    return DSERR_INVALIDPARAM;
  *p = dev(c)->speakers;
  return 0;
}
static int32_t API set_speaker(struct com *c, uint32_t n) {
  if (!dev(c)->engine)
    return DSERR_UNINITIALIZED;
  dev(c)->speakers = n;
  return 0;
}
static int32_t initialize_device(struct com *c, const struct guid *g) {
  static const struct guid zero = {0};
  static const struct guid playback = {
      0xdef00000, 0x9c6d, 0x47ed, {0xaa, 0xf1, 0x4d, 0xda, 0x8f, 0x2b, 0x5c, 3}};
  static const struct guid voice = {
      0xdef00002, 0x9c6d, 0x47ed, {0xaa, 0xf1, 0x4d, 0xda, 0x8f, 0x2b, 0x5c, 3}};
  struct device *d = dev(c);
  CiukiAudioLock();
  int initialized = d->engine != 0;
  CiukiAudioUnlock();
  if (initialized)
    return DSERR_ALREADYINITIALIZED;
  if (g && !equal(g, &zero) && !equal(g, &playback) && !equal(g, &voice))
    return DSERR_NODRIVER;
  /* Acquire outside the audio lock: it may take the loader lock. */
  uint32_t error;
  struct wa_engine *e = CiukiAudioAcquire(44100, &error);
  if (!e)
    return error == WA_ALLOCATED ? DSERR_ALLOCATED : DSERR_NODRIVER;
  CiukiAudioLock();
  int32_t r = d->engine ? DSERR_ALREADYINITIALIZED : 0;
  if (!r)
    d->engine = e;
  CiukiAudioUnlock();
  return r;
}
static int32_t API ds_initialize(struct com *c, const struct guid *g) {
  int32_t hr = initialize_device(c, g);
  return startup(dev(c), DS_OPEN, hr, dev(c)->version8, 0, 0);
}
static int32_t API certify(struct com *c, uint32_t *p) {
  if (!dev(c)->engine)
    return DSERR_UNINITIALIZED;
  (void)c;
  if (!p)
    return DSERR_INVALIDPARAM;
  *p = 1;
  return 0;
}
static int32_t API buffer_caps(struct com *c, uint32_t *p) {
  struct buffer *b = buf(c);
  if (!p || p[0] < 20)
    return startup(b->device, DS_BUFFER_CAPS, DSERR_INVALIDPARAM, b->source.flags,
                   p ? p[0] : 0, 0);
  p[1] = b->source.flags;
  p[2] = b->source.samples->bytes;
  p[3] = p[4] = 0;
  return startup(b->device, DS_BUFFER_CAPS, 0, p[1], p[2], 0);
}
static int32_t API position(struct com *c, uint32_t *play, uint32_t *write) {
  CiukiAudioLock();
  struct buffer *b = buf(c);
  if (wa_poll(b->device->engine)) {
    CiukiAudioUnlock();
    return DSERR_NODRIVER;
  }
  if (play)
    *play = b->source.heard * b->source.format.align;
  if (write)
    *write = wa_write_cursor(b->device->engine, &b->source);
  CiukiAudioUnlockQuiet();
  return 0;
}
static int32_t API get_format(struct com *c, void *out, uint32_t n,
                              uint32_t *written) {
  struct buffer *b = buf(c);
  uint32_t bytes = sizeof(b->source.format);
  if (out) {
    if (n < bytes)
      bytes = n;
    w32_copy(out, &b->source.format, bytes);
  }
  if (written)
    *written = bytes;
  return startup(b->device, DS_GET_FORMAT, out || written ? 0 : DSERR_INVALIDPARAM,
                 b->source.flags, bytes, &b->source.format);
}
static int32_t API get_volume(struct com *c, int32_t *p) {
  if (!p)
    return DSERR_INVALIDPARAM;
  *p = buf(c)->source.volume;
  return 0;
}
static int32_t API get_pan(struct com *c, int32_t *p) {
  if (!p)
    return DSERR_INVALIDPARAM;
  *p = buf(c)->source.pan;
  return 0;
}
static int32_t API get_frequency(struct com *c, uint32_t *p) {
  if (!p)
    return DSERR_INVALIDPARAM;
  *p = buf(c)->frequency;
  return 0;
}
static int32_t API status(struct com *c, uint32_t *p) {
  if (!p)
    return DSERR_INVALIDPARAM;
  struct wa_source *s = &buf(c)->source;
  uint32_t running =
      s->playing || s->end_frame > buf(c)->device->engine->consumed;
  *p = (running ? 1u : 0u) | (running && s->looping ? 4u : 0u);
  return 0;
}
static int32_t API buffer_initialize(struct com *c, void *d,
                                     const struct desc *a) {
  (void)c;
  (void)d;
  (void)a;
  return (int32_t)0x88780082;
}
static int32_t API lock_buffer(struct com *c, uint32_t offset, uint32_t n,
                               void **p1, uint32_t *n1, void **p2, uint32_t *n2,
                               uint32_t flags) {
  struct buffer *b = buf(c);
  /* The primary buffer is written only at DSSCL_WRITEPRIMARY (DirectX SDK
   * IDirectSoundBuffer::Lock, DSERR_PRIOLEVELNEEDED; Wine 10.0
   * dlls/dsound/primary.c PrimaryBufferImpl_Lock). */
  if ((b->source.flags & 1) && b->device->coop != 4)
    return DSERR_PRIOLEVELNEEDED;
  if (!p1 || !n1 || (!!p2 != !!n2) || flags & ~3u)
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  uint32_t bytes = b->source.samples->bytes;
  if (flags & 1)
    offset = wa_write_cursor(b->device->engine, &b->source);
  if (flags & 2)
    n = bytes;
  if (offset >= bytes || !n || n > bytes || b->locked) {
    CiukiAudioUnlockQuiet();
    return DSERR_INVALIDPARAM;
  }
  uint32_t first = n < bytes - offset ? n : bytes - offset;
  *p1 = b->source.samples->data + offset;
  *n1 = first;
  b->lock1 = *p1;
  b->bytes1 = first;
  b->lock2 = 0;
  b->bytes2 = 0;
  if (p2) {
    *p2 = n > first ? b->source.samples->data : 0;
    *n2 = n - first;
    b->lock2 = *p2;
    b->bytes2 = *n2;
  }
  b->locked = 1;
  CiukiAudioUnlockQuiet();
  return 0;
}
static int32_t API unlock_buffer(struct com *c, void *p1, uint32_t n1, void *p2,
                                 uint32_t n2) {
  struct buffer *b = buf(c);
  if ((b->source.flags & 1) && b->device->coop != 4)
    return DSERR_PRIOLEVELNEEDED; /* PrimaryBufferImpl_Unlock */
  CiukiAudioLock();
  int valid = b->locked && p1 == b->lock1 && p2 == b->lock2 &&
              n1 <= b->bytes1 && n2 <= b->bytes2;
  if (valid)
    b->locked = 0;
  CiukiAudioUnlockQuiet();
  return valid ? 0 : DSERR_INVALIDPARAM;
}
/* fx-wormsupd12u: Play on the primary buffer keeps the mixer running at any
 * cooperative level; it needs DSBPLAY_LOOPING (DirectX SDK
 * IDirectSoundBuffer::Play: "This flag must be set when playing a primary
 * buffer"; "Playing the Primary Buffer Continuously"; Wine 10.0
 * dlls/dsound/primary.c PrimaryBufferImpl_Play checks the flag only). Only
 * Lock and Unlock need DSSCL_WRITEPRIMARY. The refusal at DSSCL_PRIORITY
 * silenced Worms Armageddon on trial upd12u: its front end's
 * DirectSound.dll (aeAudioOpenAudio, 0x10001216) and its match (wa.exe
 * 0x49610B) play the primary looping after SetFormat and treat a failure
 * as "no sound device". The primary's own bytes are silence below
 * WRITEPRIMARY, so its Play tells no SoundSentry about a sound. */
static int32_t API play(struct com *c, uint32_t reserved, uint32_t priority,
                        uint32_t flags) {
  (void)priority;
  struct buffer *b = buf(c);
  int primary = b->source.flags & 1;
  enum startup_step step = primary ? DS_PLAY_PRIMARY : DS_PLAY_SECONDARY;
  if (reserved || flags & ~0x1fu || (primary && !(flags & 1)))
    return startup(b->device, step, DSERR_INVALIDPARAM, flags, b->source.samples->bytes, 0);
  CiukiAudioLock();
  if (voice_take(b)) {
    /* Every mixing voice sounds or is still being heard. */
    ds_refuse("play", b->source.flags, b->source.samples->bytes, DSERR_ALLOCATED);
    startup(b->device, step, DSERR_ALLOCATED, flags, b->source.samples->bytes, 0);
    CiukiAudioUnlock();
    return DSERR_ALLOCATED;
  }
  b->source.playing = 1;
  b->source.looping = !!(flags & 1);
  if (primary)
    stat_primary_plays++;
  uintptr_t hwnd = b->device->hwnd;
  int notify = !primary || b->device->coop == 4;
  startup(b->device, step, 0, flags, b->source.samples->bytes, &b->source.format);
  CiukiAudioUnlock();
  if (notify)
    CiukiAudioNotify(CIUKI_SOUND_DSOUND, hwnd);
  return 0;
}
static int32_t API set_position(struct com *c, uint32_t n) {
  struct buffer *b = buf(c);
  if (b->source.flags & 1)
    return DSERR_INVALIDCALL; /* PrimaryBufferImpl_SetCurrentPosition */
  if (n >= b->source.samples->bytes || n % b->source.format.align)
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  wa_cancel_notifications(b->device->engine, &b->source);
  wa_position(&b->source, n);
  CiukiAudioUnlock();
  return 0;
}
static int32_t API set_format(struct com *c, const struct wa_format *f) {
  struct buffer *b = buf(c);
  if (!(b->source.flags & 1))
    return startup(b->device, DS_SET_FORMAT, DSERR_INVALIDCALL, b->source.flags, 0, 0);
  /* DSSCL_PRIORITY or higher sets the primary format (DirectX SDK
   * IDirectSoundBuffer::SetFormat, DSERR_PRIOLEVELNEEDED; Wine 10.0
   * dlls/dsound/primary.c primarybuffer_SetFormat). */
  if (b->device->coop < 2)
    return startup(b->device, DS_SET_FORMAT, DSERR_PRIOLEVELNEEDED, b->source.flags, 0, 0);
  if (!wa_valid_format(f))
    return startup(b->device, DS_SET_FORMAT, DSERR_INVALIDPARAM, b->source.flags, 0, 0);
  CiukiAudioLock();
  copy_pcm(&b->source.format, f);
  b->frequency = f->rate;
  spatial_gain(b);
  wa_position(&b->source, 0);
  CiukiAudioUnlock();
  return startup(b->device, DS_SET_FORMAT, 0, b->source.flags, 0, f);
}
static int32_t API set_volume(struct com *c, int32_t v) {
  struct buffer *b = buf(c);
  if (!(b->source.flags & 0x80))
    return DSERR_CONTROLUNAVAIL;
  if (v > 0 || v < -10000)
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  b->source.volume = v;
  spatial_gain(b);
  CiukiAudioUnlock();
  return 0;
}
static int32_t API set_pan(struct com *c, int32_t v) {
  struct buffer *b = buf(c);
  if (!(b->source.flags & 0x40) || (b->source.flags & 0x10))
    return DSERR_CONTROLUNAVAIL;
  if (v > 10000 || v < -10000)
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  b->source.pan = v;
  spatial_gain(b);
  CiukiAudioUnlock();
  return 0;
}
static int32_t API set_frequency(struct com *c, uint32_t v) {
  struct buffer *b = buf(c);
  if (!(b->source.flags & 0x20))
    return DSERR_CONTROLUNAVAIL;
  if (v && (v < 100 || v > 200000))
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  b->frequency = v ? v : b->source.format.rate;
  spatial_gain(b);
  CiukiAudioUnlock();
  return 0;
}
static int32_t API stop(struct com *c) {
  CiukiAudioLock();
  struct buffer *b = buf(c);
  wa_stop(b->device->engine, &b->source);
  CiukiAudioUnlock();
  return 0;
}
static int32_t API restore(struct com *c) {
  (void)c;
  return 0;
}
static int32_t API set_fx(struct com *c, uint32_t n, void *fx,
                          uint32_t *results) {
  (void)c;
  (void)fx;
  for (unsigned i = 0; results && i < n; i++)
    results[i] = 4;
  return DSERR_CONTROLUNAVAIL;
}
static int32_t API acquire_resources(struct com *c, uint32_t flags, uint32_t n,
                                     uint32_t *r) {
  (void)c;
  (void)flags;
  for (unsigned i = 0; r && i < n; i++)
    r[i] = 0;
  return 0;
}
static int32_t API object_path(struct com *c, const struct guid *g, uint32_t i,
                               const struct guid *id, void **out) {
  (void)c;
  (void)g;
  (void)i;
  (void)id;
  if (out)
    *out = 0;
  return E_NOINTERFACE;
}
/* fx-dsnotify: IDirectSoundNotify::SetNotificationPositions. Each buffer
 * owns a table allocated to the count given, as Wine 10.0
 * dlls/dsound/buffer.c IDirectSoundNotifyImpl_SetNotificationPositions does
 * (a sorted copy; no cap below dsound.h DSBNOTIFICATIONS_MAX = 100000 and no
 * per-process total). A count above DSBNOTIFICATIONS_MAX, a missing array,
 * a null event or an offset past the buffer is DSERR_INVALIDPARAM; a playing
 * buffer answers DSERR_INVALIDCALL (DirectX SDK IDirectSoundNotify8::
 * SetNotificationPositions). The table is title memory, like the buffer's
 * samples. It is built and sorted before the audio guard; the source's
 * pointer is swapped under it, so the worker (wa_render, wa_stop) never sees
 * a partial table, and the old table is freed after. Release frees the
 * table after voice_drop has cancelled the buffer's queued events; a
 * duplicate starts with none (wa_source_init). */
static int32_t API notifications(struct com *c, uint32_t n,
                                 const struct wa_notify *v) {
  struct buffer *b = buf(c);
  if (n > WA_NOTIFICATIONS_MAX || (n && !v))
    return DSERR_INVALIDPARAM;
  uint32_t bytes = b->source.samples->bytes;
  for (uint32_t i = 0; i < n; i++)
    if (!v[i].event || (v[i].offset != WA_STOP && v[i].offset >= bytes))
      return DSERR_INVALIDPARAM;
  struct wa_notify *table = 0;
  if (n) {
    table = title_alloc(n * sizeof(*table));
    struct wa_notify *scratch = table ? title_alloc(n * sizeof(*table)) : 0;
    if (!scratch) {
      title_free(table);
      return E_OUTOFMEMORY; /* DSERR_OUTOFMEMORY */
    }
    w32_copy(table, v, n * sizeof(*table));
    wa_notify_sort(table, scratch, n);
    title_free(scratch);
  }
  CiukiAudioLock();
  if (b->source.playing) {
    CiukiAudioUnlock();
    title_free(table);
    return DSERR_INVALIDCALL;
  }
  const struct wa_notify *old = b->source.notify;
  b->source.notify = table;
  b->source.notifications = n;
  CiukiAudioUnlock();
  title_free((void *)old);
  return 0;
}
static int32_t API ks_set(struct com *c, const struct guid *g, uint32_t id,
                          void *inst, uint32_t ni, void *data, uint32_t nd) {
  (void)c;
  (void)g;
  (void)id;
  (void)inst;
  (void)ni;
  (void)data;
  (void)nd;
  return (int32_t)0x80070490;
}
static int32_t API ks_get(struct com *c, const struct guid *g, uint32_t id,
                          void *inst, uint32_t ni, void *data, uint32_t nd,
                          uint32_t *got) {
  if (got)
    *got = 0;
  return ks_set(c, g, id, inst, ni, data, nd);
}
static int32_t API ks_support(struct com *c, const struct guid *g, uint32_t id,
                              uint32_t *support) {
  (void)c;
  (void)g;
  (void)id;
  if (support)
    *support = 0;
  return (int32_t)0x80070490;
}
/* Bounded default stereo algorithm; see docs/design/directx.md. */
static int finite(float x) { return x == x && x >= -1e15f && x <= 1e15f; }
static int valid_vec(struct vector v) {
  return finite(v.x) && finite(v.y) && finite(v.z);
}
static int32_t API s_get_all(struct com *c, struct spatial *p) {
  if (!p || p->size != sizeof(*p))
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  *p = buf(c)->deferred;
  CiukiAudioUnlock();
  return 0;
}
static int32_t API s_get_cones(struct com *c, uint32_t *inside,
                               uint32_t *outside) {
  if (!inside || !outside)
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  *inside = buf(c)->deferred.inside;
  *outside = buf(c)->deferred.outside;
  CiukiAudioUnlock();
  return 0;
}
#define SPATIAL_GET(name, type, field)                                         \
  static int32_t API name(struct com *c, type *p) {                            \
    if (!p)                                                                    \
      return DSERR_INVALIDPARAM;                                               \
    CiukiAudioLock();                                                          \
    *p = buf(c)->deferred.field;                                               \
    CiukiAudioUnlock();                                                        \
    return 0;                                                                  \
  }
SPATIAL_GET(s_get_cone, struct vector, cone)
SPATIAL_GET(s_get_conevol, int32_t, cone_volume)
SPATIAL_GET(s_get_max, float, maximum)
SPATIAL_GET(s_get_min, float, minimum)
SPATIAL_GET(s_get_mode, uint32_t, mode)
SPATIAL_GET(s_get_pos, struct vector, position)
SPATIAL_GET(s_get_vel, struct vector, velocity)
static int s_valid(const struct spatial *p) {
  return p && p->size == sizeof(*p) && valid_vec(p->position) &&
         valid_vec(p->velocity) && valid_vec(p->cone) && finite(p->minimum) &&
         finite(p->maximum) && p->minimum > 0 && p->maximum >= p->minimum &&
         p->mode <= 2 && p->inside <= p->outside && p->outside <= 360 &&
         p->cone_volume <= 0 && p->cone_volume >= -10000;
}
static int32_t API s_set_all(struct com *c, const struct spatial *p,
                             uint32_t apply) {
  if (apply > 1 || !s_valid(p))
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  struct buffer *b = buf(c);
  b->deferred = *p;
  b->dirty = 1;
  if (!apply) {
    b->live = *p;
    b->dirty = 0;
    spatial_gain(b);
  }
  CiukiAudioUnlock();
  return 0;
}
/* Patch one field in both snapshots for IMMEDIATE. Other deferred fields
 * survive until CommitDeferredSettings; setters validate both snapshots. */
static int32_t s_field(struct com *c, const void *value, uint32_t offset,
                       uint32_t bytes, uint32_t apply) {
  if (apply > 1)
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  struct buffer *b = buf(c);
  struct spatial pending = b->deferred, current = b->live;
  uint32_t dirty = b->dirty;
  w32_copy((uint8_t *)&pending + offset, value, bytes);
  w32_copy((uint8_t *)&current + offset, value, bytes);
  int32_t r = !s_valid(&pending)
                  ? DSERR_INVALIDPARAM
                  : s_set_all(c, apply ? &pending : &current, apply);
  if (!r && !apply) {
    b->deferred = pending;
    b->dirty = dirty;
  }
  CiukiAudioUnlock();
  return r;
}
#define SPATIAL_VALUE(name, type, field)                                       \
  static int32_t API name(struct com *c, type v, uint32_t apply) {             \
    return s_field(c, &v, offsetof(struct spatial, field), sizeof(v), apply);  \
  }
SPATIAL_VALUE(s_set_max, float, maximum)
SPATIAL_VALUE(s_set_min, float, minimum)
SPATIAL_VALUE(s_set_mode, uint32_t, mode)
SPATIAL_VALUE(s_set_conevol, int32_t, cone_volume)
#define SPATIAL_VECTOR(name, field)                                            \
  static int32_t API name(struct com *c, float x, float y, float z,            \
                          uint32_t apply) {                                    \
    struct vector v = {x, y, z};                                               \
    return s_field(c, &v, offsetof(struct spatial, field), sizeof(v), apply);  \
  }
SPATIAL_VECTOR(s_set_pos, position)
SPATIAL_VECTOR(s_set_vel, velocity)
SPATIAL_VECTOR(s_set_cone, cone)
static int32_t API s_set_cones(struct com *c, uint32_t a, uint32_t b,
                               uint32_t apply) {
  uint32_t angles[2] = {a, b};
  return s_field(c, angles, offsetof(struct spatial, inside), sizeof(angles),
                 apply);
}
static int32_t API l_get_all(struct com *c, struct listener *p) {
  if (!p || p->size != sizeof(*p))
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  *p = dev(c)->deferred;
  CiukiAudioUnlock();
  return 0;
}
#define LISTENER_GET(name, type, field)                                        \
  static int32_t API name(struct com *c, type *p) {                            \
    if (!p)                                                                    \
      return DSERR_INVALIDPARAM;                                               \
    CiukiAudioLock();                                                          \
    *p = dev(c)->deferred.field;                                               \
    CiukiAudioUnlock();                                                        \
    return 0;                                                                  \
  }
LISTENER_GET(l_get_distance, float, distance)
LISTENER_GET(l_get_rolloff, float, rolloff)
LISTENER_GET(l_get_doppler, float, doppler)
LISTENER_GET(l_get_pos, struct vector, position)
LISTENER_GET(l_get_vel, struct vector, velocity)
static int32_t API l_get_orientation(struct com *c, struct vector *a,
                                     struct vector *b) {
  if (!a || !b)
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  *a = dev(c)->deferred.front;
  *b = dev(c)->deferred.top;
  CiukiAudioUnlock();
  return 0;
}
static void update(struct device *d) {
  for (struct buffer *o = buffer_list; o; o = o->next)
    if (o->device == d)
      spatial_gain(o);
}
static int l_valid(const struct listener *p) {
  if (!p || p->size != sizeof(*p) || !valid_vec(p->position) ||
      !valid_vec(p->velocity) || !valid_vec(p->front) || !valid_vec(p->top) ||
      !finite(p->distance) || !finite(p->rolloff) || !finite(p->doppler) ||
      p->distance <= 0 || p->rolloff < 0 || p->rolloff > 10 || p->doppler < 0 ||
      p->doppler > 10)
    return 0;
  struct vector right = cross(unit(p->top), unit(p->front));
  return dot(right, right) > 0;
}
static int32_t API l_set_all(struct com *c, const struct listener *p,
                             uint32_t apply) {
  if (apply > 1 || !l_valid(p))
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  struct device *d = dev(c);
  d->deferred = *p;
  d->dirty = 1;
  if (!apply) {
    d->live = *p;
    d->dirty = 0;
    update(d);
  }
  CiukiAudioUnlock();
  return 0;
}
static int32_t l_field(struct com *c, const void *value, uint32_t offset,
                       uint32_t bytes, uint32_t apply) {
  if (apply > 1)
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  struct device *d = dev(c);
  struct listener pending = d->deferred, current = d->live;
  uint32_t dirty = d->dirty;
  w32_copy((uint8_t *)&pending + offset, value, bytes);
  w32_copy((uint8_t *)&current + offset, value, bytes);
  int32_t r = !l_valid(&pending)
                  ? DSERR_INVALIDPARAM
                  : l_set_all(c, apply ? &pending : &current, apply);
  if (!r && !apply) {
    d->deferred = pending;
    d->dirty = dirty;
  }
  CiukiAudioUnlock();
  return r;
}
#define LISTENER_VALUE(name, field)                                            \
  static int32_t API name(struct com *c, float v, uint32_t apply) {            \
    return l_field(c, &v, offsetof(struct listener, field), sizeof(v), apply); \
  }
LISTENER_VALUE(l_set_distance, distance)
LISTENER_VALUE(l_set_rolloff, rolloff)
LISTENER_VALUE(l_set_doppler, doppler)
#define LISTENER_VECTOR(name, field)                                           \
  static int32_t API name(struct com *c, float x, float y, float z,            \
                          uint32_t apply) {                                    \
    struct vector v = {x, y, z};                                               \
    return l_field(c, &v, offsetof(struct listener, field), sizeof(v), apply); \
  }
LISTENER_VECTOR(l_set_pos, position)
LISTENER_VECTOR(l_set_vel, velocity)
static int32_t API l_set_orientation(struct com *c, float x, float y, float z,
                                     float a, float b, float d,
                                     uint32_t apply) {
  struct vector orientation[2] = {{x, y, z}, {a, b, d}};
  return l_field(c, orientation, offsetof(struct listener, front),
                 sizeof(orientation), apply);
}
static int32_t API commit(struct com *c) {
  CiukiAudioLock();
  struct device *d = dev(c);
  if (d->dirty) {
    d->live = d->deferred;
    d->dirty = 0;
  }
  for (struct buffer *o = buffer_list; o; o = o->next)
    if (o->device == d && o->dirty) {
      o->live = o->deferred;
      o->dirty = 0;
    }
  update(d);
  CiukiAudioUnlock();
  return 0;
}
#define V(f) (const void *)(f)
static const void *const device_vt[] = {
    V(query),       V(add),         V(release),       V(create_buffer),
    V(ds_caps),     V(duplicate),   V(cooperative),   V(compact),
    V(get_speaker), V(set_speaker), V(ds_initialize), V(certify)};
static const void *const buffer_vt[] = {V(query),
                                        V(add),
                                        V(release),
                                        V(buffer_caps),
                                        V(position),
                                        V(get_format),
                                        V(get_volume),
                                        V(get_pan),
                                        V(get_frequency),
                                        V(status),
                                        V(buffer_initialize),
                                        V(lock_buffer),
                                        V(play),
                                        V(set_position),
                                        V(set_format),
                                        V(set_volume),
                                        V(set_pan),
                                        V(set_frequency),
                                        V(stop),
                                        V(unlock_buffer),
                                        V(restore),
                                        V(set_fx),
                                        V(acquire_resources),
                                        V(object_path)};
static const void *const notify_vt[] = {V(query), V(add), V(release),
                                        V(notifications)};
static const void *const spatial_vt[] = {
    V(query),       V(add),         V(release),       V(s_get_all),
    V(s_get_cones), V(s_get_cone),  V(s_get_conevol), V(s_get_max),
    V(s_get_min),   V(s_get_mode),  V(s_get_pos),     V(s_get_vel),
    V(s_set_all),   V(s_set_cones), V(s_set_cone),    V(s_set_conevol),
    V(s_set_max),   V(s_set_min),   V(s_set_mode),    V(s_set_pos),
    V(s_set_vel)};
static const void *const listener_vt[] = {V(query),
                                          V(add),
                                          V(release),
                                          V(l_get_all),
                                          V(l_get_distance),
                                          V(l_get_doppler),
                                          V(l_get_orientation),
                                          V(l_get_pos),
                                          V(l_get_rolloff),
                                          V(l_get_vel),
                                          V(l_set_all),
                                          V(l_set_distance),
                                          V(l_set_doppler),
                                          V(l_set_orientation),
                                          V(l_set_pos),
                                          V(l_set_rolloff),
                                          V(l_set_vel),
                                          V(commit)};
static const void *const ks_vt[] = {V(query),  V(add),    V(release),
                                    V(ks_get), V(ks_set), V(ks_support)};
static int32_t device_object(uint32_t version8, struct com **out) {
  *out = 0;
  CiukiAudioLock();
  struct device *d = wa_alloc(sizeof(*d));
  if (!d) {
    CiukiAudioUnlock();
    return E_OUTOFMEMORY;
  }
  d->com = (struct com){device_vt, d, 1};
  d->listener = (struct com){listener_vt, d, 2};
  d->refs = 1;
  d->version8 = version8;
  d->serial = ++next_serial;
  d->coop = 1;
  d->speakers = 4;
  d->live.size = sizeof(d->live);
  d->live.distance = d->live.rolloff = d->live.doppler = 1;
  d->live.front.z = 1;
  d->live.top.y = 1;
  d->deferred = d->live;
  live_devices++;
  *out = &d->com;
  CiukiAudioUnlock();
  return 0;
}
static int32_t create_initialized(const struct guid *id, struct com **out,
                                  void *outer, uint32_t version8) {
  if (!out)
    return DSERR_INVALIDPARAM;
  *out = 0;
  if (outer)
    return DSERR_INVALIDPARAM;
  struct com *object;
  int32_t r = device_object(version8, &object);
  if (!r) {
    r = ds_initialize(object, id);
    if (r)
      release(object);
    else
      *out = object;
  }
  return r;
}
int32_t API DirectSoundCreate(const struct guid *id, struct com **out,
                              void *outer) {
  return create_initialized(id, out, outer, 0);
}
int32_t API DirectSoundCreate8(const struct guid *id, struct com **out,
                               void *outer) {
  return create_initialized(id, out, outer, 1);
}
/* fx-inst-dxredist: dsound.spec ordinal 9 (DirectX 8): GetDeviceID(src, dest)
 * turns a default-device GUID into the GUID of the device that serves it and
 * passes every other GUID through (Wine 10.0 dlls/dsound/dsound_main.c;
 * Microsoft DirectX 8 SDK, GetDeviceID). CiukiOS has one render and one
 * capture device and ds_initialize/DirectSoundCaptureCreate accept the
 * default GUIDs as its identity, so the voice defaults map to the plain
 * defaults. */
int32_t API GetDeviceID(const struct guid *src, struct guid *dest) {
  static const struct guid playback = {
      0xdef00000, 0x9c6d, 0x47ed, {0xaa, 0xf1, 0x4d, 0xda, 0x8f, 0x2b, 0x5c, 3}};
  static const struct guid capture = {
      0xdef00001, 0x9c6d, 0x47ed, {0xaa, 0xf1, 0x4d, 0xda, 0x8f, 0x2b, 0x5c, 3}};
  static const struct guid voice_playback = {
      0xdef00002, 0x9c6d, 0x47ed, {0xaa, 0xf1, 0x4d, 0xda, 0x8f, 0x2b, 0x5c, 3}};
  static const struct guid voice_capture = {
      0xdef00003, 0x9c6d, 0x47ed, {0xaa, 0xf1, 0x4d, 0xda, 0x8f, 0x2b, 0x5c, 3}};
  if (!src || !dest)
    return DSERR_INVALIDPARAM;
  const struct guid *result = src;
  if (equal(src, &playback) || equal(src, &voice_playback))
    result = &playback;
  else if (equal(src, &capture) || equal(src, &voice_capture))
    result = &capture;
  *dest = *result;
  return 0;
}
/* fx-inst-dxredist round 3: dsound.spec ordinal 10, DirectSoundFullDuplexCreate,
 * and IDirectSoundFullDuplex (Wine 10.0 dlls/dsound/duplex.c; DirectX 8 SDK).
 * The object owns one DirectSound8 render device and one DirectSoundCapture8
 * device built on the existing implementations: Initialize creates the render
 * device (default or named GUID), applies the cooperative level, creates the
 * render buffer, then creates the capture device and its buffer, and hands back
 * IDirectSoundBuffer8 / IDirectSoundCaptureBuffer8. A second Initialize is
 * DSERR_ALREADYINITIALIZED; a failure leaves nothing created. */
struct duplex {
  const void *const *vt;
  uint32_t refs;
  struct com *render;
  void *capture;
};
static const void *const duplex_vt[];
static const struct guid iid_duplex = {
    0xedcb4c7a, 0xdaab, 0x4216, {0xa4, 0x2e, 0x6c, 0x50, 0x59, 0x6d, 0xdc, 0x1d}};
static const struct guid iid_capture_buffer8 = {
    0x990df4, 0xdbb, 0x4872, {0x83, 0x3e, 0x6d, 0x30, 0x3e, 0x80, 0xae, 0xb6}};
static int32_t API duplex_query(struct duplex *d, const struct guid *id, void **out) {
  if (!out)
    return DSERR_INVALIDPARAM;
  *out = 0;
  if (!id)
    return DSERR_INVALIDPARAM;
  if (!equal(id, &iid_unknown) && !equal(id, &iid_duplex))
    return E_NOINTERFACE;
  *out = d;
  CiukiAudioLock();
  d->refs++;
  CiukiAudioUnlock();
  return 0;
}
static uint32_t API duplex_add(struct duplex *d) {
  CiukiAudioLock();
  uint32_t r = ++d->refs;
  CiukiAudioUnlock();
  return r;
}
typedef uint32_t(API *release_fn)(void *);
#define VSLOT(o, n) ((*(const void *const *const *)(o))[n])
static uint32_t API duplex_release(struct duplex *d) {
  CiukiAudioLock();
  uint32_t r = --d->refs;
  struct com *render = 0;
  void *capture = 0;
  if (!r) {
    render = d->render;
    capture = d->capture;
    live_devices--;
    wa_free(d);
  }
  CiukiAudioUnlock();
  if (!r) { /* devices are released outside the audio lock, as they take it */
    if (capture)
      ((release_fn)VSLOT(capture, 2))(capture);
    if (render)
      release(render);
  }
  return r;
}
static int32_t API duplex_initialize(struct duplex *d, const struct guid *capture_id,
                                     const struct guid *render_id, const void *capture_desc,
                                     const struct desc *render_desc, void *hwnd,
                                     uint32_t level, void **capture_buffer,
                                     struct com **render_buffer) {
  typedef int32_t(API * create_capture_fn)(void *, const void *, void **, void *);
  if (!capture_buffer || !render_buffer)
    return DSERR_INVALIDPARAM;
  *capture_buffer = 0;
  *render_buffer = 0;
  if (!capture_desc || !render_desc)
    return DSERR_INVALIDPARAM;
  CiukiAudioLock();
  int initialized = d->render != 0;
  CiukiAudioUnlock();
  if (initialized)
    return DSERR_ALREADYINITIALIZED;
  struct com *render = 0, *rbuf = 0;
  void *capture = 0, *cbuf = 0, *cbuf8 = 0;
  int32_t r = create_initialized(render_id, &render, 0, 1);
  if (!r)
    r = cooperative(render, hwnd, level);
  if (!r)
    r = create_buffer(render, render_desc, &rbuf, 0);
  if (!r)
    r = CiukiCaptureCreate(capture_id, &capture, 0, 1);
  if (!r)
    r = ((create_capture_fn)VSLOT(capture, 3))(capture, capture_desc, &cbuf, 0);
  if (!r) {
    typedef int32_t(API * query_fn)(void *, const struct guid *, void **);
    r = ((query_fn)VSLOT(cbuf, 0))(cbuf, &iid_capture_buffer8, &cbuf8);
  }
  if (cbuf) /* the 8 interface (when obtained) keeps the buffer alive */
    ((release_fn)VSLOT(cbuf, 2))(cbuf);
  if (r) {
    if (cbuf8)
      ((release_fn)VSLOT(cbuf8, 2))(cbuf8);
    if (capture)
      ((release_fn)VSLOT(capture, 2))(capture);
    if (rbuf)
      release(rbuf);
    if (render)
      release(render);
    return r;
  }
  CiukiAudioLock();
  d->render = render;
  d->capture = capture;
  CiukiAudioUnlock();
  *capture_buffer = cbuf8;
  *render_buffer = rbuf;
  return 0;
}
static const void *const duplex_vt[] = {V(duplex_query), V(duplex_add), V(duplex_release),
                                        V(duplex_initialize)};
static int32_t duplex_object(struct duplex **out) {
  *out = 0;
  CiukiAudioLock();
  struct duplex *d = wa_alloc(sizeof(*d));
  if (!d) {
    CiukiAudioUnlock();
    return E_OUTOFMEMORY;
  }
  d->vt = duplex_vt;
  d->refs = 1;
  live_devices++;
  *out = d;
  CiukiAudioUnlock();
  return 0;
}
int32_t API DirectSoundFullDuplexCreate(const struct guid *capture_id, const struct guid *render_id,
                                        const void *capture_desc, const struct desc *render_desc,
                                        void *hwnd, uint32_t level, struct duplex **out,
                                        void **capture_buffer, struct com **render_buffer,
                                        void *outer) {
  if (!out)
    return DSERR_INVALIDPARAM;
  *out = 0;
  if (outer)
    return (int32_t)0x80040110; /* CLASS_E_NOAGGREGATION */
  struct duplex *d;
  int32_t r = duplex_object(&d);
  if (r)
    return r;
  r = duplex_initialize(d, capture_id, render_id, capture_desc, render_desc, hwnd, level,
                        capture_buffer, render_buffer);
  if (r)
    duplex_release(d);
  else
    *out = d;
  return r;
}
int32_t API DirectSoundEnumerateA(int(API *callback)(const struct guid *,
                                                     const char *, const char *,
                                                     void *),
                                  void *context) {
  if (!callback)
    return DSERR_INVALIDPARAM;
  callback(0, "CiukiOS audio", "CiukiOS", context);
  return 0;
}
int32_t API DirectSoundEnumerateW(int(API *callback)(const struct guid *,
                                                     const WCHAR *,
                                                     const WCHAR *, void *),
                                  void *context) {
  if (!callback)
    return DSERR_INVALIDPARAM;
  static const WCHAR name[] = {'C', 'i', 'u', 'k', 'i', 'O', 'S',
                               ' ', 'a', 'u', 'd', 'i', 'o', 0},
                     driver[] = {'C', 'i', 'u', 'k', 'i', 'O', 'S', 0};
  callback(0, name, driver, context);
  return 0;
}
int32_t API DirectSoundCaptureCreate(const struct guid *id, void **out,
                                     void *outer) {
  return CiukiCaptureCreate(id, out, outer, 0);
}
int32_t API DirectSoundCaptureCreate8(const struct guid *id, void **out,
                                      void *outer) {
  return CiukiCaptureCreate(id, out, outer, 1);
}
int32_t API DirectSoundCaptureEnumerateA(void *callback, void *context) {
  return CiukiCaptureEnumerate(callback, context, 0);
}
int32_t API DirectSoundCaptureEnumerateW(void *callback, void *context) {
  return CiukiCaptureEnumerate(callback, context, 1);
}

/* Static factories have real external reference and LockServer accounting. */
struct ds_factory {
  const void *const *vt;
  struct guid clsid;
  uint32_t capture, version8, refs;
};
static const struct guid iid_factory = {
    1, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static uint32_t API factory_add(struct ds_factory *f) {
  CiukiAudioLock();
  factory_refs++;
  uint32_t n = ++f->refs;
  CiukiAudioUnlock();
  return n;
}
static uint32_t API factory_release(struct ds_factory *f) {
  CiukiAudioLock();
  if (f->refs) {
    f->refs--;
    factory_refs--;
  }
  uint32_t n = f->refs;
  CiukiAudioUnlock();
  return n;
}
static int32_t API factory_query(struct ds_factory *f, const struct guid *id,
                                 void **out) {
  if (!out)
    return (int32_t)0x80004003;
  *out = 0;
  if (!equal(id, &iid_unknown) && !equal(id, &iid_factory))
    return E_NOINTERFACE;
  *out = f;
  factory_add(f);
  return 0;
}
static int32_t API factory_create(struct ds_factory *f, void *outer,
                                  const struct guid *id, void **out) {
  if (!out)
    return DSERR_INVALIDPARAM;
  *out = 0;
  if (outer)
    return (int32_t)0x80040110;
  if (!id)
    return DSERR_INVALIDPARAM;
  if (f->capture == 2) { /* CLSID_DirectSoundFullDuplex */
    struct duplex *d;
    int32_t r = duplex_object(&d);
    if (r)
      return r;
    r = duplex_query(d, id, out);
    duplex_release(d);
    return r;
  }
  if (f->capture)
    return CiukiCaptureObject(id, out, f->version8);
  struct com *object = 0;
  int32_t r = device_object(f->version8, &object);
  if (r)
    return r;
  r = query(object, id, out);
  release(object);
  return r;
}
static int32_t API factory_lock(struct ds_factory *f, int lock) {
  (void)f;
  CiukiAudioLock();
  if (lock)
    server_locks++;
  else if (server_locks)
    server_locks--;
  CiukiAudioUnlock();
  return 0;
}
static const void *const factory_vt[] = {
    V(factory_query), V(factory_add), V(factory_release),
    V(factory_create), V(factory_lock)};
static struct ds_factory factories[] = {
    {factory_vt, {0x47d4d946, 0x62e8, 0x11cf,
                 {0x93, 0xbc, 0x44, 0x45, 0x53, 0x54, 0, 0}}, 0, 0, 0},
    {factory_vt, {0x3901cc3f, 0x84b5, 0x4fa4,
                 {0xba, 0x35, 0xaa, 0x81, 0x72, 0xb8, 0xa0, 0x9b}}, 0, 1, 0},
    {factory_vt, {0xb0210780, 0x89cd, 0x11d0,
                 {0xaf, 8, 0, 0xa0, 0xc9, 0x25, 0xcd, 0x16}}, 1, 0, 0},
    {factory_vt, {0xe4bcac13, 0x7f99, 0x4908,
                 {0x9a, 0x8e, 0x74, 0xe3, 0xbf, 0x24, 0xb6, 0xe1}}, 1, 1, 0},
    {factory_vt, {0xfea4300c, 0x7959, 0x4147,
                 {0xb2, 0x6a, 0x23, 0x77, 0xb9, 0xe7, 0xa9, 0x1d}}, 2, 1, 0}};
int32_t API DllGetClassObject(const struct guid *clsid, const struct guid *id,
                              void **out) {
  if (!out)
    return DSERR_INVALIDPARAM;
  *out = 0;
  if (!clsid || !id)
    return DSERR_INVALIDPARAM;
  if (!equal(id, &iid_factory) && !equal(id, &iid_unknown))
    return E_NOINTERFACE;
  for (unsigned i = 0; i < sizeof(factories) / sizeof(*factories); i++)
    if (equal(clsid, &factories[i].clsid))
      return factory_query(&factories[i], id, out);
  return (int32_t)0x80040111;
}
int32_t API DllCanUnloadNow(void) {
  CiukiAudioLock();
  int busy = live_devices || factory_refs || server_locks || CiukiCaptureCount();
  CiukiAudioUnlock();
  return busy ? 1 : 0;
}
