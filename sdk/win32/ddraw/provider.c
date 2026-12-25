/* Shared private resource views. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

static struct dd_provider_view *find(struct dd_device *d, struct dd_object *o) {
  for (struct dd_provider_view *v = d->provider_views; v; v = v->next)
    if (v->object == o)
      return v;
  return 0;
}
static BOOL valid(const struct dd_provider_ops *ops) {
  return ops && ops->version == DD_PROVIDER_VERSION && ops->size == sizeof(*ops) &&
      ops->open && ops->release && ops->display && ops->surface && ops->palette &&
      ops->clipper && ops->transfer && ops->attach && ops->bind && ops->query && ops->activate && ops->keys && ops->bound_texture &&
      ops->drawable && ops->flip && ops->window;
}
static int32_t API account(void *context, uint32_t kind, uint64_t bytes, uint32_t reserve) {
  GUARD;
  struct dd_device *d = context;
  if (kind != DD_PROVIDER_VIDEO && kind != DD_PROVIDER_SYSMEM)
    return DDERR_INVALIDPARAMS;
  if (reserve) {
    if (!dd_storage_reserve(bytes)) return DDERR_OUTOFVIDEOMEMORY;
    d->provider_bytes[kind - 1] += bytes;
    uint64_t used = d->provider_bytes[0] + d->provider_bytes[1];
    if (used > d->provider_peak) d->provider_peak = used;
  } else {
    if (bytes > d->provider_bytes[kind - 1]) return DDERR_INVALIDPARAMS;
    d->provider_bytes[kind - 1] -= bytes;
    dd_storage_return(bytes);
  }
  return 0;
}
static struct dd_provider_display display(struct dd_device *d) {
  return (struct dd_provider_display){d->hwnd, d->coop, d->mode.width,
      d->mode.height, d->mode.bpp, d->generation, d->lease.generation, d->lease.token, d->lease.active};
}
static BOOL same_display(struct dd_provider_display a, struct dd_provider_display b) {
  return a.window == b.window && a.cooperative == b.cooperative && a.width == b.width &&
      a.height == b.height && a.bits == b.bits && a.generation == b.generation &&
      a.lease_generation == b.lease_generation && a.lease_token == b.lease_token && a.active == b.active;
}
/* Staged operations own their public references while the lock is absent.
 * Busy marks prevent replacing memory or metadata passed to the provider. */
static DWORD begin(struct dd_device *d, struct dd_object *o) {
  __atomic_add_fetch(&d->provider_busy, 1, __ATOMIC_SEQ_CST);
  dd_add(&d->base.interfaces[0]);
  if (o) {
    o->provider_busy++;
    dd_add(&o->interfaces[0]);
  }
  return dd_suspend();
}
static void end(struct dd_device *d, struct dd_object *o, DWORD depth) {
  dd_resume(depth);
  if (o)
    o->provider_busy--;
  if (!__atomic_sub_fetch(&d->provider_busy, 1, __ATOMIC_SEQ_CST) &&
      __atomic_load_n(&d->provider_waiters, __ATOMIC_SEQ_CST)) {
    const struct w32_services *services = w32_get_services();
    services->wake_word(services->opaque, &d->provider_busy);
  }
  if (o)
    dd_release(&o->interfaces[0]);
  dd_release(&d->base.interfaces[0]);
}
/* fx-d3dctx: the provider choice of the process, recorded where fx-d3dquery
 * round 2 (9fefc6aa5) moved it: the first open of a root's private Wine
 * provider. Before, Wine's DirectDraw recorded it once per process when the
 * QueryInterface handover created its object (platform patch, main.c
 * ddraw_ciuki_authored: "direct3d:wined3d-gl" or
 * "direct3d:authored-fallback-gl-refused"); that path no longer runs for a
 * public authored root, so a Direct3D 3-7 process's log said nothing about
 * which provider it got (acc-d3dsav-d3d7 waited for the record). Here:
 * accepted, WineD3D on the GL provider; refused (ciuki_provider_open's
 * DDERR_UNSUPPORTED: the GL provider refused WineD3D, its NO3D root is
 * released), the authored Direct3D without a HAL; no provider (wineddraw.dll
 * or its entry missing, or a table of another version), the same fallback.
 * Busy, lost or out-of-memory opens are retried and decide nothing. The
 * first decision of the process is recorded, and again each later one that
 * differs from the last recorded (another root, or the same root on another
 * display), at most DD_PROVIDER_CHOICE_RECORDS lines per process. The low
 * byte is the last recorded choice, the rest the count; the DD lock is held. */
