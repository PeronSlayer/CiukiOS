/* SPDX-License-Identifier: MIT
 * fx-sis315 round 10: two more shared lighting scenes, included by lit_scenes.inc and run, as the
 * others, by the vendor-ICD harness and by the CiukiOS renderer inside Mesa 6.5.3.
 *
 * zlitva: colour material with vertex arrays and display lists. Every mark draws one lit draw
 * whose colour-material words show which colour sisgl.dll takes as each primitive's material: the
 * current colour (c0), the first or last vertex colour, or the colour a display list set.
 *
 * zlitcm2: the lighting re-validation triggers of the GL calls zlitcm did not probe (the GL 1.1 entry
 * points that set state outside glBegin/glEnd and the state-setting extension entry points both
 * sisgl.dll and Mesa 6.5.3 provide). As zlitcm: a draw after a validation with
 * GL_AMBIENT_AND_DIFFUSE, glColorMaterial(GL_DIFFUSE), the probed call; unlike zlitcm, the call is
 * undone (with the same entry point) before the draw, so every probe draws in the base state and
 * only the validation can differ. GL constants are numbers (the harness has no GL headers).
 * CiukiOS-written; it contains no vendor code or data. */

static const float va_pos[6][3] = {{-0.5f, -0.5f, 0.25f}, {0.5f, -0.5f, 0.0f}, {0.0f, 0.5f, -0.25f},
                                   {-0.25f, -0.75f, 0.0f}, {0.75f, -0.25f, 0.0f}, {0.25f, 0.75f, 0.0f}};
static const float va_nrm[6][3] = {{0.6f, 0.0f, 0.8f}, {0.0f, 0.6f, 0.8f}, {0.0f, 0.0f, 1.0f},
                                   {0.0f, 0.0f, 1.0f}, {0.6f, 0.0f, 0.8f}, {0.0f, 0.6f, 0.8f}};
static const float va_col[6][4] = {{0.75f, 0.5f, 0.25f, 0.625f}, {0.25f, 0.75f, 0.5f, 0.375f},
                                   {0.5f, 0.25f, 0.75f, 0.875f}, {0.125f, 0.375f, 0.625f, 0.25f},
                                   {0.875f, 0.125f, 0.375f, 0.5f}, {0.375f, 0.875f, 0.125f, 0.75f}};
static const unsigned short va_idx[6] = {2, 1, 0, 5, 4, 3};

/* The lit validation of zlitcm's base: light 0 positional, colour material (front and back,
 * GL_AMBIENT_AND_DIFFUSE) validated by a light-colour change. */
