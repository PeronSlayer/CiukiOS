/* Integer PCM renderer. No SSE/MMX, device calls or wide division in frame
 * loop. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "audio.h"
#include "gain.h"
static uint32_t min(uint32_t a, uint32_t b) { return a < b ? a : b; }
void wa_init(struct wa_engine *e, const struct wa_transport *t) {
  w32_fill(e, 0, sizeof(*e));
  e->transport = *t;
  e->rate = 44100;
  e->focused = 1;
  e->volume[0] = e->volume[1] = 65535;
  for (unsigned i=0;i<3;i++) e->line_gain[i][0]=e->line_gain[i][1]=100;
}
int wa_valid_format(const struct wa_format *f) {
  return f && f->tag == 1 && (f->channels == 1 || f->channels == 2) &&
         (f->bits == 8 || f->bits == 16) && f->rate >= 4000 &&
         f->rate <= 48000 && f->align == f->channels * f->bits / 8 &&
         f->average == f->rate * f->align;
}
uint32_t wa_open(struct wa_engine *e, uint32_t rate) {
  if (e->opened)
    return 0;
  e->rate = rate == 22050 || rate == 48000 ? rate : 44100;
  int r = e->transport.open(e->transport.opaque, e->rate);
  if (r < 0)
    return r == -12 ? WA_ALLOCATED : 6;
  uint64_t n;
  uint32_t g;
  if (e->transport.status(e->transport.opaque, &n, &g) < 0) {
    e->transport.close(e->transport.opaque);
    return 6;
  }
  e->opened = 1;
  e->audible = e->rendered; /* a fresh second of silence before idling */
  e->base_consumed = n;
  e->generation = g;
  return 0;
}
void wa_close(struct wa_engine *e) {
  if (e->opened)
    e->transport.close(e->transport.opaque);
  e->opened = 0;
}
void wa_source_init(struct wa_source *s, const struct wa_format *f) {
  w32_fill(s, 0, sizeof(*s));
  s->format = *f;
  s->frequency = f->rate;
  s->epoch = 1;
  wa_source_gain(s);
}
uint32_t wa_register(struct wa_engine *e, struct wa_source *s) {
  for (unsigned i = 0; i < WA_SOURCES; i++)
    if (!e->sources[i]) {
      s->slot = i;
      s->epoch = ++e->slot_epoch[i];
      s->active = 1;
      e->sources[i] = s;
      e->source_count++;
      return 0;
    }
  return WA_ALLOCATED;
}
void wa_cancel_notifications(struct wa_engine *e, struct wa_source *s) {
  unsigned kept = 0;
  for (unsigned i = 0; i < e->callback_count; i++) {
    struct wa_event v = e->events[(e->callback_head + i) % WA_CALLBACKS];
    if (v.message == 0 && v.handle == s->handle && !v.header)
      continue;
    e->events[(e->callback_head + kept++) % WA_CALLBACKS] = v;
  }
  e->callback_count = kept;
}
void wa_unregister(struct wa_engine *e, struct wa_source *s) {
  if (s->active && e->sources[s->slot] == s) {
    wa_cancel_notifications(e, s);
    e->slot_epoch[s->slot] = s->epoch;
    e->sources[s->slot] = 0;
    e->source_count--;
    s->active = 0;
    s->epoch++;
  }
}
uint32_t wa_db_gain(int32_t db) {
  if (db <= -10000)
    return 0;
  if (db >= 0)
    return 32768; /* one centibel table, 0.01 dB steps */
  return wa_gain_table[-db];
}
void wa_source_gain(struct wa_source *s) {
  uint32_t g = wa_db_gain(s->volume);
  s->gain[0] = g;
  s->gain[1] = g;
  if (s->pan > 0)
    s->gain[0] = g * wa_db_gain(-s->pan) / 32768;
  else if (s->pan < 0)
    s->gain[1] = g * wa_db_gain(s->pan) / 32768;
}
uint32_t wa_event(struct wa_engine *e, const struct wa_event *v) {
  if (e->callback_count == WA_CALLBACKS)
    return WA_ALLOCATED;
  e->events[(e->callback_head + e->callback_count++) % WA_CALLBACKS] = *v;
  return 0;
}
/* fx-dsnotify: position tables are sorted (wa_notify_sort), as Wine 10.0
 * dlls/dsound/buffer.c IDirectSoundNotifyImpl_SetNotificationPositions sorts
 * its copy (notify_compar) for the mixer's search (mixer.c
 * DSOUND_CheckEvent). A bottom-up merge sort keeps declaration order for
 * equal offsets in O(n log n) for up to DSBNOTIFICATIONS_MAX positions. */
