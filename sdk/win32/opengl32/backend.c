/* Bounded command journal, immutable texture LRU and coherent scalar fallback.
 * This layer has no device names/registers. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "admission.h"
#include "minimum.h" /* render3d wire errno (fx-q3-savage back-pressure) */
struct hw_texture {
  const struct sw_texture *source;
  uint64_t revision, age;
  struct sw_texture shadow;
  unsigned handle, bytes, pins;
};
struct hw_batch {
  struct hw_batch *next;
  unsigned submitted;
  uint64_t work;
  struct hw_texture *textures[2];
  struct gl_hw_command command;
};
/* fx-gl-fallback: a refused state is cached so that its later draws skip
 * the provider check. A refusal can depend on the vertices (UV, depth or
 * offset range), so a cached state is re-probed at doubling intervals; the
 * first acceptance marks it vertex-dependent and it is checked per draw. */
#define GL_HW_REFUSED 8u
struct hw_refused {
  struct sw_state state;
  uint64_t revision[2];
  unsigned kind, mask, skipped, probe, vertex;
};
struct gl_hw_context {
  const struct gl_hw_driver *driver;
  struct gl_hw_caps caps;
  unsigned context, loaded, bytes, batches;
  /* GPU-resident attachments (f7-15 lead decision): RAM is a checkpoint that
   * is read back only when the CPU needs the pixels. gpu_only: the journal
   * was dropped (full) without a readback, so RAM is stale until the next
   * sync. presented/front_pending: the last swap presented the GPU back
   * buffer; the front buffer is that completed copy, read on demand. */
  unsigned gpu_only, presented, front_pending;
  struct sw_state target; /* RAM attachments that the GPU copy mirrors */
  uint64_t age;
  struct hw_texture textures[GL_HW_TEXTURES];
  struct hw_batch *head, *tail;
  struct hw_refused refused[GL_HW_REFUSED];
  unsigned refused_next;
};
static uint64_t texture_revision;
int gl_hw_active(const struct gl_context *c) {
  return c->hardware && c->hardware->context;
}
void gl_hw_texture_changed(struct sw_texture *t) {
  /* Saturation disables caching new versions rather than reusing an identity. */
  t->revision = texture_revision == UINT64_MAX ? 0 : ++texture_revision;
}
static const struct gl_hw_driver *driver(void) {
#if defined(CIUKI_GL_NATIVE)
  /* The native provider is linked into the library; it answers zero without
   * a qualified kernel transport or under the software policy. */
  extern const struct gl_hw_driver *ciuki_gl_native_render3d(unsigned);
  const struct gl_hw_driver *d = ciuki_gl_native_render3d(GL_HW_VERSION);
#elif defined(W32_HOST_MODEL)
  extern const struct gl_hw_driver *w32_gdi_render3d(unsigned) __attribute__((weak));
  const struct gl_hw_driver *d = w32_gdi_render3d ? w32_gdi_render3d(GL_HW_VERSION) : 0;
#else
  extern void *W32API GetModuleHandleA(const char *);
  extern void *W32API GetProcAddress(void *, const char *);
  static const struct gl_hw_driver *d;
  static unsigned tried;
  if (!tried) {
    tried = 1;
    const struct gl_hw_driver *(W32API *get)(unsigned) =
        GetProcAddress(GetModuleHandleA("gdi32.dll"), "w32_gdi_render3d");
    if (get) d = get(GL_HW_VERSION);
  }
#endif
  if (!d || d->version != GL_HW_VERSION || d->bytes != sizeof(*d) ||
      !d->query || !d->open || !d->close || !d->accept || !d->load || !d->read ||
      !d->texture || !d->free_texture || !d->submit || !d->finish)
    return 0;
  return d;
}
unsigned gl_hw_waits(void) {
  const struct gl_hw_driver *d = driver();
  return d && d->waits ? d->waits() : 0;
}
static void clear_scalar(const struct gl_hw_command *q) {
  if (!q->clear_mask) return;
  const struct sw_state *s = &q->state;
  for (unsigned y = 0; y < s->height; y++)
    for (unsigned x = 0; x < s->width; x++) {
      if (s->scissor && ((int)x < s->box[0] || (int)y < s->box[1] ||
          (int)x >= s->box[0] + s->box[2] || (int)y >= s->box[1] + s->box[3]))
        continue;
      unsigned p = (s->height - 1 - y) * s->width + x;
      if ((q->clear_mask & GL_COLOR_BUFFER_BIT) && !s->color_disabled) {
        s->color[p] = (s->color[p] & ~s->color_mask) | (q->clear_color & s->color_mask);
        if (s->color2)
          s->color2[p] = (s->color2[p] & ~s->color_mask) | (q->clear_color & s->color_mask);
      }
      if ((q->clear_mask & GL_DEPTH_BUFFER_BIT) && s->depth_write) {
        if (s->depth24) s->depth24[p] = q->clear_depth;
        else s->depth[p] = (uint16_t)q->clear_depth;
      }
      if ((q->clear_mask & GL_STENCIL_BUFFER_BIT) && s->stencil)
        s->stencil[p] = (s->stencil[p] & ~s->stencil_write_mask) |
                       (q->clear_stencil & s->stencil_write_mask);
    }
}
static void discard(struct gl_hw_context *h, int replay) {
  while (h->head) {
    struct hw_batch *b = h->head;
    if (replay) {
      struct sw_state *s = &b->command.state;
      clear_scalar(&b->command);
      for (unsigned i = 0; i < b->command.count; i += 3)
        sw_triangle(s, &b->command.vertices[i], &b->command.vertices[i+1],
                    &b->command.vertices[i+2]);
    }
    for (unsigned u = 0; u < 2; u++)
      if (b->textures[u]) b->textures[u]->pins--;
    h->head = b->next;
    gl_dealloc(b);
  }
  h->tail = 0; h->batches = 0;
}
static void evict(struct gl_hw_context *h, struct hw_texture *t) {
  if (!t->handle) return;
  h->driver->free_texture(h->context, t->handle);
  for (unsigned l = 0; l < SW_LEVELS; l++) gl_dealloc(t->shadow.image[l].pixels);
  h->bytes -= t->bytes;
  *t = (struct hw_texture){0};
}
static unsigned loss_line; static int loss_code;
static void lose(struct gl_context *c, int permanent) {
  struct gl_hw_context *h = c->hardware;
  /* fallbacks counts permanent whole-context fallbacks (contract 7.2,
   * f7-14): only real faults (transport, submit, finish, read, a repeated
   * load failure) reach here since fx-gl-fallback; a refused state never
   * does, and a revocation by a new display generation is not one. */
  if (permanent) { c->hardware_failed = 1; c->fallbacks++; }
  gl_hw_loss_record(c, loss_line, loss_code, permanent); loss_line = 0; loss_code = 0;
  /* close first: no engine may still access user staging or target storage. */
  h->driver->close(h->context);
  /* Replay onto the RAM checkpoint. After a gpu_only span that checkpoint
   * is older than the journal: only a healthy refusal reads back first. */
  discard(h, 1);
  /* Provider close releases/quarantines handles; do not call them again. */
  for (unsigned i = 0; i < GL_HW_TEXTURES; i++) {
    struct hw_texture *t = &h->textures[i];
    for (unsigned l = 0; l < SW_LEVELS; l++) gl_dealloc(t->shadow.image[l].pixels);
    *t = (struct hw_texture){0};
  }
  h->context = h->bytes = h->loaded = 0;
  h->gpu_only = h->presented = h->front_pending = 0;
  memset(h->refused, 0, sizeof(h->refused)); h->refused_next = 0;
}
/* A display mode change gives the kernel a new generation and revokes this
 * context: not a hardware failure, so probe may admit a fresh context (the
 * full-screen lease of Quake III switches mode at its first swap). */
