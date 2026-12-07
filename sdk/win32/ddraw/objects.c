/* Original COM identity and auxiliary objects. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#include "internal.h"
#define LEGACY_GUID(a)                                                         \
  {a, 0xa733, 0x11ce, {0xa5, 0x21, 0, 0x20, 0xaf, 0x0b, 0xe5, 0x60}}
const DDGUID dd_unknown_iid = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
const DDGUID dd_iids[4] = {
    LEGACY_GUID(0x6c14db80),
    {0xb3a6f3e0, 0x2b43, 0x11cf, {0xa2, 0xde, 0, 0xaa, 0, 0xb9, 0x33, 0x56}},
    {0x9c59509a, 0x39bd, 0x11d1, {0x8c, 0x4a, 0, 0xc0, 0x4f, 0xd9, 0x30, 0xc5}},
    {0x15e65ec0,
     0x3b9c,
     0x11d2,
     {0xb9, 0x2f, 0, 0x60, 0x97, 0x97, 0xea, 0x5b}}};
const DDGUID dd_surface_iids[5] = {
    LEGACY_GUID(0x6c14db81),
    {0x57805885, 0x6eec, 0x11cf, {0x94, 0x41, 0xa8, 0x23, 3, 0xc1, 0x0e, 0x27}},
    {0xda044e00, 0x69b2, 0x11d0, {0xa1, 0xd5, 0, 0xaa, 0, 0xb8, 0xdf, 0xbb}},
    {0x0b2b8630, 0xad35, 0x11d0, {0x8e, 0xa6, 0, 0x60, 0x97, 0x97, 0xea, 0x5b}},
    {0x06675a80,
     0x3b9b,
     0x11d2,
     {0xb9, 0x2f, 0, 0x60, 0x97, 0x97, 0xea, 0x5b}}};
const DDGUID dd_palette_iid = LEGACY_GUID(0x6c14db84),
             dd_clipper_iid = LEGACY_GUID(0x6c14db85);
const DDGUID dd_gamma_iid = {
    0x69c11c3e, 0xb46b, 0x11d1, {0xad, 0x7a, 0, 0xc0, 0x4f, 0xc2, 0x9b, 0x4e}};
const DDGUID dd_color_iid = {
    0x4b9f0ee0, 0x0d7e, 0x11d0, {0x9b, 6, 0, 0xa0, 0xc9, 3, 0xa3, 0xb8}};
const struct dd_backend *dd_backend = &dd_native_backend;
struct dd_device *dd_devices;
DWORD dd_bytes, dd_budget;
uint64_t dd_private_bytes, dd_storage_peak;
DWORD dd_storage_available(void) {
  uint64_t used = (uint64_t)dd_bytes + dd_private_bytes;
  return used < dd_budget ? dd_budget - used : 0;
}
BOOL dd_storage_reserve(uint64_t bytes) {
  if (bytes > dd_storage_available()) return 0;
  dd_private_bytes += bytes;
  uint64_t used = (uint64_t)dd_bytes + dd_private_bytes;
  if (used > dd_storage_peak) dd_storage_peak = used;
  return 1;
}
void dd_storage_return(uint64_t bytes) {
  dd_private_bytes -= bytes;
}
static struct dd_object *objects;
static volatile DWORD lock_owner;
static DWORD lock_depth;
/* fx-q3mesa: counted waiters, as in gdi32/objects.c: no W32_WORD wake
 * (int 0x80) when nobody waits, on each DirectDraw call of a game frame. */
