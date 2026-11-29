/* Round 9: sisgl.dll's on-chip lighting (docs/design/sis315-3d-commands.md Section 5.1). The lit
 * scenes zlit, zlit2 and zlitv are shared with the Mesa test (lit_scenes.inc); zbig and zbig2,
 * vendor only, find the largest vertex packet the ICD sends. Included by sisload_scene.inc. */
typedef void (WINAPI *v_i_i)(int, int);
typedef void (WINAPI *v_4fr)(float, float, float, float);
#define glNormal3f GLF(56, v_3f)
#define glLightf GLF(159, v_ii_f)
#define glLightfv GLF(160, v_ii_fv)
#define glLightModelf GLF(163, v_i_f)
#define glLightModeli GLF(165, v_i_i)
#define glMaterialf GLF(169, v_ii_f)
#define glColorMaterial GLF(151, v_i_i)
#define glPopMatrix GLF(297, v_v)
#define glPushMatrix GLF(298, v_v)
#define glRotatef GLF(300, v_4fr)
#define glScalef GLF(302, v_3f)

/* Round 10: the entry points of lit_calls.inc (zlitva, zlitcm2), GL 1.1 dispatch offsets. */
typedef unsigned (WINAPI *u_i)(int);
typedef unsigned char (WINAPI *b_i)(int);
typedef const char *(WINAPI *s_i)(int);
typedef void (WINAPI *v_i_ip)(int, const int *);
typedef void (WINAPI *v_ii_ip)(int, int, const int *);
typedef void (WINAPI *v_ii_ffp)(int, int, float *);
typedef void (WINAPI *v_i_fp)(int, float *);
typedef void (WINAPI *v_i_ipm)(int, int *);
typedef void (WINAPI *v_ii_p)(int, int, const void *);
typedef void (WINAPI *v_iii_p)(int, int, int, const void *);
typedef void (WINAPI *v_i_p)(int, const void *);
typedef void (WINAPI *v_p)(const void *);
typedef void (WINAPI *v_f)(float);
typedef void (WINAPI *v_ff)(float, float);
typedef void (WINAPI *v_ii_d)(int, int, double);
typedef void (WINAPI *v_dd)(double, double);
typedef void (WINAPI *v_3d)(double, double, double);
typedef void (WINAPI *v_4dd)(double, double, double, double);
typedef void (WINAPI *v_8i)(int, int, int, int, int, int, int, int);
typedef void (WINAPI *v_tex1d)(int, int, int, int, int, int, int, const void *);
typedef void (WINAPI *v_i_up_fp)(int, const unsigned *, const float *);
typedef void (WINAPI *v_map1)(int, float, float, int, int, const float *);
typedef void (WINAPI *v_map2)(int, float, float, int, int, float, float, int, int, const float *);
typedef void (WINAPI *v_i_ff)(int, float, float);
typedef void (WINAPI *v_i_ff_i_ff)(int, float, float, int, float, float);
#define glNewList GLF(0, v_2i)
#define glEndList GLF(1, v_v)
#define glCallList GLF(2, v_ui)
#define glCallLists GLF(3, v_ii_p)
#define glDeleteLists GLF(4, v_2i)
#define glGenLists GLF(5, u_i)
#define glListBase GLF(6, v_ui)
#define glEdgeFlag GLF(41, v_i)
#define glVertex4f GLF(144, v_4f) /* round 11 */
#define glIndexf GLF(46, v_f)
#define glClipPlane GLF(150, v_i_p)
#define glFogiv GLF(156, v_i_ip)
#define glLighti GLF(161, v_iii)
#define glLightiv GLF(162, v_ii_ip)
#define glLightModeliv GLF(166, v_i_ip)
#define glLineStipple GLF(167, v_2i)
#define glMateriali GLF(171, v_iii)
#define glMaterialiv GLF(172, v_ii_ip)
#define glPolygonStipple GLF(175, v_p)
#define glTexParameterf GLF(178, v_ii_f)
#define glTexParameterfv GLF(179, v_ii_fv)
#define glTexParameteriv GLF(181, v_ii_ip)
#define glTexImage1D GLF(182, v_tex1d)
#define glTexEnvf GLF(184, v_ii_f)
#define glTexEnviv GLF(187, v_ii_ip)
#define glTexGend GLF(188, v_ii_d)
#define glTexGendv GLF(189, v_ii_p)
#define glTexGenf GLF(190, v_ii_f)
#define glTexGenfv GLF(191, v_ii_fv)
#define glTexGeni GLF(192, v_iii)
#define glTexGeniv GLF(193, v_ii_ip)
#define glInitNames GLF(197, v_v)
#define glLoadName GLF(198, v_ui)
#define glPassThrough GLF(199, v_f)
#define glPopName GLF(200, v_v)
#define glPushName GLF(201, v_ui)
#define glClearAccum GLF(204, v_4f)
#define glClearIndex GLF(205, v_f)
#define glIndexMask GLF(212, v_ui)
#define glAccum GLF(213, v_i_f)
#define glMap1f GLF(221, v_map1)
#define glMap2f GLF(223, v_map2)
#define glMapGrid1f GLF(225, v_i_ff)
#define glMapGrid2f GLF(227, v_i_ff_i_ff)
#define glLogicOp GLF(242, v_i)
#define glPixelZoom GLF(246, v_ff)
#define glPixelTransferf GLF(247, v_i_f)
#define glPixelTransferi GLF(248, v_2i)
#define glPixelStoref GLF(249, v_i_f)
#define glPixelMapfv GLF(251, v_ii_p)
#define glPixelMapuiv GLF(252, v_ii_p)
#define glPixelMapusv GLF(253, v_ii_p)
#define glReadBuffer GLF(254, v_i)
#define glGetFloatv GLF(262, v_i_fp)
#define glGetIntegerv GLF(263, v_i_ipm)
#define glGetLightfv GLF(264, v_ii_ffp)
#define glGetMaterialfv GLF(269, v_ii_ffp)
#define glGetString GLF(275, s_i)
#define glIsEnabled GLF(286, b_i)
#define glIsList GLF(287, b_i)
#define glDepthRange GLF(288, v_dd)
#define glLoadMatrixf GLF(291, v_p)
#define glLoadMatrixd GLF(292, v_p)
#define glMultMatrixf GLF(294, v_p)
#define glMultMatrixd GLF(295, v_p)
#define glRotated GLF(299, v_4dd)
#define glScaled GLF(301, v_3d)
#define glTranslated GLF(303, v_3d)
#define glArrayElement GLF(306, v_i)
#define glDrawElements GLF(311, v_iii_p)
#define glEdgeFlagPointer GLF(312, v_i_p)
#define glIndexPointer GLF(314, v_ii_p)
#define glInterleavedArrays GLF(317, v_ii_p)
#define glNormalPointer GLF(318, v_ii_p)
#define glPolygonOffset GLF(319, v_ff)
#define glTexCoordPointer GLF(320, v_ptr)
#define glCopyTexSubImage2D GLF(326, v_8i)
/* round 12 (px_calls.inc) */
typedef void (WINAPI *v_7i)(int, int, int, int, int, int, int);
typedef void (WINAPI *v_6i)(int, int, int, int, int, int);
typedef void (WINAPI *v_9i)(int, int, int, int, int, int, int, int, int);
typedef void (WINAPI *v_tex3d)(int, int, int, int, int, int, int, int, int, const void *);
#define glCopyTexImage1D GLF(323, v_7i)
#define glCopyTexImage2D GLF(324, v_8i)
#define glCopyTexSubImage1D GLF(325, v_6i)
#define glDeleteTextures GLF(327, v_i_p)
#define glPrioritizeTextures GLF(331, v_i_up_fp)
#define glPopClientAttrib GLF(334, v_v)
#define glPushClientAttrib GLF(335, v_ui)
/* the extension entry points, through DrvGetProcAddress */
#define glMultiDrawArraysEXT ((void (WINAPI *)(int, const int *, const int *, int))ext("glMultiDrawArraysEXT"))
#define glLockArraysEXT ((void (WINAPI *)(int, int))ext("glLockArraysEXT"))
#define glUnlockArraysEXT ((void (WINAPI *)(void))ext("glUnlockArraysEXT"))
#define glWindowPos2iARB ((void (WINAPI *)(int, int))ext("glWindowPos2iARB"))
#define glLoadTransposeMatrixfARB ((void (WINAPI *)(const float *))ext("glLoadTransposeMatrixfARB"))
#define glMultTransposeMatrixfARB ((void (WINAPI *)(const float *))ext("glMultTransposeMatrixfARB"))
#define glSecondaryColor3fEXT ((void (WINAPI *)(float, float, float))ext("glSecondaryColor3fEXT"))
#define glFogCoordfEXT ((void (WINAPI *)(float))ext("glFogCoordfEXT"))
#define glMultiTexCoord2fARB ((void (WINAPI *)(int, float, float))ext("glMultiTexCoord2fARB"))
#define glClientActiveTextureARB ((void (WINAPI *)(int))ext("glClientActiveTextureARB"))
#define glActiveTextureARB ((void (WINAPI *)(int))ext("glActiveTextureARB"))
#define glBlendColorEXT ((void (WINAPI *)(float, float, float, float))ext("glBlendColorEXT"))
#define glBlendEquationEXT ((void (WINAPI *)(int))ext("glBlendEquationEXT"))
#define glPointParameterfARB ((void (WINAPI *)(int, float))ext("glPointParameterfARB"))
#define glPointParameterfvARB ((void (WINAPI *)(int, const float *))ext("glPointParameterfvARB"))
#define glSampleCoverageARB ((void (WINAPI *)(float, int))ext("glSampleCoverageARB"))
/* round 11: GL_ARB_vertex_program (zpkv) */
#define glGenProgramsARB ((void (WINAPI *)(int, unsigned *))ext("glGenProgramsARB"))
#define glDeleteProgramsARB ((void (WINAPI *)(int, const unsigned *))ext("glDeleteProgramsARB"))
#define glBindProgramARB ((void (WINAPI *)(int, unsigned))ext("glBindProgramARB"))
#define glProgramStringARB ((void (WINAPI *)(int, int, int, const void *))ext("glProgramStringARB"))
#define glProgramEnvParameter4fARB ((void (WINAPI *)(int, unsigned, float, float, float, float))ext("glProgramEnvParameter4fARB"))
#define glProgramEnvParameter4fvARB ((void (WINAPI *)(int, unsigned, const float *))ext("glProgramEnvParameter4fvARB"))
#define glProgramLocalParameter4fARB ((void (WINAPI *)(int, unsigned, float, float, float, float))ext("glProgramLocalParameter4fARB"))
#define glVertexAttrib4fARB ((void (WINAPI *)(unsigned, float, float, float, float))ext("glVertexAttrib4fARB"))
#define glEnableVertexAttribArrayARB ((void (WINAPI *)(unsigned))ext("glEnableVertexAttribArrayARB"))
#define glDisableVertexAttribArrayARB ((void (WINAPI *)(unsigned))ext("glDisableVertexAttribArrayARB"))
#define glVertexAttribPointerARB ((void (WINAPI *)(unsigned, int, int, int, int, const void *))ext("glVertexAttribPointerARB"))
#define glGetProgramivARB ((void (WINAPI *)(int, int, int *))ext("glGetProgramivARB"))

