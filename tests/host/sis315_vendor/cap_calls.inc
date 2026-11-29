/* SPDX-License-Identifier: MIT
 * fx-sis315 round 12: packet capacity. One shared scene, included by lit_scenes.inc and run, as the
 * others, by the vendor-ICD harness and by the CiukiOS renderer inside Mesa 6.5.3.
 *
 * zcap: long primitives that fill sisgl.dll's vertex block (docs/design/sis315-3d-commands.md
 * Section 4, "Packet capacity"). The ICD appends a draw's vertices to the open packet in chunks
 * (36 input vertices for glBegin/glEnd and display lists; for vertex arrays 144, 72 for line strips
 * and loops, 36 for triangle and quad strips, 144 new vertices for fans and polygons) and, after
 * each chunk and at the end of each draw, closes the packet once the stream since the last
 * submission is longer than 32768 words. Each mark below draws one layout and primitive; its digest
 * (lit_scenes.inc) covers the length and words of every packet, so the Mesa test compares the
 * packet boundaries CiukiOS chooses with the vendor's.
 *
 * Layouts as zbig2 (sisload_lit.inc): 0-2 unlit with 0, 1, 2 texture units (4, 6, 8 words), 3-5 lit
 * (6, 8, 10 words), 6-8 lit with colour material (7, 9, 11 words). Every vertex count is a multiple
 * of 36, so every primitive is complete (the ICD draws an incomplete primitive's missing vertices
 * from its vertex buffer, report item R12-4; not copied).
 * CiukiOS-written; it contains no vendor code or data. */

#define CAP_N 10080u   /* vertices per long primitive: at least one full packet in every layout */
static float cap_pos[CAP_N][3], cap_col[CAP_N][4], cap_nrm[CAP_N][3], cap_tc[CAP_N][2];
static unsigned short cap_idx[CAP_N];
static unsigned cap_tex[2];