static volatile uint32_t lock_waiters;
static void dd_release_word(const struct w32_services *s) {
  __atomic_exchange_n(&lock_owner, 0, __ATOMIC_SEQ_CST);
  if (__atomic_load_n(&lock_waiters, __ATOMIC_SEQ_CST))
    s->wake_word(s->opaque, &lock_owner);
}
void dd_lock(void) {
  const struct w32_services *s = w32_get_services();
  DWORD tid = s->thread_id(s->opaque);
  if (__atomic_load_n(&lock_owner, __ATOMIC_ACQUIRE) == tid) {
    lock_depth++;
    return;
  }
  if (__sync_bool_compare_and_swap(&lock_owner, 0, tid)) {
    lock_depth = 1;
    return;
  }
  __atomic_add_fetch(&lock_waiters, 1, __ATOMIC_SEQ_CST);
  while (!__sync_bool_compare_and_swap(&lock_owner, 0, tid)) {
    DWORD observed = __atomic_load_n(&lock_owner, __ATOMIC_RELAXED);
    /* fx-exitproc: the pacing worker or a game thread died holding it. */
    if (observed && observed != tid && w32_exit_takeover() &&
        __sync_bool_compare_and_swap(&lock_owner, observed, tid))
      break;
    if (observed)
      s->wait_word(s->opaque, &lock_owner, observed);
  }
  __atomic_sub_fetch(&lock_waiters, 1, __ATOMIC_SEQ_CST);
  lock_depth = 1;
}
void dd_unlock(int *unused) {
  (void)unused;
  if (!--lock_depth)
    dd_release_word(w32_get_services());
}
DWORD dd_suspend(void) {
  const struct w32_services *s = w32_get_services();
  if (__atomic_load_n(&lock_owner, __ATOMIC_ACQUIRE) != s->thread_id(s->opaque))
    return 0;
  DWORD depth = lock_depth;
  lock_depth = 0;
  dd_release_word(s);
  return depth;
}
void dd_resume(DWORD depth) {
  if (depth) {
    dd_lock();
    lock_depth = depth;
  }
}
void *dd_alloc(DWORD n) {
  if (n > 0x7ffffff0u)
    return 0;
  const struct w32_services *s = w32_get_services();
  DWORD *p = s->alloc(s->opaque, n + 8);
  if (!p)
    return 0;
  p[0] = n + 8;
  p[1] = 0;
  w32_fill(p + 2, 0, n);
  return p + 2;
}
void dd_free(void *v) {
  if (!v)
    return;
  const struct w32_services *s = w32_get_services();
  DWORD *p = (DWORD *)v - 2;
  s->free(s->opaque, p, p[0]);
}
BOOL dd_equal(const DDGUID *a, const DDGUID *b) {
  if (!a || !b)
    return 0;
  const uint8_t *x = (const void *)a, *y = (const void *)b;
  for (unsigned i = 0; i < 16; i++)
    if (x[i] != y[i])
      return 0;
  return 1;
}
/* fx-exitq3b: the object is published on the list only once it is
 * complete (a release store), so no teardown ever finds an object whose
 * interface owners are still unset. */
void dd_init(struct dd_object *o, DWORD kind, DWORD bytes,
             const DWORD *generations, const void *const *const *tables,
             DWORD count) {
  o->kind = kind;
  o->refs = 1;
  o->bytes = bytes;
  for (DWORD i = 0; i < count; i++)
    o->interfaces[i] = (DD){tables[i], o, generations[i], kind};
  o->next = objects;
  __atomic_store_n(&objects, o, __ATOMIC_RELEASE);
}
DDRESULT API dd_query(DD *c, const DDGUID *id, void **out) {
  GUARD;
  if (!out || !id)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  struct dd_object *o = c->owner;
  if (dd_equal(id, &dd_unknown_iid))
    *out = &o->interfaces[0];
  if (o->kind == 1)
    for (unsigned i = 0; i < 4; i++) {
      if (dd_equal(id, &dd_iids[i]))
        *out = &o->interfaces[i];
      /* fx-wormsdd: a real Direct3D request (direct3d.c). */
      if (dd_equal(id, &dd_direct3d_iids[i]))
        return dd_direct3d_query(c, i, id, out);
    }
  if (o->kind == 2) {
    for (unsigned i = 0; i < 5; i++)
      if (dd_equal(id, &dd_surface_iids[i]))
        *out = &o->interfaces[i];
    if (dd_equal(id, &dd_gamma_iid))
      *out = &o->interfaces[5];
    if (dd_equal(id, &dd_color_iid))
      *out = &o->interfaces[6];
  }
  if ((o->kind == 3 && dd_equal(id, &dd_palette_iid)) ||
      (o->kind == 4 && dd_equal(id, &dd_clipper_iid)))
    *out = &o->interfaces[0];
  if (!*out && o->kind == 2)
    return dd_bridge_surface_query(c,id,out);
  if (!*out)
    return (DDRESULT)0x80004002u;
  o->refs++;
  return DD_OK;
}
DWORD API dd_add(DD *c) {
  GUARD;
  DD *outer = dd_bridge_outer(c->owner);
  if (outer) return dd_add(outer);
  return ++((struct dd_object *)c->owner)->refs;
}
/* The object's interface by its vtable: a foreign interface (Wine's, in an
 * explicit ddraw-wined3d process where both DirectDraws live) is never read
 * as an authored layout (its kind field would be some Wine member). */
