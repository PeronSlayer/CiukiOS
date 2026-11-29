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

/* Round 13 (items R12-1, R12-2; docs/design/sis315-3d-commands.md Section 4, "Packet capacity").
 * zclb: positions after a clear and after lighting. Each mark ends in a long draw, so its digest
 * (the length of every packet) shows where sisgl.dll's buffer position stood.
 * - b_*: a glClear that opens a submission under a given state, then a long draw. The ICD sends
 *   its state block (87 registers on class 0x400, 108 on 0x800 in the plain state) before the
 *   fill, the block the next draw sends again.
 * - b_mid, b_mid2, b_midst: glClear in the middle of a submission, after a draw (twice; after a
 *   state change).
 * - u_*: unlit draws after a lit draw. The ICD's unlit blocks then carry light-slot words. */
/* The light-slot words (registers 0x9B00-0x9FFC with their values, FNV-1a as the digests) of the first
 * block of each zclb mark, their count, and the first 0x8B04 after the first fill of the mark's first
 * submission (the fill's end sequence: the validated state word, item R12-1), class 0x400 then 0x800,
 * from sisgl.dll's captures (test_sis315_vendor.py clb_slot_digests); the Mesa test compares CiukiOS's. The unlit u_* marks carry the slots of the last
 * lit draw (item R12-2): b_l3, b_l6 and u_l0-u_clr light 0, u_2l-u_none lights 0 and 1. */
