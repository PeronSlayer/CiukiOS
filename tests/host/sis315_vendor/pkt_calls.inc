/* SPDX-License-Identifier: MIT
 * fx-sis315 round 11: packet boundaries. Two shared scenes, included by lit_scenes.inc and run, as the
 * others, by the vendor-ICD harness and by the CiukiOS renderer inside Mesa 6.5.3.
 *
 * Each mark draws a first primitive, makes the probed call (changed and restored with the same entry
 * point, as zlitcm2, or once with the value in force), draws a second primitive in the same state and
 * ends with glFinish. The number of 3D vertex packets in the mark (one: sisgl.dll kept its packet
 * open across the call; two: the call closed it) is the evidence; the lit digest (lit_scenes.inc)
 * covers the packets' words, so the Mesa test compares the same structure.
 *
 * zpkt: lit, light 0 positional, no colour material (a validation gives the words already in
 * force), the probes of zlitcm (cm_probe), zlitcm2 (cm2_probe, cm2_same), the same-value and
 * single-call forms of the closing calls (pk_same) and the drawing structures of pk_struct. zpku:
 * the same without lighting. zpkc: which colour-material colour the next packet takes (pk_colour).
 * zpka: glAccum with an accumulation buffer. zpkv: the GL_ARB_vertex_program entry points.
 * CiukiOS-written; it contains no vendor code or data. */

static const float pk_tri2[3][3] = {{-0.25f, -0.75f, 0.0f}, {0.75f, -0.25f, 0.0f}, {0.25f, 0.75f, 0.0f}};
/* The second primitive: lit_tri's attributes at other positions (distinct words). */
static void pk_tri(LIT_TABLE)
{
    (void)tbl;
    glBegin(4);
    glColor4f(0.75f, 0.5f, 0.25f, 0.625f); glNormal3f(0.6f, 0.0f, 0.8f); glVertex3f(pk_tri2[0][0], pk_tri2[0][1], pk_tri2[0][2]);
    glColor4f(0.25f, 0.75f, 0.5f, 0.375f); glNormal3f(0.0f, 0.6f, 0.8f); glVertex3f(pk_tri2[1][0], pk_tri2[1][1], pk_tri2[1][2]);
    glColor4f(0.5f, 0.25f, 0.75f, 0.875f); glNormal3f(0.0f, 0.0f, 1.0f); glVertex3f(pk_tri2[2][0], pk_tri2[2][1], pk_tri2[2][2]);
    glEnd();
}
static void pk_prim(LIT_TABLE, int mode, unsigned n)
{
    (void)tbl;
    glBegin(mode);
    for (unsigned i = 0; i < n; i++) {
        glColor4f(va_col[i % 6][0], va_col[i % 6][1], va_col[i % 6][2], va_col[i % 6][3]);
        glNormal3f(va_nrm[i % 6][0], va_nrm[i % 6][1], va_nrm[i % 6][2]);
        glVertex3f(va_pos[i % 6][0], va_pos[i % 6][1], va_pos[i % 6][2]);
    }
    glEnd();
}

/* The drawing structures: two draws of the kinds below with nothing (or only a current attribute)
 * between them. */