BOOL dd_interface_is(const DD *i, DWORD kind) {
  if (!i)
    return 0;
  const void *const *vt = i->vt;
  if (kind == 2) {
    for (unsigned g = 0; g < 5; g++)
      if (vt == dd_surface_vt[g])
        return 1;
    return 0;
  }
  return (kind == 3 && vt == dd_palette_vt) || (kind == 4 && vt == dd_clipper_vt);
}
BOOL dd_unlink(struct dd_object *o) {
  struct dd_object **slot = &objects;
  while (*slot && *slot != o)
    slot = &(*slot)->next;
  if (!*slot)
    return 0;
  *slot = o->next;
  return 1;
}
DWORD API dd_release(DD *c) {
  GUARD;
  struct dd_object *o = c->owner;
  DD *outer = dd_bridge_outer(o);
  if (outer) return dd_release(outer);
  DWORD refs = --o->refs;
  if (refs)
    return refs;
  /* Legacy CreateSurface does not AddRef the creating DD1/DD2 interface
   * (Wine's Windows-run refcount.c). Keep its backing device storage alive
   * separately so GetDDInterface, loss and cleanup cannot dereference a
   * freed authored device. Public AddRef/Release counts exclude these pins. */
  if (o->kind == 1 && ((struct dd_device *)o)->legacy_surface_pins)
    return 0;
  dd_bridge_forget(o);
  dd_provider_forget(o);
  dd_unlink(o);
  /* fx-wormsdd: a DD_KIND_FORWARD device reaches here only from process
   * exit (its own Release is direct3d.c's): Wine's DirectDraw tears its
   * objects down itself, so its interfaces are not called during detach. */
  if (o->kind == 1) {
    struct dd_device *d = (void *)o;
    dd_provider_close(d);
    /* fx-ddrawtop round 4 (review F5): Wine 10.0 ddraw_destroy leaves the
     * exclusive level with SetCooperativeLevel(NULL, DDSCL_NORMAL); the
     * swapchain's teardown (wined3d_swapchain_cleanup ->
     * wined3d_swapchain_state_restore_from_fullscreen) kills the 1.5 s
     * topmost timer and keeps WS_EX_TOPMOST. A timer left armed would call
     * native.c's TIMERPROC after FreeLibrary("ddraw.dll"). */
    if ((d->coop & DDSCL_EXCLUSIVE) && dd_backend == &dd_native_backend)
      dd_native_exclusive_end(d->hwnd, 0, 0);
    if ((d->mode_set || (d->coop & DDSCL_EXCLUSIVE)) && dd_backend->release)
      dd_backend->release(d->hwnd);
    struct dd_device **p = &dd_devices;
    while (*p && *p != d)
      p = &(*p)->next;
    if (*p)
      *p = d->next;
    dd_device_finalized(d);
  } else if (o->kind == 6)
    dd_bridge_destroy(o);
  else if (o->kind == 2)
    dd_surface_destroy((void *)o);
  else if (o->kind == 3) {
    struct dd_palette *p = (void *)o;
    if (p->parent)
      dd_release(p->parent);
  } else if (o->kind == 4)
    dd_free(((struct dd_clipper *)o)->rects);
  dd_free(o);
  return 0;
}
void dd_device_unpin(struct dd_device *d) {
  if (--d->legacy_surface_pins || d->base.refs)
    return;
  /* The caller owns the DD lock and the final internal pin. Reuse the
   * normal destructor without exposing a synthetic public reference. */
  d->base.refs = 1;
  dd_release(&d->base.interfaces[0]);
}
void API w32_ddraw_set_backend(const struct dd_backend *b) {
  GUARD;
  if (!dd_devices)
    dd_backend = b ? b : &dd_native_backend;
}
DWORD API w32_ddraw_surface_bytes(void) {
  GUARD;
  return dd_bytes;
}
void API w32_ddraw_tick(void) {
  GUARD;
  struct dd_device *d = dd_devices;
  if (d)
    dd_add(&d->base.interfaces[0]);
  while (d) {
    dd_sync(d);
    BOOL sent = 0;
    uint64_t now = dd_backend->clock_ns();
    if (d->dirty && d->primary && !d->primary->locked && !d->primary->dc && now >= d->next_frame) {
      d->in_tick = 1; /* fx-scperf round 2: the cadence record's by_tick */
      dd_present(d->primary, 0, 1);
      d->in_tick = 0;
      sent = 1;
    } else if (d->palette_pending && (d->coop & DDSCL_EXCLUSIVE) && !d->windowed_shim &&
               now >= d->palette_due)
      /* fx-wormsmatch round 2: entries whose slot came. Only then: a flush
       * before the slot signals the word, and the worker's own signal
       * would end its next wait at once. */
      sent = dd_palette_flush(d);
    /* fx-wormsmatch round 2: after sending, look again at the next slot;
     * a pass with nothing left lets only a signal wake the worker. */
    if (sent)
      d->linger = 1;
    else if (!d->dirty && !d->palette_pending)
      d->linger = 0;
    struct dd_device *next = d->next;
    if (next)
      dd_add(&next->base.interfaces[0]);
    dd_release(&d->base.interfaces[0]);
    d = next;
  }
}
/* fx-scperf round 2: the first device's due "[ddraw] cadence" line into
 * LINE (0: none due). The caller writes it after the DirectDraw lock is
 * released, so a log write never holds up the program's Lock or Blt. */
