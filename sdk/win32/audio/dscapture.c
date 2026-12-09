/* DirectSound capture on the Sound Recorder/waveIn native recording path.
 * Original implementation. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "audio.h"
#include <ciuki/abi.h>
#ifndef W32_HOST_MODEL
#include <w32/kernel32.h> /* fx-dsnotify: position tables from the process heap */
#endif
#define DC_INVALID ((int32_t)0x80070057)
#define DC_CALL ((int32_t)0x88780032)
#define DC_DRIVER ((int32_t)0x88780078)
#define DC_ALLOCATED ((int32_t)0x8878000a)
#define DC_NOMEM ((int32_t)0x8007000e)
#define DC_INTERFACE ((int32_t)0x80004002)
#define DC_FORMAT ((int32_t)0x88780064)
struct dc_guid {
  uint32_t a;
  uint16_t b, c;
  uint8_t d[8];
};
struct dc_com {
  const void *const *vt;
  void *owner;
  uint32_t kind;
};
struct dc_device {
  struct dc_com com;
  uint32_t refs, version8, initialized;
};
struct dc_buffer {
  struct dc_com com, notify;
  struct dc_device *device;
  uint32_t refs, bytes, cursor, phase, running, looping, failed, locked, flags;
  void *lock1, *lock2;
  uint32_t bytes1, bytes2, notifications;
  struct wa_notify *positions; /* fx-dsnotify: sorted, see dc_notifications */
  struct wa_format format;
  int fd;
  uint8_t data[];
};
struct dc_desc {
  uint32_t size, flags, bytes, reserved;
  const struct wa_format *format;
  uint32_t effects;
  const void *effect;
};
static const void *const dc_device_vt[], *const dc_buffer_vt[],
                                             *const dc_notify_vt[];