static int revoked(struct gl_context *c) {
  struct gl_hw_context *h = c->hardware;
  struct gl_hw_format f = {c->sw.width, c->sw.height, c->depth_bits,
                           c->stencil_bits, (unsigned)c->sw.rgb565};
  struct gl_hw_caps caps = {0};
  return !h->driver->query(c->dc, &f, &caps) || caps.generation != h->caps.generation;
}
/* fx-q3-savage (AGENTS.md Driver method: only real faults retire a device).
 * T23 982b2c54: `[gl] hardware lost site=171 code=-110 permanent=1`, the
 * submit's wait for the previous job (100 ms) while that job uploaded a
 * 640x480 colour and D24S8 target, retired Quake III's context for good.
 * ETIMEDOUT, EAGAIN and EBUSY that survive the provider's bounded retries
 * are back-pressure: the context is replayed onto RAM and reopened at the
 * next call. Device loss, quarantine (EIO, ENODEV, ...) stays permanent,
 * and so does back-pressure that never completes: GL_HW_TRANSIENT_LOSSES
 * losses without a completed frame or readback in between are a hang. */
#define GL_HW_TRANSIENT_LOSSES 8u
static int transient(int code) { return code==-ETIMEDOUT || code==-EAGAIN || code==-EBUSY; }
static void fail(struct gl_context *c) {
  int permanent=!revoked(c);
  if (permanent && transient(loss_code) && c->transient_losses<GL_HW_TRANSIENT_LOSSES) {
    permanent=0; c->transient_losses++;
  }
  if (!permanent) c->losses++;
  lose(c, permanent);
}
/* fx-t34 (T23 a442412b/5dc4dfc5: Quake III's render3d context was lost with
 * 0 triangles and no kernel refusal): the site and code of every loss. */