DWORD dd_cadence_take(char *line, DWORD size) {
  GUARD;
  uint64_t now = dd_backend->clock_ns();
  for (struct dd_device *d = dd_devices; d; d = d->next) {
    DWORD n = dd_cadence_line(d, now, line, size);
    if (n)
      return n;
  }
  return 0;
}
/* fx-wormsmatch round 2: the same for the "[ddraw] lease-frames" line. */
DWORD dd_frames_take(char *line, DWORD size) {
  GUARD;
  uint64_t now = dd_backend->clock_ns();
  for (struct dd_device *d = dd_devices; d; d = d->next) {
    DWORD n = dd_frames_line(d, now, line, size);
    if (n)
      return n;
  }
  return 0;
}
/* fx-wormsflick: the "[ddraw] lease-sync" line that follows it. */
DWORD dd_sync_take(char *line, DWORD size) {
  GUARD;
  for (struct dd_device *d = dd_devices; d; d = d->next) {
    DWORD n = dd_sync_line(d, line, size);
    if (n)
      return n;
  }
  return 0;
}
/* fx-wormsmatch round 2: the pacing worker's wake word (a sequence every
 * signal advances) and its sleep (internal.h). A futex handshake: the
 * worker reads the word, does its pass, publishes its sleep, then waits
 * only while the word still has the value it read (CIUKI_SYS_WAIT_WORD
 * compares it in the kernel); a signaller advances the word before it
 * reads the sleep, so either the worker sees the new value or the
 * signaller sees the sleep and wakes it (both sequentially consistent). */
