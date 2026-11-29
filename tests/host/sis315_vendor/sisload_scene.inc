#define GLF(off, type) ((type)(uintptr_t)tbl[1 + (off)])
typedef void (WINAPI *v_i)(int);
typedef void (WINAPI *v_ui)(unsigned);
typedef void (WINAPI *v_4i)(int, int, int, int);
typedef void (WINAPI *v_3f)(float, float, float);
typedef void (WINAPI *v_2f)(float, float);
typedef void (WINAPI *v_4f)(float, float, float, float);
typedef void (WINAPI *v_v)(void);
typedef void (WINAPI *v_d)(double);
typedef void (WINAPI *v_6d)(double, double, double, double, double, double);
typedef void (WINAPI *v_2i)(int, int);
typedef void (WINAPI *v_ii_f)(int, int, float);
typedef void (WINAPI *v_i_f)(int, float);
typedef void (WINAPI *v_i_fv)(int, const float *);
typedef void (WINAPI *v_teximg)(int, int, int, int, int, int, int, int, const void *);
typedef void (WINAPI *v_i_uip)(int, unsigned *);
typedef void (WINAPI *v_iii)(int, int, int);
typedef void (WINAPI *v_4ub)(unsigned char, unsigned char, unsigned char, unsigned char);
#define glViewport GLF(305, v_4i)
#define glClearColor GLF(206, v_4f)
#define glClear GLF(203, v_ui)
#define glBegin GLF(7, v_i)
#define glEnd GLF(43, v_v)
#define glColor3f GLF(13, v_3f)
#define glColor4f GLF(29, v_4f)
#define glVertex3f GLF(136, v_3f)
#define glVertex2f GLF(128, v_2f)
#define glTexCoord2f GLF(104, v_2f)
#define glFinish GLF(216, v_v)
#define glFlush GLF(217, v_v)
#define glEnable GLF(215, v_i)
#define glDisable GLF(214, v_i)
#define glDepthFunc GLF(245, v_i)
#define glBlendFunc GLF(241, v_2i)
#define glClearDepth GLF(208, v_d)
#define glMatrixMode GLF(293, v_i)
#define glLoadIdentity GLF(290, v_v)
#define glOrtho GLF(296, v_6d)
#define glFrustum GLF(289, v_6d)
#define glFogi GLF(155, v_2i)
#define glFogf GLF(153, v_i_f)
#define glFogfv GLF(154, v_i_fv)
#define glGenTextures GLF(328, v_i_uip)
#define glBindTexture GLF(307, v_2i)
#define glTexImage2D GLF(183, v_teximg)
#define glTexParameteri GLF(180, v_iii)
#define glTexEnvi GLF(186, v_iii)
#define glPointSize GLF(173, v_d)
#define glLineWidth GLF(168, v_d)
#define glShadeModel GLF(177, v_i)
#define glScissor GLF(176, v_4i)
#define glAlphaFunc GLF(240, v_i_f)
#define glCullFace GLF(152, v_i)
#define glDepthMask GLF(211, v_i)
#define glColorMask GLF(210, v_4i)
typedef void (WINAPI *v_3i)(int, int, int);
typedef void (WINAPI *v_ui_i_ui)(int, int, unsigned);
typedef void (WINAPI *v_subimg)(int, int, int, int, int, int, int, int, const void *);
#define glStencilFunc GLF(243, v_ui_i_ui)
#define glStencilOp GLF(244, v_3i)
#define glStencilMask GLF(209, v_ui)
#define glClearStencil GLF(207, v_i)
#define glFrontFace GLF(157, v_i)
#define glTexEnvfv GLF(185, v_iii)
#define glTranslatef GLF(304, v_3f)
#define glPolygonMode GLF(174, v_2i)
#define glHint GLF(158, v_2i)
#define glTexSubImage2D GLF(333, v_subimg)
#define glPixelStorei GLF(250, v_2i)
#define glPushAttrib GLF(219, v_ui)
#define glPopAttrib GLF(218, v_v)
typedef int (WINAPI *i_i)(int);
typedef void (WINAPI *v_i_uip2)(int, unsigned *);
#define glRenderMode GLF(196, i_i)
#define glSelectBuffer GLF(195, v_i_uip2)
typedef void (WINAPI *v_ii_fp)(int, int, float *);
#define glFeedbackBuffer GLF(194, v_ii_fp)
/* Round 6: the pixel operations (GL 1.1 dispatch offsets). */
typedef void (WINAPI *v_bitmap)(int, int, float, float, float, float, const unsigned char *);
typedef void (WINAPI *v_drawpix)(int, int, int, int, const void *);
typedef void (WINAPI *v_copypix)(int, int, int, int, int);
typedef void (WINAPI *v_readpix)(int, int, int, int, int, int, void *);
#define glBitmap GLF(8, v_bitmap)
#define glRasterPos2f GLF(64, v_2f)
#define glRasterPos3f GLF(72, v_3f)
#define glCopyPixels GLF(255, v_copypix)
#define glReadPixels GLF(256, v_readpix)
#define glDrawPixels GLF(257, v_drawpix)

#define ZS_DEPTH 0x1040000u   /* zslayout: the depth surface the ICD allocates for pixel format 6 */
static volatile int scene_marker;
static void mark(const char *what) { lg("@@ %s\n", what); capture_mark(what); }

static void tri(DWORD *tbl, float z0, float z1, float z2)
{
    glBegin(4);
    glColor3f(1, 0, 0); glVertex3f(-0.5f, -0.5f, z0);
    glColor3f(0, 1, 0); glVertex3f(0.5f, -0.5f, z1);
    glColor3f(0, 0, 1); glVertex3f(0.0f, 0.5f, z2);
    glEnd();
}


/* ---- round 3 scenes (fx-sis315 round 3) ---- */
static void tex_dump(const char *name)
{
    /* The last surface the ICD created (its texture): offset, pitch and bytes, bounded. */
    const char *dir = getenv("SIS_TEXDIR");
    if (!last_surf) return;
    lg("TEXSURF %s off=%x w=%u h=%u pitch=%u bpp=%u\n", name, (DWORD)(last_surf->mem - vram), last_surf->w,
       last_surf->h, last_surf->pitch, last_surf->bpp);
    if (!dir) return;
    char path[512]; snprintf(path, sizeof path, "%s/%s.bin", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    size_t n = (size_t)last_surf->pitch * last_surf->h; if (n > (1u << 20)) n = 1u << 20;
    fwrite(last_surf->mem, 1, n, f); fclose(f);
}
static void *ext(const char *name)
{
    void *(WINAPI *gpa)(const char *) = export_of("DrvGetProcAddress");
    void *f = gpa(name);
    lg("DrvGetProcAddress %s -> %p\n", name, f);
    if (!f) { fprintf(stderr, "no %s\n", name); _exit(8); }
    return f;
}
static void frustum_setup(DWORD *tbl)
{
    glMatrixMode(0x1701); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 10);
    glMatrixMode(0x1700); glLoadIdentity();
}
static void tri_at(DWORD *tbl, float z)
{
    glBegin(4);
    glColor3f(1, 0, 0); glVertex3f(-1, -1, z);
    glColor3f(0, 1, 0); glVertex3f(1, -1, z);
    glColor3f(0, 0, 1); glVertex3f(0, 1, z);
    glEnd();
}
static void textri(DWORD *tbl)
{
    glBegin(4);
    glColor4f(1, 0, 0, 1); glTexCoord2f(0, 0); glVertex3f(-0.5f, -0.5f, 0);
    glColor4f(0, 1, 0, 0.5f); glTexCoord2f(1, 0); glVertex3f(0.5f, -0.5f, 0);
    glColor4f(0, 0, 1, 0.25f); glTexCoord2f(0, 1); glVertex3f(0, 0.5f, 0);
    glEnd();
}
/* Round 5: the call-order scenes shared with the CiukiOS Mesa test (tests/host/sis315_mesa_test.c). */
#define ZS_TABLE DWORD *tbl
#define ZS_WORD(k, i) ((uint32_t *)(vram + ZS_DEPTH) + ((k) ? 256 * 200 + 200 + (i) : (i)))
#define ZS_LOG(when, i) lg("ZSWORD " when " %d %08x %08x\n", (i), *ZS_WORD(0, (i)), *ZS_WORD(1, (i)))
#define ZS_W win_w
#define ZS_H win_h
#define ZS_PIX(x, y) ((uint32_t *)(vram + ZS_DEPTH) + (255 - (y)) * 256 + (x))
#define ZS_PLOG(scene, tag, i, value) lg("ZSPIX %s %s %d %08x\n", (scene), (tag), (i), (unsigned)(value))
#define ZS_WINDOWPOS2I(x, y) ((void (WINAPI *)(int, int))ext("glWindowPos2iARB"))((x), (y))
#include "zs_orders.inc"

/* Round 6, vendor only. zgpa: the separate-stencil entry points DrvGetProcAddress resolves (none;
 * glBlendColorEXT is the control). zpxdepth: what the CPU pixel path stores when it writes depth
 * (planted 0x5C123456; raster z 0 and 0.5), before the switch with the default unpack alignment
 * (4) and with alignment 1, after it, with and without the stencil operation (REPLACE 0x5A, write
 * mask 0x0F); the report's decision item. */