#define LIT_TABLE DWORD *tbl
#define LIT_MTC(u, s, t) ((void (WINAPI *)(int, float, float))ext("glMultiTexCoord2fARB"))((u), (s), (t))
#define LIT_ACT(u) ((void (WINAPI *)(int))ext("glActiveTextureARB"))((u))
#define LIT_EXPECT_ERROR(e) ((void)(e))
/* Round 12 (ext_calls.inc): the extension entry points by name and their GL types. */
#define LIT_CALL WINAPI
#define LIT_PROC(n) ext(n)
typedef unsigned GLenum;
typedef float GLfloat;
typedef int GLint;
typedef int GLsizei;
/* Round 12 (px_calls.inc): the GL 1.2 calls by the EXT names sisgl.dll resolves, the GL error read. */
#define PX_TEXIMAGE3D ((v_tex3d)ext("glTexImage3DEXT"))
#define PX_COPYTEXSUB3D ((v_9i)ext("glCopyTexSubImage3DEXT"))
#define PX_ERROR(vendor, ciukios) do {                                                                \
        unsigned got_ = ((unsigned (WINAPI *)(void))tbl[1 + 261])();                                    \
        lg("PXERR %u vendor %x got %x\n", __LINE__, (unsigned)(vendor), got_);                            \
        (void)(ciukios);                                                                              \
    } while (0)