void wa_notify_sort(struct wa_notify *v, struct wa_notify *scratch,
                    uint32_t n) {
  struct wa_notify *from = v, *to = scratch;
  for (uint32_t width = 1; width < n; width *= 2) {
    for (uint32_t lo = 0; lo < n; lo += 2 * width) {
      uint32_t mid = n - lo > width ? lo + width : n;
      uint32_t hi = n - mid > width ? mid + width : n;
      uint32_t a = lo, b = mid, k = lo;
      while (a < mid && b < hi)
        to[k++] = from[b].offset < from[a].offset ? from[b++] : from[a++];
      while (a < mid)
        to[k++] = from[a++];
      while (b < hi)
        to[k++] = from[b++];
    }
    struct wa_notify *t = from;
    from = to;
    to = t;
    if (width > UINT32_MAX / 2)
      break;
  }
  if (from != v)
    w32_copy(v, from, n * sizeof(*v));
}
uint32_t wa_notify_lower(const struct wa_notify *v, uint32_t n,
                         uint32_t offset) {
  uint32_t lo = 0, hi = n;
  while (lo < hi) {
    uint32_t mid = lo + (hi - lo) / 2;
    if (v[mid].offset < offset)
      lo = mid + 1;
    else
      hi = mid;
  }
  return lo;
}
/* Stable insertion order: rendering frame, source registration slot, offset
 * declaration order; stop follows crossed offsets, wave DONE follows last PCM.
 * fx-dsnotify: the bytes from+1 .. from+advance (modulo the buffer) are walked
 * as at most one segment per buffer wrap; each segment's positions are found
 * by binary search in the sorted table, so their temporal order is offset
 * order and equal offsets keep declaration order. With EMIT clear nothing is
 * queued: the count is what wa_render reserves before the frame. */
static uint32_t notify(struct wa_engine *e, const struct wa_source *s,
                       uint32_t from, uint32_t advance, int stop, uint64_t due,
                       int emit) {
  uint32_t n = s->notifications, count = 0;
  if (!n)
    return 0; /* both walks below only match declared offsets */
  const struct wa_notify *v = s->notify;
  uint32_t bytes = s->samples ? s->samples->bytes : 0;
  uint32_t finite = wa_notify_lower(v, n, WA_STOP);
  if (bytes && advance && finite) {
    /* from < bytes <= DSBSIZE_MAX: no wide division on the i686 worker. */
    uint32_t at = (from + 1) % bytes, left = advance;
    while (left) {
      uint32_t len = bytes - at < left ? bytes - at : left;
      uint32_t k = wa_notify_lower(v, finite, at);
      uint32_t end = wa_notify_lower(v, finite, at + len);
      count += end - k;
      for (; emit && k < end; k++) {
        struct wa_event x = {.due = due,
                             .handle = s->handle,
                             .callback = {.target = v[k].event,
                                          .kind = WA_CALLBACK_EVENT}};
        wa_event(e, &x);
      }
      left -= len;
      at = 0;
    }
  }
  if (stop) {
    count += n - finite;
    for (uint32_t k = finite; emit && k < n; k++) {
      struct wa_event x = {.due = due,
                           .handle = s->handle,
                           .callback = {.target = v[k].event,
                                        .kind = WA_CALLBACK_EVENT}};
      wa_event(e, &x);
    }
  }
  return count;
}
/* fx-dsnotify: the events the next frame() of S queues, computed as frame()
 * advances (same early returns, quotient and stop test), so wa_render
 * reserves exactly what the frame needs. The previous worst case
 * (positions x buffer wraps per frame) exceeded the WA_CALLBACKS queue for
 * any table above 512 positions and stalled the renderer for good. */
