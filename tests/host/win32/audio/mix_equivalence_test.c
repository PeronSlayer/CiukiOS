/* fx-q3mesa: the production WinMM renderer against its previous version
 * (mix_oracle.c). Random source sets (PCM formats, rates, frequencies above
 * and below the output rate, loops, wave header chains with loop flags,
 * notifications, pan/volume, routes, line and master gains, focus) are
 * rendered and consumed in both; output, returned counts, events, ledger
 * stamps and source cursors must be identical. With -O2 it also times a
 * Quake III-like stream (22.05 kHz stereo looping secondary buffer into the
 * 44.1-kHz engine).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../../../../sdk/win32/audio/audio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
void oracle_wa_init(struct wa_engine *, const struct wa_transport *);
void oracle_wa_source_init(struct wa_source *, const struct wa_format *);
uint32_t oracle_wa_register(struct wa_engine *, struct wa_source *);
void oracle_wa_source_gain(struct wa_source *);
uint32_t oracle_wa_write(struct wa_engine *, struct wa_source *, struct wa_header *);
uint32_t oracle_wa_render(struct wa_engine *, int16_t *, uint32_t);
void oracle_wa_consumed(struct wa_engine *, uint64_t);
void oracle_wa_dispatch(struct wa_engine *);
void oracle_wa_unregister(struct wa_engine *, struct wa_source *);

#define SOURCES 8
#define HEADERS 6
struct world {
  struct wa_engine *e;
  struct wa_notify notes[SOURCES][4]; /* fx-dsnotify: sorted tables */
  struct wa_source src[SOURCES];
  struct wa_header hdr[SOURCES][HEADERS];
  struct wa_samples *samples[SOURCES];
  uint8_t pcm[SOURCES][HEADERS][2048];
  int registered[SOURCES];
};
static struct world worlds[2];
static uint64_t seed;
static uint32_t rnd(void) {
  seed = seed * 6364136223846793005ull + 1442695040888963407ull;
  return (uint32_t)(seed >> 33);
}
static uint32_t pick(uint32_t n) { return rnd() % n; }

typedef void (*init_fn)(struct wa_engine *, const struct wa_transport *);
typedef void (*source_init_fn)(struct wa_source *, const struct wa_format *);
typedef uint32_t (*register_fn)(struct wa_engine *, struct wa_source *);
typedef void (*gain_fn)(struct wa_source *);
typedef uint32_t (*write_fn)(struct wa_engine *, struct wa_source *, struct wa_header *);
struct api {
  init_fn init; source_init_fn source_init; register_fn reg; gain_fn gain;
  write_fn write;
  uint32_t (*render)(struct wa_engine *, int16_t *, uint32_t);
  void (*consumed)(struct wa_engine *, uint64_t);
  void (*dispatch)(struct wa_engine *);
  void (*unregister)(struct wa_engine *, struct wa_source *);
};
static const struct api apis[2] = {
  {wa_init, wa_source_init, wa_register, wa_source_gain, wa_write, wa_render,
   wa_consumed, wa_dispatch, wa_unregister},
  {oracle_wa_init, oracle_wa_source_init, oracle_wa_register,
   oracle_wa_source_gain, oracle_wa_write, oracle_wa_render,
   oracle_wa_consumed, oracle_wa_dispatch, oracle_wa_unregister},
};