static int run_scene6(DWORD *tbl, const char *scene)
{
    if (!strcmp(scene, "zgpa")) {
        static const char *const names[] = {"glStencilFuncSeparate", "glStencilOpSeparate", "glStencilMaskSeparate",
                                            "glStencilFuncSeparateATI", "glStencilOpSeparateATI",
                                            "glActiveStencilFaceEXT", "glBlendColorEXT", 0};
        void *(WINAPI *gpa)(const char *) = export_of("DrvGetProcAddress");
        for (int i = 0; names[i]; i++) lg("GPA %s %s\n", names[i], gpa(names[i]) ? "found" : "null");
        return 1;
    }
    if (!strcmp(scene, "zpxdepth")) {
        glEnable(0x0B71); glDepthFunc(0x0207);
        mark("u_depth"); tri(tbl, 0, 0, 0); glFinish();
        zs_plant(4, 8, 0); zs_plant(8, 8, 0);
        mark("u_rgba32a4"); glRasterPos3f(2.0f * 4.25f / (float)win_w - 1.0f, 2.0f * 8.25f / (float)win_h - 1.0f, 0.0f);
        glDrawPixels(2, 2, 0x1908, 0x1401, zs_rgba); glFinish();
        zs_plog("zpxdepth", "rgba32a4", 4, 8);
        glPixelStorei(0x0CF5, 1);
        mark("u_rgba32"); glRasterPos3f(2.0f * 8.25f / (float)win_w - 1.0f, 2.0f * 8.25f / (float)win_h - 1.0f, 0.0f);
        glDrawPixels(2, 2, 0x1908, 0x1401, zs_rgba); glFinish();
        zs_plog("zpxdepth", "rgba32", 8, 8);
        glEnable(0x0B90); glDisable(0x0B90);
        zs_plant(12, 8, 0); zs_plant(16, 8, 0); zs_plant(20, 8, 0);
        mark("u_rgba"); glRasterPos3f(2.0f * 12.25f / (float)win_w - 1.0f, 2.0f * 8.25f / (float)win_h - 1.0f, 0.0f);
        glDrawPixels(2, 2, 0x1908, 0x1401, zs_rgba); glFinish();
        zs_plog("zpxdepth", "rgba", 12, 8);
        mark("u_rgba_z"); glRasterPos3f(2.0f * 16.25f / (float)win_w - 1.0f, 2.0f * 8.25f / (float)win_h - 1.0f, 0.5f);
        glDrawPixels(2, 2, 0x1908, 0x1401, zs_rgba); glFinish();
        zs_plog("zpxdepth", "rgba_z", 16, 8);
        glEnable(0x0B90); glStencilFunc(0x0207, 0x5A, 0xFF); glStencilOp(0x1E01, 0x1E01, 0x1E01); glStencilMask(0x0F);
        mark("u_rgba_s"); glRasterPos3f(2.0f * 20.25f / (float)win_w - 1.0f, 2.0f * 8.25f / (float)win_h - 1.0f, 0.0f);
        glDrawPixels(2, 2, 0x1908, 0x1401, zs_rgba); glFinish();
        zs_plog("zpxdepth", "rgba_s", 20, 8);
        return 1;
    }
    return 0;
}
static uint32_t pattern(unsigned i, unsigned salt) { return 0x80000000u ^ (i * 0x01030507u) ^ (salt * 0x10204080u); }
/* Round 7, vendor only: sisgl.dll's hardware glBitmap (docs/design/sis315-3d-commands.md Section
 * 7.3). Each mark draws one or two bitmaps; after it the scene logs the bitmap cache surface the ICD
 * creates at its first glBitmap (BMCACHE) and writes its first 64 KiB to SIS_TEXDIR/bm_<mark>.bin (the
 * marks whose texels the test reads come first and stay inside it),
 * cleared to 0x5A before the next mark, so the texels of each mark are its own. */
typedef void (WINAPI *v_4f_t)(float, float, float, float);
#define glRasterPos4f GLF(80, v_4f_t)
#define glDrawBuffer GLF(202, v_i)
static struct surf *bm_cache;
static void bm_dump(const char *name)
{
    const char *dir = getenv("SIS_TEXDIR");
    if (!bm_cache) return;
    lg("BMCACHE %s off=%x w=%u h=%u pitch=%u bpp=%u\n", name, (DWORD)(bm_cache->mem - vram), bm_cache->w, bm_cache->h,
       bm_cache->pitch, bm_cache->bpp);
    if (dir) {
        char path[512]; snprintf(path, sizeof path, "%s/bm_%s.bin", dir, name);
        FILE *f = fopen(path, "wb");
        if (f) { fwrite(bm_cache->mem, 1, 65536, f); fclose(f); }
    }
    memset(bm_cache->mem, 0x5a, 65536);
}
static void bm_pos(DWORD *tbl, float x, float y) { glRasterPos2f(2.0f * x / (float)win_w - 1.0f, 2.0f * y / (float)win_h - 1.0f); }
/* Round 8, zvc: the vertex colours' quantisation. Every value goes to every channel (or, in
 * v_chan, a distinct value per channel); points unless the mark says otherwise. */