#define DD_PROVIDER_CHOICE_RECORDS 8u
DWORD dd_provider_choice;
static void choice_record(DWORD choice) {
  static const char *const names[4] = {0, "direct3d:wined3d-gl", "direct3d:authored-fallback-gl-refused",
                                       "direct3d:authored-fallback-no-provider"};
  DWORD last = dd_provider_choice & 0xffu, count = dd_provider_choice >> 8;
  if (choice == last || count >= DD_PROVIDER_CHOICE_RECORDS)
    return;
  dd_provider_choice = (count + 1) << 8 | choice;
  w32_diag("load", "ddraw.dll", names[choice]);
}
DDRESULT dd_provider_open(struct dd_device *d) {
  if (d->provider_busy)
    return DDERR_SURFACEBUSY;
  if (d->com_pending)
    return DDERR(228);
  const struct dd_provider_display snapshot = display(d);
  const BOOL existing = d->provider_root != 0;
  if (existing && same_display(snapshot, d->provider_display))
    return 0;
  /* A refusal is final for the display and driver it was made for: the
   * capability context, the no-3D wined3d and the resident handoff below are
   * not repeated on every EnumDevices/FindDevice/CreateDevice. */
  if (!existing && d->provider_refused && d->provider_refused_driver == d->driver &&
      same_display(snapshot, d->provider_refused_display))
    return DDERR_UNSUPPORTED;
  /* The provider's context may reuse the 2D heap as soon as OPEN runs.
   * Import current resident contents before that handoff, under DD's lock. */
  for (struct dd_surface *s=d->surfaces;s;s=s->next) if (s->resident_id) {
    DDRESULT e=dd_resident_read(s);
    if (e<0) return e;
    dd_resident_forget(s);
  }
  const uintptr_t driver = d->driver;
  const DWORD modern = d->d3d_mask == 8u;
  void *root = d->provider_root;
  const struct dd_provider_ops *ops = d->provider_ops;
  DWORD depth = begin(d, 0);
  DDRESULT r = 0;
  BOOL refused = 0, absent = 0;
  if (!existing) {
    dd_provider_get_ops get = dd_wine_proc("ciuki_ddraw_provider");
    ops = get ? get(DD_PROVIDER_VERSION, sizeof(*ops)) : 0;
    const struct dd_provider_budget budget = {d, account};
    absent = !valid(ops);
    r = absent ? DDERR_UNSUPPORTED : ops->open(driver, modern, &budget, &root);
    refused = r == DDERR_UNSUPPORTED;
  }
  if (r >= 0 && !root)
    r = DDERR_OUTOFMEMORY;
  if (r >= 0)
    r = ops->display(root, &snapshot);
  dd_resume(depth);
  /* Root state must not be replayed from an obsolete snapshot. */
  struct dd_provider_display now = display(d);
  if (r >= 0 && (!same_display(now, snapshot) || d->driver != driver || d->com_pending))
    r = DDERR_SURFACEBUSY;
  if (r < 0 && root && !existing) {
    dd_suspend();
    ops->release(root);
    dd_resume(depth);
    root = 0;
  }
  if (r >= 0) {
    d->provider_ops = ops;
    d->provider_root = root;
    d->provider_display = snapshot;
    d->provider_refused = 0;
  } else if (refused) {
    /* Only the provider's refusal (or no provider at all) is remembered;
     * a busy, lost or out-of-memory open is retried by the next call. */
    d->provider_refused = 1;
    d->provider_refused_driver = driver;
    d->provider_refused_display = snapshot;
  }
  if (!existing && (r >= 0 || refused))
    choice_record(r >= 0 ? 1u : absent ? 3u : 2u); /* fx-d3dctx */
  /* end expects the lock to still be suspended. */
  dd_suspend();
  end(d, 0, depth);
  return r < 0 ? r : DD_OK;
}
static DDRESULT create(struct dd_device *d, struct dd_object *o, void **out) {
  const struct dd_provider_ops *ops = d->provider_ops;
  if (o->kind == DD_PROVIDER_SURFACE) {
    struct dd_surface *s = (void *)o;
    DDPF pf;
    if (s->format.size) pf = s->format;
    else dd_pixel_format(&s->dib, &pf);
    struct dd_provider_surface desc = {s->dib.width, s->dib.height, s->caps,
        pf.flags, pf.bits, pf.red, pf.green, pf.blue, pf.alpha, s->created_generation};
    return ops->surface(d->provider_root, &desc, out);
  }
  if (o->kind == DD_PROVIDER_PALETTE) {
    struct dd_palette *p = (void *)o;
    struct dd_provider_palette desc = {.flags = p->flags};
    w32_copy(desc.entries, p->colors, sizeof(desc.entries));
    return ops->palette(d->provider_root, &desc, out);
  }
  struct dd_clipper *c = (void *)o;
  struct dd_provider_clipper desc = {c->hwnd, c->count, (const int32_t *)c->rects};
  return ops->clipper(d->provider_root, &desc, out);
}
static DDRESULT upload(struct dd_device *d, struct dd_surface *s, void *view) {
  return d->provider_ops->transfer(view, DD_PROVIDER_UPLOAD, s->dib.bits,
      s->dib.pitch, s->dib.width * (s->dib.bpp / 8), s->dib.height);
}
/* Metadata is authoritative on the public objects. Dependency snapshots stay
 * pinned/busy through the bind; a callback cannot free or mutate their storage. */
