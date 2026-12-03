/* SPDX-License-Identifier: MIT
 * Shared native/PE nouveau_vieux functional bootstrap component.
 * Pinned Mesa 7.11.2 executes all GL operations; no replacement 3D encoder.
 * The caller must finish the transaction described in admission.h. */
#include "admission.h"
#include "ciuki_mesa.h"
#include <GL/gl.h>
#include <errno.h>
#include <string.h>

int cm_nouveau_admission_triangle(struct cm_context *context, unsigned width, unsigned height)
{
    if (!context || !width || !height || width > 2048 || height > 2048) return -EINVAL;
    if (!cm_make_current(context)) return -EIO;
    struct cm_cost before, after;
    cm_get_cost(context, &before);
    if (before.error) return before.error;
    if (glGetError() != GL_NO_ERROR) return -EIO;
    /* The temporary context is fresh: no textures, depth/stencil/blend or
     * user matrices. Both buffers are hidden; no swap/present occurs. */
    glViewport(0, 0, (GLsizei)width, (GLsizei)height);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    unsigned char exterior[4] = {0xa5, 0xa5, 0xa5, 0xa5};
    unsigned char inside[4], outside[4];
    int small = width < 16 || height < 16;
    if (!small) glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, exterior);
    int valid = 1;
    /* Two colours detect a stale shadow/read-back as well as no rendering.
     * Samples are far from the triangle edges, so edge rounding is irrelevant. */
    for (unsigned pass = 0; pass < 2; pass++) {
        glColor3f(pass ? 0 : 1, pass ? 1 : 0, 0);
        glBegin(GL_TRIANGLES);
        if (small) {
            /* A tiny drawable may have no pair of interior/exterior pixels.
             * Cover it with one triangle; both successive colours must still
             * reach the read-back. Never turn small windows into a bypass. */
            glVertex2f(-1, -1); glVertex2f(3, -1); glVertex2f(-1, 3);
        } else {
            glVertex2f(-.7f, -.7f); glVertex2f(.7f, -.7f); glVertex2f(0, .7f);
        }
        glEnd(); glFinish();
        memset(inside, 0xa5, sizeof(inside)); memset(outside, 0x5a, sizeof(outside));
        glReadPixels((GLint)width / 2, (GLint)height / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, inside);
        if (!small) glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, outside);
        if (glGetError() != GL_NO_ERROR || inside[pass] < 200 || inside[1 - pass] > 40 || inside[2] > 40 ||
            (!small && memcmp(exterior, outside, 3))) { valid = 0; break; }
    }
    cm_get_cost(context, &after);
    if (after.error) return after.error;
    /* NV04 uses software T&L (fallback 1) with hardware rasterization.
     * SWRAST is fallback 2. BO reads themselves count as software_spans in
     * the personality; they are necessary for this check, not CPU draws. */
    if (after.fallback_mask > 1) return -EOPNOTSUPP;
    return valid && after.submissions > before.submissions ? 0 : -EIO;
}

int cm_nouveau_admission_bootstrap(const struct cm_display *display)
{
    if (!display || display->read_only || !display->width || !display->height ||
        display->width > 2048 || display->height > 2048) return -EINVAL;
    struct cm_context *temporary = cm_create(display, NULL);
    if (!temporary) return -EIO;
    int e = cm_nouveau_admission_triangle(temporary, display->width, display->height);
    int drained = cm_finish(temporary);
    cm_destroy(temporary);
    return drained ? drained : e;
}
