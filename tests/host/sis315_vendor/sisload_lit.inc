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

#define LIT_TABLE DWORD *tbl
#define LIT_MTC(u, s, t) ((void (WINAPI *)(int, float, float))ext("glMultiTexCoord2fARB"))((u), (s), (t))
#define LIT_ACT(u) ((void (WINAPI *)(int))ext("glActiveTextureARB"))((u))
#define LIT_EXPECT_ERROR(e) ((void)(e))
#include "lit_scenes.inc"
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