/* Both worlds are built from the same seed, so every random choice matches. */
static void build(int which, uint64_t s) {
  struct world *w = &worlds[which];
  const struct api *a = &apis[which];
  seed = s;
  struct wa_transport t = {0};
  if (!w->e) w->e = calloc(1, sizeof(*w->e));
  for (unsigned i = 0; i < SOURCES; i++) free(w->samples[i]);
  struct wa_engine *e = w->e;
  memset(w, 0, sizeof(*w));
  w->e = e;
  a->init(e, &t);
  static const uint32_t rates[] = {22050, 44100, 48000};
  e->rate = rates[pick(3)];
  e->opened = 1;
  e->focused = pick(4) != 0;
  for (unsigned c = 0; c < 2; c++)
    e->volume[c] = pick(3) ? 65535 : pick(65536);
  for (unsigned r = 0; r < 3; r++)
    for (unsigned c = 0; c < 2; c++)
      e->line_gain[r][c] = pick(3) ? 100 : pick(101);
  unsigned count = 1 + pick(SOURCES);
  for (unsigned i = 0; i < count; i++) {
    struct wa_format f = {.tag = 1};
    f.channels = 1 + pick(2);
    f.bits = pick(3) ? 16 : 8;
    static const uint32_t src_rates[] = {8000, 11025, 22050, 44100, 48000, 4000, 32000};
    f.rate = src_rates[pick(7)];
    f.align = (uint16_t)(f.channels * f.bits / 8);
    f.average = f.rate * f.align;
    struct wa_source *src = &w->src[i];
    a->source_init(src, &f);
    src->handle = 0x1000 + i;
    src->volume = pick(2) ? 0 : -(int32_t)pick(3000);
    src->pan = pick(2) ? 0 : (int32_t)pick(4001) - 2000;
    a->gain(src);
    src->route = pick(4);
    src->flags = pick(3) ? 0 : WA_GLOBAL;
    if (pick(4) == 0) src->frequency = 1000 + pick(100000);
    unsigned frames = 1 + pick(2048 / f.align);
    if (pick(3) == 0) {
      src->wave = 1;
      unsigned headers = 1 + pick(HEADERS);
      for (unsigned h = 0; h < headers; h++) {
        unsigned hf = 1 + pick(2048 / f.align);
        for (unsigned b = 0; b < hf * f.align; b++) w->pcm[i][h][b] = (uint8_t)rnd();
        struct wa_header *hd = &w->hdr[i][h];
        hd->data = (char *)w->pcm[i][h];
        hd->bytes = hf * f.align;
        hd->flags = WA_PREPARED | (pick(5) == 0 ? WA_BEGINLOOP : 0) |
                    (pick(5) == 0 ? WA_ENDLOOP : 0);
        hd->loops = pick(4);
        src->callback.kind = WA_CALLBACK_FUNCTION;
        src->callback.target = 0x99;
        assert(!a->write(e, src, hd));
      }
    } else {
      w->samples[i] = calloc(1, sizeof(struct wa_samples) + frames * f.align);
      w->samples[i]->bytes = frames * f.align;
      for (unsigned b = 0; b < frames * f.align; b++) w->samples[i]->data[b] = (uint8_t)rnd();
      src->samples = w->samples[i];
      src->looping = pick(3) != 0;
      src->playing = pick(6) != 0;
      src->paused = pick(8) == 0;
      /* fx-dsnotify: sources point at sorted tables (wa_notify_sort); both
       * renderers read the same order. */
      unsigned notes = pick(4);
      struct wa_notify scratch[4];
      for (unsigned k = 0; k < notes; k++) {
        w->notes[i][k].offset = pick(5) == 0 ? WA_STOP : pick(frames) * f.align;
        w->notes[i][k].event = 0x2000 + k;
      }
      wa_notify_sort(w->notes[i], scratch, notes);
      src->notify = w->notes[i];
      src->notifications = notes;
    }
    /* Unused slots in between: registration order differs from slot order. */
    for (unsigned gap = pick(3); gap; gap--) {
      static struct wa_source dummy;
      if (a->reg(e, &dummy)) break;
      a->unregister(e, &dummy);
    }
    if (!a->reg(e, src)) w->registered[i] = 1;
  }
}

static uintptr_t norm(int which, const void *p) {
  if (!p) return 0;
  const char *base = (const char *)&worlds[which];
  const char *c = p;
  if (c >= base && c < base + sizeof(worlds[which])) return (uintptr_t)(c - base) + 1;
  return (uintptr_t)p;
}

static void compare(unsigned step) {
  struct wa_engine *a = worlds[0].e, *b = worlds[1].e;
  if (a->rendered != b->rendered || a->audible != b->audible || a->consumed != b->consumed ||
      a->callback_count != b->callback_count || a->callback_head != b->callback_head ||
      a->header_count != b->header_count) {
    printf("FAIL engine step=%u\n", step);
    exit(1);
  }
  if (memcmp(a->ledger, b->ledger, sizeof(a->ledger))) {
    printf("FAIL ledger step=%u\n", step);
    exit(1);
  }
  for (unsigned i = 0; i < a->callback_count; i++) {
    const struct wa_event *x = &a->events[(a->callback_head + i) % WA_CALLBACKS];
    const struct wa_event *y = &b->events[(b->callback_head + i) % WA_CALLBACKS];
    if (x->due != y->due || x->handle != y->handle || x->message != y->message ||
        x->callback.target != y->callback.target || x->callback.kind != y->callback.kind ||
        norm(0, x->header) != norm(1, y->header) ||
        (x->p1 && norm(0, (void *)x->p1) != norm(1, (void *)y->p1))) {
      printf("FAIL event step=%u index=%u\n", step, i);
      exit(1);
    }
  }
  for (unsigned i = 0; i < SOURCES; i++) {
    const struct wa_source *x = &worlds[0].src[i], *y = &worlds[1].src[i];
    if (x->frame != y->frame || x->fraction != y->fraction || x->playing != y->playing ||
        x->heard != y->heard || x->heard_fraction != y->heard_fraction ||
        x->heard_samples != y->heard_samples || x->rendered_samples != y->rendered_samples ||
        x->header_at != y->header_at || x->header_frame != y->header_frame ||
        x->loop_count != y->loop_count || x->loop_start != y->loop_start ||
        x->end_frame != y->end_frame || x->epoch != y->epoch) {
      printf("FAIL source step=%u source=%u\n", step, i);
      exit(1);
    }
    for (unsigned h = 0; h < HEADERS; h++)
      if (worlds[0].hdr[i][h].flags != worlds[1].hdr[i][h].flags) {
        printf("FAIL header step=%u source=%u header=%u\n", step, i, h);
        exit(1);
      }
  }
}