#define FAIL(c,e) do { loss_line=__LINE__; loss_code=(e); fail(c); } while (0)
static void materialize_front(struct gl_context *);
void gl_hw_flush(struct gl_context *c) {
  struct gl_hw_context *h = c->hardware;
  if (!h || !h->context) return;
  for (struct hw_batch *b = h->head; b; b = b->next)
    if (!b->submitted) {
      { int e = h->driver->submit(h->context, &b->command); if (e) { FAIL(c, e); return; } }
      b->submitted = 1;
    }
}
static int front_needed(const struct gl_context *c) {
  return c->doublebuffer &&
    ((c->draw_buffer != GL_BACK && c->draw_buffer != GL_BACK_LEFT && c->draw_buffer != GL_NONE) ||
     c->read_buffer == GL_FRONT || c->read_buffer == GL_FRONT_LEFT || c->read_buffer == GL_LEFT);
}
/* The front buffer of a GPU swap is the provider's completed presentation
 * copy; it is read only when the CPU reads, draws or presents the front. */
static void materialize_front(struct gl_context *c) {
  struct gl_hw_context *h = c->hardware;
  if (!h || !h->front_pending) return;
  h->front_pending = 0;
  if (h->context && h->driver->read_presented) {
    int e = h->driver->read_presented(h->context, c->front_color, c->sw.width, c->sw.height);
    if (e) FAIL(c, e);
  }
}
void gl_hw_sync(struct gl_context *c) {
  struct gl_hw_context *h = c->hardware;
  if (!h) return;
  h->presented = 0; /* a CPU present follows, never the GPU swap copy */
  if (front_needed(c)) materialize_front(c);
  if (!h->context || (!h->head && !h->gpu_only)) return;
  gl_hw_flush(c);
  if (!h->context) return;
  /* A read failure must never partially overwrite the checkpoint. */
  struct sw_state s = h->head ? h->head->command.state : h->target;
  unsigned pixels = s.width * s.height;
  unsigned bytes = pixels * (4 + (s.color2 ? 4 : 0) + (s.depth24 ? 4 : 2) + (s.stencil ? 1 : 0));
  uint8_t *staging = gl_alloc(bytes);
  if (!staging) { FAIL(c, 0); return; }
  s.color = (uint32_t *)staging;
  unsigned at = pixels * 4;
  if (s.color2) { s.color2 = (uint32_t *)(staging + at); at += pixels * 4; }
  if (s.depth24) { s.depth24 = (uint32_t *)(staging + at); at += pixels * 4; }
  else { s.depth = (uint16_t *)(staging + at); at += pixels * 2; }
  if (s.stencil) s.stencil = staging + at;
  { int e = h->driver->finish(h->context);
    if (!e) e = h->driver->read(h->context, &s);
    if (e) { gl_dealloc(staging); FAIL(c, e); return; } }
  const struct sw_state *old = h->head ? &h->head->command.state : &h->target;
  w32_copy(old->color, s.color, pixels * 4);
  if (old->color2) w32_copy(old->color2, s.color2, pixels * 4);
  if (old->depth24) w32_copy(old->depth24, s.depth24, pixels * 4);
  else w32_copy(old->depth, s.depth, pixels * 2);
  if (old->stencil) w32_copy(old->stencil, s.stencil, pixels);
  gl_dealloc(staging);
  discard(h, 0);
  h->gpu_only = 0;
  c->transient_losses = 0;
}
void gl_hw_coherent(struct gl_context *c) {
  materialize_front(c);
  gl_hw_sync(c);
}
/* glFinish: completion. A bitmap/memory DC exposes the attachment memory to
 * the application, so it is made coherent; a window's store is private and
 * presentation reads it back only when presentation itself needs the CPU. */