static const struct { const char *mark; uint32_t digest[2]; unsigned regs[2]; uint32_t fill_end[2]; }
    clb_slots[] __attribute__((unused)) = {
    {"b_l0", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_l1", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x027ba140u, 0x06822040u}},
    {"b_l2", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x027ba140u, 0x06822040u}},
    {"b_blend", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_alpha", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_fog", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_bpts", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_bpts2", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_apts", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_apts2", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_depth", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_sc", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_cc", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_mid", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_mid2", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_midst", {0x811c9dc5u, 0x811c9dc5u}, {0, 0}, {0x0279a140u, 0x06802040u}},
    {"b_l3", {0x2f2d94eeu, 0x2aa9d226u}, {15, 15}, {0x0279a140u, 0x06802040u}},
    {"b_l6", {0x2f2d94eeu, 0x2aa9d226u}, {15, 15}, {0x0279a140u, 0x06802040u}},
    {"u_l0", {0x2f2d94eeu, 0x2aa9d226u}, {15, 15}, {0x00000000u, 0x00000000u}},
    {"u_l1", {0x2f2d94eeu, 0x2aa9d226u}, {15, 15}, {0x00000000u, 0x00000000u}},
    {"u_l2", {0x2f2d94eeu, 0x2aa9d226u}, {15, 15}, {0x00000000u, 0x00000000u}},
    {"u_clr", {0x2f2d94eeu, 0x2aa9d226u}, {15, 15}, {0x0279a140u, 0x06802040u}},
    {"u_2l", {0x6477277au, 0xfc118e73u}, {31, 32}, {0x00000000u, 0x00000000u}},
    {"u_chg", {0x6477277au, 0xfc118e73u}, {31, 32}, {0x00000000u, 0x00000000u}},
    {"u_none", {0x6477277au, 0xfc118e73u}, {31, 32}, {0x00000000u, 0x00000000u}},
};
static void clb_long(LIT_TABLE, unsigned lay)
{
    cap_prim(tbl, 4, cap_count(lay)); glFinish();
}
static void clb_clear(LIT_TABLE, const char *name, unsigned lay, unsigned bits)
{
    cap_prim(tbl, 4, 36); glFinish();   /* the state validated by a draw, the stream submitted */
    mark(name); glClear(bits); clb_long(tbl, lay);
}
static int run_clb(LIT_TABLE, const char *scene)
{
    static uint32_t texels[16];
    static const float fogc[4] = {0.25f, 0.5f, 0.75f, 1.0f}, dif[4] = {0.5f, 0.25f, 0.125f, 1.0f};
    char name[32];
    if (strcmp(scene, "zclb")) return 0;
    for (unsigned i = 0; i < CAP_N; i++) {
        cap_pos[i][0] = (float)(i % 3) / 4.0f; cap_pos[i][1] = (float)(i % 2) / 4.0f; cap_pos[i][2] = 0.0f;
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
    /* R12-1, before any lit draw: the layouts, then the other state words of the block. */
    for (unsigned lay = 0; lay < 3; lay++) {
        cap_layout(tbl, lay);
        snprintf(name, sizeof name, "b_l%u", lay);
        clb_clear(tbl, name, lay, 0x4000);
    }
    cap_layout(tbl, 0);
    glEnable(0x0BE2); glBlendFunc(0x0302, 0x0303);
    clb_clear(tbl, "b_blend", 0, 0x4000);
    glDisable(0x0BE2);
    glEnable(0x0BC0); glAlphaFunc(0x0204, 0.5f);
    clb_clear(tbl, "b_alpha", 0, 0x4000);
    glDisable(0x0BC0);
    glEnable(0x0B60); glFogfv(0x0B66, fogc); glFogi(0x0B65, 0x2601); glFogf(0x0B63, 1.0f); glFogf(0x0B64, 5.0f);
    clb_clear(tbl, "b_fog", 0, 0x4000);
    glDisable(0x0B60);
    /* one-point draws after the clear: the end-of-draw test closes the packet to the vertex, so a
     * few words in the block move the packet's end (the alpha and blend words of the block) */
    for (int k = 0; k < 4; k++) {
        static const char *names[4] = {"b_bpts", "b_bpts2", "b_apts", "b_apts2"};
        if (k < 2) { glEnable(0x0BE2); glBlendFunc(0x0302, 0x0303); } else { glEnable(0x0BC0); glAlphaFunc(0x0204, 0.5f); }
        cap_prim(tbl, 4, 36); glFinish();
        mark(names[k]); glClear(0x4000);
        if (k & 1) cap_prim(tbl, 0, 1);   /* moves the next closes by one vertex */
        for (unsigned j = 0; j < 9000; j++) cap_prim(tbl, 0, 1);
        glFinish();
        glDisable(0x0BE2); glDisable(0x0BC0);
    }
    glEnable(0x0B71);
    clb_clear(tbl, "b_depth", 0, 0x4100);   /* colour and depth: one block, two fills */
    glDisable(0x0B71);
    glEnable(0x0C11); glScissor(16, 16, 64, 64);
    clb_clear(tbl, "b_sc", 0, 0x4000);
    glDisable(0x0C11);
    cap_prim(tbl, 4, 36); glFinish();
    mark("b_cc"); glClear(0x4000); glClear(0x4000); clb_long(tbl, 0);
    cap_prim(tbl, 4, 36); glFinish();
    mark("b_mid"); cap_prim(tbl, 4, 36); glClear(0x4000); clb_long(tbl, 0);
    cap_prim(tbl, 4, 36); glFinish();
    mark("b_mid2"); cap_prim(tbl, 4, 36); glClear(0x4000); glClear(0x4000); clb_long(tbl, 0);
    cap_prim(tbl, 4, 36); glFinish();
    glBlendFunc(0x0302, 0x0303);
    mark("b_midst"); cap_prim(tbl, 4, 36); glEnable(0x0BE2); glClear(0x4000); glDisable(0x0BE2); clb_long(tbl, 0);
    /* R12-2: lit layouts, then unlit draws (and a clear) after them. */
    lit_light(tbl, 0, 0);
    for (unsigned lay = 3; lay < 9; lay += 3) {
        cap_layout(tbl, lay);
        snprintf(name, sizeof name, "b_l%u", lay);
        clb_clear(tbl, name, lay, 0x4000);
    }
    for (unsigned lay = 0; lay < 3; lay++) {
        cap_layout(tbl, 3); cap_prim(tbl, 4, 36); glFinish();
        cap_layout(tbl, lay);
        snprintf(name, sizeof name, "u_l%u", lay);
        mark(name); clb_long(tbl, lay);
    }
    cap_layout(tbl, 0);
    clb_clear(tbl, "u_clr", 0, 0x4000);
    /* two lights, the second positional */
    lit_light(tbl, 1, 1);
    cap_layout(tbl, 3); cap_prim(tbl, 4, 36); glFinish();
    cap_layout(tbl, 0);
    mark("u_2l"); clb_long(tbl, 0);
    /* lights changed while unlit: light 1 disabled, light 2 enabled, light 0's diffuse changed */
    glDisable(0x4001); lit_light(tbl, 2, 0);
    glLightfv(0x4000, 0x1201, dif);
    mark("u_chg"); clb_long(tbl, 0);
    /* no light enabled while unlit */
    glDisable(0x4000); glDisable(0x4002);
    mark("u_none"); clb_long(tbl, 0);
    lit_reset(tbl);
    glDisable(0x0B57); glDisable(0x0B50);
    return 1;
}