#define PK_STRUCTS 31u
static void pk_struct(LIT_TABLE, unsigned k)
{
    static const int firsts[2] = {0, 3}, counts[2] = {3, 3};
    static unsigned list;
    (void)tbl;
    switch (k) {
    case 0: lit_tri(tbl); pk_tri(tbl); break;                                       /* nothing between */
    case 1: lit_tri(tbl); pk_prim(tbl, 1, 2); break;                                /* triangles, lines */
    case 2: lit_tri(tbl); pk_prim(tbl, 0, 2); break;                                /* triangles, points */
    case 3: pk_prim(tbl, 1, 2); pk_prim(tbl, 1, 4); break;                          /* lines, lines */
    case 4: pk_prim(tbl, 1, 2); pk_prim(tbl, 3, 3); break;                          /* lines, line strip */
    case 5: pk_prim(tbl, 0, 2); pk_prim(tbl, 0, 3); break;                          /* points, points */
    case 6: lit_tri(tbl); pk_prim(tbl, 5, 4); break;                                /* triangles, strip */
    case 7: lit_tri(tbl); pk_prim(tbl, 7, 4); break;                                /* triangles, quads */
    case 8: lit_tri(tbl); pk_prim(tbl, 9, 5); break;                                /* triangles, polygon */
    case 9: lit_tri(tbl); pk_prim(tbl, 6, 5); break;                                /* triangles, fan */
    case 10: pk_prim(tbl, 1, 2); lit_tri(tbl); break;                               /* lines, triangles */
    case 11: lit_tri(tbl); pk_prim(tbl, 1, 2); pk_tri(tbl); break;                  /* triangles, lines, triangles */
    case 12: for (unsigned i = 0; i < 40; i++) lit_tri(tbl); break;                 /* forty glBegin/glEnd pairs */
    case 13: va_arrays(tbl, 1); glDrawArrays(4, 0, 3); glDrawArrays(4, 3, 3); va_off(tbl); break;
    case 14: va_arrays(tbl, 0); glDrawArrays(4, 0, 3); glDrawArrays(4, 3, 3); va_off(tbl); break;
    case 15: va_arrays(tbl, 1); glDrawElements(4, 3, 0x1403, va_idx); glDrawElements(4, 3, 0x1403, va_idx + 3); va_off(tbl); break;
    case 16: va_arrays(tbl, 1); glMultiDrawArraysEXT(4, firsts, counts, 2); va_off(tbl); break;
    case 17: va_arrays(tbl, 1); glDrawArrays(4, 0, 3); va_off(tbl); pk_tri(tbl); break;   /* arrays, immediate */
    case 18: lit_tri(tbl); va_arrays(tbl, 1); glDrawArrays(4, 3, 3); va_off(tbl); break;  /* immediate, arrays */
    case 19: va_arrays(tbl, 1); glDrawArrays(4, 0, 3); glDrawArrays(1, 0, 2); va_off(tbl); break; /* arrays: tris, lines */
    case 20: list = glGenLists(1); glNewList(list, 0x1300); pk_tri(tbl); glEndList();
             lit_tri(tbl); glCallList(list); glDeleteLists(list, 1); break;          /* immediate, list */
    case 21: list = glGenLists(1); glNewList(list, 0x1300); pk_tri(tbl); glEndList();
             glCallList(list); glCallList(list); glDeleteLists(list, 1); break;       /* list, list */
    case 22: list = glGenLists(1); glNewList(list, 0x1300); pk_tri(tbl); glEndList();
             glCallList(list); lit_tri(tbl); glDeleteLists(list, 1); break;           /* list, immediate */
    case 23: lit_tri(tbl); glColor4f(0.125f, 0.25f, 0.375f, 0.5f); pk_tri(tbl); break;   /* glColor between */
    case 24: lit_tri(tbl); glNormal3f(1.0f, 0.0f, 0.0f); pk_tri(tbl); break;             /* glNormal between */
    case 25: lit_tri(tbl); glTexCoord2f(0.5f, 0.0f); pk_tri(tbl); glTexCoord2f(0.0f, 0.0f); break; /* glTexCoord between */
    case 26: lit_tri(tbl); glBegin(4); glVertex4f(0.25f, 0.25f, 0.0f, 1.0f); glVertex4f(0.5f, 0.25f, 0.0f, 1.0f);
             glVertex4f(0.25f, 0.5f, 0.0f, 1.0f); glEnd(); break;                      /* glVertex4f, w 1 */
    case 27: lit_tri(tbl); glBegin(4); glEnd(); pk_tri(tbl); break;                      /* an empty glBegin/glEnd */
    case 28: lit_tri(tbl); glBegin(4); glVertex3f(0, 0, 0); glVertex3f(0.5f, 0, 0); glEnd(); pk_tri(tbl); break; /* incomplete */
    case 29: lit_tri(tbl); glEnable(0x1B57); LIT_EXPECT_ERROR(0x0500); pk_tri(tbl); break; /* an invalid enum */
    case 30: { int vp[4]; glGetIntegerv(0x0BA2, vp); lit_tri(tbl); glViewport(vp[0], vp[1], vp[2] / 2, vp[3] / 2);
               glViewport(vp[0], vp[1], vp[2], vp[3]); pk_tri(tbl); } break;          /* a viewport change, restored */
    }
}

