/* SPDX-License-Identifier: MIT
 * Private CiukiOS additions, not installed in the public SDK.
 */
#ifndef CIUKI_GPUHIST_TRIDENT_SPAN_H
#define CIUKI_GPUHIST_TRIDENT_SPAN_H
#include "drirenderbuffer.h"

/* The owner must flush copied commands, prove bounded idle, authenticate the
 * framebuffer lease and pin its mapping/clip records until end. Missing hooks
 * deny access. No fallback may treat a CPU mapping as proof of GPU idleness. */
struct gpuhist_trident_texture_slot {
    const void *object;      /* Mesa texture object, identity only */
    unsigned version;        /* texture_version when its texels were stored */
    unsigned offset;         /* byte offset inside the owner's texture heap */
};
#define GPUHIST_TRIDENT_TEXTURE_SLOTS 8u
struct gpuhist_trident_cpu_access {
    int (*begin)(void *);
    void (*end)(void *);
    void *owner;
    int error;
    /* i1 texture heap granted by the display owner: framebuffer byte offset
     * and size. Zero size = none: textured draws use Mesa's software path. */
    unsigned texture_offset, texture_bytes;
};
/* CiukiOS-side texture residency of one context (never client-visible and
 * never touched by the owner): which Mesa objects hold their level-0 texels in
 * the owner's heap. Mesa's own texture-store callbacks, which the hooks call,
 * are file-static in trident_span.c: every context of this module installs the
 * same defaults and a hook can run while the context is being destroyed. */
struct gpuhist_trident_textures {
    unsigned used;      /* bytes of the heap handed out since the last flush */
    unsigned version;   /* bumped by every texture-data change */
    struct gpuhist_trident_texture_slot slot[GPUHIST_TRIDENT_TEXTURE_SLOTS];
};
void gpuhist_trident_span_functions(driRenderbuffer *, const GLvisual *);
void gpuhist_trident_span_init(GLcontext *);
void gpuhist_trident_select_pipeline(GLcontext *);
void gpuhist_trident_swap(__DRIdrawablePrivate *);
/* fx-tridentxp round 9: the screen plane is the desktop's X1R5G5B5 (the kernel's reply, set by the loader before the
 * screen is created): front spans pack 5:5:5, front draws and clears stay on the CPU path. */
void gpuhist_trident_span_front_x1r5g5b5(int on);
int gpuhist_trident_front_is_x1r5g5b5(void);
/* fx-tridentxp round 4 (trident_probe.c): glClear of the front/back colour and the 16-bit Z (Blade and XP) or
 * 32-bit Z (XP) with the engines' fills, the rest through _swrast_Clear. */
void gpuhist_trident_clear(GLcontext *, GLbitfield);
struct gpuhist_trident_i1_state;
struct gpuhist_trident_target;
struct trident_context;
/* i1 only. Translates the current GL state into the documented scene state
 * (Z, alpha test, blending, texture unit 0). 0: expressible (all-zero state
 * means plain colour); -EOPNOTSUPP: Mesa's software path must draw. Never
 * touches the device. *texture receives the unit-0 object when textured. */
int gpuhist_trident_scene_state(struct trident_context *, struct gpuhist_trident_i1_state *,
                                struct gl_texture_object **texture, unsigned *depth_cpp);
/* Makes the object's level 0 resident in the owner's texture heap (storing
 * ARGB8888 texels through the owner's CPU access) and fills the texture
 * block of the state. -EOPNOTSUPP: no heap, too large, or no CPU access. */
/* fx-tridentxp round 3: XP engine (9910/8820). The GL state as the Blade XP record expresses it (Z, blending,
 * alpha test); -EOPNOTSUPP: Mesa's software path must draw. Never touches the device. */
struct gpuhist_trident_xp_state;
int gpuhist_trident_xp_scene_state(struct trident_context *, struct gpuhist_trident_xp_state *);
/* fx-tridentxp round 5: makes the unit-0 texture's levels resident in the owner's texture heap in the XP texel format
 * (the vendor's packing) and fills st->tex.base. -EOPNOTSUPP: no heap, too large or no CPU access (Mesa draws). */
int gpuhist_trident_xp_texture_resident(struct trident_context *, struct gpuhist_trident_xp_state *);
int gpuhist_trident_scene_texture(struct trident_context *, struct gl_texture_object *,
                                  struct gpuhist_trident_i1_state *);
#endif