#undef glTexEnvfv   /* the shared scenes pass the pointer (the scenes above pass it as an int) */
#define glTexEnvfv GLF(185, v_ii_fv)
#include "lit_scenes.inc"
#undef glTexEnvfv
#define glTexEnvfv GLF(185, v_iii)
/* Round 10, zlitcap (vendor only: CiukiOS draws some of these states on Mesa's path): whether a
 * glEnable of a capability already on, or a glDisable of one already off, makes the ICD run its
 * lighting validation (zlitcm's method: GL_AMBIENT_AND_DIFFUSE validated, glColorMaterial(GL_DIFFUSE),
 * the call, a draw). The clip planes keep every vertex (plane (0, 0, 0, 1)). */
static int run_litcap(DWORD *tbl, const char *scene)
{
    static const unsigned on_caps[] = {0x4001, 0x3000, 0x0B24, 0x0B50, 0x0C60, 0x0D97, 0x0BF2, 0x0B90, 0x3003, 0x4007};
    static const unsigned off_caps[] = {0x3003, 0x0DB0, 0x0C63, 0x8620, 0x4003, 0x1B57, 0x0BF1, 0x0D80};
    double keep[4] = {0, 0, 0, 1};
    char nm[32];
    if (strcmp(scene, "zlitcap")) return 0;
    glEnable(0x0B50); lit_reset(tbl); lit_light(tbl, 0, 1); glEnable(0x0B57);
    glClipPlane(0x3000, keep); glClipPlane(0x3003, keep);
    for (unsigned i = 0; i < sizeof on_caps / sizeof on_caps[0]; i++) {
        glEnable(on_caps[i]); va_validate(tbl);
        snprintf(nm, sizeof nm, "on_base%u", i); mark(nm); va_plain_tri(tbl); glFinish();
        glColorMaterial(0x0408, 0x1201); glEnable(on_caps[i]);
        snprintf(nm, sizeof nm, "on_probe%u", i); mark(nm); va_plain_tri(tbl); glFinish();
        if (on_caps[i] != 0x0B50) glDisable(on_caps[i]);
    }
    for (unsigned i = 0; i < sizeof off_caps / sizeof off_caps[0]; i++) {
        va_validate(tbl);
        snprintf(nm, sizeof nm, "off_base%u", i); mark(nm); va_plain_tri(tbl); glFinish();
        glColorMaterial(0x0408, 0x1201); glDisable(off_caps[i]);   /* 0x1B57: no capability (a control) */
        snprintf(nm, sizeof nm, "off_probe%u", i); mark(nm); va_plain_tri(tbl); glFinish();
    }
    glDisable(0x0B57); glDisable(0x0B50);
    return 1;
}
/* Round 11, zpkb (vendor only: the bitmap quad is in window coordinates, which depend on the window
 * size, so its words differ from the Mesa test's 128x128 window): a glBitmap between two triangles
 * splits the packet without ending the colour-material batch; the Mesa test checks the same
 * structure (sis315_mesa_test.c check_bitmap_packets). */