static void equivalence(unsigned scenarios) {
  static int16_t out[2][WA_QUANTUM * 2];
  uint64_t frames = 0;
  for (unsigned n = 0; n < scenarios; n++) {
    uint64_t s = 0x51a7e5ull * (n + 1);
    build(0, s);
    build(1, s);
    seed = s ^ 0xabcdefull;
    for (unsigned step = 0; step < 48; step++) {
      uint32_t want = 1 + pick(WA_QUANTUM);
      uint32_t r[2];
      for (int k = 0; k < 2; k++) {
        r[k] = apis[k].render(worlds[k].e, out[k], want);
        worlds[k].e->accepted += r[k];
      }
      if (r[0] != r[1] || memcmp(out[0], out[1], r[0] * 4)) {
        printf("FAIL render scenario=%u step=%u r=%u/%u\n", n, step, r[0], r[1]);
        exit(1);
      }
      frames += r[0];
      uint64_t lag = pick(WA_LEAD + 64);
      uint64_t to = worlds[0].e->accepted > lag ? worlds[0].e->accepted - lag : 0;
      if (pick(7) == 0) to = worlds[0].e->accepted + 5; /* clamp path */
      for (int k = 0; k < 2; k++) apis[k].consumed(worlds[k].e, to);
      compare(step);
      if (pick(3) == 0)
        for (int k = 0; k < 2; k++) apis[k].dispatch(worlds[k].e);
      compare(step);
    }
  }
  printf("PASS mix equivalence scenarios=%u frames=%llu\n", scenarios,
         (unsigned long long)frames);
}

static double now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e9 + t.tv_nsec;
}
/* A Quake III-like stream: SNDDMA's 64-KiB, 22 050-Hz 16-bit stereo looping
 * secondary buffer (win_snd.c) in the 44.1-kHz DirectSound engine. */
static double cost(int which) {
  struct world *w = &worlds[which];
  const struct api *a = &apis[which];
  struct wa_transport t = {0};
  if (!w->e) w->e = calloc(1, sizeof(*w->e));
  a->init(w->e, &t);
  w->e->rate = 44100;
  w->e->opened = 1;
  struct wa_format f = {.tag = 1, .channels = 2, .bits = 16, .rate = 22050,
                        .align = 4, .average = 22050 * 4};
  struct wa_source *src = &w->src[0];
  a->source_init(src, &f);
  free(w->samples[0]);
  w->samples[0] = calloc(1, sizeof(struct wa_samples) + 65536);
  w->samples[0]->bytes = 65536;
  for (unsigned b = 0; b < 65536; b++) w->samples[0]->data[b] = (uint8_t)(b * 37);
  src->samples = w->samples[0];
  src->looping = src->playing = 1;
  a->gain(src);
  assert(!a->reg(w->e, src));
  static int16_t out[WA_QUANTUM * 2];
  unsigned quanta = 20000;
  double start = now_ns();
  for (unsigned q = 0; q < quanta; q++) {
    uint32_t r = a->render(w->e, out, WA_QUANTUM);
    w->e->accepted += r;
    a->consumed(w->e, w->e->accepted - 256);
  }
  return (now_ns() - start) / (quanta * (double)WA_QUANTUM);
}

int main(int argc, char **argv) {
  equivalence(argc > 1 ? (unsigned)atoi(argv[1]) : 400);
  if (argc > 2) {
    double before = cost(1), after = cost(0);
    printf("COST ns_per_output_frame before=%.1f after=%.1f ratio=%.2f\n", before, after,
           before / after);
  }
  for (int k = 0; k < 2; k++) {
    for (unsigned i = 0; i < SOURCES; i++) free(worlds[k].samples[i]);
    free(worlds[k].e);
  }
  return 0;
}