static uint32_t crossings(const struct wa_engine *e, const struct wa_source *s) {
  if (s->wave || !s->notifications || !s->samples || !s->format.align)
    return 0;
  uint32_t total = s->samples->bytes / s->format.align;
  if (!total || s->frame >= total)
    return 0;
  uint32_t advance = (s->fraction + s->frequency) / e->rate;
  return notify(0, s, s->frame * s->format.align, advance * s->format.align,
                !s->looping && s->frame + advance >= total, 0, 0);
}
void wa_stop(struct wa_engine *e, struct wa_source *s) {
  if (s->playing || s->end_frame > e->consumed) {
    wa_cancel_notifications(e, s);
    s->playing = 0;
    s->end_frame = e->consumed;
    s->frame = s->heard;
    s->fraction = s->heard_fraction;
    s->epoch++;
    notify(e, s, 0, 0, 1, e->consumed, 1);
  }
}
void wa_position(struct wa_source *s, uint32_t byte) {
  s->frame = s->heard = byte / s->format.align;
  s->fraction = s->heard_fraction = 0;
  s->epoch++;
}
uint32_t wa_write_cursor(const struct wa_engine *e, const struct wa_source *s) {
  if (!s->samples || !s->samples->bytes)
    return 0;
  uint32_t frames = s->samples->bytes / s->format.align;
  uint32_t ahead = (WA_LEAD * s->frequency + e->rate - 1) / e->rate;
  return ((s->heard + ahead) % frames) * s->format.align;
}
uint32_t wa_write(struct wa_engine *e, struct wa_source *s,
                  struct wa_header *h) {
  if (!h || !(h->flags & WA_PREPARED))
    return 34;
  if (h->flags & WA_QUEUED)
    return WA_BUSY;
  if (!h->data || !h->bytes || h->bytes % s->format.align)
    return WA_INVALID;
  if (s->header_at && !s->loop_count) {
    uint32_t used = s->header_at;
    for (unsigned i = used; i < s->header_count; i++)
      s->headers[i - used] = s->headers[i];
    s->header_count -= used;
    s->header_at = 0;
  }
  if (e->header_count == WA_HEADERS || s->header_count == WA_HEADERS)
    return WA_ALLOCATED;
  if (!s->header_count) {
    s->loop_start = s->loop_count = s->break_loop = 0;
  }
  h->flags = (h->flags & ~WA_DONE) | WA_QUEUED;
  s->headers[s->header_count++] = h;
  e->header_count++;
  s->playing = 1;
  return 0;
}
static void done(struct wa_engine *e, struct wa_source *s, struct wa_header *h,
                 uint64_t due) {
  struct wa_event v = {.due = due,
                       .callback = s->callback,
                       .handle = s->handle,
                       .p1 = (uintptr_t)h,
                       .message = 0x3bd,
                       .header = h};
  wa_event(e, &v);
}
uint32_t wa_reset(struct wa_engine *e, struct wa_source *s) {
  for (unsigned k = 0; k < e->callback_count; k++) {
    struct wa_event *v = &e->events[(e->callback_head + k) % WA_CALLBACKS];
    if (v->header && v->handle == s->handle)
      v->due = e->consumed;
  }
  uint32_t n = s->header_count - s->header_at;
  if (n > WA_CALLBACKS - e->callback_count)
    return WA_ALLOCATED;
  for (unsigned i = s->header_at; i < s->header_count; i++)
    done(e, s, s->headers[i], e->consumed);
  s->header_at = s->header_count = s->header_frame = 0;
  s->rendered_samples = s->heard_samples = 0;
  s->loop_start = s->loop_count = s->break_loop = 0;
  s->playing = s->paused = 0;
  for (unsigned k = 0; k < e->callback_count; k++) {
    struct wa_event *v = &e->events[(e->callback_head + k) % WA_CALLBACKS];
    if (v->header && v->handle == s->handle) {
      v->header->flags = (v->header->flags & ~WA_QUEUED) | WA_DONE;
      v->header = 0;
      if (e->header_count)
        e->header_count--;
    }
  }
  wa_position(s, 0);
  return 0;
}
static int32_t decode(const uint8_t *p, uint32_t bits) {
  return bits == 8 ? ((int32_t)*p - 128) * 256 : (int16_t)w32_u16(p);
}
static int32_t lerp(int32_t a, int32_t b, uint32_t phase, uint32_t rate) {
  if (!phase)
    return a; /* m * 0 / rate */
  int32_t d = b - a;
  if (!d)
    return a;
  uint32_t m = (uint32_t)(d < 0 ? -d : d);
  int32_t v = (int32_t)(m * phase / rate);
  return a + (d < 0 ? -v : v);
}
static void read_frame(struct wa_source *s, const uint8_t *p, int32_t out[2]) {
  out[0] = decode(p, s->format.bits);
  out[1] = s->format.channels == 1
               ? out[0]
               : decode(p + s->format.bits / 8, s->format.bits);
}
static void frame(struct wa_engine *e, struct wa_source *s, int32_t out[2],
                  uint64_t due) {
  uint32_t total;
  const uint8_t *p;
  struct wa_header *h = 0;
  if (s->wave) {
    if (s->header_at == s->header_count) {
      s->playing = 0;
      return;
    }
    h = s->headers[s->header_at];
    total = h->bytes / s->format.align;
    p = (const uint8_t *)h->data;
    s->frame = s->header_frame;
    if ((h->flags & WA_BEGINLOOP) && !s->header_frame && !s->loop_count) {
      s->loop_start = s->header_at;
      s->loop_count = h->loops ? h->loops : 1;
    }
  } else {
    if (!s->samples)
      return;
    total = s->samples->bytes / s->format.align;
    p = s->samples->data;
  }
  if (!total || s->frame >= total)
    return;
  uint32_t next = s->frame + 1;
  const uint8_t *q = p;
  uint32_t qframe = next;
  if (next == total) {
    qframe = s->looping ? 0 : total - 1;
    if (s->wave && s->header_at + 1 < s->header_count) {
      q = (const uint8_t *)s->headers[s->header_at + 1]->data;
      qframe = 0;
    }
  }
  int32_t a[2], b[2];
  read_frame(s, p + s->frame * s->format.align, a);
  read_frame(s, q + qframe * s->format.align, b);
  int mute = !e->focused && !(s->flags & WA_GLOBAL);
  for (unsigned c = 0; c < 2; c++)
    out[c] = mute ? 0
                  : lerp(a[c], b[c], s->fraction, e->rate) *
                        (int32_t)s->gain[c] / 32768;
  uint32_t from = s->frame * s->format.align;
  s->fraction += s->frequency;
  /* fx-q3mesa: the quotient is at most a few (frequency <= 100 kHz, output
   * rate >= 22.05 kHz); subtraction gives the same quotient and remainder
   * without two wide divisions per source frame on the i686 worker. */
  uint32_t advance = 0;
  if (s->fraction < 8u * e->rate)
    while (s->fraction >= e->rate) {
      s->fraction -= e->rate;
      advance++;
    }
  else {
    advance = s->fraction / e->rate;
    s->fraction %= e->rate;
  }
  s->frame += advance;
  s->rendered_samples += advance;
  if (s->wave) {
    while (s->frame >= total) {
      s->frame -= total;
      if ((h->flags & WA_ENDLOOP) && s->loop_count > 1 && !s->break_loop) {
        s->loop_count--;
        s->header_at = s->loop_start;
      } else {
        if (h->flags & WA_ENDLOOP) {
          s->loop_count = 0;
          for (unsigned i = s->loop_start; i < s->header_at; i++)
            done(e, s, s->headers[i], due);
        }
        if (!s->loop_count)
          done(e, s, h, due);
        s->header_at++;
      }
      if (s->header_at == s->header_count) {
        s->playing = 0;
        s->frame = 0;
        break;
      }
      h = s->headers[s->header_at];
      total = h->bytes / s->format.align;
    }
    s->header_frame = s->frame;
  } else {
    int stop = !s->looping && s->frame >= total;
    notify(e, s, from, advance * s->format.align, stop, due, 1);
    if (s->frame >= total) {
      s->frame = s->looping ? s->frame % total : 0;
      if (stop) {
        s->playing = 0;
        s->end_frame = due;
      }
    }
  }
}
/* fx-q3mesa: the WinMM worker renders every output frame here (about 190
 * quanta per second for a 44.1-kHz DirectSound stream). The per-frame work
 * used to scan all WA_SOURCES slots twice and divide about a dozen times
 * (reserve, line and master gain). The registered sources, their callback
 * repeat bound and their line gains cannot change inside one call (the
 * caller owns the audio guard and no callback runs here), so they are taken
 * once per call. Unit gains skip their exact identity arithmetic. Output,
 * event order and ledger stamps are bit-identical (tests/host/win32/audio
 * mix_equivalence_test.c runs the previous renderer as the oracle). */