/* The calls that close sisgl.dll's packet on a change (the probes above), made once more with the
 * value in force, or alone (pk_same_pre/pk_same_post set up and undo what the call alone leaves). */
#define PK_SAME 36u
static void pk_same_pre(LIT_TABLE, unsigned j)
{
    (void)tbl;
    if (j == 33) glPushMatrix();
    if (j == 35) glPushAttrib(0x800);
}
static void pk_same(LIT_TABLE, unsigned j)
{
    static const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static unsigned char ones[128];
    float f4[4];
    (void)tbl;
    switch (j) {
    case 0: mat_v4(tbl, 0x0408, 0x1200, 0.2f, 0.2f, 0.2f, 1.0f); break;          /* material ambient */
    case 1: glMaterialf(0x0408, 0x1601, 0.0f); break;                           /* shininess */
    case 2: glMateriali(0x0408, 0x1601, 0); break;
    case 3: mat_v4(tbl, 0x0404, 0x1201, 0.8f, 0.8f, 0.8f, 1.0f); break;         /* front diffuse */
    case 4: mat_v4(tbl, 0x0405, 0x1600, 0.0f, 0.0f, 0.0f, 1.0f); break;         /* back emission */
    case 5: glLoadIdentity(); break;
    case 6: glPushMatrix(); glPopMatrix(); break;
    case 7: glTranslatef(0.0f, 0.0f, 0.0f); break;
    case 8: glMultMatrixf(id); break;
    case 9: glLoadMatrixf(id); break;
    case 10: glRotatef(0.0f, 0.0f, 0.0f, 1.0f); break;
    case 11: glScalef(1.0f, 1.0f, 1.0f); break;
    case 12: glLoadTransposeMatrixfARB(id); break;
    case 13: glMatrixMode(0x1701); glLoadIdentity(); glMatrixMode(0x1700); break;   /* projection */
    case 14: glMatrixMode(0x1702); glLoadIdentity(); glMatrixMode(0x1700); break;   /* texture */
    case 15: glDepthRange(0.0, 1.0); break;
    case 16: glPolygonOffset(0.0f, 0.0f); break;
    case 17: glDisable(0x8037); break;                                          /* polygon offset fill */
    case 18: glDisable(0x2A02); break;
    case 19: glDisable(0x2A01); break;
    case 20: glDisable(0x0C11); break;                                          /* scissor test */
    case 21: glDisable(0x0C60); break;                                          /* texture generation S */
    case 22: glDisable(0x0C61); break;                                          /* T */
    case 23: memset(ones, 0xFF, sizeof ones); glPolygonStipple(ones); break;
    case 24: glPushAttrib(0x800); glPopAttrib(); break;                         /* viewport bit */
    case 25: glPushAttrib(0x8); glPopAttrib(); break;                           /* polygon bit */
    case 26: glPushAttrib(0x2000); glPopAttrib(); break;                        /* enable bit */
    case 27: glPushAttrib(0x40); glPopAttrib(); break;                          /* lighting bit */
    case 28: glPointParameterfARB(0x8126, 0.0f); break;                          /* point size min */
    case 29: f4[0] = 1.0f; f4[1] = f4[2] = 0.0f; glPointParameterfvARB(0x8129, f4); break;
    case 30: glHint(0x0C51, 0x1100); break;                                     /* point smooth hint */
    case 31: glDisable(0x8642); break;                                          /* vertex program point size */
    case 32: glPushMatrix(); break;                                             /* alone; popped after the mark */
    case 33: glPopMatrix(); break;                                              /* alone; pushed before the mark */
    case 34: glPushAttrib(0x800); break;                                        /* alone; popped after the mark */
    case 35: glPopAttrib(); break;                                              /* alone; pushed before the mark */
    }
}
static void pk_same_post(LIT_TABLE, unsigned j)
{
    (void)tbl;
    if (j == 32) glPopMatrix();
    if (j == 34) glPopAttrib();
}

