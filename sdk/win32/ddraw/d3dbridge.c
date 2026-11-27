/* Public Direct3D identities over private Wine resources.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
typedef uint16_t WORD;
#ifndef W32_HOST_MODEL
int _fltused = 1; /* Microsoft COFF marker for the D3D float-argument slots. */
#endif
#ifndef DD_WINE_API
#define DD_WINE_API API
#endif
#define BRIDGE_CHILD 6u
#define BRIDGE_STAGES 8u /* Wine WINED3D_MAX_FFP_TEXTURES, D3D7 texture stages. */
#define BRIDGE_NOINTERFACE ((DDRESULT)0x80004002u)
#define BRIDGE_NOAGGREGATION ((DDRESULT)0x80040110u)
#define SLOT(w, n) ((*(const void *const *const *)(w))[n])
struct dd_bridge_block {
  struct dd_bridge_block *next;
  DWORD handle, mask;
  DD *textures[BRIDGE_STAGES];
};
struct dd_bridge_edge {
  struct dd_bridge_edge *next;
  DWORD group;
  uintptr_t key;
  DD *object;
};
struct dd_bridge_handle {
  struct dd_bridge_handle *next;
  DWORD handle;
  DD *object; /* weak: removed by dd_bridge_forget before storage retirement */
};
struct dd_d3d_child {
  struct dd_object base;
  struct dd_d3d_child *next;
  struct dd_device *root;
  void *identity, *private[4];
  DWORD first, mask, canonical;
  DD *outer; /* Weak public surface outer unknown of a legacy D3D1 device. */
  DD *target, *textures[BRIDGE_STAGES];
  struct dd_bridge_edge *edges;
  struct dd_bridge_handle *handles;
  struct dd_bridge_block *blocks, *recording;
};
struct dd_bridge_work {
  struct dd_bridge_work *next;
  DD *object;
};
struct dd_bridge_call {
  struct dd_device *root;
  struct dd_d3d_child *child, *render;
  struct dd_bridge_work *work;
  DD *self;
  void *private, *aliases[12];
  DD *pins[12];
  DWORD count, depth, active, pinned;
};
/* Generated catalogue/signatures below are internal and follow Wine d3d.h. */
static const DDGUID bridge_iids[20];
static const void *const *const bridge_tables[20];
static DWORD bridge_first(DWORD index) {
  return index < 4 ? 0 : index == 4 ? 4 : index < 8 ? 5 : index < 10 ? 8 :
      index < 13 ? 10 : index == 13 ? 13 : index < 18 ? 14 : 18;
}
static DWORD bridge_last(DWORD first) {
  return first == 0 ? 3 : first == 4 ? 4 : first == 5 ? 7 : first == 8 ? 9 :
      first == 10 ? 12 : first == 13 ? 13 : first == 14 ? 17 : 19;
}
static BOOL bridge_interface(DD *c, DWORD index) {
  return c && index < 20 && c->vt == bridge_tables[index];
}
static struct dd_device *bridge_root(DD *c, DWORD index) {
  if (index < 4)
    return c->owner;
  if (index == 8 || index == 9)
    return ((struct dd_surface *)c->owner)->device;
  return ((struct dd_d3d_child *)c->owner)->root;
}
static void bridge_activity_end(struct dd_device *d);
static void bridge_private_release(struct dd_device *d, void *p) {
  if (p) {
    __atomic_add_fetch(&d->provider_busy,1,__ATOMIC_SEQ_CST);
    DWORD depth = dd_suspend();
    d->provider_ops->release(p);
    dd_resume(depth);
    bridge_activity_end(d);
  }
}
static void bridge_activity_end(struct dd_device *d) {
  if (!__atomic_sub_fetch(&d->provider_busy,1,__ATOMIC_SEQ_CST) &&
      __atomic_load_n(&d->provider_waiters,__ATOMIC_SEQ_CST)) {
    const struct w32_services *s = w32_get_services();
    s->wake_word(s->opaque,&d->provider_busy);
  }
}
static DDRESULT bridge_private_query(struct dd_device *d, void *p, const DDGUID *iid, void **out) {
  __atomic_add_fetch(&d->provider_busy,1,__ATOMIC_SEQ_CST);
  DWORD depth = dd_suspend();
  DDRESULT r = d->provider_ops->query(p, iid, out);
  dd_resume(depth);
  bridge_activity_end(d);
  return r;
}
static void bridge_private_add(struct dd_device *d, void *p) {
  __atomic_add_fetch(&d->provider_busy,1,__ATOMIC_SEQ_CST);
  DWORD depth = dd_suspend();
  ((DWORD(DD_WINE_API *)(void *))SLOT(p,1))(p);
  dd_resume(depth);
  bridge_activity_end(d);
}
static void bridge_replace(DD **slot, DD *value) {
  if (value)
    dd_add(value);
  DD *old = *slot;
  *slot = value;
  if (old)
    dd_release(old);
}
static void bridge_block_free(struct dd_bridge_block *b) {
  if (!b) return;
  for (DWORD i = 0; i < BRIDGE_STAGES; i++)
    if (b->textures[i]) dd_release(b->textures[i]);
  dd_free(b);
}
static void bridge_snapshot(struct dd_bridge_block *b, DD **textures, DWORD mask) {
  /* Acquire the entire replacement set before releasing any old member. */
  DD *next[BRIDGE_STAGES] = {0};
  for (DWORD i = 0; i < BRIDGE_STAGES; i++)
    if ((mask & (1u << i)) && (next[i] = textures[i])) dd_add(next[i]);
  for (DWORD i = 0; i < BRIDGE_STAGES; i++) {
    DD *old = b->textures[i];
    b->textures[i] = next[i];
    if (old) dd_release(old);
  }
  b->mask = mask;
}
static struct dd_bridge_block *bridge_block(struct dd_d3d_child *o, DWORD handle) {
  for (struct dd_bridge_block *b = o->blocks; b; b = b->next)
    if (b->handle == handle) return b;
  return 0;
}
static struct dd_bridge_edge *bridge_edge_new(DWORD group, uintptr_t key, DD *object) {
  struct dd_bridge_edge *e = dd_alloc(sizeof(*e));
  if (!e) return 0;
  e->group = group; e->key = key; e->object = object;
  if (object) dd_add(object);
  return e;
}
static void bridge_edge_free(struct dd_bridge_edge *e) {
  if (!e) return;
  DD *object = e->object;
  dd_free(e);
  if (object) dd_release(object);
}
static void bridge_edge_commit(struct dd_d3d_child *o, struct dd_bridge_edge *e) {
  struct dd_bridge_edge **slot = &o->edges;
  while (*slot && ((*slot)->group != e->group || (*slot)->key != e->key))
    slot = &(*slot)->next;
  struct dd_bridge_edge *old = *slot;
  e->next = old ? old->next : 0;
  *slot = e;
  bridge_edge_free(old);
}
static void bridge_edge_delete(struct dd_d3d_child *o, DWORD group, uintptr_t key) {
  struct dd_bridge_edge **slot = &o->edges;
  while (*slot && ((*slot)->group != group || (*slot)->key != key)) slot = &(*slot)->next;
  struct dd_bridge_edge *e = *slot;
  if (e) { *slot = e->next; bridge_edge_free(e); }
}
DD *dd_bridge_outer(struct dd_object *o) {
  return o->kind == BRIDGE_CHILD ? ((struct dd_d3d_child *)o)->outer : 0;
}
void dd_bridge_forget(struct dd_object *object) {
  if (object->kind == 2 && ((struct dd_surface *)object)->legacy_device) {
    struct dd_d3d_child *o = ((struct dd_surface *)object)->legacy_device;
    ((struct dd_surface *)object)->legacy_device = 0;
    dd_bridge_forget(&o->base);
    dd_unlink(&o->base);
    dd_bridge_destroy(&o->base);
    dd_free(o);
  }
  for (struct dd_device *d = dd_devices; d; d = d->next)
    for (struct dd_d3d_child *o = d->d3d_children; o; o = o->next) {
      struct dd_bridge_handle **slot = &o->handles;
      while (*slot) {
        struct dd_bridge_handle *h = *slot;
        if (h->object->owner == object) { *slot = h->next; dd_free(h); }
        else slot = &h->next;
      }
    }
}
void dd_bridge_destroy(struct dd_object *base) {
  struct dd_d3d_child *o = (void *)base;
  struct dd_device *d = o->root;
  struct dd_d3d_child **slot = &d->d3d_children;
  while (*slot && *slot != o) slot = &(*slot)->next;
  if (*slot) *slot = o->next;
  /* Drop Wine bindings before retiring their public identities. */
  for (DWORD i = 0; i < 4; i++) bridge_private_release(d, o->private[i]);
  bridge_private_release(d, o->identity);
  while (o->edges) {
    struct dd_bridge_edge *e = o->edges;
    o->edges = e->next; bridge_edge_free(e);
  }
  while (o->handles) {
    struct dd_bridge_handle *h = o->handles;
    o->handles = h->next; dd_free(h);
  }
  bridge_block_free(o->recording);
  while (o->blocks) {
    struct dd_bridge_block *b = o->blocks;
    o->blocks = b->next; bridge_block_free(b);
  }
  for (DWORD i = 0; i < BRIDGE_STAGES; i++)
    if (o->textures[i]) dd_release(o->textures[i]);
  if (!o->outer) {
    if (o->target) dd_release(o->target);
    dd_release(&d->base.interfaces[0]);
  }
}
void dd_bridge_detach(struct dd_device *d) {
  /* Pin every child while removing edges that may point at another child. */
  for (struct dd_d3d_child *o = d->d3d_children; o; o = o->next) o->base.refs++;
  for (struct dd_d3d_child *o = d->d3d_children; o; o = o->next)
    while (o->edges) {
      struct dd_bridge_edge *e = o->edges;
      o->edges = e->next; bridge_edge_free(e);
    }
  while (d->d3d_children) {
    struct dd_d3d_child *o = d->d3d_children;
    if (o->outer) dd_bridge_forget(o->outer->owner);
    else { o->base.refs = 1; dd_release(&o->base.interfaces[0]); }
  }
}
static DDRESULT API bridge_query(DD *c, const DDGUID *iid, void **out) {
  GUARD;
  if (!iid || !out) return DDERR_INVALIDPARAMS;
  *out = 0;
  struct dd_d3d_child *o = c->owner;
  if (o->outer && dd_equal(iid,&dd_unknown_iid)) return dd_query(o->outer,iid,out);
  if (dd_equal(iid, &dd_unknown_iid)) *out = &o->base.interfaces[o->canonical];
  for (DWORD i = o->first; i <= bridge_last(o->first); i++)
    if ((o->mask & (1u << i)) && dd_equal(iid, &bridge_iids[i]))
      *out = &o->base.interfaces[i - o->first];
  if (!*out) return o->outer ? dd_query(o->outer,iid,out) : BRIDGE_NOINTERFACE;
  dd_add(*out);
  return 0;
}
/* Normalize reverse results. Consume Wine's returned reference on every path. */
static DDRESULT bridge_export(struct dd_bridge_call *call, void *value, DWORD index, void **out) {
  struct dd_device *d = call->root;
  *out = 0;
  if (!value) return 0;
  void *identity = 0;
  DDRESULT r = bridge_private_query(d, value, &dd_unknown_iid, &identity);
  if (r < 0 || !identity) {
    bridge_private_release(d, value);
    return r < 0 ? r : BRIDGE_NOINTERFACE;
  }
  if (index < 4) {
    void *root_identity = 0;
    r = bridge_private_query(d, d->provider_root, &dd_unknown_iid, &root_identity);
    if (r >= 0 && root_identity == identity && (d->d3d_mask & (1u << index))) {
      *out = &d->base.interfaces[7 + index]; dd_add(*out);
    } else r = DDERR_INVALIDPARAMS;
    bridge_private_release(d, root_identity);
  } else if (index == 8 || index == 9 || index >= 20) {
    for (struct dd_provider_view *v = d->provider_views; v && !*out; v = v->next) {
      if (v->object->kind != 2) continue;
      void *candidate = 0;
      r = bridge_private_query(d, v->private, &dd_unknown_iid, &candidate);
      if (r >= 0 && candidate == identity) {
        DWORD offset = index == 8 ? 7 : index == 9 ? 8 : index - 20;
        *out = &v->object->interfaces[offset]; dd_add(*out);
      }
      bridge_private_release(d, candidate);
    }
    r = *out ? 0 : DDERR_INVALIDPARAMS;
  } else {
    struct dd_d3d_child *o;
    for (o = d->d3d_children; o; o = o->next)
      if (o->identity == identity) break;
    if (o) {
      if (bridge_first(index) != o->first || !(o->mask & (1u << index))) r = BRIDGE_NOINTERFACE;
      else { *out = &o->base.interfaces[index - o->first]; dd_add(*out); r = 0; }
    } else {
      o = dd_alloc(sizeof(*o));
      if (!o) r = DDERR_OUTOFMEMORY;
      else {
        DWORD first = bridge_first(index), last = bridge_last(first);
        o->first = first; o->canonical = index-first; o->root = d; o->identity = identity; identity = 0;
        o->private[index - first] = value; value = 0;
        o->mask = 1u << index;
        for (DWORD i = first; i <= last; i++) {
          if (i == index) continue;
          void *alias = 0;
          DDRESULT hr = bridge_private_query(d, o->identity, &bridge_iids[i], &alias);
          if (hr >= 0 && alias) { o->private[i-first] = alias; o->mask |= 1u << i; }
          else bridge_private_release(d, alias);
        }
        DWORD generations[4]; const void *const *tables[4];
        for (DWORD i = first; i <= last; i++) {
          generations[i-first] = i; tables[i-first] = bridge_tables[i];
        }
        dd_init(&o->base, BRIDGE_CHILD, sizeof(*o), generations, tables, last-first+1);
        o->next = d->d3d_children; d->d3d_children = o;
        dd_add(&d->base.interfaces[0]);
        *out = &o->base.interfaces[index-first]; r = 0;
      }
    }
  }
  bridge_private_release(d, identity);
  bridge_private_release(d, value);
  return r;
}
/* NextViewport is a borrowed result in Wine; retain its private alias only
 * for normalization, then balance the public export's temporary reference. */