volatile uint32_t dd_pacing_word, dd_pacing_sleep, dd_pacing_until;
void dd_pacing_signal(uint64_t due) {
  __atomic_add_fetch(&dd_pacing_word, 1, __ATOMIC_SEQ_CST);
  uint32_t sleep = __atomic_load_n(&dd_pacing_sleep, __ATOMIC_SEQ_CST);
  if (!sleep)
    return; /* awake: it reads the word again before it sleeps */
  /* Asleep until a time no later than DUE: it comes by then. DUE 0 (the
   * stop) always wakes it. */
  if (due && sleep == 1 &&
      (int32_t)((uint32_t)(due / 1000000u) - __atomic_load_n(&dd_pacing_until, __ATOMIC_SEQ_CST)) >= 0)
    return;
  const struct w32_services *s = w32_get_services();
  s->wake_word(s->opaque, &dd_pacing_word);
}
static uint64_t earlier(uint64_t a, uint64_t b) { return a < b ? a : b; }
uint64_t dd_pacing_due(uint64_t now) {
  GUARD;
  uint64_t due = DD_PACING_IDLE;
  for (struct dd_device *d = dd_devices; d; d = d->next) {
    struct dd_surface *p = d->primary;
    BOOL exclusive = (d->coop & DDSCL_EXCLUSIVE) && !d->windowed_shim;
    if (!p || p->lost || (exclusive && !d->lease.active))
      continue; /* a lost lease waits for the program's Restore */
    BOOL presenting = __atomic_load_n(&d->presenting, __ATOMIC_SEQ_CST) != 0;
    /* A frame left for the worker. A locked primary (Unlock and ReleaseDC
     * present), a frame in the kernel or a window blit in progress signal
     * at their end. After a frame or palette load it sent, the worker
     * looks again at the next slot of either (linger). */
    if (!p->locked && !p->dc && !p->busy && !presenting &&
        (d->dirty || (d->linger && d->next_frame > now)))
      due = earlier(due, d->next_frame);
    if (exclusive && !presenting && (d->palette_pending || (d->linger && d->palette_due > now)))
      due = earlier(due, d->palette_due);
    /* The record windows end (cadence, lease-frames): the lease-frames
     * window opens at an exclusive frame or palette load and signals its
     * end (surface.c dd_stats_frame), so frames a program presents from
     * its own thread are recorded too; a closed window wakes nothing. */
    if (d->cadence.start && (d->cadence.presents || d->cadence.refused))
      due = earlier(due, d->cadence.start + DD_CADENCE_NS);
    if (d->stats.since)
      due = earlier(due, d->stats.since + DD_FRAMES_NS);
  }
  /* Something due that could not go (a refused frame or palette load):
   * the next slot, never a busy loop. */
  if (due != DD_PACING_IDLE && due <= now)
    due = dd_slot_after(now, 1);
  return due;
}
void API w32_ddraw_process_exit(void) {
  if (dd_backend == &dd_native_backend)
    dd_native_stop();
  GUARD;
  /* fx-scperf: a frame in the kernel runs without this lock (surface.c
   * dd_present); FreeLibrary waits for it before the storage goes. After
   * ExitProcess (w32_exit_takeover) its thread is gone: no wait. */
  while (!w32_exit_takeover()) {
    struct dd_device *d = dd_devices;
    while (d && !__atomic_load_n(&d->presenting, __ATOMIC_SEQ_CST))
      d = d->next;
    if (!d)
      break;
    dd_present_settle(d); /* the list may change meanwhile: scan again */
  }
  while (!w32_exit_takeover()) {
    struct dd_device *d = dd_devices;
    while (d && !d->provider_busy)
      d = d->next;
    if (!d)
      break;
    dd_provider_settle(d);
  }
  /* Private-data IUnknowns may retain D3D children. Release those edges
   * before forcing child counts; callbacks run without the authored mutex.
   * Restart after each callback because it may retire another public object. */
  for (;;) {
    struct dd_object *o = objects;
    while (o && !(o->kind == 2 && ((struct dd_surface *)o)->private_data)) o = o->next;
    if (!o) break;
    dd_surface_detach_private((void *)o);
  }
  /* fx-wormsrun: orphaned implicit surfaces (their complex root is gone,
   * surface.c orphan_implicit) are on no device list but still hold their
   * device; they go first, while that device is alive. */
  for (;;) {
    struct dd_object *o = objects;
    while (o && !(o->kind == 2 && ((struct dd_surface *)o)->orphan))
      o = o->next;
    if (!o)
      break;
    o->refs = 1;
    dd_release(&o->interfaces[0]);
  }
  /* Child references are broken before releasing the device. DLL detach owns
   * the process; application interface pointers are no longer usable. */
  /* A palette may be unattached or attached to a different device. Remove
   * its creation-time parent edge before forcing any device's final count;
   * the later palette destructor must not release a retired device. */
  for (struct dd_object *o = objects; o; o = o->next)
    if (o->kind == 3) {
      struct dd_palette *p = (void *)o;
      DD *parent = p->parent;
      p->parent = 0;
      if (parent)
        dd_release(parent);
    }
  while (dd_devices) {
    struct dd_device *d = dd_devices;
    d->base.refs++;
    dd_bridge_detach(d);
    for (;;) {
      struct dd_surface *s = d->surfaces;
      while (s && !s->depth) s = s->next;
      if (!s) break;
      struct dd_surface *depth = s->depth; s->depth = 0;
      dd_release(&depth->base.interfaces[0]);
    }
    for (struct dd_surface *s = d->surfaces; s; s = s->next)
      for (DWORD i = 0; i < s->count; i++)
        s->attached[i] = 0;
    while (d->surfaces) {
      struct dd_surface *s = d->surfaces;
      s->count = 0;
      s->base.refs = 1;
      dd_release(&s->base.interfaces[0]);
    }
    d->base.refs = 1;
    dd_release(&d->base.interfaces[0]);
  }
  while (objects) {
    objects->refs = 1;
    dd_release(&objects->interfaces[0]);
  }
}
/* fx-exitq3b: lpReserved non-NULL is ExitProcess. The other threads are
 * terminated, perhaps inside DirectDraw with an object half built (dd_init)
 * or a list half updated, and their stacks may be gone. Microsoft, DllMain:
 * when the process is terminating "it is not safe for the DLL to clean up
 * the resources. Instead, the DLL should allow the operating system to
 * reclaim the memory"; Wine 10.0 dlls/ddraw/main.c releases nothing then.
 * DirectDraw touches no object, surface, application IUnknown or lock: the
 * pacing worker is already terminated, the heap goes with the address
 * space, and the desktop revokes the display lease and restores the mode
 * when the process's window client is dropped (desk_drop_client), as after
 * TerminateProcess or a crash. FreeLibrary (lpReserved NULL) still tears
 * everything down. */