static struct dc_buffer *dc_active;
static uint32_t dc_devices;
static const struct dc_guid dc_unknown = {
    0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const struct dc_guid dc_capture = {
    0xb0210781, 0x89cd, 0x11d0, {0xaf, 8, 0, 0xa0, 0xc9, 0x25, 0xcd, 0x16}};
static const struct dc_guid dc_capture_buffer = {
    0xb0210782, 0x89cd, 0x11d0, {0xaf, 8, 0, 0xa0, 0xc9, 0x25, 0xcd, 0x16}};
static const struct dc_guid dc_capture_buffer8 = {
    0x990df4, 0xdbb, 0x4872, {0x83, 0x3e, 0x6d, 0x30, 0x3e, 0x80, 0xae, 0xb6}};
static const struct dc_guid dc_notification = {
    0xb0210783, 0x89cd, 0x11d0, {0xaf, 8, 0, 0xa0, 0xc9, 0x25, 0xcd, 0x16}};
extern int W32API SetEvent(void *);
static int dc_equal(const void *p, const void *q) {
  const uint8_t *a = p, *b = q;
  if (!p || !q)
    return 0;
  for (unsigned i = 0; i < 16; i++)
    if (a[i] != b[i])
      return 0;
  return 1;
}
static int dc_ctl(int fd, uint32_t op, void *p, uint32_t n) {
  return wa_capture_native(CIUKI_SYS_DEVCTL, (uintptr_t)fd, op, (uintptr_t)p,
                           n);
}
static void dc_close(int fd) {
  if (fd >= 0)
    (void)wa_capture_native(CIUKI_SYS_CLOSE, (uintptr_t)fd, 0, 0, 0);
}
static int dc_open(struct ciuki_audio_capture *caps) {
  int fd = wa_capture_native(CIUKI_SYS_OPEN, (uintptr_t)"/dev/audio",
                             O_RDONLY | O_NONBLOCK, 0, 0);
  *caps = (struct ciuki_audio_capture){.version = 1, .size = sizeof(*caps)};
  if (fd >= 0 && (dc_ctl(fd, AUDIO_CAPTURE_CAPS, caps, sizeof(*caps)) < 0 ||
                  !caps->available)) {
    dc_close(fd);
    return -ENODEV;
  }
  return fd;
}
static int32_t dc_error(int e) {
  return e == -EBUSY    ? DC_ALLOCATED
         : e == -ENOMEM ? DC_NOMEM
         : e == -EINVAL ? DC_FORMAT
                        : DC_DRIVER;
}
static uint32_t W32API dc_add(struct dc_com *c) {
  CiukiAudioLock();
  uint32_t r = c->kind == 1 ? ++((struct dc_device *)c->owner)->refs
                            : ++((struct dc_buffer *)c->owner)->refs;
  CiukiAudioUnlock();
  return r;
}
/* fx-dsnotify: a capture buffer's position table, allocated to the count
 * given (Wine 10.0 dlls/dsound/capture.c
 * IDirectSoundNotifyImpl_SetNotificationPositions), from the program's
 * process heap like DirectSound's buffer tables. */
static void *dc_table_alloc(uint32_t bytes) {
#ifdef W32_HOST_MODEL
  return wa_alloc(bytes);
#else
  return HeapAlloc(GetProcessHeap(), 0, bytes);
#endif
}
static void dc_table_free(void *p) {
  if (!p)
    return;
#ifdef W32_HOST_MODEL
  wa_free(p);
#else
  HeapFree(GetProcessHeap(), 0, p);
#endif
}
/* The positions in [first, first+bytes), or the stop positions when BYTES is
 * zero, in offset order: binary search in the sorted table, so a frame costs
 * no more than the positions it crosses. */
static void dc_signal(struct dc_buffer *b, uint32_t first, uint32_t bytes) {
  uint32_t n = b->notifications;
  if (!n)
    return;
  uint32_t finite = wa_notify_lower(b->positions, n, WA_STOP);
  uint32_t k = bytes ? wa_notify_lower(b->positions, finite, first) : finite;
  for (; k < n; k++) {
    uint32_t at = b->positions[k].offset;
    if (bytes ? at == WA_STOP || at - first >= bytes : at != WA_STOP)
      break;
    SetEvent((void *)b->positions[k].event);
  }
}
static int32_t dc_halt(struct dc_buffer *b) {
  if (!b->running)
    return 0;
  struct ciuki_audio_capture c = {.version = 1, .size = sizeof(c)};
  int r = dc_ctl(b->fd, AUDIO_CAPTURE_STOP, &c, sizeof(c));
  b->running = 0;
  if (r < 0)
    b->failed = 1;
  dc_signal(b, 0, 0);
  return r < 0 ? DC_DRIVER : 0;
}
static uint32_t W32API dc_release(struct dc_com *c) {
  CiukiAudioLock();
  uint32_t r;
  if (c->kind == 1) {
    struct dc_device *d = c->owner;
    r = --d->refs;
    if (!r) {
      dc_devices--;
      wa_free(d);
    }
  } else {
    struct dc_buffer *b = c->owner;
    r = --b->refs;
    if (!r) {
      b->notifications = 0;
      (void)dc_halt(b);
      dc_table_free(b->positions); /* fx-dsnotify */
      b->positions = 0;
      dc_close(b->fd);
      dc_active = 0;
      dc_release(&b->device->com);
      wa_free(b);
    }
  }
  CiukiAudioUnlock();
  return r;
}
static int32_t W32API dc_query(struct dc_com *c, const struct dc_guid *id,
                               void **out) {
  if (!out || !id)
    return DC_INVALID;
  *out = 0;
  if (c->kind == 1) {
    if (dc_equal(id, &dc_unknown) || dc_equal(id, &dc_capture))
      *out = &((struct dc_device *)c->owner)->com;
  } else {
    struct dc_buffer *b = c->owner;
    if (dc_equal(id, &dc_unknown) || dc_equal(id, &dc_capture_buffer) ||
        (b->device->version8 && dc_equal(id, &dc_capture_buffer8)))
      *out = &b->com;
    else if (dc_equal(id, &dc_notification))
      *out = &b->notify;
  }
  if (!*out)
    return DC_INTERFACE;
  dc_add(*out);
  return 0;
}
static int32_t W32API dc_create_buffer(struct dc_com *c,
                                       const struct dc_desc *d, void **out,
                                       void *outer) {
  if (!out)
    return DC_INVALID;
  *out = 0;
  if (!((struct dc_device *)c->owner)->initialized)
    return (int32_t)0x887800aa;
  if (outer)
    return (int32_t)0x80040110;
  if (!d ||
      (d->size != offsetof(struct dc_desc, effects) && d->size != sizeof(*d)) ||
      d->reserved || (d->flags & ~0x80000000u) || !d->format ||
      (d->size == sizeof(*d) && d->effects))
    return DC_INVALID;
  if (!wa_valid_format(d->format) || d->format->rate > 48000)
    return DC_FORMAT;
  if (d->bytes < d->format->align || d->bytes > d->format->average * 30 ||
      d->bytes % d->format->align || !d->bytes)
    return DC_INVALID;
  CiukiAudioLock();
  struct ciuki_audio_capture caps;
  int fd = dc_open(&caps);
  if (fd < 0) {
    CiukiAudioUnlock();
    return dc_error(fd);
  }
  int e = dc_active ? -EBUSY
                    : dc_ctl(fd, AUDIO_CAPTURE_ACQUIRE, &caps, sizeof(caps));
  if (e < 0) {
    dc_close(fd);
    CiukiAudioUnlock();
    return dc_error(e);
  }
  struct dc_buffer *b = wa_alloc(sizeof(*b) + d->bytes);
  if (!b) {
    dc_close(fd);
    CiukiAudioUnlock();
    return DC_NOMEM;
  }
  b->com = (struct dc_com){dc_buffer_vt, b, 2};
  b->notify = (struct dc_com){dc_notify_vt, b, 3};
  b->device = c->owner;
  b->refs = 1;
  b->fd = fd;
  b->format = *d->format;
  b->bytes = d->bytes;
  b->flags = d->flags;
  w32_fill(b->data, b->format.bits == 8 ? 128 : 0, b->bytes);
  dc_add(c);
  dc_active = b;
  *out = &b->com;
  CiukiAudioUnlock();
  return 0;
}
static int32_t W32API dc_caps(struct dc_com *c, uint32_t *p) {
  if (c->kind == 1 && !((struct dc_device *)c->owner)->initialized)
    return (int32_t)0x887800aa;
  if (!p || p[0] != 16)
    return DC_INVALID;
  CiukiAudioLock();
  p[1] = 0;
  if (c->kind == 1) {
    p[2] = 0xfff;
    p[3] = 2;
  } else {
    p[1] = ((struct dc_buffer *)c->owner)->flags;
    p[2] = ((struct dc_buffer *)c->owner)->bytes;
    p[3] = 0;
  }
  CiukiAudioUnlock();
  return 0;
}
static int32_t W32API dc_initialize(struct dc_com *c, const void *id) {
  struct dc_device *d = c->owner;
  CiukiAudioLock();
  int initialized = d->initialized;
  CiukiAudioUnlock();
  if (initialized)
    return (int32_t)0x88780082;
  static const struct dc_guid zero = {0};
  static const struct dc_guid default_capture = {
      0xdef00001, 0x9c6d, 0x47ed,
      {0xaa, 0xf1, 0x4d, 0xda, 0x8f, 0x2b, 0x5c, 3}};
  static const struct dc_guid default_voice = {
      0xdef00003, 0x9c6d, 0x47ed,
      {0xaa, 0xf1, 0x4d, 0xda, 0x8f, 0x2b, 0x5c, 3}};
  if (id && !dc_equal(id, &zero) && !dc_equal(id, &default_capture) &&
      !dc_equal(id, &default_voice))
    return DC_DRIVER;
  struct ciuki_audio_capture caps;
  int fd = dc_open(&caps);
  if (fd < 0)
    return dc_error(fd);
  dc_close(fd);
  uint32_t error;
  if (!CiukiAudioAcquire(0, &error))
    return error == WA_ALLOCATED ? DC_ALLOCATED : DC_DRIVER;
  CiukiAudioLock();
  int32_t r = d->initialized ? (int32_t)0x88780082 : 0;
  if (!r)
    d->initialized = 1;
  CiukiAudioUnlock();
  return r;
}
static int32_t W32API dc_buffer_initialize(struct dc_com *c, void *device,
                                           const void *desc) {
  (void)c;
  (void)device;
  (void)desc;
  return (int32_t)0x88780082;
}
static int32_t W32API dc_position(struct dc_com *c, uint32_t *capture,
                                  uint32_t *read) {
  CiukiAudioLock();
  struct dc_buffer *b = c->owner;
  if (capture)
    *capture = b->cursor;
  if (read)
    *read = b->cursor; /* native copied frames are already safe to read */
  int32_t r = b->failed ? DC_DRIVER : 0;
  CiukiAudioUnlock();
  return r;
}
static int32_t W32API dc_get_format(struct dc_com *c, void *out, uint32_t size,
                                    uint32_t *written) {
  struct dc_buffer *b = c->owner;
  if (written)
    *written = sizeof(b->format);
  if (!out)
    return written ? 0 : DC_INVALID;
  if (size < sizeof(b->format))
    return DC_INVALID;
  w32_copy(out, &b->format, sizeof(b->format));
  return 0;
}
static int32_t W32API dc_status(struct dc_com *c, uint32_t *out) {
  if (!out)
    return DC_INVALID;
  CiukiAudioLock();
  struct dc_buffer *b = c->owner;
  *out = b->running ? 1u | (b->looping ? 2u : 0) : 0;
  CiukiAudioUnlock();
  return 0;
}
static int32_t W32API dc_lock(struct dc_com *c, uint32_t offset, uint32_t bytes,
                              void **p1, uint32_t *n1, void **p2, uint32_t *n2,
                              uint32_t flags) {
  if (!p1 || !n1 || (!!p2 != !!n2) || flags & ~1u)
    return DC_INVALID;
  CiukiAudioLock();
  struct dc_buffer *b = c->owner;
  if (flags)
    bytes = b->bytes;
  if (offset >= b->bytes || !bytes || bytes > b->bytes || b->locked) {
    CiukiAudioUnlock();
    return DC_INVALID;
  }
  uint32_t first = bytes < b->bytes - offset ? bytes : b->bytes - offset;
  *p1 = b->lock1 = b->data + offset;
  *n1 = b->bytes1 = first;
  b->lock2 = 0;
  b->bytes2 = 0;
  if (p2) {
    *p2 = b->lock2 = bytes > first ? b->data : 0;
    *n2 = b->bytes2 = bytes - first;
  }
  b->locked = 1;
  CiukiAudioUnlock();
  return 0;
}
static int32_t W32API dc_unlock(struct dc_com *c, void *p1, uint32_t n1,
                                void *p2, uint32_t n2) {
  CiukiAudioLock();
  struct dc_buffer *b = c->owner;
  int valid = b->locked && p1 == b->lock1 && p2 == b->lock2 &&
              n1 <= b->bytes1 && n2 <= b->bytes2;
  if (valid)
    b->locked = 0;
  CiukiAudioUnlock();
  return valid ? 0 : DC_INVALID;
}
static int32_t W32API dc_start(struct dc_com *c, uint32_t flags) {
  if (flags & ~1u)
    return DC_INVALID;
  CiukiAudioLock();
  struct dc_buffer *b = c->owner;
  int32_t r = b->failed ? DC_DRIVER : 0;
  if (!r && !b->running) {
    struct ciuki_audio_capture caps = {.version = 1, .size = sizeof(caps)};
    int e = dc_ctl(b->fd, AUDIO_CAPTURE_CAPS, &caps, sizeof(caps));
    if (!e) {
      caps.rate = 48000;
      caps.channels = 2;
      caps.format = CIUKI_AUDIO_S16LE;
      caps.gain = 100;
      e = dc_ctl(b->fd, AUDIO_CAPTURE_START, &caps, sizeof(caps));
    }
    if (e < 0)
      r = dc_error(e);
    else {
      b->running = 1;
      b->looping = flags;
      b->phase = 0;
    }
  }
  CiukiAudioUnlock();
  return r;
}
static int32_t W32API dc_stop(struct dc_com *c) {
  CiukiAudioLock();
  int32_t r = dc_halt(c->owner);
  CiukiAudioUnlock();
  return r;
}
/* fx-dsnotify: up to DSBNOTIFICATIONS_MAX positions per capture buffer, in
 * a table allocated to the count given and sorted like DirectSound's
 * (wa_notify_sort); DSERR_INVALIDPARAM above that, for a missing array, a
 * null event or an offset past the buffer; DSERR_INVALIDCALL while
 * capturing; DSERR_OUTOFMEMORY without memory. */
static int32_t W32API dc_notifications(struct dc_com *c, uint32_t count,
                                       const struct wa_notify *p) {
  if (count > WA_NOTIFICATIONS_MAX || (count && !p))
    return DC_INVALID;
  struct dc_buffer *b = c->owner;
  for (unsigned i = 0; i < count; i++)
    if (!p[i].event || (p[i].offset != WA_STOP && p[i].offset >= b->bytes))
      return DC_INVALID;
  struct wa_notify *table = 0;
  if (count) {
    table = dc_table_alloc(count * sizeof(*table));
    struct wa_notify *scratch =
        table ? dc_table_alloc(count * sizeof(*table)) : 0;
    if (!scratch) {
      dc_table_free(table);
      return DC_NOMEM;
    }
    w32_copy(table, p, count * sizeof(*table));
    wa_notify_sort(table, scratch, count);
    dc_table_free(scratch);
  }
  CiukiAudioLock();
  if (b->running) {
    CiukiAudioUnlock();
    dc_table_free(table);
    return DC_CALL;
  }
  struct wa_notify *old = b->positions;
  b->positions = table;
  b->notifications = count;
  CiukiAudioUnlock();
  dc_table_free(old);
  return 0;
}
static int32_t W32API dc_fx_status(struct dc_com *c, uint32_t count,
                                   uint32_t *status) {
  (void)c;
  (void)count;
  (void)status;
  return (int32_t)0x80004001;
}
static int32_t W32API dc_object(struct dc_com *c, const void *g, uint32_t index,
                                const void *iid, void **out) {
  (void)c;
  (void)g;
  (void)index;
  (void)iid;
  if (out)
    *out = 0;
  return DC_INTERFACE;
}
#define DC_V(f) (const void *)(f)
static const void *const dc_device_vt[] = {
    DC_V(dc_query),         DC_V(dc_add),  DC_V(dc_release),
    DC_V(dc_create_buffer), DC_V(dc_caps), DC_V(dc_initialize)};
static const void *const dc_buffer_vt[] = {
    DC_V(dc_query),    DC_V(dc_add),
    DC_V(dc_release),  DC_V(dc_caps),
    DC_V(dc_position), DC_V(dc_get_format),
    DC_V(dc_status),   DC_V(dc_buffer_initialize),
    DC_V(dc_lock),     DC_V(dc_start),
    DC_V(dc_stop),     DC_V(dc_unlock),
    DC_V(dc_object),   DC_V(dc_fx_status)};
static const void *const dc_notify_vt[] = {
    DC_V(dc_query), DC_V(dc_add), DC_V(dc_release), DC_V(dc_notifications)};
/* Internal WinMM/DSOUND bridge, not a public SDK interface. */
uint32_t W32API CiukiCaptureCount(void) {
  CiukiAudioLock();
  uint32_t n = dc_devices;
  CiukiAudioUnlock();
  return n;
}
static int32_t dc_allocate_device(void **out, uint32_t version8) {
  if (!out)
    return DC_INVALID;
  *out = 0;
  CiukiAudioLock();
  struct dc_device *d = wa_alloc(sizeof(*d));
  if (!d) {
    CiukiAudioUnlock();
    return DC_NOMEM;
  }
  d->com = (struct dc_com){dc_device_vt, d, 1};
  d->refs = 1;
  d->version8 = version8;
  dc_devices++;
  *out = &d->com;
  CiukiAudioUnlock();
  return 0;
}
int32_t W32API CiukiCaptureObject(const void *id, void **out, uint32_t version8) {
  if (!out)
    return DC_INVALID;
  *out = 0;
  if (!id)
    return DC_INVALID;
  struct dc_com *object;
  int32_t r = dc_allocate_device((void **)&object, version8);
  if (!r) {
    r = dc_query(object, id, out);
    dc_release(object);
  }
  return r;
}
int32_t W32API CiukiCaptureCreate(const void *id, void **out, void *outer,
                                  uint32_t version8) {
  if (!out)
    return DC_INVALID;
  *out = 0;
  if (outer)
    return (int32_t)0x80040110;
  struct dc_com *object;
  int32_t r = dc_allocate_device((void **)&object, version8);
  if (!r) {
    r = dc_initialize(object, id);
    if (r)
      dc_release(object);
    else
      *out = object;
  }
  return r;
}
int32_t W32API CiukiCaptureEnumerate(void *callback, void *context,
                                     uint32_t wide) {
  if (!callback)
    return DC_INVALID;
  struct ciuki_audio_capture caps;
  int fd = dc_open(&caps);
  if (fd < 0)
    return 0;
  dc_close(fd);
  if (!wide)
    ((int(W32API *)(const void *, const char *, const char *, void *))callback)(
        0, "CiukiOS capture", "CiukiOS", context);
  else {
    static const WCHAR name[] = {'C', 'i', 'u', 'k', 'i', 'O', 'S', ' ',
                                 'c', 'a', 'p', 't', 'u', 'r', 'e', 0};
    static const WCHAR driver[] = {'C', 'i', 'u', 'k', 'i', 'O', 'S', 0};
    ((int(W32API *)(const void *, const WCHAR *, const WCHAR *,
                    void *))callback)(0, name, driver, context);
  }
  return 0;
}
/* Worker owns audio guard; all COM methods use that same guard. No queued
 * pointers or callbacks, and no DLL callback survives final Release. */
uint32_t wa_capture_wait(void) {
  return dc_active && dc_active->running ? 5 : UINT32_MAX;
}
void wa_capture_tick(void) {
  struct dc_buffer *b = dc_active;
  if (!b || !b->running)
    return;
  for (unsigned pass = 0; pass < 4 && b->running; pass++) {
    struct ciuki_audio_capture_data c = {
        .version = 1, .size = sizeof(c), .frames = CIUKI_CAPTURE_FRAMES};
    int e = dc_ctl(b->fd, AUDIO_CAPTURE_READ, &c, sizeof(c));
    if (e == -EAGAIN || e == -EINTR)
      return;
    if (e < 0 || c.captured > CIUKI_CAPTURE_FRAMES) {
      b->failed = 1;
      (void)dc_halt(b);
      return;
    }
    for (unsigned i = 0; i < c.captured && b->running; i++) {
      b->phase += b->format.rate;
      if (b->phase < 48000)
        continue;
      b->phase -= 48000;
      uint32_t first = b->cursor;
      int32_t left = c.pcm[i * 2], right = c.pcm[i * 2 + 1];
      if (b->format.channels == 1)
        left = (left + right) / 2;
      for (unsigned ch = 0; ch < b->format.channels; ch++) {
        int32_t sample = ch ? right : left;
        if (b->format.bits == 16) {
          w32_put16(b->data + b->cursor, (uint16_t)sample);
          b->cursor += 2;
        } else
          b->data[b->cursor++] = (uint8_t)((sample + 32768) / 256);
      }
      dc_signal(b, first, b->format.align);
      if (b->cursor == b->bytes) {
        b->cursor = 0;
        if (!b->looping)
          (void)dc_halt(b);
      }
    }
    if (!c.captured)
      return;
  }
}