typedef void (WINAPI *v_4d)(double, double, double, double);
typedef void (WINAPI *v_3ub)(unsigned char, unsigned char, unsigned char);
typedef void (WINAPI *v_ptr)(int, int, int, const void *);
typedef void (WINAPI *v_iii_draw)(int, int, int);
typedef void (WINAPI *v_ii_fv)(int, int, const float *);
#define glColor4d GLF(27, v_4d)
#define glColor4ub GLF(35, v_4ub)
#define glColor3ub GLF(19, v_3ub)
typedef void (WINAPI *v_fv)(const float *);
#define glColor4fv GLF(30, v_fv)
#define glColorPointer GLF(308, v_ptr)
#define glVertexPointer GLF(321, v_ptr)
#define glEnableClientState GLF(313, v_i)
#define glDisableClientState GLF(309, v_i)
#define glDrawArrays GLF(310, v_iii_draw)
#define glMaterialfv GLF(170, v_ii_fv)
#define glLightModelfv GLF(164, v_i_fv)
static const unsigned char zvc_band[] = {1, 2, 3, 5, 31, 64, 100, 127, 128, 129, 200, 254, 255};
static float zvc_vals[1024];
static unsigned zvc_n;
static void zvc_set(void)
{
    zvc_n = 0;
    for (int n = 0; n <= 256; n++) zvc_vals[zvc_n++] = (float)n / 256.0f;                     /* 257 exact */
    for (int n = 1; n <= 256; n++) zvc_vals[zvc_n++] = nextafterf((float)n / 256.0f, -1.0f);  /* 256 below */
    for (int n = 0; n <= 255; n++) zvc_vals[zvc_n++] = nextafterf((float)n / 256.0f, 2.0f);   /* 256 above */
    for (int n = 0; n <= 255; n++) zvc_vals[zvc_n++] = (float)n / 255.0f;                     /* 256 ubyte values */
}
static int run_zvc(DWORD *tbl)
{
    static const float range[] = {-1.0f, -0.5f, -1e-30f, -0.0f, 1.0000001f, 1.5f, 2.0f, 255.0f, 1e30f, -1.5f, -3.0f};
    static float arr[1024 * 4], pos[1024 * 3];
    zvc_set();
    mark("v_points"); glBegin(0);
    for (unsigned i = 0; i < zvc_n; i++) { float v = zvc_vals[i]; glColor4f(v, v, v, v); glVertex3f(0, 0, 0); }
    glEnd(); glFinish();
    /* the bands around each step: v = (n + d) / 256 for d = -2^-j and +2^-j, j = 1..24, n in zvc_band */
    mark("v_band"); glBegin(0);
    for (unsigned b = 0; b < sizeof zvc_band / sizeof zvc_band[0]; b++)
        for (int j = 1; j <= 24; j++)
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                float v = (float)(((double)zvc_band[b] + sgn * ldexp(1.0, -j)) / 256.0);
                glColor4f(v, v, v, v); glVertex3f(0, 0, 0);
            }
    glEnd(); glFinish();
    mark("v_chan"); glBegin(0);
    for (unsigned i = 0; i < zvc_n; i++) {
        float v = zvc_vals[i], w = zvc_vals[(i + 300) % zvc_n], x = zvc_vals[(i + 600) % zvc_n], y = zvc_vals[(i + 900) % zvc_n];
        glColor4f(v, w, x, y); glVertex3f(0, 0, 0);
    }
    glEnd(); glFinish();
    mark("v_range"); glBegin(0);
    for (unsigned i = 0; i < sizeof range / sizeof range[0]; i++) { float v = range[i]; glColor4f(v, v, v, v); glVertex3f(0, 0, 0); }
    glEnd(); glFinish();
    mark("v_4d"); glBegin(0);
    for (unsigned i = 0; i < zvc_n; i++) { double v = zvc_vals[i]; glColor4d(v, v, v, v); glVertex3f(0, 0, 0); }
    glEnd(); glFinish();
    mark("v_4fv"); glBegin(0);
    for (unsigned i = 0; i < zvc_n; i++) { float c[4] = {zvc_vals[i], zvc_vals[i], zvc_vals[i], zvc_vals[i]}; glColor4fv(c); glVertex3f(0, 0, 0); }
    glEnd(); glFinish();
    mark("v_4ub"); glBegin(0);
    for (int n = 0; n <= 255; n++) { glColor4ub((unsigned char)n, (unsigned char)n, (unsigned char)n, (unsigned char)n); glVertex3f(0, 0, 0); }
    glEnd(); glFinish();
    mark("v_3f"); glBegin(0);
    for (unsigned i = 0; i < 257; i++) { float v = zvc_vals[i]; glColor3f(v, v, v); glVertex3f(0, 0, 0); }
    glEnd(); glFinish();
    mark("v_3ub"); glBegin(0);
    for (int n = 0; n <= 255; n++) { glColor3ub((unsigned char)n, (unsigned char)n, (unsigned char)n); glVertex3f(0, 0, 0); }
    glEnd(); glFinish();
    mark("v_tri"); glBegin(4);
    for (unsigned i = 0; i + 2 < zvc_n; i += 3) {
        for (unsigned k = 0; k < 3; k++) { float v = zvc_vals[i + k]; glColor4f(v, v, v, v); glVertex3f(k == 1 ? 0.5f : -0.5f, k == 2 ? 0.5f : -0.5f, 0); }
    }
    glEnd(); glFinish();
    glShadeModel(0x1D00);
    mark("v_flat"); glBegin(4);
    for (unsigned i = 0; i + 2 < zvc_n; i += 3) {
        for (unsigned k = 0; k < 3; k++) { float v = zvc_vals[i + k]; glColor4f(v, v, v, v); glVertex3f(k == 1 ? 0.5f : -0.5f, k == 2 ? 0.5f : -0.5f, 0); }
    }
    glEnd(); glFinish();
    glShadeModel(0x1D01);
    mark("v_lines"); glBegin(1);
    for (unsigned i = 0; i + 1 < zvc_n; i += 2) {
        for (unsigned k = 0; k < 2; k++) { float v = zvc_vals[i + k]; glColor4f(v, v, v, v); glVertex3f(k ? 0.5f : -0.5f, 0, 0); }
    }
    glEnd(); glFinish();
    for (unsigned i = 0; i < zvc_n; i++) {
        for (unsigned k = 0; k < 4; k++) arr[i * 4 + k] = zvc_vals[i];
        pos[i * 3] = pos[i * 3 + 1] = pos[i * 3 + 2] = 0;
    }
    glEnableClientState(0x8074); glEnableClientState(0x8076);
    glVertexPointer(3, 0x1406, 0, pos);
    mark("v_array"); glColorPointer(4, 0x1406, 0, arr); glDrawArrays(0, 0, (int)zvc_n); glFinish();
    {
        static unsigned char ub[256 * 4];
        for (int n = 0; n < 256; n++) for (int k = 0; k < 4; k++) ub[n * 4 + k] = (unsigned char)n;
        mark("v_array_ub"); glColorPointer(4, 0x1401, 0, ub); glDrawArrays(0, 0, 256); glFinish();
    }
    glDisableClientState(0x8076); glDisableClientState(0x8074);
    {
        /* lit: no light enabled, scene ambient zero: the colour is the emission, alpha the
         * diffuse alpha (OpenGL 1.3, Section 2.13.1) */
        static const float zero[4] = {0, 0, 0, 0};
        glLightModelfv(0x0B53, zero);
        glMaterialfv(0x0408, 0x1200, zero);
        glEnable(0x0B50);
        mark("v_lit"); glBegin(0);
        for (unsigned i = 0; i < zvc_n; i++) {
            float v = zvc_vals[i], e[4] = {v, v, v, 1}, d[4] = {0, 0, 0, v};
            glMaterialfv(0x0408, 0x1600, e); glMaterialfv(0x0408, 0x1201, d); glVertex3f(0, 0, 0);
        }
        glEnd(); glFinish();
        glDisable(0x0B50);
    }
    return 1;
}
static int run_scene7(DWORD *tbl, const char *scene)
{
    static unsigned char bits[4096];
    if (!strcmp(scene, "zvc")) return run_zvc(tbl);
    if (!strcmp(scene, "zclip")) {
        /* Round 7: the clip words of the 3D clear (Section 7.2) for scissored and partial clears. */
        glEnable(0x0B90); glClearStencil(3); glClearDepth(0.5);
        mark("x_full"); glClear(0x500); glFinish();
        mark("x_sc"); glEnable(0x0C11); glScissor(10, 20, 30, 40); glClear(0x500); glFinish();
        mark("x_sc_s"); glClear(0x400); glFinish();
        mark("x_sc_z"); glClear(0x100); glFinish();
        mark("x_sc_edge"); glScissor(200, 230, 100, 100); glClear(0x500); glFinish();
        mark("x_sc_neg"); glScissor(-5, -7, 20, 30); glClear(0x500); glFinish();
        mark("x_sc_1"); glScissor(0, 255, 256, 1); glClear(0x500); glFinish();
        mark("x_sc_empty"); glScissor(10, 10, 0, 5); glClear(0x500); glFinish();
        glDisable(0x0C11);
        mark("x_vp"); glViewport(10, 20, 30, 40); glClear(0x500); glFinish(); glViewport(0, 0, win_w, win_h);
        mark("x_full2"); glClear(0x500); glFinish();
        return 1;
    }
    if (strcmp(scene, "zbm")) return 0;
    for (unsigned i = 0; i < sizeof bits; i++) bits[i] = (unsigned char)(i * 37u + 11u);
    bits[0] = 0xa0; bits[1] = 0x50;
    glPixelStorei(0x0CF5, 1);
#define BM(name, body) do { mark(name); body; glFinish(); if (!bm_cache) bm_cache = last_surf; bm_dump(name); } while (0)
    BM("bm_basic", (bm_pos(tbl, 8.25f, 8.25f), glBitmap(4, 2, 0, 0, 0, 0, bits)));
    BM("bm_colour", (glColor4f(1, 0.5f, 0.25f, 0.75f), bm_pos(tbl, 20.25f, 8.25f), glColor3f(0, 1, 0),
                     glBitmap(4, 2, 0, 0, 0, 0, bits)));
    glColor4f(1, 1, 1, 1);
    BM("bm_orig", (bm_pos(tbl, 40.25f, 8.25f), glBitmap(4, 2, 1.5f, 0.5f, 0, 0, bits)));
    BM("bm_int", (bm_pos(tbl, 48, 8), glBitmap(4, 2, 0, 0, 0, 0, bits)));
    BM("bm_13x5", (bm_pos(tbl, 60.25f, 8.25f), glBitmap(13, 5, 0, 0, 0, 0, bits)));
    BM("bm_1x1", (bm_pos(tbl, 80.25f, 8.25f), glBitmap(1, 1, 0, 0, 0, 0, bits)));
    BM("bm_9x1", (bm_pos(tbl, 84.25f, 8.25f), glBitmap(9, 1, 0, 0, 0, 0, bits)));
    BM("bm_two", (bm_pos(tbl, 8.25f, 40.25f), glBitmap(4, 2, 0, 0, 6, 1, bits), glBitmap(13, 5, 0, 0, 0, 0, bits)));
    BM("bm_move", (bm_pos(tbl, 8.25f, 50.25f), glBitmap(0, 0, 0, 0, 10, 2, 0), glBitmap(4, 2, 0, 0, 0, 0, bits)));
    BM("bm_zero", (bm_pos(tbl, 8.25f, 60.25f), glBitmap(0, 0, 0, 0, 10, 2, 0)));
    BM("bm_lsb", (glPixelStorei(0x0CF1, 1), bm_pos(tbl, 8.25f, 70.25f), glBitmap(4, 2, 0, 0, 0, 0, bits),
                  glPixelStorei(0x0CF1, 0)));
    BM("bm_skip", (glPixelStorei(0x0CF2, 32), glPixelStorei(0x0CF4, 3), glPixelStorei(0x0CF3, 1),
                   bm_pos(tbl, 8.25f, 80.25f), glBitmap(5, 2, 0, 0, 0, 0, bits),
                   glPixelStorei(0x0CF2, 0), glPixelStorei(0x0CF4, 0), glPixelStorei(0x0CF3, 0)));
    BM("bm_align4", (glPixelStorei(0x0CF5, 4), bm_pos(tbl, 8.25f, 90.25f), glBitmap(13, 3, 0, 0, 0, 0, bits),
                     glPixelStorei(0x0CF5, 1)));
    BM("bm_lsb_tri", (glPixelStorei(0x0CF1, 1), tri(tbl, 0, 0, 0), bm_pos(tbl, 8.25f, 70.25f), glBitmap(4, 2, 0, 0, 0, 0, bits)));
    BM("bm_lsb_next", (bm_pos(tbl, 8.25f, 70.25f), glBitmap(4, 2, 0, 0, 0, 0, bits)));
    glPixelStorei(0x0CF1, 0);
    BM("bm_align4_tri", (glPixelStorei(0x0CF5, 4), tri(tbl, 0, 0, 0), bm_pos(tbl, 8.25f, 90.25f),
                         glBitmap(13, 3, 0, 0, 0, 0, bits), glPixelStorei(0x0CF5, 1)));
    BM("bm_33x17", (bm_pos(tbl, 100.25f, 30.25f), glBitmap(33, 17, 0, 0, 0, 0, bits)));
    BM("bm_64x64", (bm_pos(tbl, 150.25f, 30.25f), glBitmap(64, 64, 0, 0, 0, 0, bits)));
    BM("bm_300x3", (bm_pos(tbl, 0.25f, 100.25f), glBitmap(300, 3, 0, 0, 0, 0, bits)));
    BM("bm_3x200", (bm_pos(tbl, 230.25f, 10.25f), glBitmap(3, 200, 0, 0, 0, 0, bits)));
    BM("bm_1100x2", (bm_pos(tbl, 0.25f, 120.25f), glBitmap(1100, 2, 0, 0, 0, 0, bits)));
    BM("bm_600x40", (bm_pos(tbl, 0.25f, 130.25f), glBitmap(600, 40, 0, 0, 0, 0, bits)));
    BM("bm_z", (glRasterPos3f(2.0f * 8.25f / (float)win_w - 1.0f, 2.0f * 100.25f / (float)win_h - 1.0f, 0.5f),
                glBitmap(4, 2, 0, 0, 0, 0, bits)));
    BM("bm_w", (glRasterPos4f(2.0f * (2.0f * 8.25f / (float)win_w - 1.0f), 2.0f * (2.0f * 110.25f / (float)win_h - 1.0f), 0, 2),
                glBitmap(4, 2, 0, 0, 0, 0, bits)));
    BM("bm_depth", (glEnable(0x0B71), glDepthFunc(0x0203), bm_pos(tbl, 8.25f, 120.25f), glBitmap(4, 2, 0, 0, 0, 0, bits),
                    glDisable(0x0B71)));
    BM("bm_fog", (glEnable(0x0B60), bm_pos(tbl, 8.25f, 130.25f), glBitmap(4, 2, 0, 0, 0, 0, bits), glDisable(0x0B60)));
    BM("bm_blend", (glEnable(0x0BE2), glBlendFunc(0x0302, 0x0303), glEnable(0x0BC0), glAlphaFunc(0x0204, 0.5f),
                    bm_pos(tbl, 8.25f, 140.25f), glBitmap(4, 2, 0, 0, 0, 0, bits), glDisable(0x0BE2), glDisable(0x0BC0)));
    BM("bm_scissor", (glEnable(0x0C11), glScissor(4, 100, 30, 60), bm_pos(tbl, 8.25f, 150.25f),
                      glBitmap(4, 2, 0, 0, 0, 0, bits), glDisable(0x0C11)));
    BM("bm_cmask", (glColorMask(1, 0, 1, 1), bm_pos(tbl, 8.25f, 160.25f), glBitmap(4, 2, 0, 0, 0, 0, bits),
                    glColorMask(1, 1, 1, 1)));
    BM("bm_cull", (glEnable(0x0B44), glCullFace(0x0405), bm_pos(tbl, 8.25f, 165.25f), glBitmap(4, 2, 0, 0, 0, 0, bits)));
    BM("bm_cull_front", (glCullFace(0x0404), bm_pos(tbl, 20.25f, 165.25f), glBitmap(4, 2, 0, 0, 0, 0, bits),
                         glCullFace(0x0405), glDisable(0x0B44)));
    BM("bm_front", (glDrawBuffer(0x0404), bm_pos(tbl, 8.25f, 170.25f), glBitmap(4, 2, 0, 0, 0, 0, bits), glDrawBuffer(0x0405)));
    {
        static uint32_t texels[8 * 8];
        unsigned tx;
        for (int i = 0; i < 64; i++) texels[i] = ((i ^ (i >> 3)) & 1) ? 0xff0000ffu : 0xffffffffu;
        glGenTextures(1, &tx); glBindTexture(0x0DE1, tx);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 0x1908, 8, 8, 0, 0x1908, 0x1401, texels);
        glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x2100);
        BM("bm_tex_before", textri(tbl));
        BM("bm_tex", (bm_pos(tbl, 8.25f, 180.25f), glBitmap(4, 2, 0, 0, 0, 0, bits)));
        BM("bm_tex_after", textri(tbl));
        BM("bm_tex_batch", (textri(tbl), bm_pos(tbl, 8.25f, 190.25f), glBitmap(4, 2, 0, 0, 0, 0, bits), textri(tbl)));
        glDisable(0x0DE1);
    }
    {
        static uint32_t lv[16 * 16];
        unsigned tm; glGenTextures(1, &tm); glBindTexture(0x0DE1, tm);
        for (int l = 0, s = 16; s >= 1; l++, s /= 2) {
            for (int i = 0; i < s * s; i++) lv[i] = pattern(i, l + 1);
            glTexImage2D(0x0DE1, l, 0x1908, s, s, 0, 0x1908, 0x1401, lv);
        }
        glTexParameteri(0x0DE1, 0x2801, 0x2703); glTexParameteri(0x0DE1, 0x2800, 0x2601);
        glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x1E01);
        BM("bm_mip_before", textri(tbl));
        BM("bm_mip", (bm_pos(tbl, 30.25f, 180.25f), glBitmap(4, 2, 0, 0, 0, 0, bits)));
        glDisable(0x0DE1);
    }
    {
        void (WINAPI *active)(int) = ext("glActiveTextureARB");
        void (WINAPI *mtc)(int, float, float) = ext("glMultiTexCoord2fARB");
        static uint32_t a[16 * 16], b[16 * 16];
        unsigned t2[2];
        for (int i = 0; i < 256; i++) { a[i] = pattern(i, 1); b[i] = pattern(i, 2); }
        glGenTextures(2, t2);
        active(0x84C0); glBindTexture(0x0DE1, t2[0]); glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, a); glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x2100);
        active(0x84C1); glBindTexture(0x0DE1, t2[1]); glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, b); glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x2100);
        BM("bm_mt_before", (glBegin(4), glColor4f(1, 0, 0, 1), mtc(0x84C0, 0, 0), mtc(0x84C1, 0.5f, 0), glVertex3f(-0.5f, -0.5f, 0),
                            mtc(0x84C0, 1, 0), mtc(0x84C1, 1, 0.5f), glVertex3f(0.5f, -0.5f, 0),
                            mtc(0x84C0, 0, 1), mtc(0x84C1, 0, 1), glVertex3f(0, 0.5f, 0), glEnd()));
        BM("bm_mt", (bm_pos(tbl, 40.25f, 180.25f), glBitmap(4, 2, 0, 0, 0, 0, bits)));
        glDisable(0x0DE1); active(0x84C0); glDisable(0x0DE1);
    }
    BM("bm_tri_batch", (tri(tbl, 0, 0, 0), bm_pos(tbl, 8.25f, 200.25f), glBitmap(4, 2, 0, 0, 0, 0, bits), tri(tbl, 0, 0, 0)));
    BM("bm_invalid", (glRasterPos2f(5, 5), glBitmap(4, 2, 0, 0, 0, 0, bits)));
    /* For comparison, the vertex colours' quantisation: the same values on points. */
    mark("vc_points"); glBegin(0);
    for (int k = 0; k <= 1020; k++) { float v = (float)k / 1020.0f; glColor4f(v, v, v, v); glVertex3f(0, 0, 0); }
    glEnd(); glFinish();
    /* The raster colour's quantisation: v = k / 1020 in every channel, one 1x1 bitmap each. */
    mark("bm_qc");
    for (int k = 0; k <= 1020; k++) {
        float v = (float)k / 1020.0f;
        glColor4f(v, v, v, v); bm_pos(tbl, 8.25f, 8.25f); glBitmap(1, 1, 0, 0, 0, 0, bits);
    }
    glFinish();
