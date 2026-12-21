/* Native GLX visual registration for the existing server, not a GL renderer.
 * DDX configuration templates and private pointers follow GlxSetVisualConfigs;
 * the frontend binds actual ScreenRec visuals before DRI context creation.
 * No client-provided visual/private pointer crosses this interface.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <string.h>
#define NATIVE_GLX_VISUALS 256u

void GlxSetVisualConfigs(int count, __GLXvisualConfig *configs, void **privates)
{
    struct xddx *p = xddx_current;
    if (!p || !p->alloc_owner || p->alloc_owner > XDDX_MAX_SCREENS ||
        count <= 0 || (unsigned)count > NATIVE_GLX_VISUALS || !configs || !privates) return;
    xddx_glx_screen *g = &p->glx[p->alloc_owner - 1];
    if (g->pGlxVisual) return; /* never replace records used by live contexts */
    __GLXvisualConfig *copy = xddx_alloc((unsigned)count * sizeof(*copy), 0);
    void **private_copy = xddx_alloc((unsigned)count * sizeof(*private_copy), 0);
    if (!copy || !private_copy) { xfree(copy); xfree(private_copy); return; }
    memcpy(copy, configs, (unsigned)count * sizeof(*copy));
    memcpy(private_copy, privates, (unsigned)count * sizeof(*private_copy));
    *g = (xddx_glx_screen){.pGlxVisual = copy, .pVisualPriv = private_copy,
        .pending = count, .generation = serverGeneration};
}

Bool xddx_glx_bind(ScreenPtr screen, const VisualID *ids, unsigned count)
{
    struct xddx *p = xddx_current;
    if (!p || !screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS ||
        screen != &p->screens[screen->myNum].screen || !ids || !count || count > NATIVE_GLX_VISUALS ||
        screen->numVisuals <= 0 || screen->numVisuals > (int)NATIVE_GLX_VISUALS || !screen->visuals) return FALSE;
    xddx_glx_screen *g = &p->glx[screen->myNum];
    if (!g->pGlxVisual || !g->pVisualPriv || g->numVisuals || g->pending != (int)count ||
        g->generation != serverGeneration) return FALSE;
    for (unsigned i = 0; i < count; i++) {
        const __GLXvisualConfig *c = &g->pGlxVisual[i];
        if (!ids[i] || ids[i] > 0xfffffffful ||
            (c->vid != (VisualID)-1 && c->vid != ids[i])) return FALSE;
        for (unsigned j = 0; j < i; j++) if (ids[j] == ids[i]) return FALSE;
        VisualPtr found = NULL;
        for (int j = 0; j < screen->numVisuals; j++) if (screen->visuals[j].vid == ids[i]) {
            if (found) return FALSE;
            found = &screen->visuals[j];
        }
        /* X visual depth counts RGB planes; GLX buffer size can also
         * include alpha (24-depth X, 32-bit RGBA). Retain the exact-depth
         * case as well, including an existing 32-depth ARGB visual. */
        if (!found || (c->class != -1 && c->class != found->class) ||
            c->bufferSize <= 0 || c->bufferSize > 32 ||
            c->alphaSize < 0 || c->alphaSize > c->bufferSize ||
            (c->bufferSize != found->nplanes &&
             c->bufferSize - c->alphaSize != found->nplanes) || !c->rgba ||
            c->redMask != found->redMask || c->greenMask != found->greenMask ||
            c->blueMask != found->blueMask) return FALSE;
    }
    for (unsigned i = 0; i < count; i++) g->pGlxVisual[i].vid = ids[i];
    g->numVisuals = (int)count;
    g->pending = 0;
    return TRUE;
}

void xddx_glx_release(unsigned long owner)
{
    struct xddx *p = xddx_current;
    if (!p) return;
    /* Only after the display owner's drain proof and resource destructors;
     * private values are borrowed from the DDX, never freed here. */
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) if (owner == ~0ul || owner == i + 1) {
        if (p->glx[i].contexts || p->glx[i].drawables || p->glx[i].busy) continue;
        if (p->glx[i].native_visuals) {
            p->screens[i].screen.visuals = p->glx[i].previous_visuals;
            p->screens[i].screen.numVisuals = p->glx[i].previous_visual_count;
            xfree(p->glx[i].native_visuals);
        }
        xfree(p->glx[i].pGlxVisual);
        xfree(p->glx[i].pVisualPriv);
        memset(&p->glx[i], 0, sizeof(p->glx[i]));
    }
}