BOOL API DDrawDllMain(void *module, DWORD reason, void *reserved) {
  (void)module;
  if (reason == 0 && !reserved)
    w32_ddraw_process_exit();
  return 1;
}

static DDRESULT API palette_caps(DD *c, DWORD *out) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = ((struct dd_palette *)c->owner)->flags;
  return 0;
}
static DDRESULT API palette_get(DD *c, DWORD flags, DWORD first, DWORD count,
                                PALETTEENTRY *out) {
  GUARD;
  if (flags || !out || first > 256 || count > 256 - first)
    return DDERR_INVALIDPARAMS;
  w32_copy(out, ((struct dd_palette *)c->owner)->colors + first, count * 4);
  return 0;
}
static DDRESULT API palette_init(DD *c, DD *d, DWORD f, PALETTEENTRY *p) {
  (void)c;
  (void)d;
  (void)f;
  (void)p;
  return DDERR(5);
}
static DDRESULT API palette_set(DD *c, DWORD flags, DWORD first, DWORD count,
                                PALETTEENTRY *in) {
  GUARD;
  if (flags || !in || first > 256 || count > 256 - first)
    return DDERR_INVALIDPARAMS;
  struct dd_palette *p = c->owner;
  if (p->base.provider_busy)
    return DDERR_SURFACEBUSY;
  dd_provider_forget(&p->base);
  w32_copy(p->colors + first, in, count * 4);
  dd_palette_update(p, first, count);
  return 0;
}
const void *const dd_palette_vt[] = {dd_query,     dd_add,      dd_release,
                                     palette_caps, palette_get, palette_init,
                                     palette_set};
