/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 4: the Mesa 26.2.2 framebuffer the Chrome9 driver keeps.
 *
 * Mesa 26.2.2 binds colour and depth targets by value: struct
 * pipe_framebuffer_state holds struct pipe_surface cbufs[] and zsbuf whose
 * texture, format, nr_samples, level, first_layer and last_layer describe the
 * view, and an unbound slot has texture == NULL (p_state.h of 26.2.2, struct
 * pipe_surface and struct pipe_framebuffer_state).  Mesa 21.3.9 binds
 * surfaces made by pipe_context.create_surface by pointer, NULL when unbound,
 * with the view in pipe_surface.u.tex (p_state.h of 21.3.9).
 *
 * The driver keeps the 26.2.2 shape as struct chrome9_framebuffer_state and
 * converts at its set_framebuffer_state() entry (adapted hunk);
 * chrome9_surface.pipe keeps the bound 21.3.9 surface for the 21.3.9
 * helpers that take one (util_clear_render_target).  The copy and release
 * follow 26.2.2 util_copy_framebuffer_state() and
 * util_unreference_framebuffer_state() (util/u_framebuffer.c:93-139), which
 * hold a resource reference per bound slot; the 21.3.9 surface is held
 * alongside. */
#ifndef CHROME9_FRAMEBUFFER26_H
#define CHROME9_FRAMEBUFFER26_H

#include <string.h>

#include "pipe/p_state.h"
#include "util/u_inlines.h"

struct chrome9_surface {
   enum pipe_format format;
   unsigned nr_samples;
   unsigned first_layer;
   unsigned last_layer;
   unsigned level;
   struct pipe_resource *texture;
   /* The 21.3.9 surface this view was taken from, or NULL. */
   struct pipe_surface *pipe;
};

struct chrome9_framebuffer_state {
   uint32_t width, height;
   uint16_t layers;
   uint8_t samples;
   uint8_t nr_cbufs;
   bool pls_enabled;
   uint8_t viewmask;
   struct chrome9_surface cbufs[PIPE_MAX_COLOR_BUFS];
   struct chrome9_surface zsbuf;
   struct pipe_resource *resolve;
};

/* A non-owning 26.2.2 view of a bound 21.3.9 surface. */
static inline void
chrome9_surface_from_pipe(struct chrome9_surface *dst,
                          struct pipe_surface *src)
{
   memset(dst, 0, sizeof(*dst));
   if (!src || !src->texture)
      return;
   dst->format = src->format;
   dst->nr_samples = src->nr_samples;
   dst->texture = src->texture;
   dst->pipe = src;
   if (src->texture->target != PIPE_BUFFER) {
      dst->level = src->u.tex.level;
      dst->first_layer = src->u.tex.first_layer;
      dst->last_layer = src->u.tex.last_layer;
   }
}

/* A non-owning 26.2.2 view of a 21.3.9 framebuffer state. */
static inline const struct chrome9_framebuffer_state *
chrome9_framebuffer_from_pipe(struct chrome9_framebuffer_state *dst,
                              const struct pipe_framebuffer_state *src)
{
   memset(dst, 0, sizeof(*dst));
   if (!src)
      return NULL;
   dst->width = src->width;
   dst->height = src->height;
   dst->layers = src->layers;
   dst->samples = src->samples;
   dst->nr_cbufs = src->nr_cbufs;
   for (unsigned i = 0; i < src->nr_cbufs && i < PIPE_MAX_COLOR_BUFS; i++)
      chrome9_surface_from_pipe(&dst->cbufs[i], src->cbufs[i]);
   chrome9_surface_from_pipe(&dst->zsbuf, src->zsbuf);
   return dst;
}

static inline void
chrome9_surface_assign(struct chrome9_surface *dst,
                       const struct chrome9_surface *src)
{
   struct pipe_surface *psurf = dst->pipe;
   struct pipe_resource *texture = dst->texture;

   pipe_surface_reference(&psurf, src ? src->pipe : NULL);
   pipe_resource_reference(&texture, src ? src->texture : NULL);
   if (src)
      *dst = *src;
   else
      memset(dst, 0, sizeof(*dst));
   dst->pipe = psurf;
   dst->texture = texture;
}

/* 26.2.2 util_unreference_framebuffer_state() (u_framebuffer.c:129). */
static inline void
chrome9_unreference_framebuffer_state(struct chrome9_framebuffer_state *fb)
{
   for (unsigned i = 0; i < PIPE_MAX_COLOR_BUFS; i++)
      chrome9_surface_assign(&fb->cbufs[i], NULL);
   chrome9_surface_assign(&fb->zsbuf, NULL);
   pipe_resource_reference(&fb->resolve, NULL);
   memset(fb, 0, sizeof(*fb));
}

/* 26.2.2 util_copy_framebuffer_state() (u_framebuffer.c:92). */
static inline void
chrome9_copy_framebuffer_state(struct chrome9_framebuffer_state *dst,
                               const struct chrome9_framebuffer_state *src)
{
   unsigned i;

   if (!src) {
      chrome9_unreference_framebuffer_state(dst);
      return;
   }
   dst->width = src->width;
   dst->height = src->height;
   dst->samples = src->samples;
   dst->layers = src->layers;
   for (i = 0; i < src->nr_cbufs; i++)
      chrome9_surface_assign(&dst->cbufs[i], &src->cbufs[i]);
   for (; i < PIPE_MAX_COLOR_BUFS; i++)
      chrome9_surface_assign(&dst->cbufs[i], NULL);
   dst->nr_cbufs = src->nr_cbufs;
   dst->pls_enabled = src->pls_enabled;
   dst->viewmask = src->viewmask;
   chrome9_surface_assign(&dst->zsbuf, &src->zsbuf);
   pipe_resource_reference(&dst->resolve, src->resolve);
}

#endif