#undef BM
    return 1;
}
#include "sisload_lit.inc"
static int run_scene3(DWORD *tbl, const char *scene)
{
    if (!strcmp(scene, "fog2")) {
        float c[4] = {0.25f, 0.5f, 0.75f, 1};
        frustum_setup(tbl);
        glEnable(0x0B60); glFogfv(0x0B66, c);
        mark("f_linear"); glFogi(0x0B65, 0x2601); glFogf(0x0B63, 2.0f); glFogf(0x0B64, 6.0f); tri_at(tbl, -3); glFinish();
        mark("f_linear2"); glFogf(0x0B63, 1.0f); glFogf(0x0B64, 9.0f); tri_at(tbl, -3); glFinish();
        mark("f_exp"); glFogi(0x0B65, 0x0800); glFogf(0x0B62, 0.25f); tri_at(tbl, -3); glFinish();
        mark("f_exp_d"); glFogf(0x0B62, 0.5f); tri_at(tbl, -3); glFinish();
        mark("f_exp2"); glFogi(0x0B65, 0x0801); glFogf(0x0B62, 0.25f); tri_at(tbl, -3); glFinish();
        mark("f_mv"); glFogi(0x0B65, 0x2601); glFogf(0x0B63, 2.0f); glFogf(0x0B64, 6.0f);
        glMatrixMode(0x1700); glTranslatef(0.25f, 0.5f, -3); tri_at(tbl, 0); glFinish(); glLoadIdentity();
        mark("f_nicest"); glHint(0x0C54, 0x1102); tri_at(tbl, -3); glFinish();
        mark("f_off"); glDisable(0x0B60); tri_at(tbl, -3); glFinish();
        return 1;
    }
    if (!strcmp(scene, "mv")) {
        frustum_setup(tbl);
        mark("mv_translate"); glMatrixMode(0x1700); glTranslatef(0.25f, 0.5f, -3); tri_at(tbl, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "stencil")) {
        static const int fn[8] = {0x0200, 0x0201, 0x0202, 0x0203, 0x0204, 0x0205, 0x0206, 0x0207};
        static const char *fnm[8] = {"s0200", "s0201", "s0202", "s0203", "s0204", "s0205", "s0206", "s0207"};
        mark("s_clear"); glClearStencil(5); glClear(0x400); glFinish();
        mark("s_clear_zs"); glClearDepth(0.5); glClearStencil(0xA5); glClear(0x500); glFinish();
        mark("s_clear_mask"); glStencilMask(0x0F); glClearStencil(0x33); glClear(0x400); glFinish(); glStencilMask(0xFF);
        glEnable(0x0B90);
        for (int i = 0; i < 8; i++) { mark(fnm[i]); glStencilFunc(fn[i], 3, 0xFF); tri(tbl, 0, 0, 0); glFinish(); }
        mark("s_refmask"); glStencilFunc(0x0202, 0x5A, 0x3C); tri(tbl, 0, 0, 0); glFinish();
        glStencilFunc(0x0207, 0x12, 0xFF);
        mark("s_op_kzr"); glStencilOp(0x1E00, 0, 0x1E01); tri(tbl, 0, 0, 0); glFinish();
        mark("s_op_idi"); glStencilOp(0x1E02, 0x1E03, 0x150A); tri(tbl, 0, 0, 0); glFinish();
        mark("s_op_wrap"); glStencilOp(0x8507, 0x8508, 0x1E00); tri(tbl, 0, 0, 0); glFinish();
        glEnable(0x0B71); glDepthFunc(0x0201);
        mark("s_op_z"); glStencilOp(0x1E01, 0x1E02, 0x1E03); tri(tbl, 0, 0, 0); glFinish();
        mark("s_wmask"); glStencilMask(0x0F); tri(tbl, 0, 0, 0); glFinish(); glStencilMask(0xFF);
        glDisable(0x0B71);
        mark("s_off"); glDisable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zslayout")) {
        /* Round 4: when the ICD moves 0x8B08 between the 32-bit and the 24/8 stencil layout. */
        glEnable(0x0B71); glDepthFunc(0x0201);
        mark("l_depth"); tri(tbl, 0, 0, 0); glFinish();
        mark("l_zclear0"); glClearDepth(1.0); glClear(0x100); glFinish();
        /* The harness executes no engine command: plant 32-bit depth words in the depth surface
         * (offset ZS_DEPTH, the 8B14 the ICD programs here; the test checks it) and log them
         * around the first stencil use, to see what the ICD does to the existing depth contents. */
        static const uint32_t planted[4] = {0x02000000u, 0x01f80000u, 0x01f00000u, 0x01fc0000u};
        uint32_t *zs = (uint32_t *)(vram + ZS_DEPTH);
        for (int i = 0; i < 4; i++) { zs[i] = planted[i]; zs[256 * 200 + 200 + i] = planted[i] | 0xfc000000u; }
        for (int i = 0; i < 4; i++) lg("ZSWORD before %d %08x %08x\n", i, zs[i], zs[256 * 200 + 200 + i]);
        mark("l_sten_on"); glEnable(0x0B90); glStencilFunc(0x0207, 1, 0xFF); tri(tbl, 0, 0, 0); glFinish();
        for (int i = 0; i < 4; i++) lg("ZSWORD switched %d %08x %08x\n", i, zs[i], zs[256 * 200 + 200 + i]);
        mark("l_sten_off"); glDisable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        glEnable(0x0B90); glDisable(0x0B90);
        for (int i = 0; i < 4; i++) lg("ZSWORD again %d %08x %08x\n", i, zs[i], zs[256 * 200 + 200 + i]);
        mark("l_zclear1"); glClear(0x100); glFinish();
        mark("l_after_z1"); tri(tbl, 0, 0, 0); glFinish();
        mark("l_sclear"); glClearStencil(1); glClear(0x400); glFinish();
        mark("l_after_s"); tri(tbl, 0, 0, 0); glFinish();
        mark("l_zclear2"); glClear(0x100); glFinish();
        mark("l_after_z2"); tri(tbl, 0, 0, 0); glFinish();
        mark("l_nodepth"); glDisable(0x0B71); tri(tbl, 0, 0, 0); glFinish();
        mark("l_sten_on2"); glEnable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zstrigger")) {
        /* Round 4: glClearStencil(0) + a stencil clear, then glClearStencil(non-zero) alone. */
        glEnable(0x0B71); glDepthFunc(0x0201);
        mark("t_cs0"); glClearStencil(0); glClear(0x400); glFinish();
        mark("t_tri0"); tri(tbl, 0, 0, 0); glFinish();
        mark("t_cs5"); glClearStencil(5); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (zs_orders(tbl, scene)) return 1;
    if (run_scene6(tbl, scene)) return 1;
    if (run_scene7(tbl, scene)) return 1;
    if (lit_scenes(tbl, scene)) return 1;
    if (run_big(tbl, scene)) return 1;
    if (run_litcap(tbl, scene)) return 1;
    if (run_big2(tbl, scene)) return 1;
    if (run_pkb(tbl, scene) || run_pkx(tbl, scene)) return 1;      /* round 11 */
    if (run_zext(tbl, scene)) return 1;                            /* round 12 */
    if (!strcmp(scene, "cull")) {
        glEnable(0x0B44);
        mark("c_back"); glCullFace(0x0405); tri(tbl, 0, 0, 0); glFinish();
        mark("c_front"); glCullFace(0x0404); tri(tbl, 0, 0, 0); glFinish();
        mark("c_both"); glCullFace(0x0408); tri(tbl, 0, 0, 0); glFinish();
        mark("c_cw_back"); glFrontFace(0x0900); glCullFace(0x0405); tri(tbl, 0, 0, 0); glFinish();
        mark("c_cw_front"); glCullFace(0x0404); tri(tbl, 0, 0, 0); glFinish();
        glFrontFace(0x0901); glDisable(0x0B44);
        mark("c_off"); tri(tbl, 0, 0, 0); glFinish();
        mark("c_polyline"); glPolygonMode(0x0408, 0x1B01); tri(tbl, 0, 0, 0); glFinish(); glPolygonMode(0x0408, 0x1B02);
        return 1;
    }
    if (!strcmp(scene, "mip")) {
        static uint32_t lv[16 * 16];
        unsigned t; glGenTextures(1, &t); glBindTexture(0x0DE1, t);
        for (int l = 0, s = 16; s >= 1; l++, s /= 2) {
            for (int i = 0; i < s * s; i++) lv[i] = pattern(i, l + 1);
            glTexImage2D(0x0DE1, l, 0x1908, s, s, 0, 0x1908, 0x1401, lv);
        }
        glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x1E01);
        static const int mf[6] = {0x2700, 0x2701, 0x2702, 0x2703, 0x2600, 0x2601};
        static const char *mn[6] = {"m_nn", "m_ln", "m_nl", "m_ll", "m_n_nomip", "m_l_nomip"};
        for (int i = 0; i < 6; i++) {
            mark(mn[i]); glTexParameteri(0x0DE1, 0x2801, mf[i]); glTexParameteri(0x0DE1, 0x2800, i & 1 ? 0x2601 : 0x2600);
            textri(tbl); glFinish();
        }
        mark("m_magn_minl"); glTexParameteri(0x0DE1, 0x2801, 0x2703); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        textri(tbl); glFinish();
        mark("m_rect"); { static uint32_t r[32 * 8]; for (int i = 0; i < 256; i++) r[i] = pattern(i, 9);
          unsigned u; glGenTextures(1, &u); glBindTexture(0x0DE1, u);
          for (int l = 0, w = 32, h = 8; w >= 1 || h >= 1; l++) {
              glTexImage2D(0x0DE1, l, 0x1908, w ? w : 1, h ? h : 1, 0, 0x1908, 0x1401, r);
              if (w <= 1 && h <= 1) break;
              w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
          }
          glTexParameteri(0x0DE1, 0x2801, 0x2703); glTexParameteri(0x0DE1, 0x2800, 0x2601); }
        textri(tbl); glFinish();
        return 1;
    }
    if (!strcmp(scene, "filters")) {
        static uint32_t lv[16 * 16];
        static const int mf[6] = {0x2600, 0x2601, 0x2700, 0x2701, 0x2702, 0x2703};
        unsigned t[2]; glGenTextures(2, t);
        glBindTexture(0x0DE1, t[0]);
        for (int l = 0, s = 16; s >= 1; l++, s /= 2) {
            for (int i = 0; i < s * s; i++) lv[i] = pattern(i, l + 1);
            glTexImage2D(0x0DE1, l, 0x1908, s, s, 0, 0x1908, 0x1401, lv);
        }
        glBindTexture(0x0DE1, t[1]);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, lv);
        glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x1E01);
        for (int o = 0; o < 2; o++) {
            glBindTexture(0x0DE1, t[o]);
            for (int mag = 0; mag < 2; mag++)
                for (int i = 0; i < (o ? 2 : 6); i++) {
                    char nm[32]; snprintf(nm, sizeof nm, "%s_%04x_%04x", o ? "single" : "chain", mf[i], 0x2600 + mag);
                    mark(nm); glTexParameteri(0x0DE1, 0x2801, mf[i]); glTexParameteri(0x0DE1, 0x2800, 0x2600 + mag);
                    textri(tbl); glFinish();
                }
        }
        glBindTexture(0x0DE1, t[0]); glTexParameteri(0x0DE1, 0x2801, 0x2703); glTexParameteri(0x0DE1, 0x2800, 0x2601);
        mark("lod_base1"); glTexParameteri(0x0DE1, 0x813C, 1); textri(tbl); glFinish();
        mark("lod_max2"); glTexParameteri(0x0DE1, 0x813C, 0); glTexParameteri(0x0DE1, 0x813D, 2); textri(tbl); glFinish();
        mark("lod_bias"); glTexParameteri(0x0DE1, 0x813D, 1000); { typedef void (WINAPI *v_iif)(int, int, float);
          ((v_iif)(uintptr_t)tbl[1 + 184])(0x2300 + 0x2001 - 0x2300 + 0x8500 - 0x2001, 0x8501, 1.5f); } textri(tbl); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zread")) {
        /* The ICD's own CPU read-back decodes the depth/stencil words it finds in video memory. */
        typedef void (WINAPI *v_rp)(int, int, int, int, int, int, void *);
        static const uint32_t words[16] = {0x02000000, 0x01f80000, 0x01f00000, 0x01fc0000, 0x00ffffff, 0x01000000,
            0x5a000000, 0x5a01f800, 0xff000000, 0x000000ff, 0x80000000, 0x7fffffff, 0x00800000, 0x01ffffff,
            0x12345678, 0xffffffff};
        static const uint16_t w16[4] = {0xffff, 0x8000, 0x0001, 0x1234};
        glClearDepth(1.0); glClear(0x100); glFinish();
        unsigned pitch = 1024, bpp = getenv("SIS_ZBPP") ? atoi(getenv("SIS_ZBPP")) : 32;
        for (unsigned y = 0; y < 256; y++)
            for (unsigned x = 0; x < 16; x++) {
                if (bpp == 32) *(uint32_t *)(vram + 0x1040000 + y * pitch + 4 * x) = words[x];
                else *(uint16_t *)(vram + 0x1040000 + y * 512 + 2 * x) = w16[x & 3];
            }
        mark("zread");
        static float z[16]; static uint8_t s[16]; static uint32_t zi[16];
        ((v_rp)(uintptr_t)tbl[1 + 256])(0, 0, 16, 1, 0x1902, 0x1406, z);
        ((v_rp)(uintptr_t)tbl[1 + 256])(0, 0, 16, 1, 0x1901, 0x1401, s);
        ((v_rp)(uintptr_t)tbl[1 + 256])(0, 0, 16, 1, 0x1902, 0x1405, zi);
        for (int i = 0; i < 16; i++) lg("ZREAD word=%08x depth=%.9g (%08x) uint=%08x stencil=%u\n", bpp == 32 ? words[i] : w16[i & 3], z[i], *(uint32_t *)&z[i], zi[i], s[i]);
        return 1;
    }
    if (!strcmp(scene, "mtenv")) {
        void (WINAPI *active)(int) = ext("glActiveTextureARB");
        void (WINAPI *mtc)(int, float, float) = ext("glMultiTexCoord2fARB");
        static uint32_t a[16 * 16]; for (int i = 0; i < 256; i++) a[i] = pattern(i, 1);
        static uint8_t px[16 * 16 * 4]; for (int i = 0; i < (int)sizeof px; i++) px[i] = (uint8_t)(i * 37 + 11);
        static const float ec[4] = {0.25f, 0.5f, 0.75f, 0.5f};
        unsigned t[2]; glGenTextures(2, t);
        active(0x84C0); glBindTexture(0x0DE1, t[0]); glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, a); glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x2100);
        active(0x84C1); glBindTexture(0x0DE1, t[1]); glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glEnable(0x0DE1); glTexEnvfv(0x2300, 0x2201, (int)(uintptr_t)ec);
        static const int env[5] = {0x2100, 0x1E01, 0x2101, 0x0BE2, 0x0104};
        static const char *en[5] = {"modulate", "replace", "decal", "blend", "add"};
        static const struct { int internal, format; const char *name; } fm[6] = {
            {0x1907, 0x1907, "u1_rgb"}, {0x1909, 0x1909, "u1_lum"}, {0x190A, 0x190A, "u1_la"},
            {0x1906, 0x1906, "u1_alpha"}, {0x8049, 0x1909, "u1_int"}, {0x1908, 0x1908, "u1_rgba"}};
        for (int f = 0; f < 6; f++)
            for (int i = 0; i < 5; i++) {
                char nm[40]; snprintf(nm, sizeof nm, "%s_%s", fm[f].name, en[i]);
                glTexImage2D(0x0DE1, 0, fm[f].internal, 16, 16, 0, fm[f].format, 0x1401, px);
                mark(nm); glTexEnvi(0x2300, 0x2200, env[i]);
                glBegin(4);
                glColor4f(1, 0, 0, 1); mtc(0x84C0, 0, 0); mtc(0x84C1, 0.5f, 0); glVertex3f(-0.5f, -0.5f, 0);
                glColor4f(0, 1, 0, 0.5f); mtc(0x84C0, 1, 0); mtc(0x84C1, 1, 0.5f); glVertex3f(0.5f, -0.5f, 0);
                glColor4f(0, 0, 1, 0.25f); mtc(0x84C0, 0, 1); mtc(0x84C1, 0, 1); glVertex3f(0, 0.5f, 0);
                glEnd(); glFinish();
            }
        mark("u0_rgb_u1_rgba"); active(0x84C0); glTexImage2D(0x0DE1, 0, 0x1907, 16, 16, 0, 0x1907, 0x1401, px);
        active(0x84C1); glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, px); glTexEnvi(0x2300, 0x2200, 0x2100);
        glBegin(4);
        glColor4f(1, 0, 0, 1); mtc(0x84C0, 0, 0); mtc(0x84C1, 0.5f, 0); glVertex3f(-0.5f, -0.5f, 0);
        glColor4f(0, 1, 0, 0.5f); mtc(0x84C0, 1, 0); mtc(0x84C1, 1, 0.5f); glVertex3f(0.5f, -0.5f, 0);
        glColor4f(0, 0, 1, 0.25f); mtc(0x84C0, 0, 1); mtc(0x84C1, 0, 1); glVertex3f(0, 0.5f, 0);
        glEnd(); glFinish();
        return 1;
    }
    if (!strcmp(scene, "envc")) {
        static uint32_t a[16 * 16]; for (int i = 0; i < 256; i++) a[i] = pattern(i, 3);
        unsigned t; glGenTextures(1, &t); glBindTexture(0x0DE1, t);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, a); glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x0BE2);
        static const float ec[5][4] = {{0, 0, 0, 0}, {1, 0, 0, 1}, {0, 1, 0, 0.5f}, {0.1f, 0.2f, 0.3f, 0.4f}, {1, 1, 1, 1}};
        static const char *nm[5] = {"c_zero", "c_red", "c_green", "c_mix", "c_white"};
        for (int i = 0; i < 5; i++) { mark(nm[i]); glTexEnvfv(0x2300, 0x2201, (int)(uintptr_t)ec[i]); textri(tbl); glFinish(); }
        return 1;
    }
    if (!strcmp(scene, "wrap")) {
        static uint32_t a[16 * 16]; for (int i = 0; i < 256; i++) a[i] = pattern(i, 3);
        unsigned t; glGenTextures(1, &t); glBindTexture(0x0DE1, t);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, a); glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x1E01);
        static const int w[5] = {0x2901, 0x2900, 0x812F, 0x8370, 0x812D};
        static const char *n[5] = {"rep", "clamp", "edge", "mirror", "border"};
        for (int s = 0; s < 5; s++) for (int u = 0; u < 5; u++) {
            char nm[32]; snprintf(nm, sizeof nm, "w_%s_%s", n[s], n[u]);
            mark(nm); glTexParameteri(0x0DE1, 0x2802, w[s]); glTexParameteri(0x0DE1, 0x2803, w[u]); textri(tbl); glFinish();
        }
        return 1;
    }
    if (!strcmp(scene, "multitex")) {
        void (WINAPI *active)(int) = ext("glActiveTextureARB");
        void (WINAPI *mtc)(int, float, float) = ext("glMultiTexCoord2fARB");
        static uint32_t a[16 * 16], b[16 * 16];
        for (int i = 0; i < 256; i++) { a[i] = pattern(i, 1); b[i] = pattern(i, 2); }
        unsigned t[2]; glGenTextures(2, t);
        active(0x84C0); glBindTexture(0x0DE1, t[0]); glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, a); glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x2100);
        active(0x84C1); glBindTexture(0x0DE1, t[1]); glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, b); glEnable(0x0DE1);
        static const int env[5] = {0x2100, 0x1E01, 0x2101, 0x0BE2, 0x0104};
        static const char *en[5] = {"mt_modulate", "mt_replace", "mt_decal", "mt_blend", "mt_add"};
        for (int i = 0; i < 5; i++) {
            mark(en[i]); glTexEnvi(0x2300, 0x2200, env[i]);
            glBegin(4);
            glColor4f(1, 0, 0, 1); mtc(0x84C0, 0, 0); mtc(0x84C1, 0.5f, 0); glVertex3f(-0.5f, -0.5f, 0);
            glColor4f(0, 1, 0, 0.5f); mtc(0x84C0, 1, 0); mtc(0x84C1, 1, 0.5f); glVertex3f(0.5f, -0.5f, 0);
            glColor4f(0, 0, 1, 0.25f); mtc(0x84C0, 0, 1); mtc(0x84C1, 0, 1); glVertex3f(0, 0.5f, 0);
            glEnd(); glFinish();
        }
        mark("mt_unit1_only"); active(0x84C0); glDisable(0x0DE1); active(0x84C1); glTexEnvi(0x2300, 0x2200, 0x2100);
        glBegin(4);
        glColor4f(1, 0, 0, 1); mtc(0x84C1, 0.5f, 0); glVertex3f(-0.5f, -0.5f, 0);
        glColor4f(0, 1, 0, 0.5f); mtc(0x84C1, 1, 0.5f); glVertex3f(0.5f, -0.5f, 0);
        glColor4f(0, 0, 1, 0.25f); mtc(0x84C1, 0, 1); glVertex3f(0, 0.5f, 0);
        glEnd(); glFinish();
        return 1;
    }
    if (!strcmp(scene, "texenv")) {
        static uint32_t a[16 * 16]; for (int i = 0; i < 256; i++) a[i] = pattern(i, 3);
        unsigned t; glGenTextures(1, &t); glBindTexture(0x0DE1, t);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, a); glEnable(0x0DE1);
        static const float ec[4] = {0.25f, 0.5f, 0.75f, 0.5f};
        glTexEnvfv(0x2300, 0x2201, (int)(uintptr_t)ec);
        static const int env[5] = {0x2100, 0x1E01, 0x2101, 0x0BE2, 0x0104};
        static const char *en[5] = {"e_modulate", "e_replace", "e_decal", "e_blend", "e_add"};
        for (int i = 0; i < 5; i++) { mark(en[i]); glTexEnvi(0x2300, 0x2200, env[i]); textri(tbl); glFinish(); }
        static const struct { int internal, format; const char *name; } fm[6] = {
            {0x1907, 0x1907, "e_rgb"}, {0x1909, 0x1909, "e_lum"}, {0x190A, 0x190A, "e_la"},
            {0x1906, 0x1906, "e_alpha"}, {0x8049, 0x1909, "e_int"}, {0x1908, 0x1908, "e_rgba"}};
        static uint8_t px[16 * 16 * 4]; for (int i = 0; i < (int)sizeof px; i++) px[i] = (uint8_t)(i * 37 + 11);
        for (int f = 0; f < 6; f++)
            for (int i = 0; i < 5; i++) {
                char nm[40]; snprintf(nm, sizeof nm, "%s_%s", fm[f].name, en[i] + 2);
                glTexImage2D(0x0DE1, 0, fm[f].internal, 16, 16, 0, fm[f].format, 0x1401, px);
                mark(nm); glTexEnvi(0x2300, 0x2200, env[i]); textri(tbl); glFinish();
            }
        return 1;
    }
    if (!strcmp(scene, "formats")) {
        static const struct { int internal, format, type; const char *name; } fm[] = {
            {0x8056, 0x1908, 0x1401, "x_rgba4"}, {0x8057, 0x1908, 0x1401, "x_rgb5a1"}, {0x8050, 0x1907, 0x1401, "x_rgb5"},
            {0x8051, 0x1907, 0x1401, "x_rgb8"}, {0x8058, 0x1908, 0x1401, "x_rgba8"}, {0x8040, 0x1909, 0x1401, "x_l8"},
            {0x803C, 0x1906, 0x1401, "x_a8"}, {0x8045, 0x190A, 0x1401, "x_l8a8"}, {0x804B, 0x1909, 0x1401, "x_i8"},
            {0x8043, 0x190A, 0x1401, "x_l4a4"}, {3, 0x1907, 0x1401, "x_3"}, {4, 0x1908, 0x1401, "x_4"},
            {1, 0x1909, 0x1401, "x_1"}, {2, 0x190A, 0x1401, "x_2"}, {0x1907, 0x1907, 0x8363, "x_rgb_565"},
            {0x1908, 0x80E1, 0x1401, "x_bgra"}, {0x1908, 0x1908, 0x8033, "x_rgba_4444"}, {0x1908, 0x1908, 0x8034, "x_rgba_5551"},
            {0x803B, 0x1906, 0x1401, "x_a4"}, {0x803F, 0x1909, 0x1401, "x_l4"}, {0x804A, 0x1909, 0x1401, "x_i4"},
            {0x804F, 0x1907, 0x1401, "x_r3g3b2"}, {0x8055, 0x1907, 0x1401, "x_rgba2"}};
        static uint8_t px[16 * 16 * 4]; for (int i = 0; i < (int)sizeof px; i++) px[i] = (uint8_t)(i * 37 + 11);
        unsigned t; glGenTextures(1, &t); glBindTexture(0x0DE1, t);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x2100);
        for (unsigned f = 0; f < sizeof fm / sizeof fm[0]; f++) {
            mark(fm[f].name);
            glTexImage2D(0x0DE1, 0, fm[f].internal, 16, 16, 0, fm[f].format, fm[f].type, px);
            textri(tbl); glFinish();
            tex_dump(fm[f].name);
        }
        return 1;
    }
    if (!strcmp(scene, "narrow")) {
        static const struct { int w, h, internal, format, type; const char *name; } nm[] = {
            {4, 4, 0x1908, 0x1908, 0x1401, "n_rgba_4x4"}, {2, 2, 0x1908, 0x1908, 0x1401, "n_rgba_2x2"},
            {1, 1, 0x1908, 0x1908, 0x1401, "n_rgba_1x1"}, {8, 2, 0x1908, 0x1908, 0x1401, "n_rgba_8x2"},
            {2, 8, 0x1908, 0x1908, 0x1401, "n_rgba_2x8"}, {8, 8, 0x1907, 0x1907, 0x8363, "n_565_8x8"},
            {16, 1, 0x1908, 0x1908, 0x1401, "n_rgba_16x1"}, {1, 16, 0x1908, 0x1908, 0x1401, "n_rgba_1x16"},
            {32, 32, 0x1908, 0x1908, 0x1401, "n_rgba_32x32"}, {64, 4, 0x1908, 0x1908, 0x1401, "n_rgba_64x4"},
            {8, 8, 0x8040, 0x1909, 0x1401, "n_l8_8x8"}};
        static uint8_t px[64 * 64 * 4]; for (int i = 0; i < (int)sizeof px; i++) px[i] = (uint8_t)(i * 37 + 11);
        unsigned t; glGenTextures(1, &t); glBindTexture(0x0DE1, t);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glEnable(0x0DE1); glTexEnvi(0x2300, 0x2200, 0x2100);
        for (unsigned f = 0; f < sizeof nm / sizeof nm[0]; f++) {
            mark(nm[f].name);
            glTexImage2D(0x0DE1, 0, nm[f].internal, nm[f].w, nm[f].h, 0, nm[f].format, nm[f].type, px);
            textri(tbl); glFinish();
            tex_dump(nm[f].name);
        }
        return 1;
    }
    if (!strcmp(scene, "depthclr")) {
        glEnable(0x0B71); glDepthFunc(0x0201);
        mark("d_clear1"); glClearDepth(1.0); glClear(0x100); glFinish();
        mark("d_clear_half"); glClearDepth(0.5); glClear(0x100); glFinish();
        mark("d_clear_q"); glClearDepth(0.25); glClear(0x100); glFinish();
        mark("d_clear_cz"); glClearDepth(0.75); glClear(0x4100); glFinish();
        mark("d_tri"); tri(tbl, 0.1f, 0.2f, 0.3f); glFinish();
        mark("d_mask"); glDepthMask(0); tri(tbl, 0, 0, 0); glFinish(); glDepthMask(1);
        return 1;
    }
    if (!strcmp(scene, "clip")) {
        frustum_setup(tbl);
        mark("k_inside"); tri_at(tbl, -3); glFinish();
        mark("k_near"); glBegin(4);
        glColor3f(1, 0, 0); glVertex3f(-1, -1, -3);
        glColor3f(0, 1, 0); glVertex3f(1, -1, -3);
        glColor3f(0, 0, 1); glVertex3f(0, 0.5f, -0.5f);
        glEnd(); glFinish();
        mark("k_behind"); glBegin(4);
        glColor3f(1, 0, 0); glVertex3f(-1, -1, -3);
        glColor3f(0, 1, 0); glVertex3f(1, -1, -3);
        glColor3f(0, 0, 1); glVertex3f(0, 0.5f, 2.0f);
        glEnd(); glFinish();
        mark("k_far"); glBegin(4);
        glColor3f(1, 0, 0); glVertex3f(-1, -1, -3);
        glColor3f(0, 1, 0); glVertex3f(1, -1, -3);
        glColor3f(0, 0, 1); glVertex3f(0, 0.5f, -20);
        glEnd(); glFinish();
        mark("k_wide"); glBegin(4);
        glColor3f(1, 0, 0); glVertex3f(-300, -1, -3);
        glColor3f(0, 1, 0); glVertex3f(300, -1, -3);
        glColor3f(0, 0, 1); glVertex3f(0, 400, -3);
        glEnd(); glFinish();
        mark("k_side"); glBegin(4);
        glColor3f(1, 0, 0); glVertex3f(-1, -1, -3);
        glColor3f(0, 1, 0); glVertex3f(9, -1, -3);
        glColor3f(0, 0, 1); glVertex3f(0, 1, -3);
        glEnd(); glFinish();
        mark("k_out"); glBegin(4);
        glColor3f(1, 0, 0); glVertex3f(20, 20, -3);
        glColor3f(0, 1, 0); glVertex3f(30, 20, -3);
        glColor3f(0, 0, 1); glVertex3f(25, 30, -3);
        glEnd(); glFinish();
        mark("k_line"); glBegin(1); glColor3f(1, 1, 1); glVertex3f(-1, 0, -3); glVertex3f(1, 0, -0.5f); glEnd(); glFinish();
        mark("k_point"); glBegin(0); glVertex3f(0, 0, -3); glVertex3f(50, 0, -3); glVertex3f(0, 0, 2); glEnd(); glFinish();
        mark("k_quad_near"); glBegin(7);
        glColor3f(1, 0, 0); glVertex3f(-1, -1, -3); glVertex3f(1, -1, -3);
        glColor3f(0, 0, 1); glVertex3f(1, 1, -0.5f); glVertex3f(-1, 1, -0.5f);
        glEnd(); glFinish();
        return 1;
    }
    return 0;
}