static DDRESULT metadata(struct dd_device *d, struct dd_surface *s, void *view) {
  struct dd_object *deps[5];
  void *private[5] = {0};
  DWORD count = 2;
  deps[0] = s->palette ? &s->palette->base : 0;
  deps[1] = s->clipper ? &s->clipper->base : 0;
  if (s->depth) deps[count++] = &s->depth->base;
  s->base.provider_busy++;
  dd_add(&s->base.interfaces[0]);
  for (DWORD i = 0; i < count; i++)
    if (deps[i])
      dd_add(&deps[i]->interfaces[0]);
  DDRESULT r = 0;
  DWORD prepared = 0;
  for (; prepared < count; prepared++) {
    if (!deps[prepared])
      continue;
    r = dd_provider_view(d, &deps[prepared]->interfaces[0], &private[prepared]);
    if (r < 0)
      break;
    deps[prepared]->provider_busy++;
  }
  if (r >= 0) {
    DWORD depth = begin(d, &s->base);
    r = s->dib.bpp == 8 ? d->provider_ops->bind(view, DD_PROVIDER_PALETTE, private[0]) : 0;
    if (r >= 0)
      r = d->provider_ops->bind(view, DD_PROVIDER_CLIPPER, private[1]);
    for (DWORD i = 2; r >= 0 && i < count; i++)
      r = d->provider_ops->attach(view, private[i], 1);
    if (r >= 0 && count == 2)
      r = d->provider_ops->attach(view, 0, 0);
    if (r >= 0) {
      uint32_t ranges[4] = {s->dest_key.low,s->dest_key.high,s->source_key.low,s->source_key.high};
      r = d->provider_ops->keys(view,s->keys,ranges);
    }
    end(d, &s->base, depth);
  }
  for (DWORD i = 0; i < count; i++)
    if (deps[i]) {
      if (i < prepared)
        deps[i]->provider_busy--;
      dd_release(&deps[i]->interfaces[0]);
    }
  s->base.provider_busy--;
  dd_release(&s->base.interfaces[0]);
  return r;
}
static void rollback(struct dd_device *d, uint64_t checkpoint) {
  for (;;) {
    struct dd_provider_view **slot = &d->provider_views;
    while (*slot && (*slot)->serial <= checkpoint)
      slot = &(*slot)->next;
    struct dd_provider_view *v = *slot;
    if (!v)
      return;
    *slot = v->next;
    DWORD depth = begin(d, 0);
    d->provider_ops->release(v->private);
    end(d, 0, depth);
    dd_free(v);
  }
}
DDRESULT dd_provider_view(struct dd_device *d, DD *c, void **out) {
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  if (!dd_interface_is(c, 2) && !dd_interface_is(c, 3) && !dd_interface_is(c, 4))
    return DDERR_INVALIDPARAMS;
  struct dd_object *o = c->owner;
  if (d->provider_busy || o->provider_busy)
    return DDERR_SURFACEBUSY;
  struct dd_surface *s = o->kind == 2 ? (void *)o : 0;
  if (s) {
    if (s->device != d || s->orphan)
      return DDERR_INVALIDPARAMS;
    if (s->lost)
      return DDERR_SURFACELOST;
    if (s->locked || s->dc || s->busy)
      return DDERR_SURFACEBUSY;
  }
  DDRESULT r = dd_provider_open(d);
  if (r < 0)
    return r;
  struct dd_provider_view *v = find(d, o);
  if (v) {
    if (s && v->cpu_newer) {
      DWORD depth = begin(d, o);
      r = upload(d, s, v->private);
      end(d, o, depth);
      if (r < 0)
        return r;
      v->cpu_newer = 0;
    }
    if (s && (r = metadata(d, s, v->private)) < 0)
      return r;
    *out = v->private; /* borrowed; the public object owns the cached view */
    return 0;
  }
  v = dd_alloc(sizeof(*v));
  if (!v)
    return DDERR_OUTOFMEMORY;
  void *view = 0;
  dd_add(&o->interfaces[0]); /* staging pin, through metadata and publication */
  DWORD depth = begin(d, o);
  r = create(d, o, &view);
  if (r >= 0 && !view)
    r = DDERR_OUTOFMEMORY;
  if (r >= 0 && s)
    r = upload(d, s, view);
  if (r < 0 && view)
    d->provider_ops->release(view);
  end(d, o, depth);
  if (r >= 0 && s && s->lost) {
    r = DDERR_SURFACELOST;
    depth = begin(d, o);
    d->provider_ops->release(view);
    end(d, o, depth);
  }
  /* Dependencies may recursively stage their own views. Roll all of those
   * back too if binding this new surface fails. */
  uint64_t checkpoint = d->provider_serial;
  if (r >= 0 && s) {
    r = metadata(d, s, view);
    if (r < 0) {
      rollback(d, checkpoint);
      depth = begin(d, o);
      d->provider_ops->release(view);
      end(d, o, depth);
    }
  }
  if (r >= 0) {
    v->object = o;
    v->private = view;
    v->serial = ++d->provider_serial;
    v->next = d->provider_views;
    d->provider_views = v;
    *out = view;
  } else
    dd_free(v);
  dd_release(&o->interfaces[0]);
  return r < 0 ? r : DD_OK;
}
DDRESULT dd_provider_read(struct dd_surface *s) {
  struct dd_device *d = s->device;
  struct dd_provider_view *v = find(d, &s->base);
  if (!v || !v->provider_newer)
    return 0;
  if (d->provider_busy || s->base.provider_busy || s->locked || s->dc || s->busy)
    return DDERR_SURFACEBUSY;
  /* Do not expose partially downloaded contents after a transfer failure. */
  DWORD bytes = s->dib.pitch * s->dib.height;
  if (!dd_storage_reserve(bytes))
    return DDERR_OUTOFVIDEOMEMORY;
  void *staging = dd_alloc(bytes);
  if (!staging) {
    dd_storage_return(bytes);
    return DDERR_OUTOFMEMORY;
  }
  w32_copy(staging, s->dib.bits, bytes);
  DWORD depth = begin(d, &s->base);
  DDRESULT r = d->provider_ops->transfer(v->private, DD_PROVIDER_DOWNLOAD, staging,
      s->dib.pitch, s->dib.width * (s->dib.bpp / 8), s->dib.height);
  dd_resume(depth);
  if (r >= 0 && s->lost)
    r = DDERR_SURFACELOST;
  if (r >= 0) {
    w32_copy(s->dib.bits, staging, bytes);
    v->provider_newer = 0;
  }
  dd_free(staging);
  dd_storage_return(bytes);
  dd_suspend();
  end(d, &s->base, depth);
  return r;
}
void dd_provider_written(struct dd_surface *s) {
  struct dd_provider_view *v = find(s->device, &s->base);
  if (v) {
    /* A flip chain's front-plane draw remains private until Flip; the
     * pacing worker must not download/present it as an authored 2D frame. */
    if (!(s->caps & DDSCAPS_FLIP)) dd_damage(s, 0);
    s->uniqueness++;
    v->provider_newer = 1;
    v->cpu_newer = 0;
  }
}
DDRESULT dd_provider_drawable(struct dd_surface *target) {
  struct dd_device *d = target->device;
  struct dd_surface *front = d->primary;
  if (!front || front->count != 1 || !(d->coop & DDSCL_EXCLUSIVE) || d->windowed_shim ||
      (target != front && target != front->attached[0])) return 0;
  struct dd_surface *back = front->attached[0];
  void *f = 0, *b = 0;
  DDRESULT r = dd_provider_view(d,&front->base.interfaces[0],&f);
  if (r < 0) return r;
  if ((r = dd_provider_view(d,&back->base.interfaces[0],&b)) < 0) return r;
  dd_add(&back->base.interfaces[0]); back->base.provider_busy++;
  DWORD depth = begin(d,&front->base);
  r = d->provider_ops->drawable(d->provider_root,f,b);
  end(d,&front->base,depth);
  back->base.provider_busy--; dd_release(&back->base.interfaces[0]);
  /* Nonmatching storage retains the ordinary rendering route. Flip will
   * decline the GPU shortcut and keep the authored CPU implementation. */
  return r < 0 ? r : 0;
}
/* fx-d3dsav2d: a normal-level present of the primary (busy) is waited for
 * with the call's wait flag, DDERR_WASSTILLDRAWING without it, as the
 * authored path's dd_surface_ready (internal.h dd_surface_idle). It answered
 * DDERR_SURFACEBUSY whatever the flags. */