static int32_t line_scale(int32_t v, uint32_t gain) {
  return gain == 100 ? v : v * (int32_t)gain / 100;
}
uint32_t wa_render(struct wa_engine *e, int16_t *out, uint32_t n) {
  n = min(n, WA_QUANTUM);
  struct wa_source *list[WA_SOURCES];
  uint16_t slot[WA_SOURCES];
  uint32_t gain[WA_SOURCES][2];
  unsigned count = 0;
  for (unsigned k = 0; k < WA_SOURCES; k++) {
    struct wa_source *s = e->sources[k];
    if (!s)
      continue;
    unsigned route = s->route < 3 ? s->route : 0;
    list[count] = s;
    slot[count] = (uint16_t)k;
    gain[count][0] = e->line_gain[route][0];
    gain[count][1] = e->line_gain[route][1];
    count++;
  }
  uint32_t master[2] = {e->volume[0], e->volume[1]};
  uint32_t i;
  for (i = 0; i < n; i++) { /* The reserve covers the positions each source
                               crosses in this frame and its wave heads. */
    uint32_t reserve = 0;
    for (unsigned j = 0; j < count; j++) {
      struct wa_source *s = list[j];
      if (s->playing && !s->paused)
        reserve += crossings(e, s) +
                   (s->wave ? s->header_count - s->header_at : 0);
    }
    /* fx-dsnotify: a frame that needs more than the whole queue (positions
     * crowded closer than one frame's advance) renders once the queue is
     * empty, keeping the first WA_CALLBACKS events, instead of stalling
     * every source of the process for good. */
    if (reserve > WA_CALLBACKS - e->callback_count &&
        (e->callback_count || reserve <= WA_CALLBACKS))
      break;
    int32_t sum[2] = {0, 0};
    uint64_t due = e->accepted + e->pending_frames + i + 1;
    struct wa_stamp *stamps = e->ledger[(uint32_t)(due - 1) % WA_LEAD];
    for (unsigned j = 0; j < count; j++) {
      struct wa_source *s = list[j];
      if (s->playing && !s->paused) {
        int32_t v[2] = {0, 0};
        frame(e, s, v, due);
        sum[0] += line_scale(v[0], gain[j][0]);
        sum[1] += line_scale(v[1], gain[j][1]);
      }
      stamps[slot[j]] = (struct wa_stamp){
          s->frame, s->fraction, s->epoch, s->rendered_samples};
    }
    if (e->synth) {
      int32_t midi[2]={0,0}; e->synth(e->synth_context, midi, 1, e->rate);
      for (unsigned c=0;c<2;c++) sum[c]+=midi[c]*(int32_t)e->line_gain[1][c]/100;
    }
    e->rendered++;
    for (unsigned c = 0; c < 2; c++) {
      int32_t v = sum[c];
      if (master[c] != 65535) {
        uint32_t magnitude = (uint32_t)(v < 0 ? -v : v);
        uint32_t g = master[c];
        magnitude =
            (magnitude / 65535) * g + (magnitude % 65535) * g / 65535;
        v = v < 0 ? -(int32_t)magnitude : (int32_t)magnitude;
      } /* unit gain: q*65535 + r*65535/65535 == magnitude */
      if (v > 32767)
        v = 32767;
      else if (v < -32768)
        v = -32768;
      out[i * 2 + c] = (int16_t)v;
    }
    if (out[i * 2] || out[i * 2 + 1])
      e->audible = e->rendered;
  }
  return i;
}
int wa_idle(const struct wa_engine *e) {
  if (!e->opened || e->synth || e->callback_count || e->pending_frames)
    return 0;
  for (unsigned k = 0; k < WA_SOURCES; k++) {
    const struct wa_source *s = e->sources[k];
    if (s && s->playing && !s->paused)
      return 0;
  }
  return e->rendered - e->audible >= e->rate;
}
/* Each source takes the stamp of the newest consumed frame rendered in its
 * current epoch. fx-q3mesa: scan back from that frame instead of replaying
 * every consumed frame over every slot (up to 256 x 64 stamps per worker
 * pass); the ledger index repeats every WA_LEAD frames, so WA_LEAD stamps
 * cover every distinct entry the forward replay could have used last. */