void gl_hw_finish(struct gl_context *c) {
  struct gl_hw_context *h = c->hardware;
  unsigned w = 0, hh = 0, window = 0;
  if (!h || !h->context) return;
  if (!gl_target(c->dc, &w, &hh, &window) || !window) { gl_hw_sync(c); return; }
  gl_hw_flush(c);
  if (h->context) { int e = h->driver->finish(h->context); if (e) FAIL(c, e); }
}
int gl_hw_swap_front(struct gl_context *c) {
  struct gl_hw_context *h = c->hardware;
  if (!h) return 0;
  int gpu = h->context && h->presented && h->driver->read_presented;
  h->presented = 0; h->front_pending = gpu;
  return gpu;
}
/* The presented journal is complete and submitted: nothing is read back
 * into, or replayed onto, the released pixels; the next target is loaded
 * from its own pixels unless its first command overwrites it entirely. */
void gl_hw_release(struct gl_context *c) {
  struct gl_hw_context *h = c->hardware;
  if (!h) return;
  discard(h, 0);
  h->gpu_only = h->presented = h->front_pending = h->loaded = 0;
}
void gl_hw_software(struct gl_context *c) {
  gl_hw_sync(c);
  if (c->hardware) c->hardware->loaded = 0;
}
void gl_hw_close(struct gl_context *c) {
  struct gl_hw_context *h = c->hardware;
  if (!h) return;
  gl_hw_coherent(c);
  if (h->context) {
    for (unsigned i = 0; i < GL_HW_TEXTURES; i++) evict(h, &h->textures[i]);
    h->driver->close(h->context);
  }
  gl_dealloc(h);
  c->hardware = 0;
}
/* fx-glqual (upd12p trial log, Quake III's second run): the kernel answers
 * a QUERY made while this mode's 3D admission is still in progress (the
 * lease's 2D activation, the owner's cached revalidation or its boot
 * qualification) with EBUSY or ETIMEDOUT, never with an unqualified record
 * (core/render3d_transport.c). Such an answer says nothing about the
 * hardware. A context selects its provider when it is created and at its
 * first full-screen lease: there a transient answer is asked again within
 * one bound, as a Windows ICD's DrvCreateContext completes after the
 * driver's mode set instead of failing (the rule of Mesa's open, mesa.c
 * GL_MESA_OPEN_BOUND_MS). Every other call (the per-call probe) never
 * waits: a transient answer keeps a hardware session that is already open
 * and leaves a context without one in software for that call only. */