static void run_scene(DWORD *tbl, const char *scene)
{
    mark("begin");
    glViewport(0, 0, win_w, win_h);
    glMatrixMode(0x1701); glLoadIdentity();
    glMatrixMode(0x1700); glLoadIdentity();
    mark("clear");
    glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
    glClear(0x4000);
    glFinish();
    if (run_scene3(tbl, scene)) return;
    if (!strcmp(scene, "clear")) return;
    if (!strcmp(scene, "tri")) {
        mark("tri");
        tri(tbl, 0, 0, 0);
        glFinish();
        return;
    }
    if (!strcmp(scene, "depth")) {
        mark("depthclear");
        glClearDepth(1.0); glClear(0x100);
        glFinish();
        mark("depthtri");
        glEnable(0x0B71); glDepthFunc(0x0201);
        tri(tbl, 0.1f, 0.1f, 0.1f);
        glFinish();
        return;
    }
    if (!strcmp(scene, "blend")) {
        mark("blend");
        glEnable(0x0BE2); glBlendFunc(0x0302, 0x0303);
        glBegin(4); glColor4f(1, 1, 1, 0.5f); glVertex3f(-0.5f, -0.5f, 0); glVertex3f(0.5f, -0.5f, 0); glVertex3f(0, 0.5f, 0); glEnd();
        glFinish();
        return;
    }
    if (!strcmp(scene, "fog")) {
        mark("fog");
        glEnable(0x0B60); glFogi(0x0B65, 0x2601); glFogf(0x0B63, 0.0f); glFogf(0x0B64, 1.0f);
        float c[4] = {1, 1, 0, 1}; glFogfv(0x0B66, c);
        tri(tbl, -0.5f, 0, 0.5f);
        glFinish();
        return;
    }
    if (!strcmp(scene, "tex")) {
        mark("teximage");
        static uint32_t texels[8 * 8];
        for (int i = 0; i < 64; i++) texels[i] = ((i ^ (i >> 3)) & 1) ? 0xff0000ffu : 0xffffffffu;
        unsigned t; glGenTextures(1, &t); glBindTexture(0x0DE1, t);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 0x1908, 8, 8, 0, 0x1908, 0x1401, texels);
        glEnable(0x0DE1);
        glTexEnvi(0x2300, 0x2200, 0x1E01);
        mark("texquad");
        glBegin(7);
        glTexCoord2f(0, 0); glVertex3f(-0.5f, -0.5f, 0);
        glTexCoord2f(1, 0); glVertex3f(0.5f, -0.5f, 0);
        glTexCoord2f(1, 1); glVertex3f(0.5f, 0.5f, 0);
        glTexCoord2f(0, 1); glVertex3f(-0.5f, 0.5f, 0);
        glEnd();
        glFinish();
        return;
    }
    if (!strcmp(scene, "scissor")) {
        mark("scissor");
        glEnable(0x0C11); glScissor(10, 20, 30, 40);
        tri(tbl, 0, 0, 0);
        glFinish();
        return;
    }
    if (!strcmp(scene, "zfuncs")) {
        static const char *nm[8] = {"z0200", "z0201", "z0202", "z0203", "z0204", "z0205", "z0206", "z0207"};
        glEnable(0x0B71);
        for (int i = 0; i < 8; i++) { mark(nm[i]); glDepthFunc(0x0200 + i); tri(tbl, 0, 0, 0); glFinish(); }
        mark("zmask"); glDepthMask(0); tri(tbl, 0, 0, 0); glFinish();
        return;
    }
    if (!strcmp(scene, "blends")) {
        static const int f[][2] = {{1, 0}, {1, 1}, {0x0302, 0x0303}, {0x0306, 0}, {0x0304, 0x0305}, {0, 0x0300}, {0x0308, 1}, {0x0307, 0x0301}};
        static const char *nm[8] = {"b_one_zero", "b_one_one", "b_sa_isa", "b_dc_zero", "b_da_ida", "b_zero_sc", "b_sat_one", "b_idc_isc"};
        glEnable(0x0BE2);
        for (int i = 0; i < 8; i++) { mark(nm[i]); glBlendFunc(f[i][0], f[i][1]); tri(tbl, 0, 0, 0); glFinish(); }
        glDisable(0x0BE2);
        static const int af[] = {0x0200, 0x0201, 0x0202, 0x0203, 0x0204, 0x0205, 0x0206, 0x0207};
        static const char *an[8] = {"a0200", "a0201", "a0202", "a0203", "a0204", "a0205", "a0206", "a0207"};
        glEnable(0x0BC0);
        for (int i = 0; i < 8; i++) { mark(an[i]); glAlphaFunc(af[i], 0.5f); tri(tbl, 0, 0, 0); glFinish(); }
        glDisable(0x0BC0);
        mark("colormask"); glColorMask(1, 0, 1, 0); tri(tbl, 0, 0, 0); glFinish(); glColorMask(1, 1, 1, 1);
        mark("flat"); glShadeModel(0x1D00); tri(tbl, 0, 0, 0); glFinish(); glShadeModel(0x1D01);
        mark("cullback"); glEnable(0x0B44); glCullFace(0x0405); tri(tbl, 0, 0, 0); glFinish(); glDisable(0x0B44);
        return;
    }
    if (!strcmp(scene, "texmodes")) {
        static uint32_t texels[16 * 16];
        for (int i = 0; i < 256; i++) texels[i] = ((i ^ (i >> 4)) & 1) ? 0x80ff0000u : 0xff00ff00u;
        unsigned t; glGenTextures(1, &t); glBindTexture(0x0DE1, t);
        glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601);
        glTexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x1401, texels);
        glEnable(0x0DE1);
        static const int env[] = {0x2100, 0x1E01, 0x0BE2, 0x2101};
        static const char *en[4] = {"t_modulate", "t_replace", "t_blend", "t_decal"};
        for (int i = 0; i < 4; i++) {
            mark(en[i]); glTexEnvi(0x2300, 0x2200, env[i]);
            glBegin(4);
            glColor3f(1, 0, 0); glTexCoord2f(0, 0); glVertex3f(-0.5f, -0.5f, 0);
            glColor3f(0, 1, 0); glTexCoord2f(1, 0); glVertex3f(0.5f, -0.5f, 0);
            glColor3f(0, 0, 1); glTexCoord2f(0, 1); glVertex3f(0, 0.5f, 0);
            glEnd(); glFinish();
        }
        mark("t_clamp"); glTexParameteri(0x0DE1, 0x2802, 0x2900); glTexParameteri(0x0DE1, 0x2803, 0x2900);
        glTexEnvi(0x2300, 0x2200, 0x2100); tri(tbl, 0, 0, 0); glFinish();
        mark("t_rgb565"); { static uint16_t t565[64]; for (int i = 0; i < 64; i++) t565[i] = 0xf800;
          glTexImage2D(0x0DE1, 0, 0x8D62 /* GL_RGB565 may be unknown; use GL_RGB5 */ - 0x8D62 + 0x8050, 8, 8, 0, 0x1907, 0x8363, t565); }
        tri(tbl, 0, 0, 0); glFinish();
        return;
    }
    if (!strcmp(scene, "persp")) {
        typedef void (WINAPI *v_4fv)(float, float, float, float);
        mark("vertex4");
        glBegin(4);
        glColor3f(1, 0, 0); GLF(144, v_4fv)(-1, -1, 0, 2);
        glColor3f(0, 1, 0); GLF(144, v_4fv)(1, -1, 0, 2);
        glColor3f(0, 0, 1); GLF(144, v_4fv)(0, 1, 0, 2);
        glEnd(); glFinish();
        mark("frustum");
        glMatrixMode(0x1701); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 10);
        glMatrixMode(0x1700); glLoadIdentity();
        glBegin(4);
        glColor3f(1, 0, 0); glVertex3f(-1, -1, -2);
        glColor3f(0, 1, 0); glVertex3f(1, -1, -4);
        glColor3f(0, 0, 1); glVertex3f(0, 1, -3);
        glEnd(); glFinish();
        return;
    }
    if (!strcmp(scene, "viewport")) {
        typedef void (WINAPI *v_2d)(double, double);
        mark("vp"); glViewport(10, 20, 100, 50); tri(tbl, 0, 0, 0); glFinish();
        mark("vprange"); GLF(288, v_2d)(0.25, 0.75); tri(tbl, 0, 0, 0); glFinish();
        return;
    }
    if (!strcmp(scene, "lines")) {
        mark("lines");
        glBegin(1); glColor3f(1, 1, 1); glVertex3f(-0.5f, 0, 0); glVertex3f(0.5f, 0.25f, 0); glEnd();
        glFinish();
        mark("points");
        glBegin(0); glVertex3f(0, 0, 0); glVertex3f(0.25f, 0.25f, 0); glEnd();
        glFinish();
        return;
    }
}