void wa_consumed(struct wa_engine *e, uint64_t n) {
  if (n > e->accepted)
    n = e->accepted;
  if (n <= e->consumed)
    return;
  uint64_t span64 = n - e->consumed;
  uint32_t span = span64 > WA_LEAD ? WA_LEAD : (uint32_t)span64;
  uint32_t last = (uint32_t)(n - 1) % WA_LEAD;
  for (unsigned k = 0; k < WA_SOURCES; k++) {
    struct wa_source *s = e->sources[k];
    if (!s)
      continue;
    for (uint32_t back = 0; back < span; back++) {
      struct wa_stamp *v = &e->ledger[(last + WA_LEAD - back) % WA_LEAD][k];
      if (s->epoch == v->epoch) {
        s->heard = v->frame;
        s->heard_fraction = v->fraction;
        s->heard_samples = v->samples;
        break;
      }
    }
  }
  e->consumed = n;
}
void wa_dispatch(
    struct wa_engine *e) { /* A later immediate reset callback can precede an
                              unconsumed notification. */
  for (unsigned n = 0; n < 64; n++) {
    unsigned found = e->callback_count;
    for (unsigned k = 0; k < e->callback_count; k++)
      if (e->events[(e->callback_head + k) % WA_CALLBACKS].due <= e->consumed) {
        found = k;
        break;
      }
    if (found == e->callback_count)
      break;
    struct wa_event v = e->events[(e->callback_head + found) % WA_CALLBACKS];
    for (unsigned k = found; k + 1 < e->callback_count; k++)
      e->events[(e->callback_head + k) % WA_CALLBACKS] =
          e->events[(e->callback_head + k + 1) % WA_CALLBACKS];
    e->callback_count--;
    if (v.completion_flags)
      *v.completion_flags =
          (*v.completion_flags & ~v.completion_clear) | v.completion_set;
    if (v.completion_count && *v.completion_count)
      (*v.completion_count)--;
    if (v.header) {
      v.header->flags = (v.header->flags & ~WA_QUEUED) | WA_DONE;
      if (e->header_count)
        e->header_count--;
    }
    if (e->transport.dispatch)
      e->transport.dispatch(e->transport.opaque, &v);
  }
}
uint32_t wa_poll(struct wa_engine *e) {
  if (!e->opened)
    return 0;
  uint64_t consumed;
  uint32_t generation;
  if (e->transport.status(e->transport.opaque, &consumed, &generation) < 0 ||
      generation != e->generation || consumed < e->base_consumed)
    return 6;
  wa_consumed(e, consumed - e->base_consumed);
  return 0;
}
uint32_t wa_pump(struct wa_engine *e) {
  if (!e->opened)
    return 0;
  uint32_t error = wa_poll(e);
  return error ? error : wa_pump_polled(e);
}
/* fx-q3mesa: the worker polls the device once per pass (output_pass) and
 * then pumps; a second status call per pump only re-read the same counter. */
uint32_t wa_pump_polled(struct wa_engine *e) {
  if (!e->opened)
    return 0;
  uint32_t lead = (uint32_t)(e->accepted - e->consumed);
  if (lead >= WA_LEAD)
    return 0;
  if (!e->pending_frames) {
    uint32_t count = min(WA_QUANTUM, WA_LEAD - lead);
    e->pending_at = 0;
    e->pending_frames = wa_render(e, e->pending, count);
  }
  if (e->pending_frames) {
    uint32_t count = min(e->pending_frames, WA_LEAD - lead);
    int r = e->transport.write(e->transport.opaque,
                               e->pending + e->pending_at * 2, count);
    if (r < 0)
      return r == -11 ? 0 : 6;
    if ((uint32_t)r > count)
      return 6;
    e->accepted += (uint32_t)r;
    e->pending_at += (uint32_t)r;
    e->pending_frames -= (uint32_t)r;
  }
  return 0;
}