/* One scene: every probe of zlitcm, zlitcm2 and the structures. */
static void run_pk(LIT_TABLE, const char *prefix)
{
    char name[32];
    for (unsigned k = 0; k < PK_STRUCTS; k++) {
        snprintf(name, sizeof name, "%s_s%u", prefix, k);
        mark(name); pk_struct(tbl, k); glFinish();
    }
    for (unsigned k = 1; k < LIT_CM_PROBES; k++) {
        if (k == 23 || k == 35) continue; /* colour material is off here; the viewport is pk_struct 30 */
        if (k == 22 && !strcmp(prefix, "u")) continue;   /* it leaves lighting on */
        snprintf(name, sizeof name, "%s_c%u", prefix, k);
        mark(name); lit_tri(tbl); cm_probe(tbl, k, 0); cm_probe(tbl, k, 1); pk_tri(tbl); glFinish();
        if (k == 34) glEnable(0x4000);
    }
    for (unsigned k = 0; k < LIT_CM2_PROBES; k++) {
        snprintf(name, sizeof name, "%s_p%u", prefix, k);
        mark(name); lit_tri(tbl); cm2_probe(tbl, k, 0); cm2_probe(tbl, k, 1); pk_tri(tbl); glFinish();
    }
    for (unsigned j = 0; j < LIT_CM2_SAME; j++) {
        snprintf(name, sizeof name, "%s_q%u", prefix, j);
        mark(name); lit_tri(tbl); cm2_same(tbl, j); pk_tri(tbl); glFinish();
        if (j == 8 && !strcmp(prefix, "u")) glDisable(0x0B50);
        if (j == 11) glDisable(0x0B57);
    }
    for (unsigned j = 0; j < PK_SAME; j++) {
        snprintf(name, sizeof name, "%s_r%u", prefix, j);
        pk_same_pre(tbl, j);
        mark(name); lit_tri(tbl); pk_same(tbl, j); pk_tri(tbl); glFinish();
        pk_same_post(tbl, j);
    }
}
/* zpkc: colour material (GL_AMBIENT_AND_DIFFUSE) and packet boundaries: a glColor outside
 * glBegin/glEnd between the two triangles, then the call k, which keeps the packet open, closes it,
 * or changes the state; the second packet's material words show the colour it takes. */