static void va_validate(LIT_TABLE)
{
    (void)tbl;
    glColorMaterial(0x0408, 0x1602);
    lit_v4(tbl, 0, 0x1201, 0.9f, 0.375f, 0.4375f, 0.5f);
    lit_v4(tbl, 0, 0x1201, 0.3125f, 0.375f, 0.4375f, 0.5f);
}
static void va_arrays(LIT_TABLE, int colours)
{
    (void)tbl;
    glVertexPointer(3, 0x1406, 0, va_pos);
    glNormalPointer(0x1406, 0, va_nrm);
    glColorPointer(4, 0x1406, 0, va_col);
    glEnableClientState(0x8074);                  /* GL_VERTEX_ARRAY */
    glEnableClientState(0x8075);                  /* GL_NORMAL_ARRAY */
    if (colours) glEnableClientState(0x8076);     /* GL_COLOR_ARRAY */
}
static void va_off(LIT_TABLE)
{
    (void)tbl;
    glDisableClientState(0x8074); glDisableClientState(0x8075); glDisableClientState(0x8076);
}
/* One immediate triangle without glColor: its glBegin's colour is the current colour. */
static void va_plain_tri(LIT_TABLE)
{
    (void)tbl;
    glBegin(4);
    for (int i = 0; i < 3; i++) { glNormal3f(va_nrm[i][0], va_nrm[i][1], va_nrm[i][2]); glVertex3f(va_pos[i][0], va_pos[i][1], va_pos[i][2]); }
    glEnd();
}
static void va_coloured_tri(LIT_TABLE, int first, int colour_first)
{
    (void)tbl;
    glBegin(4);
    for (int i = first; i < first + 3; i++) {
        if (i > first || colour_first) glColor4f(va_col[i][0], va_col[i][1], va_col[i][2], va_col[i][3]);
        glNormal3f(va_nrm[i][0], va_nrm[i][1], va_nrm[i][2]);
        glVertex3f(va_pos[i][0], va_pos[i][1], va_pos[i][2]);
    }
    glEnd();
}
static int run_litva(LIT_TABLE, const char *scene)
{
    static const float c0[4] = {0.0625f, 0.3125f, 0.5625f, 0.8125f}, c1[4] = {0.9375f, 0.6875f, 0.4375f, 0.1875f};
    int firsts[2] = {0, 3}, counts[2] = {3, 3};
    unsigned list;
    if (strcmp(scene, "zlitva")) return 0;
    glEnable(0x0B50);
    lit_reset(tbl);
    lit_light(tbl, 0, 1);
    glEnable(0x0B57);
    /* vertex arrays */
    va_validate(tbl); glColor4fv(c0);
    mark("a_nocolour"); va_arrays(tbl, 0); glDrawArrays(4, 0, 3); va_off(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("a_colour"); va_arrays(tbl, 1); glDrawArrays(4, 0, 3); va_off(tbl); glFinish();
    mark("a_after"); va_plain_tri(tbl); glFinish();               /* the current colour after a colour array */
    va_validate(tbl); glColor4fv(c0);
    mark("a_two"); va_arrays(tbl, 1); glDrawArrays(4, 0, 6); va_off(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("a_elements"); va_arrays(tbl, 1); glDrawElements(4, 6, 0x1403, va_idx); va_off(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("a_multi"); va_arrays(tbl, 1); glMultiDrawArraysEXT(4, firsts, counts, 2); va_off(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("a_strip"); va_arrays(tbl, 1); glDrawArrays(5, 0, 4); va_off(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("a_locked"); va_arrays(tbl, 1); glLockArraysEXT(0, 6); glDrawArrays(4, 0, 6); glUnlockArraysEXT();
    va_off(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("a_element"); va_arrays(tbl, 1); glBegin(4); glArrayElement(2); glArrayElement(1); glArrayElement(0); glEnd();
    va_off(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("a_mixed"); va_arrays(tbl, 1); glDrawArrays(4, 0, 3); va_coloured_tri(tbl, 3, 1); glDrawArrays(4, 3, 3);
    va_off(tbl); glFinish();
    /* display lists */
    list = glGenLists(8);
    glNewList(list, 0x1300);                       /* the colour outside glBegin, none inside */
    glColor4fv(c1); va_plain_tri(tbl);
    glEndList();
    glNewList(list + 1, 0x1300);                   /* colours inside glBegin only */
    va_coloured_tri(tbl, 0, 1);
    glEndList();
    glNewList(list + 2, 0x1300);                   /* two primitives, the second's colour from the first */
    va_coloured_tri(tbl, 0, 1); va_coloured_tri(tbl, 3, 0);
    glEndList();
    glNewList(list + 3, 0x1300);                   /* two primitives, colours set between them */
    glColor4fv(c1); va_plain_tri(tbl); glColor4fv(c0); va_coloured_tri(tbl, 3, 0);
    glEndList();
    glNewList(list + 4, 0x1300);                   /* the first vertex takes the current colour */
    va_coloured_tri(tbl, 0, 0);
    glEndList();
    glNewList(list + 5, 0x1300);                   /* a colour array compiled into the list */
    va_arrays(tbl, 1); glDrawArrays(4, 0, 6); va_off(tbl);
    glEndList();
    va_validate(tbl); glColor4fv(c0);
    mark("l_outside"); glCallList(list); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("l_inside"); glCallList(list + 1); glFinish();
    mark("l_after"); va_plain_tri(tbl); glFinish();               /* the current colour after the list */
    va_validate(tbl); glColor4fv(c0);
    mark("l_two"); glCallList(list + 2); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("l_between"); glCallList(list + 3); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("l_first_current"); glCallList(list + 4); glFinish();
    va_validate(tbl); glColor4fv(c1);
    mark("l_array"); glCallList(list + 5); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("l_compile_execute"); glNewList(list + 6, 0x1301); va_coloured_tri(tbl, 3, 1); glEndList(); glFinish();
    va_validate(tbl); glColor4fv(c1);
    mark("l_replay"); glCallList(list + 6); glFinish();
    glDeleteLists(list, 8);
    /* The colour-material colour rule (docs/design/sis315-3d-commands.md 5.1): a validation takes the
     * current colour, glColor outside glBegin/glEnd (immediate or replayed) sets it, colours inside
     * glBegin/glEnd and colour arrays do not, and a batch keeps the value of its first glBegin. */
    va_validate(tbl); glColor4fv(c0);
    mark("i_two"); va_plain_tri(tbl); glColor4fv(c1); va_plain_tri(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("i_two_in"); va_coloured_tri(tbl, 0, 1); va_plain_tri(tbl); glFinish();
    mark("i_next"); va_plain_tri(tbl); glFinish();               /* no validation: still c0 */
    va_validate(tbl); glColor4fv(c0);
    mark("i_flush"); va_coloured_tri(tbl, 0, 1); glFlush(); va_plain_tri(tbl); glFinish();
    glColor4fv(c1);
    mark("i_nov"); va_plain_tri(tbl); glFinish();                /* no validation, glColor outside: c1 */
    va_validate(tbl); glColor4fv(c0);
    mark("a_then_i"); va_arrays(tbl, 1); glDrawArrays(4, 0, 3); va_off(tbl); glColor4fv(c1); va_plain_tri(tbl); glFinish();
    list = glGenLists(3);
    glNewList(list, 0x1300); va_coloured_tri(tbl, 3, 1); glEndList();
    glNewList(list + 1, 0x1300); glColor4fv(c1); va_plain_tri(tbl); glEndList();
    va_validate(tbl); glColor4fv(c0);
    mark("r_inside"); glCallList(list); glFinish();
    mark("r_again"); glCallList(list); glFinish();
    glColor4fv(c1);
    mark("r_c1"); glCallList(list); glFinish();
    mark("r_plain"); va_plain_tri(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("ce_plain"); glNewList(list + 2, 0x1301); glColor4fv(c1); va_plain_tri(tbl); glEndList(); glFinish();
    mark("ce_after"); va_plain_tri(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("r_outside"); glCallList(list + 1); glFinish();
    mark("r_outside_after"); va_plain_tri(tbl); glFinish();
    va_validate(tbl); glColor4fv(c0);
    mark("v_im"); va_coloured_tri(tbl, 0, 1); glFinish();
    va_validate(tbl);
    mark("v_im_after"); va_plain_tri(tbl); glFinish();           /* a validation takes the current colour */
    va_validate(tbl); glColor4fv(c0);
    mark("v_ar"); va_arrays(tbl, 1); glDrawArrays(4, 0, 3); va_off(tbl); glFinish();
    va_validate(tbl);
    mark("v_ar_after"); va_plain_tri(tbl); glFinish();           /* a colour array leaves the current colour */
    va_validate(tbl); glColor4fv(c0);
    mark("v_li"); glCallList(list); glFinish();
    va_validate(tbl);
    mark("v_li_after"); va_plain_tri(tbl); glFinish();           /* a replayed list sets the current colour */
    va_validate(tbl); glColor4fv(c0);
    mark("v_lo0"); va_plain_tri(tbl); glFinish();
    mark("v_lo"); glCallList(list + 1); glFinish();              /* a replayed glColor outside glBegin */
    glDeleteLists(list, 3);
    glDisable(0x0B57);
    /* per-vertex materials compiled into a list (zlitv's points): Mesa 6.5.3's display-list binding
     * (round 10 backport, PATCHES.md item 60) */
    lit_reset(tbl);
    glEnable(0x4000);
    list = glGenLists(1);
    glNewList(list, 0x1300);
    glBegin(0);
    for (unsigned i = 0; i < 8; i++) {
        float v = (float)i / 8.0f, e[4] = {v, v, v, 1}, d[4] = {0, 0, 0, v};
        glMaterialfv(0x0408, 0x1600, e); glMaterialfv(0x0408, 0x1201, d);
        glVertex3f(lit_r(lit_r((float)i / 32.0f) - 0.4f), 0.0f, 0.0f);
    }
    glEnd();
    glEndList();
    mark("l_materials"); glCallList(list); glFinish();
    glDeleteLists(list, 1);
    mark("i_materials");                                         /* the same points in immediate mode */
    glBegin(0);
    for (unsigned i = 0; i < 8; i++) {
        float v = (float)i / 8.0f, e[4] = {v, v, v, 1}, d[4] = {0, 0, 0, v};
        glMaterialfv(0x0408, 0x1600, e); glMaterialfv(0x0408, 0x1201, d);
        glVertex3f(lit_r(lit_r((float)i / 32.0f) - 0.4f), 0.0f, 0.0f);
    }
    glEnd(); glFinish();
    glDisable(0x0B50);
    return 1;
}

/* zlitcm2's probes: the probed call k, changed (undo 0) or restored (undo 1) with the same entry point. */
static void cm2_probe(LIT_TABLE, unsigned k, int undo)
{
    static const unsigned caps[] = {0x0BC0, 0x0DE1, 0x0DE0, 0x0C11, 0x0B90, 0x0BD0, 0x0B20, 0x0B10, 0x0B41, 0x0B24,
                                    0x0B42, 0x8037, 0x2A02, 0x2A01, 0x3000, 0x0C60, 0x0D80, 0x0D97, 0x0DB7, 0x0BF2,
                                    0x8458, 0x8513, 0x806F, 0x4007, 0x0BF1, 0x0C61, 0x0C62};
    static float sel_feedback[64];
    static unsigned sel_buffer[16];
    static unsigned char stipple[128];
    static const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static const float s2[16] = {2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1};
    static const double idd[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static const float ctl1[3][3] = {{0, 0, 0}, {0.5f, 0.5f, 0}, {1, 0, 0}};
    static const float ctl2[2][2][3] = {{{0, 0, 0}, {1, 0, 0}}, {{0, 1, 0}, {1, 1, 0}}};
    float f4[4], g4[4];
    int i4[4];
    unsigned u;
    (void)tbl;
    if (k < sizeof caps / sizeof caps[0]) {         /* capabilities zlitcm did not probe (k 0-26) */
        unsigned cap = caps[k];
        int on = cap == 0x0BD0 ? undo : !undo;      /* GL_DITHER is on initially */
        if (on) glEnable(cap); else glDisable(cap);
        return;
    }
    switch (k) {
    case 27: glLighti(0x4000, 0x1205, undo ? 0 : 4); break;                          /* spot exponent */
    case 28: i4[0] = undo ? 0 : 4; glLightiv(0x4000, 0x1205, i4); break;
    case 29: glLightModelf(0x0B51, undo ? 0.0f : 1.0f); break;                       /* local viewer */
    case 30: i4[0] = undo ? 0 : 1; glLightModeliv(0x0B52, i4); break;                 /* two-sided */
    case 31: glMateriali(0x0408, 0x1601, undo ? 0 : 9); break;                       /* shininess */
    case 32: i4[0] = undo ? 0 : 9; glMaterialiv(0x0408, 0x1601, i4); break;
    case 33: if (!undo) { glGetLightfv(0x4000, 0x1201, f4); glGetMaterialfv(0x0404, 0x1201, g4); } break;
    case 34: if (!undo) { glGetFloatv(0x0B00, f4); glGetIntegerv(0x0B54, i4); (void)glIsEnabled(0x0B50); } break;
    case 35: glCullFace(undo ? 0x0405 : 0x0404); break;
    case 36: glFogf(0x0B62, undo ? 1.0f : 0.5f); break;                              /* density */
    case 37: f4[0] = f4[1] = f4[2] = f4[3] = undo ? 0.0f : 0.5f; glFogfv(0x0B66, f4); break;
    case 38: glFogi(0x0B65, undo ? 0x0800 : 0x2601); break;                          /* mode EXP / LINEAR */
    case 39: i4[0] = undo ? 0x0800 : 0x0801; glFogiv(0x0B65, i4); break;
    case 40: glHint(0x0C50, undo ? 0x1100 : 0x1102); break;                          /* perspective hint */
    case 41: glLineStipple(undo ? 1 : 2, undo ? 0xFFFF : 0xAAAA); break;
    case 42: glLineWidth(undo ? 1.0f : 2.0f); break;
    case 43: glPointSize(undo ? 1.0f : 2.0f); break;
    case 44: glPolygonMode(0x0408, undo ? 0x1B02 : 0x1B01); break;
    case 45: memset(stipple, undo ? 0xFF : 0xAA, sizeof stipple); glPolygonStipple(stipple); break;
    case 46: glScissor(0, 0, undo ? 128 : 64, undo ? 128 : 64); break;
    case 47: glTexParameteri(0x0DE1, 0x2801, undo ? 0x2702 : 0x2600); break;          /* min filter */
    case 48: glTexParameterf(0x0DE1, 0x2800, undo ? 9729.0f : 9728.0f); break;        /* mag filter */
    case 49: f4[0] = f4[1] = f4[2] = f4[3] = undo ? 0.0f : 0.5f; glTexParameterfv(0x0DE1, 0x1004, f4); break;
    case 50: i4[0] = undo ? 0x2901 : 0x812F; glTexParameteriv(0x0DE1, 0x2802, i4); break; /* wrap S */
    case 51: glTexEnvi(0x2300, 0x2200, undo ? 0x2100 : 0x2101); break;                  /* modulate / decal */
    case 52: glTexEnvf(0x2300, 0x2200, undo ? 8448.0f : 8449.0f); break;              /* modulate / decal */
    case 53: f4[0] = f4[1] = f4[2] = f4[3] = undo ? 0.0f : 0.5f; glTexEnvfv(0x2300, 0x2201, f4); break;
    case 54: i4[0] = undo ? 0x2100 : 0x0BE2; glTexEnviv(0x2300, 0x2200, i4); break;  /* modulate / blend */
    case 55: glTexGeni(0x2000, 0x2500, undo ? 0x2400 : 0x2401); break;               /* S: eye / object linear */
    case 56: glTexGenf(0x2000, 0x2500, undo ? 9216.0f : 9217.0f); break;
    case 57: glTexGend(0x2000, 0x2500, undo ? 9216.0 : 9217.0); break;
    case 58: f4[0] = undo ? 1.0f : 0.5f; f4[1] = f4[2] = f4[3] = 0.0f; glTexGenfv(0x2000, 0x2501, f4); break; /* object plane */
    case 59: i4[0] = undo ? 0x2400 : 0x2401; glTexGeniv(0x2000, 0x2500, i4); break;
    case 60: { double d4[4] = {undo ? 1.0 : 0.5, 0, 0, 0}; glTexGendv(0x2000, 0x2501, d4); } break;
    case 61: { static const uint32_t t[4] = {0xFF0000FFu, 0xFF00FF00u, 0xFFFF0000u, 0xFFFFFFFFu};
               if (!undo) glTexImage2D(0x0DE1, 0, 4, 2, 2, 0, 0x1908, 0x1401, t); } break;
    case 62: { static const uint32_t t[1] = {0xFF808080u};
               if (!undo) glTexSubImage2D(0x0DE1, 0, 0, 0, 1, 1, 0x1908, 0x1401, t); } break;
    case 63: { static const uint32_t t[2] = {0xFF0000FFu, 0xFF00FF00u};
               if (!undo) glTexImage1D(0x0DE0, 0, 4, 2, 0, 0x1908, 0x1401, t); } break;
    case 64: { static unsigned tex; if (!undo) { glGenTextures(1, &tex); glBindTexture(0x0DE1, (int)tex); }
               else { glBindTexture(0x0DE1, 0); glDeleteTextures(1, &tex); } } break;
    case 65: { static unsigned tex; float pr = undo ? 1.0f : 0.5f;
               if (!undo) glGenTextures(1, &tex);
               glPrioritizeTextures(1, &tex, &pr); if (undo) glDeleteTextures(1, &tex); } break;
    case 66: if (!undo) glCopyTexSubImage2D(0x0DE1, 0, 0, 0, 0, 0, 1, 1); break;
    case 67: if (!undo) { glSelectBuffer(16, sel_buffer); glRenderMode(0x1C02); glInitNames(); glPushName(1);
                          glLoadName(2); glPopName(); } else (void)glRenderMode(0x1C00); break;
    case 68: if (!undo) { glFeedbackBuffer(64, 0x0600, sel_feedback); glRenderMode(0x1C01); glPassThrough(1.0f); }
             else (void)glRenderMode(0x1C00); break;
    case 69: if (!undo) { glInitNames(); glPushName(1); glLoadName(2); glPopName(); glPassThrough(1.0f); } break; /* render mode */
    case 70: { static int b; if (!undo) { glGetIntegerv(0x0C01, &b); glDrawBuffer(0x0408); } else glDrawBuffer(b); } break;
    case 71: { static int b; if (!undo) { glGetIntegerv(0x0C02, &b); glReadBuffer(0x0404); } else glReadBuffer(b); } break;
    case 72: glClearColor(undo ? 0.25f : 0.5f, 0.5f, 0.75f, 1.0f); break;
    case 73: glClearIndex(undo ? 0.0f : 1.0f); break;
    case 74: glClearAccum(undo ? 0.0f : 0.5f, 0, 0, 0); break;
    case 75: glClearDepth(undo ? 1.0 : 0.5); break;
    case 76: glClearStencil(0); break;                                              /* stays 0 (no layout switch) */
    case 77: glStencilMask(undo ? 0xFFFFFFFFu : 0x0Fu); break;
    case 78: glDepthMask(undo ? 1 : 0); break;
    case 79: glIndexMask(undo ? 0xFFFFFFFFu : 0x0Fu); break;
    case 80: if (!undo) { glAccum(0x0101, 1.0f); LIT_EXPECT_ERROR(0x0502); } break;  /* no accumulation buffer */
    case 81: if (!undo) glFlush(); break;
    case 82: if (!undo) glFinish(); break;
    case 83: case 84: case 85: case 86: case 87: case 88: case 89: case 90: case 91: case 92: case 93: case 94:
    case 95: case 96: case 97: case 98: case 99: {
        static const unsigned bits[] = {0x1, 0x2, 0x4, 0x8, 0x10, 0x20, 0x80, 0x100, 0x400, 0x800, 0x1000, 0x2000,
                                        0x4000, 0x8000, 0x10000, 0x20000, 0x40000};
        if (!undo) { glPushAttrib(bits[k - 83]); glPopAttrib(); }
    } break;
    case 100: if (!undo) { glPushAttrib(0x000FFFFF); glPopAttrib(); } break;      /* GL_ALL_ATTRIB_BITS */
    case 101: if (!undo) { glPushClientAttrib(0xFFFFFFFFu); glPopClientAttrib(); } break;
    case 102: if (!undo) { glMap1f(0x0D97, 0.0f, 1.0f, 3, 3, &ctl1[0][0]); glMapGrid1f(4, 0.0f, 1.0f); } break;
    case 103: if (!undo) { glMap2f(0x0DB7, 0, 1, 3, 2, 0, 1, 6, 2, &ctl2[0][0][0]); glMapGrid2f(4, 0, 1, 4, 0, 1); } break;
    case 104: glAlphaFunc(undo ? 0x0207 : 0x0204, undo ? 0.0f : 0.5f); break;
    case 105: glBlendFunc(undo ? 1 : 0x0302, undo ? 0 : 0x0303); break;
    case 106: glLogicOp(undo ? 0x1503 : 0x1506); break;                             /* copy / xor */
    case 107: glStencilFunc(undo ? 0x0207 : 0x0202, undo ? 0 : 1, undo ? 0xFFFFFFFFu : 0xFFu); break;
    case 108: glStencilOp(0x1E00, 0x1E00, undo ? 0x1E00 : 0x1E02); break;
    case 109: glDepthFunc(undo ? 0x0201 : 0x0203); break;
    case 110: glPixelZoom(undo ? 1.0f : 2.0f, undo ? 1.0f : 2.0f); break;
    case 111: glPixelTransferf(0x0D14, undo ? 1.0f : 2.0f); break;                  /* red scale */
    case 112: glPixelTransferi(0x0D12, undo ? 0 : 1); break;                         /* index shift */
    case 113: glPixelStoref(0x0D02, undo ? 0.0f : 2.0f); break;                      /* pack row length */
    case 114: glPixelStorei(0x0CF5, undo ? 4 : 1); break;                            /* unpack alignment */
    case 115: f4[0] = undo ? 0.0f : 0.5f; glPixelMapfv(0x0C76, 1, f4); break;       /* R to R */
    case 116: u = undo ? 0u : 1u; glPixelMapuiv(0x0C70, 1, &u); break;              /* I to I */
    case 117: { unsigned short s = undo ? 0 : 1; glPixelMapusv(0x0C71, 1, &s); } break; /* S to S */
    case 118: if (!undo) { uint32_t px[4]; glReadPixels(0, 0, 1, 1, 0x1908, 0x1401, px); } break;
    case 119: glRasterPos3f(undo ? 0.0f : 0.25f, 0.0f, 0.0f); break;
    case 120: glWindowPos2iARB(undo ? 0 : 3, 0); break;
    case 121: if (!undo) glBitmap(0, 0, 0.0f, 0.0f, 1.0f, 0.0f, 0); else glBitmap(0, 0, 0.0f, 0.0f, -1.0f, 0.0f, 0); break;
    case 122: glDepthRange(undo ? 0.0 : 0.25, undo ? 1.0 : 0.75); break;
    case 123: glMatrixMode(undo ? 0x1700 : 0x1701); break;
    case 124: glMatrixMode(0x1701); if (!undo) glOrtho(-2, 2, -2, 2, -1, 1); else glLoadIdentity(); glMatrixMode(0x1700); break;
    case 125: glMatrixMode(0x1701); if (!undo) glFrustum(-1, 1, -1, 1, 1, 10); else glLoadIdentity(); glMatrixMode(0x1700); break;
    case 126: if (!undo) { glPushMatrix(); glTranslatef(0.25f, 0, 0); } else glPopMatrix(); break;
    case 127: glLoadMatrixf(undo ? id : s2); break;
    case 128: if (!undo) glMultMatrixf(s2); else glLoadMatrixd(idd); break;
    case 129: if (!undo) { glScaled(2, 2, 2); glTranslated(0.5, 0, 0); glRotated(10, 0, 0, 1); glMultMatrixd(idd); }
              else glLoadIdentity(); break;
    case 130: glMatrixMode(0x1702); if (!undo) glTranslatef(0.5f, 0, 0); else glLoadIdentity(); glMatrixMode(0x1700); break;
    case 131: glLoadTransposeMatrixfARB(undo ? id : s2); break;
    case 132: if (!undo) glMultTransposeMatrixfARB(s2); else glLoadIdentity(); break;
    case 133: glPolygonOffset(undo ? 0.0f : 1.0f, undo ? 0.0f : 1.0f); break;
    case 134: glEdgeFlag(undo ? 1 : 0); break;
    case 135: if (undo) glNormal3f(0.0f, 0.0f, 1.0f); else glNormal3f(1.0f, 0.0f, 0.0f); break;   /* lit_tri's last */
    case 136: if (undo) glColor4f(0.5f, 0.25f, 0.75f, 0.875f); else glColor4f(0.125f, 0.25f, 0.375f, 0.5f); break;
    case 137: glTexCoord2f(undo ? 0.0f : 0.5f, 0.0f); break;
    case 138: glIndexf(undo ? 1.0f : 2.0f); break;
    case 139: glSecondaryColor3fEXT(undo ? 0.0f : 0.5f, 0.0f, 0.0f); break;
    case 140: glFogCoordfEXT(undo ? 0.0f : 0.5f); break;
    case 141: glMultiTexCoord2fARB(0x84C1, undo ? 0.0f : 0.5f, 0.0f); break;
    case 142: if (!undo) { glColorPointer(4, 0x1406, 0, va_col); glVertexPointer(3, 0x1406, 0, va_pos);
                           glNormalPointer(0x1406, 0, va_nrm); glTexCoordPointer(2, 0x1406, 0, va_pos);
                           glEdgeFlagPointer(0, va_pos); glIndexPointer(0x1406, 0, va_pos); } break;
    case 143: if (!undo) glEnableClientState(0x8076); else glDisableClientState(0x8076); break;
    case 144: if (!undo) glInterleavedArrays(0x2A26, 0, va_col); else va_off(tbl); break;  /* GL_C4F_N3F_V3F */
    case 145: if (!undo) glLockArraysEXT(0, 3); else glUnlockArraysEXT(); break;
    case 146: glClientActiveTextureARB(undo ? 0x84C0 : 0x84C1); break;
    case 147: glActiveTextureARB(undo ? 0x84C0 : 0x84C1); break;
    case 148: { static unsigned l; if (!undo) { l = glGenLists(1); glNewList(l, 0x1300); glDepthFunc(0x0203); glEndList(); }
                else { (void)glIsList(l); glDeleteLists(l, 1); } } break;
    case 149: { static unsigned l; if (!undo) { l = glGenLists(1); glNewList(l, 0x1300); glDepthFunc(0x0203); glEndList();
                                               glCallList(l); }
                else { glDepthFunc(0x0201); glDeleteLists(l, 1); } } break;
    case 150: { static unsigned l; if (!undo) { unsigned char n = 0; l = glGenLists(1); glNewList(l, 0x1300); glEndList();
                                               glListBase(l); glCallLists(1, 0x1401, &n); }
                else { glListBase(0); glDeleteLists(l, 1); } } break;
    case 151: glBlendColorEXT(undo ? 0.0f : 0.5f, 0, 0, 0); break;
    case 152: glBlendEquationEXT(undo ? 0x8006 : 0x800A); break;                    /* add / subtract */
    case 153: glPointParameterfARB(0x8126, undo ? 0.0f : 2.0f); break;              /* point size min */
    case 154: f4[0] = undo ? 1.0f : 0.5f; f4[1] = f4[2] = 0.0f; glPointParameterfvARB(0x8129, f4); break; /* distance att. */
    case 155: glSampleCoverageARB(undo ? 1.0f : 0.5f, 0); break;
    case 156: if (!undo) glClear(0x4000); break;
    case 157: { double eq[4] = {undo ? 0.0 : 1.0, 0, 0, 0}; glClipPlane(0x3000, eq); } break;
    case 158: if (!undo) { uint32_t px = 0xFF808080u; glRasterPos2f(0.9f, 0.9f); glDrawPixels(1, 1, 0x1908, 0x1401, &px); }
              else glRasterPos2f(0.0f, 0.0f); break;
    case 159: if (!undo) { glRasterPos2f(0.9f, 0.9f); glCopyPixels(0, 0, 1, 1, 0x1800); } else glRasterPos2f(0.0f, 0.0f); break;
    case 160: case 161: case 162: case 163: case 164: case 165: {    /* the other glHint targets */
        static const unsigned targets[] = {0x0C51, 0x0C52, 0x0C53, 0x0C54, 0x8192, 0x84EF};
        glHint(targets[k - 160], undo ? 0x1100 : 0x1102);
    } break;
    case 166: case 167: case 168: {     /* a trigger in a list: compiled only, compiled and executed, replayed */
        static unsigned l;
        if (!undo) {
            l = glGenLists(1);
            glNewList(l, k == 167 ? 0x1301 : 0x1300); glShadeModel(0x1D00); glShadeModel(0x1D01); glEndList();
            if (k == 168) glCallList(l);
        } else {
            glDeleteLists(l, 1);
        }
    } break;
    default: {                          /* the capabilities Mesa 6.5.3 also accepts, k 169 on */
        static const unsigned caps2[] = {0x3001, 0x3002, 0x3003, 0x3004, 0x3005, 0x0D90, 0x0D91, 0x0D92, 0x0D93,
                                         0x0D94, 0x0D95, 0x0D96, 0x0D98, 0x0DB0, 0x0DB1, 0x0DB2, 0x0DB3, 0x0DB4,
                                         0x0DB5, 0x0DB6, 0x0DB8, 0x0C63, 0x809D, 0x809E, 0x809F, 0x80A0, 0x8620,
                                         0x8642, 0x8643};
        unsigned i = k - 169;
        if (i < sizeof caps2 / sizeof caps2[0]) {
            int on = caps2[i] == 0x809D ? undo : !undo;   /* GL_MULTISAMPLE is on initially */
            if (on) glEnable(caps2[i]); else glDisable(caps2[i]);
        }
    } break;
    }
}
#define LIT_CM2_PROBES 198u
/* zlitcm2's same-value probes: one call to a trigger entry point that sets the value already in
 * force (does an unchanged value count?). */
static void cm2_same(LIT_TABLE, unsigned j)
{
    float f4[4] = {0.3125f, 0.375f, 0.4375f, 0.5f}, amb[4] = {0.2f, 0.2f, 0.2f, 1.0f}, f;
    int i4[4] = {0, 0, 0, 0};
    double eq[4] = {0, 0, 0, 0};
    static unsigned char ones[128];
    (void)tbl;
    switch (j) {
    case 0: glLightfv(0x4000, 0x1201, f4); break;
    case 1: glLightf(0x4000, 0x1205, 0.0f); break;
    case 2: glLighti(0x4000, 0x1205, 0); break;
    case 3: glLightiv(0x4000, 0x1205, i4); break;
    case 4: glLightModelfv(0x0B53, amb); break;
    case 5: glLightModeli(0x0B52, 0); break;
    case 6: glLightModelf(0x0B51, 0.0f); break;
    case 7: glLightModeliv(0x0B52, i4); break;
    case 8: glEnable(0x0B50); break;
    case 9: glEnable(0x4000); break;
    case 10: glDisable(0x4001); break;
    case 11: glEnable(0x0B57); break;
    case 12: glDisable(0x0BA1); break;
    case 13: glDisable(0x803A); break;
    case 14: glShadeModel(0x1D01); break;
    case 15: glColorMask(1, 1, 1, 1); break;
    case 16: glGetIntegerv(0x0BA2, i4); glViewport(i4[0], i4[1], i4[2], i4[3]); break;
    case 17: glDisable(0x0B90); break;
    case 18: glEnable(0x0BD0); break;
    case 19: glDisable(0x0B20); break;
    case 20: glDisable(0x3000); break;
    case 21: glDisable(0x0C60); break;
    case 22: glDisable(0x0BF2); break;
    case 23: glDisable(0x8458); break;
    case 24: glHint(0x0C50, 0x1100); break;
    case 25: glLineStipple(1, 0xFFFF); break;
    case 26: memset(ones, 0xFF, sizeof ones); glPolygonStipple(ones); break;
    case 27: glTexGeni(0x2000, 0x2500, 0x2400); break;
    case 28: glGetIntegerv(0x0C01, i4); glDrawBuffer(i4[0]); break;
    case 29: glGetIntegerv(0x0C02, i4); glReadBuffer(i4[0]); break;
    case 30: glClearAccum(0, 0, 0, 0); break;
    case 31: glClearDepth(1.0); break;
    case 32: glStencilMask(0xFFFFFFFFu); break;
    case 33: glIndexMask(0xFFFFFFFFu); break;
    case 34: glLogicOp(0x1503); break;
    case 35: glStencilFunc(0x0207, 0, 0xFFFFFFFFu); break;
    case 36: glStencilOp(0x1E00, 0x1E00, 0x1E00); break;
    case 37: glClipPlane(0x3000, eq); break;
    case 38: (void)glRenderMode(0x1C00); break;
    case 39: glDisable(0x0D80); break;
    case 40: glDisable(0x0D97); break;
    case 41: glDisable(0x0B42); break;
    case 42: glDisable(0x0B10); break;
    case 43: glDisable(0x0B41); break;
    case 44: glDisable(0x0B24); break;
    case 45: glDisable(0x0BF1); break;
    case 46: glDisable(0x4007); break;
    case 47: f = 9216.0f; glTexGenfv(0x2000, 0x2500, &f); break;
    case 48: glHint(0x8192, 0x1100); break;
    case 49: glDisable(0x0C61); break;
    }
}
#define LIT_CM2_SAME 50u
static int run_litcm2(LIT_TABLE, const char *scene)
{
    char name[32];
    if (strcmp(scene, "zlitcm2")) return 0;
    glEnable(0x0B50);
    lit_reset(tbl);
    lit_light(tbl, 0, 1);
    glEnable(0x0B57);
    for (unsigned k = 0; k < LIT_CM2_PROBES; k++) {
        va_validate(tbl);
        snprintf(name, sizeof name, "c2_base%u", k);
        mark(name); lit_tri(tbl); glFinish();
        glColorMaterial(0x0408, 0x1201);
        cm2_probe(tbl, k, 0);
        cm2_probe(tbl, k, 1);
        snprintf(name, sizeof name, "c2_probe%u", k);
        mark(name); lit_tri(tbl); glFinish();
    }
    for (unsigned j = 0; j < LIT_CM2_SAME; j++) {
        va_validate(tbl);
        snprintf(name, sizeof name, "c2_sbase%u", j);
        mark(name); lit_tri(tbl); glFinish();
        glColorMaterial(0x0408, 0x1201);
        cm2_same(tbl, j);
        snprintf(name, sizeof name, "c2_same%u", j);
        mark(name); lit_tri(tbl); glFinish();
    }
    glDisable(0x0B57);
    glDisable(0x0B50);
    return 1;
}