DDRESULT dd_create_palette(DD *c, DWORD flags, PALETTEENTRY *entries, DD **out,
                           void *outer) {
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  if (outer)
    return (DDRESULT)0x80040110u;
  if (!entries || !(flags & DDPCAPS_8BIT) ||
      (flags & ~(4u | 0x10u | 0x20u | 0x40u | 0x80u)))
    return DDERR_INVALIDPARAMS;
  struct dd_palette *p = dd_alloc(sizeof(*p));
  if (!p)
    return DDERR_OUTOFMEMORY;
  DWORD gen = 1;
  const void *const *vt = dd_palette_vt;
  dd_init(&p->base, 3, sizeof(*p), &gen, &vt, 1);
  if (c->generation >= 4) {
    p->parent = c;
    dd_add(c);
  }
  p->flags = flags;
  w32_copy(p->colors, entries, 1024);
  *out = &p->base.interfaces[0];
  return 0;
}
DDRESULT dd_clip_rects(struct dd_clipper *c, RECT *out, DWORD *count) {
  if (!c || !count)
    return DDERR_NOCLIPLIST;
  if (c->hwnd)
    return dd_backend->clip ? dd_backend->clip(c->hwnd, out, count)
                            : DDERR_NOCLIPLIST;
  if (!c->rects)
    return DDERR_NOCLIPLIST;
  if (!out) {
    *count = c->count;
    return 0;
  }
  if (*count < c->count) {
    *count = c->count;
    return DDERR_MOREDATA;
  }
  w32_copy(out, c->rects, c->count * sizeof(RECT));
  *count = c->count;
  return 0;
}
static DDRESULT API clip_list(DD *c, RECT *limit, RGNDATA *out, DWORD *bytes) {
  GUARD;
  if (!bytes)
    return DDERR_INVALIDPARAMS;
  /* fx-wormsflick: the 16 KiB list from the heap (the toolchain's 4 KiB
   * frame limit), as Blt's since fx-gamesquit. */
  RECT *rects = dd_alloc(DD_MAX_RECTS * sizeof(RECT));
  if (!rects)
    return DDERR_OUTOFMEMORY;
  DWORD n = DD_MAX_RECTS;
  DDRESULT r = dd_clip_rects(c->owner, rects, &n);
  if (r) {
    dd_free(rects);
    return r;
  }
  DWORD used = 0;
  RECT bounds = {0};
  for (DWORD i = 0; i < n; i++) {
    RECT v = rects[i];
    if (limit) {
      if (v.left < limit->left)
        v.left = limit->left;
      if (v.top < limit->top)
        v.top = limit->top;
      if (v.right > limit->right)
        v.right = limit->right;
      if (v.bottom > limit->bottom)
        v.bottom = limit->bottom;
    }
    if (v.right <= v.left || v.bottom <= v.top)
      continue;
    if (!used)
      bounds = v;
    else {
      if (v.left < bounds.left)
        bounds.left = v.left;
      if (v.top < bounds.top)
        bounds.top = v.top;
      if (v.right > bounds.right)
        bounds.right = v.right;
      if (v.bottom > bounds.bottom)
        bounds.bottom = v.bottom;
    }
    rects[used++] = v;
  }
  DWORD need = sizeof(RGNDATAHEADER) + used * sizeof(RECT), capacity = *bytes;
  *bytes = need;
  if (!out || capacity < need) {
    dd_free(rects);
    return out ? DDERR_MOREDATA : 0;
  }
  out->rdh = (RGNDATAHEADER){32, 1, used, used * sizeof(RECT), bounds};
  w32_copy(out->Buffer, rects, used * sizeof(RECT));
  dd_free(rects);
  return 0;
}
static DDRESULT API clip_hwnd(DD *c, uintptr_t *out) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = ((struct dd_clipper *)c->owner)->hwnd;
  return 0;
}
static DDRESULT API clip_init(DD *c, DD *d, DWORD flags) {
  GUARD;
  (void)d;
  struct dd_clipper *p = c->owner;
  if (flags)
    return DDERR_INVALIDPARAMS;
  if (p->initialized)
    return DDERR(5);
  p->initialized = 1;
  return 0;
}
static DDRESULT API clip_changed(DD *c, BOOL *out) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  struct dd_clipper *p = c->owner;
  *out = p->changed || p->hwnd;
  p->changed = 0;
  return 0;
}
static DDRESULT API clip_set(DD *c, RGNDATA *in, DWORD flags) {
  GUARD;
  struct dd_clipper *p = c->owner;
  if (p->base.provider_busy)
    return DDERR_SURFACEBUSY;
  if (flags)
    return DDERR_INVALIDPARAMS;
  if (p->hwnd)
    return DDERR_CLIPPERISUSINGHWND;
  RECT *replacement = 0;
  DWORD n = 0;
  if (in) {
    n = in->rdh.nCount;
    if (in->rdh.dwSize != 32 || in->rdh.iType != 1 || n > DD_MAX_RECTS ||
        in->rdh.nRgnSize != n * sizeof(RECT))
      return DDERR_INVALIDPARAMS;
    replacement = dd_alloc(n * sizeof(RECT) + 1);
    if (!replacement)
      return DDERR_OUTOFMEMORY;
    w32_copy(replacement, in->Buffer, n * sizeof(RECT));
    for (DWORD i = 0; i < n; i++)
      if (replacement[i].left > replacement[i].right ||
          replacement[i].top > replacement[i].bottom) {
        dd_free(replacement);
        return DDERR_INVALIDRECT;
      }
  }
  dd_provider_forget(&p->base);
  dd_free(p->rects);
  p->rects = replacement;
  p->count = n;
  p->changed = 1;
  return 0;
}
static DDRESULT API clip_set_hwnd(DD *c, DWORD flags, uintptr_t hwnd) {
  GUARD;
  if (flags)
    return DDERR_INVALIDPARAMS;
  struct dd_clipper *p = c->owner;
  if (p->base.provider_busy)
    return DDERR_SURFACEBUSY;
  if (hwnd) {
    DWORD count = 0;
    DDRESULT r =
        dd_backend->clip ? dd_backend->clip(hwnd, 0, &count) : DDERR_NOCLIPLIST;
    if (r)
      return r;
  }
  dd_provider_forget(&p->base);
  p->hwnd = hwnd;
  p->changed = 1;
  return 0;
}
const void *const dd_clipper_vt[] = {dd_query,     dd_add,    dd_release,
                                     clip_list,    clip_hwnd, clip_init,
                                     clip_changed, clip_set,  clip_set_hwnd};