#define GL_HW_ADMISSION_PAUSE_MS 10u
#define GL_HW_ADMISSION_BOUND_MS 5000u
static int admission_transient(unsigned query_error) {
  return query_error == GL_HW_QUERY_BUSY || query_error == GL_HW_QUERY_TIMEOUT;
}
static int query_admitted(const struct gl_hw_driver *d, struct gl_context *c,
                          const struct gl_hw_format *f, struct gl_hw_caps *caps, int wait) {
  *caps = (struct gl_hw_caps){0};
  int ok = d->query(c->dc, f, caps);
  if (ok || !wait || !admission_transient(caps->query_error)) return ok;
  uint64_t start = gl_now_ms(), end;
  unsigned attempts = 1;
  for (;;) {
    /* Frozen or absent clock: the attempt count carries the same bound. */
    uint64_t now = gl_now_ms();
    if (attempts >= GL_HW_ADMISSION_BOUND_MS / GL_HW_ADMISSION_PAUSE_MS ||
        (start && now && now - start >= GL_HW_ADMISSION_BOUND_MS)) break;
    gl_pause_ms(GL_HW_ADMISSION_PAUSE_MS);
    *caps = (struct gl_hw_caps){0};
    attempts++;
    ok = d->query(c->dc, f, caps);
    if (ok || !admission_transient(caps->query_error)) break;
  }
  end = gl_now_ms();
  gl_hw_admission_record(c, ok ? "qualified" : !admission_transient(caps->query_error) ? "unqualified" :
      caps->query_error == GL_HW_QUERY_TIMEOUT ? "timeout" : "busy",
      attempts, start && end >= start ? end - start : 0);
  return ok;
}
static void probe(struct gl_context *c, int wait) {
  const char *reason="context_failed";
  if (c->hardware_failed) goto selected;
  const struct gl_hw_driver *d = driver();
  if (!d) { gl_hw_close(c); reason="provider_unavailable"; goto selected; }
  struct gl_hw_format f = {c->sw.width, c->sw.height, c->depth_bits,
                           c->stencil_bits, (unsigned)c->sw.rgb565};
  struct gl_hw_caps caps;
  if (!query_admitted(d, c, &f, &caps, wait) || caps.version != GL_HW_VERSION || !caps.generation ||
      caps.max_vertices < 3 || caps.max_vertices > GL_HW_VERTICES ||
      !caps.max_pixel_work ||
      caps.texture_units > 2 || caps.max_size < f.width || caps.max_size < f.height ||
      caps.texture_bytes > 32u * 1024u * 1024u) {
    /* A transient answer is no verdict on an open session: keep it (a
     * revoked one fails its own calls and is reopened by a later probe). */
    if (admission_transient(caps.query_error) && gl_hw_active(c)) return;
    gl_hw_close(c);
    reason=caps.query_error==GL_HW_QUERY_TIMEOUT ? "qualification_timeout" :
        caps.query_error==GL_HW_QUERY_BUSY ? "qualification_busy" : "target_unqualified";
    goto selected;
  }
  /* fx-q3-savage: a back-pressure loss left the session closed (context 0)
   * on the same generation; reopen it like a revoked one. */
  if (c->hardware && (c->hardware->driver != d || !c->hardware->context ||
      memcmp(&c->hardware->caps, &caps, sizeof(caps)))) {
    /* Checkpoint the old session if it still answers; a new generation
     * that revoked it fails the reads, which fail() treats as revocation
     * (replay, no permanent mark), never as a hardware failure. */
    gl_hw_close(c);
  }
  if (!c->hardware) {
    struct gl_hw_context *h = gl_alloc(sizeof(*h));
    if (!h) { reason="context_memory"; goto selected; }
    h->driver = d; h->caps = caps;
    c->hardware = h;
    int error=d->open(c->dc, &f, &h->context);
    if (error || !h->context) {
      if (h->context) d->close(h->context);
      gl_dealloc(h); c->hardware=0;
      /* OPEN's own QUERY can lose admission after query_admitted passed.
       * Its errno is no permanent hardware verdict. Use software for this
       * call and let a later probe retry, without another selection bound
       * or replaying a possibly executed wire OPEN on timeout. */
      if (error==-EBUSY || error==-EAGAIN)
        reason="provider_open_busy";
      else { c->hardware_failed=1; reason="provider_open_failed"; }
      goto selected;
    }
  }
  reason="qualified";
  /* fx-t31 review (Mesa e3748eb1: the fixed 24-bit Z's "lowest resolution
   * of depth values" sets the polygon-offset unit): adopt the device's
   * unit, and quantize scalar-path depth writes the same way so a
   * GL_EQUAL/GL_LEQUAL pass drawn on the CPU over hardware depth agrees. */
  if (c->depth_bits==24 && caps.depth_unit>1) {
    c->depth_unit=caps.depth_unit;
    unsigned bits=0; while ((1u<<bits)<caps.depth_unit) bits++;
    c->sw.depth24_bits=(1u<<bits)==caps.depth_unit && bits<24 ? 24-bits : 0;
  }
selected:
  if (c->path_reason!=reason || c->path_hardware!=(unsigned)gl_hw_active(c)) {
    c->path_reason=reason; c->path_hardware=gl_hw_active(c);
    gl_sw_record(c,0);
  }
}
void gl_hw_probe(struct gl_context *c) { probe(c, 0); }
void gl_hw_select(struct gl_context *c) { probe(c, 1); }
static int ready(struct gl_context *c, int full) {
  struct gl_hw_context *h = c->hardware;
  if (!h || !h->context) return 0;
  /* A command that overwrites every attachment needs no upload of RAM.
   * fx-gl-fallback: a failed upload is retried once before it counts as a
   * real fault (a passing presenter conflict must not retire the context). */
  if (!h->loaded && !full) {
    int e = h->driver->load(h->context, &c->sw);
    if (e) e = h->driver->load(h->context, &c->sw);
    if (e) { FAIL(c, e); return 0; }
  }
  if (!h->loaded) h->target = c->sw;
  h->loaded = 1;
  return 1;
}
/* glClear of every attachment of the current target, unmasked and
 * unscissored: the frame no longer depends on any earlier content. */
static int full_clear(const struct gl_context *c, unsigned mask) {
  const struct sw_state *s = &c->sw;
  if (!(mask & GL_COLOR_BUFFER_BIT) || s->color_disabled || s->color2 || s->color_mask != 0xffffffffu)
    return 0;
  if (s->scissor && (s->box[0] > 0 || s->box[1] > 0 || s->box[0] + s->box[2] < (int)s->width ||
                     s->box[1] + s->box[3] < (int)s->height))
    return 0;
  if ((s->depth || s->depth24) && (!(mask & GL_DEPTH_BUFFER_BIT) || !s->depth_write)) return 0;
  if (s->stencil && (!(mask & GL_STENCIL_BUFFER_BIT) || (s->stencil_write_mask & 255u) != 255u)) return 0;
  return 1;
}
/* A full journal is submitted and dropped without a readback: the GPU copy
 * stays authoritative (gpu_only) until the CPU needs the pixels. */