static int run_pkb(DWORD *tbl, const char *scene)
{
    static const float c0[4] = {0.0625f, 0.3125f, 0.5625f, 0.8125f}, c1[4] = {0.9375f, 0.6875f, 0.4375f, 0.1875f};
    static const unsigned char b8[8] = {0xFF, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xFF};
    if (strcmp(scene, "zpkb")) return 0;
    glEnable(0x0B50); lit_reset(tbl); lit_light(tbl, 0, 1); glEnable(0x0B57);
    va_validate(tbl); glColor4fv(c0);
    mark("b_bitmap"); va_plain_tri(tbl); glColor4fv(c1); glRasterPos2f(0.5f, 0.5f);
    glBitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, b8); glRasterPos2f(0.0f, 0.0f); va_plain_tri(tbl); glFinish();
    glDisable(0x0B57); glDisable(0x0B50);
    return 1;
}
/* Round 12, zext (vendor only): sisgl.dll's GL_EXTENSIONS and GL_VERSION into the log (compared with
 * sgis_vendor_extensions of ext_calls.inc by test_sis315_vendor.py test_extensions). */
static int run_zext(DWORD *tbl, const char *scene)
{
    if (strcmp(scene, "zext")) return 0;
    lg("EXT %s\n", glGetString(0x1F03));
    lg("VER %s\n", glGetString(0x1F02));
    return 1;
}
/* Round 11, zpkx (vendor only): the state-setting entry points sisgl.dll implements and Mesa 6.5.3
 * lacks (GL_SGIS_multitexture, GL_KTX_buffer_region, GL_WIN_swap_hint, GL_ATI_vertex_array_object,
 * GL_ATI_element_array, GL_NV_vertex_array_range), probed as zpka/zpkv: x_base/x_probe (does the
 * call validate the lighting words?) and x_pk (does it close the packet, end the batch?). The
 * signatures are the extensions' (SGI, Kinetix, Microsoft, ATI and NVIDIA specifications as in the
 * OpenGL registry); GL_ATI_vertex_array_object's buffers come from glNewObjectBufferATI. */