static DDRESULT create_clipper(DWORD flags, DD **out, void *outer) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  if (flags)
    return DDERR_INVALIDPARAMS;
  if (outer)
    return (DDRESULT)0x80040110u;
  struct dd_clipper *p = dd_alloc(sizeof(*p));
  if (!p)
    return DDERR_OUTOFMEMORY;
  DWORD gen = 1;
  const void *const *vt = dd_clipper_vt;
  dd_init(&p->base, 4, sizeof(*p), &gen, &vt, 1);
  p->initialized = 1;
  *out = &p->base.interfaces[0];
  return 0;
}
/* fx-wormsdd: in a proven Direct3D process without authored objects the
 * clipper is Wine's, as the DirectDraw objects created then (direct3d.c):
 * clippers attach to any object's surfaces, and Wine's surfaces accept only
 * Wine's clippers. IDirectDraw::CreateClipper of an authored object (only
 * reachable while that object lives, so never beside Wine's objects) and of
 * a forwarder (Wine's own CreateClipper) are the same function, as in Wine. */
DDRESULT API DirectDrawCreateClipper(DWORD flags, DD **out, void *outer) {
  return create_clipper(flags, out, outer);
}
DDRESULT dd_create_clipper(DD *c, DWORD flags, DD **out, void *outer) {
  (void)c;
  return create_clipper(flags, out, outer);
}