static void drop_journal(struct gl_context *c) {
  struct gl_hw_context *h = c->hardware;
  gl_hw_flush(c);
  if (!h->context) return;
  discard(h, 0);
  h->gpu_only = 1;
}
/* After a full clear, earlier commands are dead and the journal is a
 * complete description from any base: no readback, nothing to replay. */
static void rebase(struct gl_hw_context *h, struct hw_batch *keep) {
  while (h->head && h->head != keep) {
    struct hw_batch *b = h->head;
    for (unsigned u = 0; u < 2; u++)
      if (b->textures[u]) b->textures[u]->pins--;
    h->head = b->next; h->batches--;
    gl_dealloc(b);
  }
  h->gpu_only = 0;
}
static struct hw_texture *resident(struct gl_context *c, struct sw_texture *source) {
  struct gl_hw_context *h = c->hardware;
  if (!source->revision) gl_hw_texture_changed(source);
  if (!source->revision) return 0;
  for (unsigned i = 0; i < GL_HW_TEXTURES; i++) {
    struct hw_texture *t = &h->textures[i];
    if (t->handle && t->source == source && t->revision == source->revision) {
      t->age = ++h->age; t->pins++; return t;
    }
  }
  unsigned bytes = 0;
  for (unsigned l = 0; l < SW_LEVELS; l++) {
    const struct sw_image *m = &source->image[l];
    if (m->w > SW_MAX_SIZE || m->h > SW_MAX_SIZE) return 0;
    if (m->pixels) bytes += m->w * m->h * 4;
  }
  if (!bytes || bytes > h->caps.texture_bytes) return 0;
  struct hw_texture *slot = 0;
  for (;;) {
    struct hw_texture *old = 0;
    for (unsigned i = 0; i < GL_HW_TEXTURES; i++) {
      struct hw_texture *t = &h->textures[i];
      if (!t->handle) slot = t;
      else if (!t->pins && (!old || t->age < old->age)) old = t;
    }
    if (slot && bytes <= h->caps.texture_bytes - h->bytes) break;
    if (old) { evict(h, old); continue; }
    /* All candidates are used by the journal. Read before dropping versions. */
    if (!h->head) return 0;
    gl_hw_sync(c);
    if (!h->context) return 0;
  }
  struct sw_texture shadow = *source;
  for (unsigned l = 0; l < SW_LEVELS; l++) {
    shadow.image[l].pixels = 0;
    shadow.image[l].compressed = 0;
  }
  for (unsigned l = 0; l < SW_LEVELS; l++) {
    const struct sw_image *m = &source->image[l];
    if (m->pixels) {
      unsigned size = m->w * m->h * 4;
      shadow.image[l].pixels = gl_alloc(size);
      if (!shadow.image[l].pixels) goto rejected;
      w32_copy(shadow.image[l].pixels, m->pixels, size);
    }
  }
  unsigned handle = 0;
  if (h->driver->texture(h->context, &shadow, &handle) || !handle) {
    if (handle) h->driver->free_texture(h->context, handle);
    goto rejected;
  }
  *slot = (struct hw_texture){source, source->revision, ++h->age, shadow, handle, bytes, 1};
  h->bytes += bytes;
  return slot;
rejected:
  for (unsigned l = 0; l < SW_LEVELS; l++) gl_dealloc(shadow.image[l].pixels);
  return 0;
}
/* fx-gl-fallback: this draw or clear goes to the CPU; the context stays.
 * The caller synchronises RAM (gl_hw_software) before the scalar draw and
 * the next hardware batch reloads it. A refusal while the GPU copy is
 * loaded is a hardware-to-CPU transition (one readback, one later upload). */