#define PK_X 12u
static void pk_x(DWORD *tbl, unsigned k, int undo)
{
    static float data[64];
    static unsigned buf, region;
    static unsigned short idx[3] = {0, 1, 2};
    (void)tbl;
    switch (k) {
    case 0: ((void (WINAPI *)(int))ext("glSelectTextureSGIS"))(undo ? 0x835F : 0x8360); break;  /* TEXTURE0/1_SGIS */
    case 1: ((void (WINAPI *)(int))ext("glSelectTextureCoordSetSGIS"))(undo ? 0x835F : 0x8360); break;
    case 2: ((void (WINAPI *)(int, float, float))ext("glMultiTexCoord2fSGIS"))(0x8360, undo ? 0.0f : 0.5f, 0.0f); break;
    case 3: ((void (WINAPI *)(int, int, int, int, const void *))ext("glMultiTexCoordPointerSGIS"))(0x8360, 2, 0x1406, 0, data); break;
    case 4: if (!undo) ((void (WINAPI *)(int, int, int, int))ext("glAddSwapHintRectWIN"))(0, 0, 8, 8); break;
    case 5: if (!undo) { region = ((unsigned (WINAPI *)(int))ext("glNewBufferRegion"))(1); /* GL_KTX_BACK_REGION */
                         ((void (WINAPI *)(unsigned, int, int, int, int))ext("glReadBufferRegion"))(region, 0, 0, 4, 4); }
            else ((void (WINAPI *)(unsigned))ext("glDeleteBufferRegion"))(region); break;
    case 6: if (!undo) ((void (WINAPI *)(unsigned, int, int, int, int, int, int))ext("glDrawBufferRegion"))(region, 0, 0, 4, 4, 8, 8); break;
    case 7: if (!undo) buf = ((unsigned (WINAPI *)(int, const void *, int))ext("glNewObjectBufferATI"))((int)sizeof data, data, 0x8760);
            else ((void (WINAPI *)(unsigned))ext("glFreeObjectBufferATI"))(buf); break;           /* GL_STATIC_ATI */
    case 8: if (!undo) { buf = ((unsigned (WINAPI *)(int, const void *, int))ext("glNewObjectBufferATI"))((int)sizeof data, data, 0x8760);
                         ((void (WINAPI *)(int, int, int, int, unsigned, unsigned))ext("glArrayObjectATI"))(0x8074, 3, 0x1406, 0, buf, 0); }
            else ((void (WINAPI *)(unsigned))ext("glFreeObjectBufferATI"))(buf); break;           /* GL_VERTEX_ARRAY */
    case 9: if (!undo) ((void (WINAPI *)(int, const void *))ext("glElementPointerATI"))(0x1403, idx); break;
    case 10: if (!undo) ((void (WINAPI *)(int, const void *))ext("glVertexArrayRangeNV"))((int)sizeof data, data); break;
    case 11: if (!undo) ((void (WINAPI *)(void))ext("glFlushVertexArrayRangeNV"))(); break;
    }
}
static int run_pkx(DWORD *tbl, const char *scene)
{
    static const float c0[4] = {0.0625f, 0.3125f, 0.5625f, 0.8125f}, c1[4] = {0.9375f, 0.6875f, 0.4375f, 0.1875f};
    char name[32];
    if (strcmp(scene, "zpkx")) return 0;
    glEnable(0x0B50); lit_reset(tbl); lit_light(tbl, 0, 1); glEnable(0x0B57);
    for (unsigned k = 0; k < PK_X; k++) {
        va_validate(tbl);
        snprintf(name, sizeof name, "x_base%u", k); mark(name); va_plain_tri(tbl); glFinish();
        glColorMaterial(0x0408, 0x1201);
        pk_x(tbl, k, 0); pk_x(tbl, k, 1);
        snprintf(name, sizeof name, "x_probe%u", k); mark(name); va_plain_tri(tbl); glFinish();
        va_validate(tbl); glColor4fv(c0);
        snprintf(name, sizeof name, "x_pk%u", k); mark(name); va_plain_tri(tbl); glColor4fv(c1);
        pk_x(tbl, k, 0); pk_x(tbl, k, 1);
        va_plain_tri(tbl); glFinish();
    }
    glDisable(0x0B57); glDisable(0x0B50);
    return 1;
}
/* Round 9, zbig: the largest vertex packet the ICD sends (one long primitive per vertex layout). */
static int run_big(DWORD *tbl, const char *scene)
{
    unsigned n = getenv("SIS_BIGN") ? (unsigned)atoi(getenv("SIS_BIGN")) : 6000u;
    if (strcmp(scene, "zbig")) return 0;
    mark("b_points4"); glBegin(0);
    for (unsigned i = 0; i < n; i++) { glColor4f(0.5f, 0.25f, 0.75f, 1.0f); glVertex3f((float)(i % 100) / 100.0f, 0, 0); }
    glEnd(); glFinish();
    mark("b_tris4"); glBegin(4);
    for (unsigned i = 0; i < n * 3; i++) { glColor4f(0.5f, 0.25f, 0.75f, 1.0f); glVertex3f((float)(i % 3) / 4.0f, (float)(i % 2) / 4.0f, 0); }
    glEnd(); glFinish();
    {
        static uint32_t texels[16];
        unsigned t[2];
        typedef void (WINAPI *v_ii_ff)(int, float, float);
        void (WINAPI *mtc)(int, float, float) = (v_ii_ff)ext("glMultiTexCoord2fARB");
        void (WINAPI *act)(int) = (void (WINAPI *)(int))ext("glActiveTextureARB");
        for (int i = 0; i < 16; i++) texels[i] = 0xFF000000u | (uint32_t)i * 0x00101010u;
        glGenTextures(2, t);
        for (int u = 0; u < 2; u++) {
            act(0x84C0 + u); glBindTexture(0x0DE1, (int)t[u]);
            glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
            glTexImage2D(0x0DE1, 0, 4, 4, 4, 0, 0x1908, 0x1401, texels); glEnable(0x0DE1);
        }
        mark("b_tex2_8"); glBegin(4);
        for (unsigned i = 0; i < n * 3; i++) {
            glColor4f(0.5f, 0.25f, 0.75f, 1.0f); mtc(0x84C0, 0.5f, 0.25f); mtc(0x84C1, 0.25f, 0.5f);
            glVertex3f((float)(i % 3) / 4.0f, (float)(i % 2) / 4.0f, 0);
        }
        glEnd(); glFinish();
        glEnable(0x0B50); glEnable(0x4000); glEnable(0x0B57);
        mark("b_lit_cm_tex2_11"); glBegin(4);
        for (unsigned i = 0; i < n * 3; i++) {
            glColor4f(0.5f, 0.25f, 0.75f, 1.0f); mtc(0x84C0, 0.5f, 0.25f); mtc(0x84C1, 0.25f, 0.5f); glNormal3f(0, 0, 1);
            glVertex3f((float)(i % 3) / 4.0f, (float)(i % 2) / 4.0f, 0);
        }
        glEnd(); glFinish();
        glDisable(0x0B57); glDisable(0x4000); glDisable(0x0B50);
        act(0x84C1); glDisable(0x0DE1); act(0x84C0); glDisable(0x0DE1);
    }
    mark("b_lines4"); glBegin(1);
    for (unsigned i = 0; i < n * 2; i++) { glColor4f(0.5f, 0.25f, 0.75f, 1.0f); glVertex3f((float)(i % 2) / 4.0f, 0, 0); }
    glEnd(); glFinish();
    return 1;
}
/* Round 9, zbig2: the same over every layout (unlit 4/6/8 words, lit 6..11 words), triangles,
 * lines and points each. */
