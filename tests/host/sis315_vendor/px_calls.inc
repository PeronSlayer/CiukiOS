/* SPDX-License-Identifier: MIT
 * fx-sis315 round 12: the copy-texture calls, the pixel calls in error cases and with an invalid
 * raster position, and the colour matrix mode. One shared scene, included by lit_scenes.inc and
 * run by the vendor-ICD harness and by the CiukiOS renderer inside Mesa 6.5.3.
 *
 * zpkm: lit, light 0, colour material (as zpka): for each probe, m_base/m_probe (does the call make
 * sisgl.dll validate its lighting words?) and m_pk (does it close the packet, and does the next
 * packet take the colour-material colour again, i.e. does it end the batch?). The includer also
 * provides PX_ERROR(vendor, ciukios): the GL error the call left, as sisgl.dll reports it (the
 * harness logs what it reads) and as Mesa 6.5.3 reports it (the Mesa test checks it), and
 * PX_TEXIMAGE3D / PX_COPYTEXSUB3D (the GL 1.2 entry points, by the vendor's EXT names in the harness).
 * CiukiOS-written; it contains no vendor code or data. */

#define PX_PROBES 17u
static unsigned px_tex[3];
static void px_probe(LIT_TABLE, unsigned k)
{
    static const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static const unsigned char b8[8] = {0xff, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xff};
    uint32_t px[4] = {0xFF808080u, 0xFF808080u, 0xFF808080u, 0xFF808080u};
    (void)tbl;
    switch (k) {
    case 0: glBindTexture(0x0DE1, px_tex[0]); glCopyTexImage2D(0x0DE1, 0, 0x1908, 0, 0, 4, 4, 0); PX_ERROR(0, 0); break;
    case 1: glBindTexture(0x0DE0, px_tex[1]); glCopyTexImage1D(0x0DE0, 0, 0x1908, 0, 0, 4, 0); PX_ERROR(0, 0); break;
    case 2: glBindTexture(0x0DE0, px_tex[1]); glCopyTexSubImage1D(0x0DE0, 0, 0, 0, 0, 4); PX_ERROR(0, 0); break;
    case 3: glBindTexture(0x806F, px_tex[2]); PX_COPYTEXSUB3D(0x806F, 0, 0, 0, 0, 0, 0, 4, 4); PX_ERROR(0, 0); break;
    case 4: glCopyTexImage2D(0x0DE1, -1, 0x1908, 0, 0, 4, 4, 0); PX_ERROR(0x0501, 0x0501); break;     /* level -1 */
    case 5: glCopyTexImage1D(0x0DE1, 0, 0x1908, 0, 0, 4, 0); PX_ERROR(0x0500, 0x0500); break;        /* 2D target */
    case 6: glDrawPixels(1, 1, 0x1234, 0x1401, px); PX_ERROR(0x0500, 0x0500); break;                  /* format */
    case 7: glDrawPixels(-1, 1, 0x1908, 0x1401, px); PX_ERROR(0x0501, 0x0501); break;                 /* width */
    case 8: glReadPixels(0, 0, 1, 1, 0x1908, 0x1234, px); PX_ERROR(0x0500, 0x0500); break;            /* type */
    case 9: glCopyPixels(0, 0, 1, 1, 0x1234); PX_ERROR(0x0500, 0x0500); break;                        /* type */
    case 10: glRasterPos3f(0.0f, 0.0f, -5.0f); glDrawPixels(1, 1, 0x1908, 0x1401, px);                /* invalid position */
             glRasterPos2f(0.0f, 0.0f); PX_ERROR(0, 0); break;
    case 11: glRasterPos3f(0.0f, 0.0f, -5.0f); glCopyPixels(0, 0, 1, 1, 0x1800); glRasterPos2f(0.0f, 0.0f);
             PX_ERROR(0, 0); break;
    case 12: glRasterPos3f(0.0f, 0.0f, -5.0f); glBitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, b8); glRasterPos2f(0.0f, 0.0f);
             PX_ERROR(0, 0); break;
    case 13: glMatrixMode(0x1800); PX_ERROR(0x0500, 0); glLoadIdentity(); glMatrixMode(0x1700); break; /* GL_COLOR */
    case 14: glMatrixMode(0x1800); glMatrixMode(0x1700); PX_ERROR(0x0500, 0); break;
    case 15: glMatrixMode(0x1800); glPushMatrix(); glPopMatrix(); glMatrixMode(0x1700); PX_ERROR(0x0500, 0); break;
    case 16: glMatrixMode(0x1800); glMultMatrixf(id); glMatrixMode(0x1700); PX_ERROR(0x0500, 0); break;
    }
}
static int run_px(LIT_TABLE, const char *scene)
{
    static const float c0[4] = {0.0625f, 0.3125f, 0.5625f, 0.8125f}, c1[4] = {0.9375f, 0.6875f, 0.4375f, 0.1875f};
    static uint32_t texels[64];
    char name[32];
    if (strcmp(scene, "zpkm")) return 0;
    for (int i = 0; i < 64; i++) texels[i] = 0xFF000000u | (uint32_t)i * 0x00040404u;
    glGenTextures(3, px_tex);
    glBindTexture(0x0DE1, px_tex[0]); glTexImage2D(0x0DE1, 0, 4, 4, 4, 0, 0x1908, 0x1401, texels);
    glBindTexture(0x0DE0, px_tex[1]); glTexImage1D(0x0DE0, 0, 4, 4, 0, 0x1908, 0x1401, texels);
    glBindTexture(0x806F, px_tex[2]); PX_TEXIMAGE3D(0x806F, 0, 4, 4, 4, 4, 0, 0x1908, 0x1401, texels);
    glBindTexture(0x0DE1, 0); glBindTexture(0x0DE0, 0); glBindTexture(0x806F, 0);
    PX_ERROR(0, 0);
    glEnable(0x0B50);
    lit_reset(tbl);
    lit_light(tbl, 0, 1);
    glEnable(0x0B57);
    for (unsigned k = 0; k < PX_PROBES; k++) {
        va_validate(tbl);
        snprintf(name, sizeof name, "m_base%u", k);
        mark(name); va_plain_tri(tbl); glFinish();
        glColorMaterial(0x0408, 0x1201);
        px_probe(tbl, k);
        snprintf(name, sizeof name, "m_probe%u", k);
        mark(name); va_plain_tri(tbl); glFinish();
        va_validate(tbl); glColor4fv(c0);
        snprintf(name, sizeof name, "m_pk%u", k);
        mark(name); va_plain_tri(tbl); glColor4fv(c1);
        px_probe(tbl, k);
        va_plain_tri(tbl); glFinish();
    }
    glDisable(0x0B57);
    glDisable(0x0B50);
    return 1;
}