static void refused_draw(struct gl_context *c) {
  c->refused_draws++;
  if (c->hardware && c->hardware->loaded) c->transitions++;
}
static void refusal_key(const struct gl_context *c, unsigned mask,
                        const struct sw_vertex *v, struct hw_refused *k) {
  memset(k, 0, sizeof(*k));
  memcpy(&k->state, &c->sw, sizeof(k->state));
  k->state.offset = 0; /* per-triangle polygon offset: a vertex-range input */
  k->kind = v ? 1 : 2; k->mask = v ? 0 : mask;
  for (unsigned u = 0; u < 2; u++)
    if (v && k->state.unit[u].enabled && k->state.unit[u].texture)
      k->revision[u] = k->state.unit[u].texture->revision;
}
static struct hw_refused *refused_entry(struct gl_hw_context *h, const struct hw_refused *k) {
  for (unsigned i = 0; i < GL_HW_REFUSED; i++) {
    struct hw_refused *e = &h->refused[i];
    if (e->kind == k->kind && e->mask == k->mask &&
        !memcmp(e->revision, k->revision, sizeof(k->revision)) &&
        !memcmp(&e->state, &k->state, sizeof(k->state))) return e;
  }
  return 0;
}
static struct hw_batch *batch(struct gl_context *c, unsigned mask,
                              const struct sw_vertex *v) {
  struct gl_hw_context *h = c->hardware;
  if (!h || !h->context) return 0;
  /* Hysteresis: this whole frame runs on the CPU (gl_hw_frame). */
  if (c->cpu_frame) return 0;
  struct hw_refused key, *cached;
  refusal_key(c, mask, v, &key);
  cached = refused_entry(h, &key);
  if (cached && !cached->vertex && ++cached->skipped < cached->probe) {
    refused_draw(c); return 0;
  }
  int accepted=h->driver->accept(h->context, &c->sw, mask, v, v ? 3 : 0);
  if (accepted<0) {
    if (cached) cached->probe = cached->probe < 64 ? cached->probe * 2 : cached->probe + 64;
    else {
      struct hw_refused *slot = &h->refused[h->refused_next++ % GL_HW_REFUSED];
      *slot = key; slot->probe = 1;
      gl_hw_refused_state_record(c, mask, v, 0);
    }
    refused_draw(c); return 0;
  }
  if (cached && accepted > 0) cached->vertex = 1;
  if (!accepted) { if (!c->refusals++) gl_hw_refusal_record(c,mask,v,0); return 0; }
  uint64_t work=v ? gl_hw_triangle_work(v) : 0;
  if (v && !gl_hw_batch_room(&h->caps,0,0,work)) {
    gl_hw_refused_state_record(c, mask, v, "pixel-work");
    refused_draw(c); return 0;
  }
  if (h->batches == GL_HW_BATCHES) drop_journal(c);
  if (!ready(c, !v && full_clear(c, mask))) return 0;
  struct sw_state state = c->sw;
  struct hw_texture *textures[2] = {0};
  for (unsigned u = 0; u < 2; u++) {
    if (v && state.unit[u].enabled) {
      if (u >= h->caps.texture_units || !(textures[u] = resident(c, state.unit[u].texture)))
        goto rejected;
      state.unit[u].texture = &textures[u]->shadow;
    } else state.unit[u].texture = 0;
  }
  struct hw_batch *b = h->tail;
  if (v && b && !b->submitted && !b->command.clear_mask &&
      gl_hw_batch_room(&h->caps,b->command.count,b->work,work) &&
      !memcmp(&b->command.state, &state, sizeof(state))) {
    for (unsigned u = 0; u < 2; u++) if (textures[u]) textures[u]->pins--;
    return b;
  }
  b = gl_alloc(sizeof(*b));
  if (!b) goto rejected;
  b->command.state = state;
  for (unsigned u = 0; u < 2; u++) {
    b->textures[u] = textures[u];
    b->command.texture[u] = textures[u] ? textures[u]->handle : 0;
  }
  if (h->tail) h->tail->next = b;
  else h->head = b;
  h->tail = b; h->batches++;
  return b;
rejected:
  for (unsigned u = 0; u < 2; u++)
    if (textures[u] && textures[u]->pins) textures[u]->pins--;
  if (!c->refusals++) gl_hw_refusal_record(c,mask,v,"texture-upload");
  return 0;
}
int gl_hw_triangle(struct gl_context *c, const struct sw_vertex *v) {
  struct hw_batch *b = batch(c, 0, v);
  if (!b) { gl_hw_software(c); return 0; }
  w32_copy(&b->command.vertices[b->command.count], v, 3 * sizeof(*v));
  b->command.count += 3;
  b->work += gl_hw_triangle_work(v);
  c->hardware_draws++; c->frame_hardware_draws++;
  return 1;
}
int gl_hw_clear(struct gl_context *c, unsigned mask, unsigned color, unsigned depth) {
  if (c->census) gl_census_clear(c,mask);
  /* Accumulation is outside this backend's semantics. */
  if (!mask || (mask & GL_ACCUM_BUFFER_BIT)) { gl_hw_software(c); return 0; }
  struct hw_batch *b = batch(c, mask, 0);
  if (!b) { gl_hw_software(c); return 0; }
  b->command.clear_mask = mask; b->command.clear_color = color;
  b->command.clear_depth = depth; b->command.clear_stencil = c->clear_stencil;
  c->hardware_draws++; c->frame_hardware_draws++;
  if (full_clear(c, mask)) rebase(c->hardware, b);
  return 1;
}
int gl_hw_present(struct gl_context *c, unsigned token, unsigned generation,
                   unsigned width, unsigned height, unsigned bpp, unsigned pitch) {
  struct gl_hw_context *h = c->hardware;
  if (!h || !h->context || !h->loaded || !h->driver->present) return 0;
  /* Draw selection is independent of swap's back-buffer source. Selection
   * changes invalidate loaded, so a loaded target always matches sw.color. */
  if (c->sw.color != c->back_color) return 0;
  gl_hw_flush(c);
  if (!h->context) return 0;
  { int e = h->driver->finish(h->context); if (e) { FAIL(c, e); return 0; } }
  int presented = h->driver->present(h->context, token, generation, width, height, bpp, pitch);
  /* GPU frame: no readback; the swap records the front buffer lazily. */
  h->presented = presented > 0;
  if (presented > 0) c->transient_losses = 0;
  return presented;
}
/* fx-glwindow: the same completed-frame swap into a window region. */
int gl_hw_present_window(struct gl_context *c, unsigned handle, unsigned generation,
                         unsigned width, unsigned height, unsigned out[4]) {
  struct gl_hw_context *h = c->hardware;
  if (!h || !h->context || !h->loaded || !h->driver->present_window) return 0;
  if (c->sw.color != c->back_color) return 0;
  gl_hw_flush(c);
  if (!h->context) return 0;
  { int e = h->driver->finish(h->context); if (e) { FAIL(c, e); return 0; } }
  int presented = h->driver->present_window(h->context, handle, generation, width, height, out);
  h->presented = presented > 0;
  if (presented > 0) c->transient_losses = 0;
  return presented;
}
/* fx-gl-fallback hysteresis. A frame that switched from hardware to the
 * CPU more than once with more than half of its draws refused, or more than
 * GL_HW_FRAME_TRANSITIONS times in any case, makes the next cpu_backoff frames run whole
 * on the CPU (one synchronised copy instead of one per switch). The length
 * doubles while retried frames stay over the bound, up to 64 frames, and a
 * hardware frame under the bound resets it: never a permanent latch. */