static int run_big2(DWORD *tbl, const char *scene)
{
    static uint32_t texels[16];
    unsigned n = getenv("SIS_BIGN") ? (unsigned)atoi(getenv("SIS_BIGN")) : 12000u, t[2];
    typedef void (WINAPI *v_ii_ff)(int, float, float);
    void (WINAPI *mtc)(int, float, float);
    void (WINAPI *act)(int);
    static const int prims[3] = {4, 1, 0};
    char name[48];
    if (strcmp(scene, "zbig2")) return 0;
    mtc = (v_ii_ff)ext("glMultiTexCoord2fARB");
    act = (void (WINAPI *)(int))ext("glActiveTextureARB");
    for (int i = 0; i < 16; i++) texels[i] = 0xFF000000u | (uint32_t)i * 0x00101010u;
    glGenTextures(2, t);
    for (int u = 0; u < 2; u++) {
        act(0x84C0 + u); glBindTexture(0x0DE1, (int)t[u]);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 4, 4, 4, 0, 0x1908, 0x1401, texels);
    }
    for (unsigned lay = 0; lay < 9; lay++) {
        unsigned units = lay < 3 ? lay : (lay - 3) % 3, lit = lay >= 3, cm = lay >= 6;
        for (int u = 0; u < 2; u++) { act(0x84C0 + u); if ((unsigned)u < units) glEnable(0x0DE1); else glDisable(0x0DE1); }
        act(0x84C0);
        if (lit) { glEnable(0x0B50); glEnable(0x4000); } else { glDisable(0x0B50); glDisable(0x4000); }
        if (cm) glEnable(0x0B57); else glDisable(0x0B57);
        for (unsigned p = 0; p < (getenv("SIS_BIGP") ? (unsigned)atoi(getenv("SIS_BIGP")) : 3u); p++) {
            snprintf(name, sizeof name, "g_l%u_p%u", lay, p);
            mark(name); glBegin(prims[p]);
            for (unsigned i = 0; i < n * 3; i++) {
                glColor4f(0.5f, 0.25f, 0.75f, 1.0f); mtc(0x84C0, 0.5f, 0.25f); mtc(0x84C1, 0.25f, 0.5f); glNormal3f(0, 0, 1);
                glVertex3f((float)(i % 3) / 4.0f, (float)(i % 2) / 4.0f, 0);
            }
            glEnd(); glFinish();
        }
    }
    glDisable(0x0B57); glDisable(0x0B50); glDisable(0x4000);
    act(0x84C1); glDisable(0x0DE1); act(0x84C0); glDisable(0x0DE1);
    return 1;
}