#define PK_COLOUR 39u
static void pk_colour(LIT_TABLE, unsigned k)
{
    static const float c1[4] = {0.9375f, 0.6875f, 0.4375f, 0.1875f}, c2[4] = {0.5f, 0.25f, 0.125f, 1.0f};
    static const float am[4] = {0.125f, 0.1875f, 0.25f, 0.3125f};
    uint32_t px[4] = {0xFF808080u, 0xFF808080u, 0xFF808080u, 0xFF808080u};
    (void)tbl;
    va_plain_tri(tbl);
    glColor4fv(c1);
    switch (k) {
    case 0: break;                                                                  /* nothing */
    case 1: glAlphaFunc(0x0204, 0.5f); glAlphaFunc(0x0207, 0.0f); break;            /* changed, restored */
    case 2: glDepthFunc(0x0203); glDepthFunc(0x0201); break;
    case 3: glEnable(0x0BE2); glDisable(0x0BE2); break;                             /* blending */
    case 4: glEnable(0x0BE2); break;                                                /* a change kept */
    case 5: glLoadIdentity(); break;                                                /* closes the packet */
    case 6: glFlush(); break;
    case 7: glMaterialf(0x0408, 0x1601, 9.0f); glMaterialf(0x0408, 0x1601, 0.0f); break;
    case 8: glShadeModel(0x1D01); break;                                            /* a validation */
    case 9: glPolygonOffset(1.0f, 1.0f); glPolygonOffset(0.0f, 0.0f); break;
    case 10: glDepthRange(0.0, 1.0); break;
    case 11: glFrontFace(0x0900); glFrontFace(0x0901); break;
    case 12: glCullFace(0x0404); glCullFace(0x0405); break;
    case 13: glEnable(0x0B44); glDisable(0x0B44); break;                            /* culling */
    case 14: glClear(0x4000); break;
    case 15: glReadPixels(0, 0, 1, 1, 0x1908, 0x1401, px); break;
    case 16: glMaterialf(0x0408, 0x1601, 9.0f); glMaterialf(0x0408, 0x1601, 0.0f); glColor4fv(c2); break;
    case 17: glMaterialf(0x0408, 0x1601, 0.0f); break;                              /* the value in force */
    case 18: glMateriali(0x0408, 0x1601, 0); break;                                 /* closes the packet */
    case 19: glPushAttrib(0x40); glPopAttrib(); break;                              /* lighting bit */
    case 20: glEnable(0x0B57); break;                                               /* a validation */
    case 21: glDisable(0x0B50); glEnable(0x0B50); break;
    case 22: lit_v4(tbl, 0, 0x1200, 0.5f, 0.5f, 0.5f, 1.0f); lit_v4(tbl, 0, 0x1200, am[0], am[1], am[2], am[3]); break;
    case 23: glFinish(); break;
    case 24: glLoadIdentity(); glColor4fv(c2); break;                               /* the colour after the close */
    case 25: glPushAttrib(0x800); glPopAttrib(); break;                             /* viewport bit */
    case 26: glColorMaterial(0x0408, 0x1602); break;                                /* the mode in force */
    case 27: glDisable(0x0B57); glEnable(0x0B57); break;
    case 28: glRasterPos2f(0.9f, 0.9f); glDrawPixels(1, 1, 0x1908, 0x1401, px); glRasterPos2f(0.0f, 0.0f); break;
    case 29: glRasterPos2f(0.9f, 0.9f); glCopyPixels(0, 0, 1, 1, 0x1800); glRasterPos2f(0.0f, 0.0f); break;
    case 30: glCopyTexSubImage2D(0x0DE1, 0, 0, 0, 0, 0, 1, 1); break;
    case 31: glBitmap(0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0); break;                     /* zero size (validates) */
    case 32: mat_v4(tbl, 0x0408, 0x1600, 0.0f, 0.0f, 0.0f, 1.0f); break;           /* the emission in force */
    case 33: glAccum(0x0101, 1.0f); LIT_EXPECT_ERROR(0x0502); break;                /* no accumulation buffer */
    case 34: glPushAttrib(0x2000); glPopAttrib(); break;                            /* enable bit */
    case 35: glPushAttrib(0x000FFFFF); glPopAttrib(); break;                        /* every group */
    case 36: glPushAttrib(0x8); glPopAttrib(); break;                               /* polygon bit */
    case 37: glPushAttrib(0x80000); glPopAttrib(); break;                           /* scissor bit */
    case 38: glPushAttrib(0x200); glPopAttrib(); break;                              /* accumulation bit */
    }
    va_plain_tri(tbl);
    if (k == 4) glDisable(0x0BE2);
}
/* zpka: glAccum with an accumulation buffer (every pixel format of sisgl.dll has one, 64 bits; the
 * Mesa test creates its zpka context with one), the five operations and an accumulation clear:
 * a_base/a_probe as zlitcm2 (does the call validate the lighting words?), a_pk as zpkc (does it
 * close the packet, end the batch?). */
#define PK_ACCUM 7u
static void pk_accum(LIT_TABLE, unsigned k)
{
    (void)tbl;
    switch (k) {
    case 0: glAccum(0x0101, 0.5f); break;                       /* GL_LOAD */
    case 1: glAccum(0x0100, 0.5f); break;                       /* GL_ACCUM */
    case 2: glAccum(0x0103, 0.5f); break;                       /* GL_MULT */
    case 3: glAccum(0x0104, 0.25f); break;                      /* GL_ADD */
    case 4: glAccum(0x0102, 1.0f); break;                       /* GL_RETURN */
    case 5: glClear(0x0200); break;                             /* GL_ACCUM_BUFFER_BIT */
    case 6: glAccum(0x0101, 1.0f); glAccum(0x0102, 1.0f); break;
    }
}
/* zpkv: the GL_ARB_vertex_program entry points both drivers implement (vertex programs disabled, so
 * every draw stays fixed-function), changed and restored as zlitcm2's probes: v_base/v_probe (a
 * validation?) and v_pk (a packet close?). Programs are not deleted: the harness does not model the
 * heap calls of sisgl.dll's glDeleteProgramsARB. */