static DDRESULT bridge_export_borrowed(struct dd_bridge_call *call, void *value, DWORD index, void **out) {
  if (value) bridge_private_add(call->root,value);
  DDRESULT r = bridge_export(call,value,index,out);
  if (r >= 0 && *out) dd_release(*out);
  return r;
}
static DDRESULT bridge_background(struct dd_d3d_child *o, DWORD index, void **out, BOOL *valid) {
  if (!valid) return DDERR_INVALIDPARAMS;
  *valid = 0; *out = 0;
  for (struct dd_bridge_edge *e = o->edges; e; e = e->next)
    if (e->group == 1 && e->object) {
      DDRESULT r = dd_query(e->object,&dd_surface_iids[index-20],out);
      if (r >= 0) *valid = 1;
      return r;
    }
  return 0;
}
/* Import an explicitly typed COM parameter. Never inspect foreign layouts. */
static DDRESULT bridge_import(struct dd_bridge_call *call, DD *object, DWORD index, void **out) {
  *out = 0;
  if (!object) return 0;
  struct dd_device *d = call->root;
  void *base = 0;
  DWORD at = call->count;
  if (index >= 20 || index == 8 || index == 9) {
    if (!(dd_interface_is(object, 2) || bridge_interface(object,8) || bridge_interface(object,9)))
      return DDERR_INVALIDPARAMS;
    struct dd_surface *s = object->owner;
    if (s->device != d) return DDERR_INVALIDPARAMS;
    call->pins[call->count++] = object; dd_add(object);
    DDRESULT r = dd_provider_view(d, &s->base.interfaces[0], &base);
    if (r < 0) return r;
  } else if (index < 4) {
    if (!bridge_interface(object, index) || object->owner != d) return DDERR_INVALIDPARAMS;
    call->pins[call->count++] = object; dd_add(object);
    base = d->provider_root;
  } else {
    if (!bridge_interface(object,index)) return DDERR_INVALIDPARAMS;
    struct dd_d3d_child *o = object->owner;
    if (o->root != d || !(o->mask & (1u << index))) return DDERR_INVALIDPARAMS;
    call->pins[call->count++] = object; dd_add(object);
    base = o->private[index-o->first];
  }
  const DDGUID *iid = index >= 20 ? &dd_surface_iids[index-20] : &bridge_iids[index];
  DDRESULT r;
  if (index >= 4 && index < 20 && index != 8 && index != 9) {
    /* A legacy aggregated device delegates QI to its surface outer, which
     * need not expose the device IID. This is already the exact held alias. */
    bridge_private_add(d,base);
    *out = base; r = 0;
  } else r = bridge_private_query(d, base, iid, out);
  call->aliases[at] = *out;
  if (r < 0) return r;
  if (!*out) return BRIDGE_NOINTERFACE;
  return 0;
}
static DDRESULT bridge_work_pin(struct dd_bridge_call *call, DD *object) {
  struct dd_bridge_work *pin = dd_alloc(sizeof(*pin));
  if (!pin) return DDERR_OUTOFMEMORY;
  pin->object = object; dd_add(object);
  pin->next = call->work; call->work = pin;
  return 0;
}
static struct dd_d3d_child *bridge_renderer(struct dd_d3d_child *o) {
  if (o->first == 14) return o;
  if (o->first != 10) return 0;
  for (struct dd_d3d_child *d = o->root->d3d_children; d; d = d->next)
    if (d->first == 14)
      for (struct dd_bridge_edge *e = d->edges; e; e = e->next)
        if (e->group == 3 && e->object && e->object->owner == o) return d;
  return 0;
}
static DDRESULT bridge_prepare_work(struct dd_bridge_call *call) {
  struct dd_d3d_child *o = call->render;
  if (!o) return 0;
  DDRESULT r = bridge_work_pin(call,&o->base.interfaces[o->canonical]);
  if (r < 0) return r;
  struct dd_surface *primary = o->root->primary;
  if (primary && primary->count == 1 && o->target &&
      (o->target->owner == primary || o->target->owner == primary->attached[0]))
    if ((r = bridge_work_pin(call,&primary->base.interfaces[0])) < 0) return r;
  /* Pin the entire weak handle table before the first unlock. Execute buffers
   * can select any texture/material by scalar handle while Wine executes. */
  for (struct dd_bridge_handle *h = o->handles; h; h = h->next)
    if ((r = bridge_work_pin(call,h->object)) < 0) return r;
  for (struct dd_bridge_work *p = call->work; p; p = p->next)
    if (((struct dd_object *)p->object->owner)->kind == 2) {
      void *view;
      if ((r = dd_provider_view(o->root,&((struct dd_object *)p->object->owner)->interfaces[0],&view)) < 0)
        return r;
    }
  return 0;
}
static DDRESULT bridge_binding(struct dd_bridge_call *call, DWORD stage) {
  void *texture = 0;
  struct dd_device *d = call->root;
  DWORD depth = dd_suspend();
  DWORD generation = call->self->generation == 14 ? 1 : call->self->generation == 15 ? 2 : call->self->generation == 16 ? 3 : 7;
  DDRESULT r = d->provider_ops->bound_texture(call->private,generation,stage,&texture);
  dd_resume(depth);
  DD *surface = 0;
  if (r >= 0) r = bridge_export(call,texture,24,(void **)&surface);
  else bridge_private_release(d,texture);
  if (r >= 0 && stage < BRIDGE_STAGES) bridge_replace(&call->render->textures[stage],surface);
  if (surface) dd_release(surface);
  return r;
}
static DDRESULT bridge_sync_child(struct dd_d3d_child *o) {
  if (o->target) {
    void *view;
    DDRESULT r = dd_provider_view(o->root, &((struct dd_object *)o->target->owner)->interfaces[0], &view);
    if (r < 0) return r;
    if ((r = dd_provider_drawable(o->target->owner)) < 0) return r;
  }
  for (DWORD i = 0; i < BRIDGE_STAGES; i++)
    if (o->textures[i]) {
      void *view;
      DDRESULT r = dd_provider_view(o->root, &((struct dd_object *)o->textures[i]->owner)->interfaces[0], &view);
      if (r < 0) return r;
    }
  return 0;
}
static DDRESULT bridge_activate(struct dd_bridge_call *call);
static DDRESULT bridge_prepare(struct dd_bridge_call *call, DD *c, DWORD index, BOOL drawing) {
  call->root = bridge_root(c,index); call->self = c;
  struct dd_device *d = call->root;
  dd_add(c); dd_add(&d->base.interfaces[0]); call->pinned = 1;
  if (d->provider_busy) return DDERR_SURFACEBUSY;
  dd_sync(d);
  if (drawing && (d->coop & DDSCL_EXCLUSIVE) && !d->lease.active) return DDERR_SURFACELOST;
  if (index < 4 && dd_direct3d_no_hal) return DDERR_UNSUPPORTED;
  DDRESULT r = dd_provider_open(d);
  if (r < 0) return r;
  if (index >= 4 && index != 8 && index != 9) {
    call->child = c->owner;
    call->private = call->child->private[index-call->child->first];
    call->render = bridge_renderer(call->child);
    if (drawing && call->render && (r = bridge_activate(call)) < 0) return r;
    if (drawing && (r = bridge_prepare_work(call)) < 0) return r;
    if (drawing && call->render && (r = bridge_sync_child(call->render)) < 0) return r;
  } else if ((r = bridge_import(call,c,index,&call->private)) < 0) return r;
  return 0;
}
static DDRESULT bridge_activate(struct dd_bridge_call *call) {
  struct dd_device *d = call->root;
  __atomic_add_fetch(&d->provider_busy,1,__ATOMIC_SEQ_CST);
  DWORD depth = dd_suspend();
  DDRESULT r = d->provider_ops->activate(d->provider_root);
  dd_resume(depth);
  bridge_activity_end(d);
  return r;
}
static void bridge_enter(struct dd_bridge_call *call) {
  __atomic_add_fetch(&call->root->provider_busy,1,__ATOMIC_SEQ_CST);
  call->active = 1;
  call->depth = dd_suspend();
}
static void bridge_resume(struct dd_bridge_call *call) { dd_resume(call->depth); }
static DDRESULT bridge_finish(struct dd_bridge_call *call, DDRESULT result) {
  struct dd_device *d = call->root;
  if (d)
    for (DWORD i = 0; i < call->count; i++) {
      bridge_private_release(d, call->aliases[i]);
      dd_release(call->pins[i]);
    }
  while (call->work) {
    struct dd_bridge_work *pin = call->work;
    call->work = pin->next;
    dd_release(pin->object); dd_free(pin);
  }
  if (call->active) bridge_activity_end(d);
  if (call->pinned) {
    dd_release(call->self);
    dd_release(&d->base.interfaces[0]);
  }
  return result;
}
static void bridge_load_metadata(struct dd_surface *dst, struct dd_surface *src, BOOL modern) {
  if (!dst || !src || dst == src) return;
  if (src->keys & DDCKEY_SRCBLT) {
    dst->source_key = src->source_key; dst->keys |= DDCKEY_SRCBLT;
  }
  if (modern && (src->keys & DDCKEY_DESTBLT)) {
    dst->dest_key = src->dest_key; dst->keys |= DDCKEY_DESTBLT;
  }
  if (src->palette && dst->palette) {
    w32_copy(dst->palette->colors,src->palette->colors,sizeof(dst->palette->colors));
    dd_provider_forget(&dst->palette->base);
    dd_palette_update(dst->palette,0,256);
  }
}
static void bridge_writes(struct dd_d3d_child *o) {
  if (!o || !o->target) return;
  struct dd_surface *s = o->target->owner;
  dd_provider_written(s);
  if (s->depth) dd_provider_written(s->depth);
}
DDRESULT dd_bridge_surface_query(DD *c, const DDGUID *iid, void **out) {
  struct dd_surface *s = c->owner;
  for (DWORD i = 8; i <= 9; i++)
    if (dd_equal(iid,&bridge_iids[i])) {
      if (s->created_generation == 7)
        return BRIDGE_NOINTERFACE;
      *out = &s->base.interfaces[7+i-8]; dd_add(*out); return 0;
    }
  static const DDGUID hal = {0x84e63de0,0x46aa,0x11cf,{0x81,0x6f,0,0,0xc0,0x20,0x15,0x6e}};
  static const DDGUID rgb = {0xa4665c60,0x2673,0x11cf,{0xa3,0x1a,0,0xaa,0,0xb9,0x33,0x56}};
  if (s->created_generation == 7 || !(s->device->d3d_mask & 7u) || !(dd_equal(iid,&hal) || dd_equal(iid,&rgb) ||
      dd_equal(iid,&bridge_iids[14]))) return BRIDGE_NOINTERFACE;
  if (s->legacy_device) {
    *out = &s->legacy_device->base.interfaces[0]; dd_add(*out); return 0;
  }
  struct dd_bridge_call call = {.root=s->device,.self=c};
  dd_add(c); dd_add(&s->device->base.interfaces[0]); call.pinned = 1;
  DDRESULT r = dd_provider_open(s->device);
  if (r < 0) return bridge_finish(&call,r == DDERR_UNSUPPORTED ? DDERR_OUTOFMEMORY : r);
  if ((r = bridge_activate(&call)) < 0) return bridge_finish(&call,r);
  void *view = 0, *device = 0;
  if ((r = dd_provider_view(s->device,&s->base.interfaces[0],&view)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  bridge_resume(&call);
  r = bridge_private_query(s->device,view,dd_equal(iid,&bridge_iids[14]) ? &hal : iid,&device);
  if (r >= 0) r = bridge_export(&call,device,14,out);
  else bridge_private_release(s->device,device);
  if (r >= 0 && *out) {
    struct dd_d3d_child *o = ((DD *)*out)->owner;
    o->outer = o->target = &s->base.interfaces[0];
    s->legacy_device = o;
    /* The surface owns this cache; public AddRef/Release delegate to it.
     * Its creating-interface edge already keeps root storage alive. */
    dd_add(o->outer);
    dd_release(&s->device->base.interfaces[0]);
  }
  return bridge_finish(&call,r);
}
#include "d3dslots.inc"