static void cap_vertex(LIT_TABLE, unsigned i)
{
    (void)tbl;
    glColor4f(0.5f, 0.25f, 0.75f, 1.0f); LIT_MTC(0x84C0, 0.5f, 0.25f); LIT_MTC(0x84C1, 0.25f, 0.5f);
    glNormal3f(0, 0, 1);
    glVertex3f(cap_pos[i % CAP_N][0], cap_pos[i % CAP_N][1], cap_pos[i % CAP_N][2]);
}
static void cap_prim(LIT_TABLE, int mode, unsigned n)
{
    glBegin(mode);
    for (unsigned i = 0; i < n; i++) cap_vertex(tbl, i);
    glEnd();
}
/* The layout of zbig2: units, lighting, colour material. */
static void cap_layout(LIT_TABLE, unsigned lay)
{
    unsigned units = lay < 3 ? lay : (lay - 3) % 3, lit = lay >= 3, cm = lay >= 6;
    (void)tbl;
    for (int u = 0; u < 2; u++) {
        LIT_ACT(0x84C0 + u);
        if ((unsigned)u < units) glEnable(0x0DE1); else glDisable(0x0DE1);
    }
    LIT_ACT(0x84C0);
    if (lit) { glEnable(0x0B50); glEnable(0x4000); } else { glDisable(0x0B50); glDisable(0x4000); }
    if (cm) glEnable(0x0B57); else glDisable(0x0B57);
}
static void cap_arrays(LIT_TABLE, int on)
{
    (void)tbl;
    if (on) {
        glVertexPointer(3, 0x1406, 0, cap_pos); glColorPointer(4, 0x1406, 0, cap_col); glNormalPointer(0x1406, 0, cap_nrm);
        glEnableClientState(0x8074); glEnableClientState(0x8076); glEnableClientState(0x8075);
        for (int u = 0; u < 2; u++) {
            glClientActiveTextureARB(0x84C0 + u); glTexCoordPointer(2, 0x1406, 0, cap_tc); glEnableClientState(0x8078);
        }
        glClientActiveTextureARB(0x84C0);
    } else {
        for (int u = 0; u < 2; u++) { glClientActiveTextureARB(0x84C0 + u); glDisableClientState(0x8078); }
        glClientActiveTextureARB(0x84C0);
        glDisableClientState(0x8074); glDisableClientState(0x8076); glDisableClientState(0x8075);
    }
}
/* Vertices per long primitive of a layout: about 1.25 packets, a multiple of 36. */
static unsigned cap_count(unsigned lay)
{
    static const unsigned words[9] = {4, 6, 8, 6, 8, 10, 7, 9, 11};
    unsigned n = 41000u / words[lay] / 36u * 36u;
    return n < CAP_N ? n : CAP_N / 36u * 36u;
}
static int run_cap(LIT_TABLE, const char *scene)
{
    static const int modes[9] = {0, 1, 2, 3, 5, 6, 7, 8, 9};   /* every GL primitive but GL_TRIANGLES */
    static uint32_t texels[16];
    char name[32];
    unsigned list;
    if (strcmp(scene, "zcap")) return 0;
    for (unsigned i = 0; i < CAP_N; i++) {
        cap_pos[i][0] = (float)(i % 3) / 4.0f; cap_pos[i][1] = (float)(i % 2) / 4.0f; cap_pos[i][2] = 0.0f;
        cap_col[i][0] = 0.5f; cap_col[i][1] = 0.25f; cap_col[i][2] = 0.75f; cap_col[i][3] = 1.0f;
        cap_nrm[i][0] = 0.0f; cap_nrm[i][1] = 0.0f; cap_nrm[i][2] = 1.0f;
        cap_tc[i][0] = 0.5f; cap_tc[i][1] = 0.25f;
        cap_idx[i] = (unsigned short)i;
    }
    for (int i = 0; i < 16; i++) texels[i] = 0xFF000000u | (uint32_t)i * 0x00101010u;
    lit_reset(tbl);
    glGenTextures(2, cap_tex);
    for (int u = 0; u < 2; u++) {
        LIT_ACT(0x84C0 + u); glBindTexture(0x0DE1, cap_tex[u]);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 4, 4, 4, 0, 0x1908, 0x1401, texels);
    }
    LIT_ACT(0x84C0);
    lit_light(tbl, 0, 0);
    /* Unlit, no texture, before any lit draw (sisgl.dll's unlit blocks carry light-slot words once
     * lighting has been validated, report item R12-2): separate small draws, each closed by the
     * end-of-draw check; a long draw after a clear in the same submission. */
    cap_layout(tbl, 0);
    cap_prim(tbl, 4, 36); glFinish();
    mark("c0_sep");
    for (unsigned j = 0; j < 3000; j++) cap_prim(tbl, 4, 3);
    glFinish();
    mark("c0_sepl");
    for (unsigned j = 0; j < 4500; j++) cap_prim(tbl, 1, 2);
    glFinish();
    mark("c0_loops");
    for (unsigned j = 0; j < 150; j++) cap_prim(tbl, 2, 36);
    glFinish();
    mark("c0_clr");
    glClear(0x4000); cap_prim(tbl, 4, cap_count(0)); glFinish();
    cap_arrays(tbl, 1);
    mark("c0_asep");
    for (unsigned j = 0; j < 3000; j++) glDrawArrays(4, 0, 3);
    glFinish();
    mark("c0_a2x");
    glDrawArrays(0, 0, 9000); glDrawArrays(0, 0, 9000);
    glFinish();
    cap_arrays(tbl, 0);
    for (unsigned lay = 0; lay < 9; lay++) {
        cap_layout(tbl, lay);
        cap_prim(tbl, 4, 36); glFinish();   /* the layout's textures and lighting words in place */
        snprintf(name, sizeof name, "c%u_t", lay);
        mark(name); cap_prim(tbl, 4, cap_count(lay)); glFinish();
        if (lay != 0 && lay != 8) continue;
        for (unsigned m = 0; m < 9; m++) {
            snprintf(name, sizeof name, "c%u_m%d", lay, modes[m]);
            mark(name); cap_prim(tbl, modes[m], cap_count(lay)); glFinish();
        }
        /* one-point draws: in the eleven-word layout the 2954th point ends exactly at the block
         * (274 + 11 * 2954 = 32768 words), which does not close the packet (the test is "past") */
        if (lay == 8) {
            mark("c8_pts");
            for (unsigned j = 0; j < 4000; j++) cap_prim(tbl, 0, 1);
            glFinish();
        }
        /* a draw starting in a filled packet: the chunks restart at its glBegin */
        snprintf(name, sizeof name, "c%u_pre", lay);
        mark(name); cap_prim(tbl, 4, 48); cap_prim(tbl, 4, cap_count(lay)); glFinish();
        snprintf(name, sizeof name, "c%u_spre", lay);
        mark(name); cap_prim(tbl, 5, 48); cap_prim(tbl, 5, cap_count(lay)); glFinish();
        /* vertex arrays: one draw per primitive */
        cap_arrays(tbl, 1);
        for (unsigned m = 0; m < 9; m++) {
            snprintf(name, sizeof name, "c%u_a%d", lay, modes[m]);
            mark(name); glDrawArrays(modes[m], 0, (int)cap_count(lay)); glFinish();
        }
        snprintf(name, sizeof name, "c%u_at", lay);
        mark(name); glDrawArrays(4, 0, (int)cap_count(lay)); glFinish();
        snprintf(name, sizeof name, "c%u_e", lay);
        mark(name); glDrawElements(4, (int)cap_count(lay), 0x1403, cap_idx); glFinish();
        snprintf(name, sizeof name, "c%u_apre", lay);
        mark(name); glDrawArrays(4, 0, 48); glDrawArrays(4, 0, (int)cap_count(lay)); glFinish();
        cap_arrays(tbl, 0);
    }
    /* a display list draws as glBegin/glEnd */
    list = glGenLists(1);
    glNewList(list, 0x1300); cap_prim(tbl, 5, cap_count(0)); glEndList();
    mark("c0_list");
    cap_prim(tbl, 5, 48); glCallList(list); glFinish();
    glDeleteLists(list, 1);
    glDisable(0x0B57); glDisable(0x0B50);
    return 1;
}