#define PK_VP 9u
static void pk_vp(LIT_TABLE, unsigned k, int undo)
{
    static const char text[] = "!!ARBvp1.0\nMOV result.position, vertex.position;\nEND\n";
    static unsigned id;
    static const float zero[4] = {0, 0, 0, 0}, one[4] = {1, 2, 3, 4};
    static float attr_array[16];
    int iv[4];
    (void)tbl;
    switch (k) {
    case 0: if (!undo) { glGenProgramsARB(1, &id); glBindProgramARB(0x8620, id); }
            else glBindProgramARB(0x8620, 0); break;
    case 1: glProgramEnvParameter4fARB(0x8620, 0, undo ? 0.0f : 1.0f, 2.0f, 3.0f, 4.0f); break;
    case 2: glProgramEnvParameter4fvARB(0x8620, 1, undo ? zero : one); break;
    case 3: if (!undo) { glGenProgramsARB(1, &id); glBindProgramARB(0x8620, id);
                         glProgramStringARB(0x8620, 0x8875, (int)sizeof text - 1, text); }
            else glBindProgramARB(0x8620, 0); break;
    case 4: if (!undo) { glGenProgramsARB(1, &id); glBindProgramARB(0x8620, id);
                         glProgramStringARB(0x8620, 0x8875, (int)sizeof text - 1, text);
                         glProgramLocalParameter4fARB(0x8620, 0, 1.0f, 2.0f, 3.0f, 4.0f); }
            else glBindProgramARB(0x8620, 0); break;
    case 5: glVertexAttrib4fARB(6, undo ? 0.0f : 0.5f, 0.0f, 0.0f, 1.0f); break;   /* a generic attribute */
    case 6: if (!undo) glEnableVertexAttribArrayARB(6); else glDisableVertexAttribArrayARB(6); break;
    case 7: glVertexAttribPointerARB(6, 4, 0x1406, 0, undo ? 0 : 16, attr_array); break;
    case 8: if (!undo) glGetProgramivARB(0x8620, 0x88A0, iv); break;               /* GL_MAX_PROGRAM_INSTRUCTIONS */
    }
}
static int run_litpk(LIT_TABLE, const char *scene)
{
    static const float c0[4] = {0.0625f, 0.3125f, 0.5625f, 0.8125f}, c1[4] = {0.9375f, 0.6875f, 0.4375f, 0.1875f};
    char name[32];
    if (!strcmp(scene, "zpka") || !strcmp(scene, "zpkv")) {
        int vp = !strcmp(scene, "zpkv");
        unsigned n = vp ? PK_VP : PK_ACCUM;
        glEnable(0x0B50);
        lit_reset(tbl);
        lit_light(tbl, 0, 1);
        glEnable(0x0B57);
        for (unsigned k = 0; k < n; k++) {
            va_validate(tbl);
            snprintf(name, sizeof name, "%s_base%u", vp ? "v" : "a", k);
            mark(name); va_plain_tri(tbl); glFinish();
            glColorMaterial(0x0408, 0x1201);
            if (vp) { pk_vp(tbl, k, 0); pk_vp(tbl, k, 1); } else pk_accum(tbl, k);
            snprintf(name, sizeof name, "%s_probe%u", vp ? "v" : "a", k);
            mark(name); va_plain_tri(tbl); glFinish();
            va_validate(tbl); glColor4fv(c0);
            snprintf(name, sizeof name, "%s_pk%u", vp ? "v" : "a", k);
            mark(name); va_plain_tri(tbl); glColor4fv(c1);
            if (vp) { pk_vp(tbl, k, 0); pk_vp(tbl, k, 1); } else pk_accum(tbl, k);
            va_plain_tri(tbl); glFinish();
        }
        glDisable(0x0B57);
        glDisable(0x0B50);
        return 1;
    }
    if (!strcmp(scene, "zpkc")) {
        glEnable(0x0B50);
        lit_reset(tbl);
        lit_light(tbl, 0, 1);
        glEnable(0x0B57);
        for (unsigned k = 0; k < PK_COLOUR; k++) {
            va_validate(tbl); glColor4fv(c0);
            snprintf(name, sizeof name, "k%u", k);
            mark(name); pk_colour(tbl, k); glFinish();
        }
        glDisable(0x0B57);
        glDisable(0x0B50);
        return 1;
    }
    if (!strcmp(scene, "zpkt")) {
        glEnable(0x0B50);
        lit_reset(tbl);
        lit_light(tbl, 0, 1);
        run_pk(tbl, "l");
        glDisable(0x0B50);
        return 1;
    }
    if (!strcmp(scene, "zpku")) {
        lit_reset(tbl);
        lit_light(tbl, 0, 1);
        glDisable(0x0B50);
        run_pk(tbl, "u");
        return 1;
    }
    return 0;
}