static DDRESULT ready(struct dd_surface *s, DWORD flags, DWORD wait_flag) {
  return dd_surface_idle(s, flags, wait_flag);
}
DDRESULT dd_provider_flip(struct dd_surface *front, DD *target, DWORD flags, DWORD interval) {
  struct dd_device *d = front->device;
  if (!d->provider_root || d->primary != front || front->count != 1 ||
      !(front->caps & DDSCAPS_FLIP) || !(d->coop & DDSCL_EXCLUSIVE) || d->windowed_shim)
    return 1; /* not an eligible private two-plane chain */
  struct dd_surface *back = front->attached[0];
  if (target && target->owner != back) return DDERR_INVALIDPARAMS;
  if (front->dib.pitch != back->dib.pitch || front->dib.size != back->dib.size ||
      front->dib.bpp != back->dib.bpp || front->dib.masks[0] != back->dib.masks[0] ||
      front->dib.masks[1] != back->dib.masks[1] || front->dib.masks[2] != back->dib.masks[2])
    return DDERR_INVALIDCAPS;
  DDRESULT r = ready(front, flags, DDFLIP_WAIT);
  if (r < 0 || (r = ready(back, flags, DDFLIP_WAIT)) < 0) return r;
  uint64_t now = dd_backend->clock_ns();
  BOOL wait = !!(flags & DDFLIP_WAIT);
  if (!(flags & DDFLIP_NOVSYNC) && now < d->next_frame) {
    if (!wait) return DDERR_WASSTILLDRAWING;
    dd_backend->wait_ns(d->next_frame);
    if ((r = ready(front, flags, DDFLIP_WAIT)) < 0 || (r = ready(back, flags, DDFLIP_WAIT)) < 0) return r;
  }
  if ((r = dd_provider_open(d)) < 0 || (r = dd_provider_drawable(back)) < 0) return r;
  struct dd_provider_view *f = find(d,&front->base), *b = find(d,&back->base);
  if (!f || !b) return 1;
  if (d->gamma_pending && dd_backend->gamma) {
    if ((r = dd_backend->gamma(&d->lease,&front->gamma)) < 0) return r;
    d->gamma_pending = 0;
  }
  dd_add(&front->base.interfaces[0]); /* retain through the locked commit */
  dd_add(&back->base.interfaces[0]); back->base.provider_busy++;
  DWORD depth = begin(d,&front->base);
  r = d->provider_ops->flip(d->provider_root,f->private,b->private,flags & DDFLIP_NOVSYNC ? 0 : interval);
  end(d,&front->base,depth);
  back->base.provider_busy--;
  if (r) {
    dd_release(&back->base.interfaces[0]); dd_release(&front->base.interfaces[0]);
    return r;
  }
  void *allocation = front->allocation; front->allocation = back->allocation; back->allocation = allocation;
  uint8_t *pixels = front->dib.bits; front->dib.bits = back->dib.bits; back->dib.bits = pixels;
  DWORD bytes = front->allocation_bytes; front->allocation_bytes = back->allocation_bytes; back->allocation_bytes = bytes;
  DWORD newer = f->provider_newer; f->provider_newer = b->provider_newer; b->provider_newer = newer;
  newer = f->cpu_newer; f->cpu_newer = b->cpu_newer; b->cpu_newer = newer;
  front->uniqueness++; back->uniqueness++;
  d->stats.flips++; d->stats.flip_overrides += !!target; d->stats.frames++;
  d->dirty = d->damage_any = d->damage_whole = 0;
  d->next_frame = dd_slot_after(dd_backend->clock_ns(),interval);
  dd_release(&back->base.interfaces[0]); dd_release(&front->base.interfaces[0]);
  return 0;
}
DDRESULT dd_provider_window(struct dd_surface *dest, const RECT *dr, struct dd_surface *source, const RECT *sr, DWORD flags) {
  struct dd_device *d = dest->device;
  if (!source || source->device != d || !d->provider_root || d->primary != dest ||
      (d->coop & DDSCL_EXCLUSIVE) || !dest->clipper || !dest->clipper->hwnd ||
      (flags & ~(DDBLT_WAIT | DDBLT_DONOTWAIT))) return 1;
  struct dd_provider_view *view = find(d,&source->base);
  if (!view) return 1;
  DDRESULT r = ready(dest, flags, DDBLT_WAIT);
  if (r < 0 || (r = ready(source, flags, DDBLT_WAIT)) < 0) return r;
  if ((r = dd_provider_open(d)) < 0) return r;
  void *private = 0;
  if ((r = dd_provider_view(d,&source->base.interfaces[0],&private)) < 0) return r;
  RECT full = {0,0,source->dib.width,source->dib.height};
  RECT area = dr ? *dr : (RECT){0,0,dest->dib.width,dest->dib.height};
  if (sr) full = *sr;
  dd_add(&dest->base.interfaces[0]); dest->base.provider_busy++;
  dd_add(&source->base.interfaces[0]);
  DWORD depth = begin(d,&source->base);
  r = d->provider_ops->window(d->provider_root,private,dest->clipper->hwnd,(const int32_t *)&area,(const int32_t *)&full);
  end(d,&source->base,depth);
  dest->base.provider_busy--;
  if (!r) d->dirty = d->damage_any = d->damage_whole = 0;
  dd_release(&dest->base.interfaces[0]); dd_release(&source->base.interfaces[0]);
  return r;
}
void dd_provider_modified(struct dd_surface *s) {
  struct dd_provider_view *v = find(s->device, &s->base);
  if (v) {
    v->cpu_newer = 1;
    v->provider_newer = 0;
  }
}
void dd_provider_forget(struct dd_object *o) {
  /* Unlink before calling Wine, including a cross-root palette/clipper. */
  for (;;) {
    struct dd_device *d;
    struct dd_provider_view **slot = 0;
    for (d = dd_devices; d; d = d->next) {
      slot = &d->provider_views;
      while (*slot && (*slot)->object != o)
        slot = &(*slot)->next;
      if (*slot)
        break;
    }
    if (!d)
      return;
    struct dd_provider_view *v = *slot;
    *slot = v->next;
    void *private = v->private;
    dd_free(v);
    DWORD depth = begin(d, 0);
    d->provider_ops->release(private);
    end(d, 0, depth);
    /* The final temporary reference may have destroyed D. Search again
     * under the lock instead of retaining its next pointer across Wine. */
  }
}
void dd_provider_close(struct dd_device *d) {
  const struct dd_provider_ops *ops = d->provider_ops;
  void *root = d->provider_root;
  struct dd_provider_view *views = d->provider_views;
  d->provider_views = 0;
  d->provider_root = 0;
  d->provider_ops = 0;
  while (views) {
    struct dd_provider_view *next = views->next;
    void *private = views->private;
    dd_free(views);
    DWORD depth = dd_suspend();
    ops->release(private);
    dd_resume(depth);
    views = next;
  }
  if (root) {
    DWORD depth = dd_suspend();
    ops->release(root);
    dd_resume(depth);
  }
}
void dd_provider_settle(struct dd_device *d) {
  dd_add(&d->base.interfaces[0]);
  __atomic_add_fetch(&d->provider_waiters, 1, __ATOMIC_SEQ_CST);
  DWORD busy;
  while (!w32_exit_takeover() && (busy = __atomic_load_n(&d->provider_busy, __ATOMIC_SEQ_CST))) {
    DWORD depth = dd_suspend();
    const struct w32_services *services = w32_get_services();
    services->wait_word(services->opaque, &d->provider_busy, busy);
    dd_resume(depth);
  }
  __atomic_sub_fetch(&d->provider_waiters, 1, __ATOMIC_SEQ_CST);
  dd_release(&d->base.interfaces[0]);
}