#define GL_HW_FRAME_TRANSITIONS 16u
#define GL_HW_CPU_FRAMES_MAX 64u
void gl_hw_frame(struct gl_context *c) {
  uint64_t now[4] = {c->hardware_draws, c->software_draws, c->refused_draws, c->transitions};
  uint64_t d[4];
  for (unsigned i = 0; i < 4; i++) { d[i] = now[i] - c->frame_base[i]; c->frame_base[i] = now[i]; }
  if (c->cpu_frame) {
    c->cpu_frame_count++;
    if (c->cpu_frames) c->cpu_frames--;
    c->cpu_frame = c->cpu_frames != 0;
  } else if (gl_hw_active(c) && d[3] > 1 &&
             (d[2] > d[0] || d[3] > GL_HW_FRAME_TRANSITIONS)) {
    c->cpu_backoff = !c->cpu_backoff ? 1 :
        c->cpu_backoff * 2 > GL_HW_CPU_FRAMES_MAX ? GL_HW_CPU_FRAMES_MAX : c->cpu_backoff * 2;
    c->cpu_frames = c->cpu_backoff; c->cpu_frame = 1;
    gl_hw_frame_record(c, d[0], d[2], d[3]);
  } else if (d[0]) c->cpu_backoff = 0;
  /* Per-second draw record while a context has used the hardware path. */
  uint64_t ms = gl_now_ms();
  c->window_frames++;
  if (!c->window_ms) {
    c->window_ms = ms ? ms : 1;
    if (!ms) c->window_frames = 1;
  }
  int elapsed = ms ? ms - c->window_ms >= 1000 : c->window_frames >= 64;
  if (!elapsed) return;
  uint64_t total[5] = {now[0], now[1], now[2], now[3], c->cpu_frame_count}, delta[5];
  for (unsigned i = 0; i < 5; i++) { delta[i] = total[i] - c->window_base[i]; c->window_base[i] = total[i]; }
  if ((c->hardware || c->path_hardware || delta[0]) && (delta[0] || delta[1]))
    gl_hw_draw_record(c, ms ? ms - c->window_ms : 0, delta);
  c->window_ms = ms ? ms : 1; c->window_frames = 0;
}
