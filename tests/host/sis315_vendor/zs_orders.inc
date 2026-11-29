/* SPDX-License-Identifier: MIT
 * fx-sis315 round 5: the GL call-order scenes for the 0x8B0C word and the 24/8 layout switch, written
 * once and run twice: by the vendor-ICD harness (sisload_scene.inc, captures pinned by
 * tests/host/test_sis315_vendor.py test_zs_call_orders) and by the CiukiOS renderer inside Mesa
 * 6.5.3 (tests/host/sis315_mesa_test.c). Each scene is a fresh context: sisgl.dll keeps its 0x8B0C
 * shadow per context (docs/design/sis315-3d-commands.md Section 6.2).
 *
 * The includer provides the GL entry points by their GL names, mark(const char *), tri(tbl, z0, z1,
 * z2) (one Gouraud triangle at -0.5..0.5 in the default projection), ZS_TABLE (the first parameter
 * of zs_orders), ZS_WORD(k, i) (a pointer to depth word i of row 0 for k = 0, of the second planted
 * row for k = 1, both outside the triangle) and ZS_LOG(when, i). Round 6 adds ZS_W/ZS_H (the window
 * size), ZS_PIX(x, y) (a pointer to the depth word at window coordinates x, y, origin bottom-left)
 * and ZS_PLOG(scene, tag, i, value) (the vendor harness logs the value, the Mesa test checks it
 * against zs_pix_expect). GL constants are written as numbers because the harness has no GL
 * headers. CiukiOS-written; it contains no vendor code or data.
 *
 * zs_expect: what sisgl.dll emits in each mark (both classes 0x400 and 0x800 alike), as parsed by
 * zs_summary in test_sis315_vendor.py and by the Mesa test: packets is the number of 2D and 3D
 * packets; state the last 0x8B0C before the first 3D packet or 3D clear block; clear the 0x8B0C the
 * first 3D clear block writes itself; bit11 is 0x8B04 bit 11 in that block. ZS_VENDOR_ONLY rows are
 * marks where the vendor's commands differ from CiukiOS's by design: none since round 7 (round 6
 * admitted zsel/q_sdraw; round 7 draws glBitmap on the chip as sisgl.dll, zpx_bitmap/w_op). Round 7
 * adds ZS_WINDOWPOS2I(x, y) (glWindowPos2iARB) to what the includer provides. */
#define ZS_NONE 0x1u       /* no 3D draw or clear in the mark (state), or no 0x8B0C of its own (clear) */
#define ZS_NOCLEAR 0x2u    /* no 3D clear in the mark */
#define ZS_VENDOR_ONLY 1u
struct zs_expect { const char *scene, *mark; unsigned packets; uint32_t state, clear; unsigned bit11, flags; };
static const struct zs_expect zs_expect[] = {
    {"zso_ds", "a_ds", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zso_ds", "a_dmask0", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_ds", "a_dmask1", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_ds", "a_smask", 1, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_ds", "a_soff", 1, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_sd", "b_s", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_sd", "b_d", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_sd", "b_smask", 1, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_sd", "b_soff", 1, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_sd", "b_doff_son", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_mask", "c_mask_off", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zso_mask", "c_son", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_mask", "c_mask33", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_mask", "c_don", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_mask", "c_dfunc", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_mask", "c_maskff", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_nodraw", "d_toggle", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zso_nodraw", "d_colorclear", 1, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zso_nodraw", "d_after", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_clr", "e_s", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_clr", "e_zs", 1, 0xff000000u, ZS_NONE, 0, 0},
    {"zso_clr", "e_z", 1, 0xff000000u, 0x00ffffffu, 1, 0},
    {"zso_clr", "e_st", 1, 0xff000000u, 0xff000000u, 1, 0},
    {"zso_clr", "e_zs_mask", 1, 0x0f000000u, ZS_NONE, 0, 0},
    {"zso_clr", "e_z_mask", 1, 0x0f000000u, 0x00ffffffu, 1, 0},
    {"zso_clr", "e_draw", 1, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_clr0", "f_zs", 1, 0xffffffffu, ZS_NONE, 0, 0},
    {"zso_clr0", "f_z", 1, 0xffffffffu, 0x00ffffffu, 1, 0},
    {"zso_clr0", "f_st", 1, 0xffffffffu, 0xff000000u, 1, 0},
    {"zso_clr0", "f_zs_mask", 1, 0x0fffffffu, ZS_NONE, 0, 0},
    {"zso_clr0", "f_z_mask", 1, 0x0fffffffu, 0x00ffffffu, 1, 0},
    {"zso_clr0", "f_draw", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zso_clrmask", "h_s", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_clrmask", "h_zs_draw", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_clrmask", "h_st0", 1, 0xff000000u, 0x33000000u, 1, 0},
    {"zso_clrmask", "h_zs0", 1, 0xff000000u, ZS_NONE, 0, 0},
    {"zso_clrmask", "h_st", 1, 0x33000000u, 0x33000000u, 1, 0},
    {"zso_clrmask", "h_zs", 1, 0x33000000u, ZS_NONE, 0, 0},
    {"zso_clrmask", "h_z", 1, 0x33000000u, 0x00ffffffu, 1, 0},
    {"zso_trig", "g_first", 2, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_dmask1", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_soff", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_son", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_func", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_op", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_clearval", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_same_mask", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_sclear", 3, 0xff000000u, 0x0f000000u, 1, 0},
    {"zso_trig", "g_den", 2, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_same_func", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_same_enable", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_popcolour", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_pushstencil", 2, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_popstencil", 2, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_popdepth", 1, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zso_trig", "g_off_mask33", 1, 0x33000000u, ZS_NOCLEAR, 0, 0},
    {"zsel", "q_depth", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zsel", "q_sclear", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zsel", "q_zsclear", 1, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zsel", "q_sdraw", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zsel", "q_sclear2", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zstop", "p_depth", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zstop", "p_cs0", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zstop", "p_sten_on", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    /* round 6 */
    {"zpop", "r_depth", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zpop", "r_sel", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zpop", "r_off", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zpop", "r_pop", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zpop", "r_pop2", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zpop", "r_sclear", 1, 0xffffffffu, 0xff000000u, 1, 0},
    {"zpop", "r_after", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx", "v_depth", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx", "v_draw32", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx", "v_read32", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx", "v_copy32", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx", "v_rgba", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx", "v_draw", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx", "v_read", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx", "v_copy", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx", "v_after", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_draw", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_draw", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_draw", "w_after", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_copy", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_copy", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_copy", "w_after", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_bitmap", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_bitmap", "w_op", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_bitmap", "w_after", 1, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    /* round 7: zpx_none is the control (nothing between the depth mask changes keeps the low bits);
     * glReadPixels validates whatever it reads; so do glRasterPos and glWindowPos2iARB; a raster
     * position in GL_SELECT validates and leaves the derive pending. */
    {"zpx_none", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_none", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_none", "w_after", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_read", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_read", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_read", "w_after", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_readz", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_readz", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_readz", "w_after", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_readc", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_readc", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_readc", "w_after", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_rpos", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_rpos", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_rpos", "w_after", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_wpos", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_wpos", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_wpos", "w_after", 1, 0xff000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_rpos_sel", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_rpos_sel", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_rpos_sel", "w_after", 1, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    /* round 8: a raster position in GL_FEEDBACK acts as in GL_SELECT; the feedback round trip
     * alone (zpx_fb_none) does not */
    {"zpx_rpos_fb", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_rpos_fb", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_rpos_fb", "w_after", 1, 0x0f000000u, ZS_NOCLEAR, 0, 0},
    {"zpx_fb_none", "w_first", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
    {"zpx_fb_none", "w_op", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zpx_fb_none", "w_after", 1, 0x0fffffffu, ZS_NOCLEAR, 0, 0},
};
static const char *const zs_scenes[] = {"zso_ds", "zso_sd", "zso_mask", "zso_nodraw", "zso_clr", "zso_clr0",
                                        "zso_clrmask", "zso_trig", "zsel", "zstop", "zpop", "zpx", "zpx_draw",
                                        "zpx_copy", "zpx_bitmap", "zpx_none", "zpx_read", "zpx_readz", "zpx_readc",
                                        "zpx_rpos", "zpx_wpos", "zpx_rpos_sel", "zpx_rpos_fb", "zpx_fb_none"};
/* zstop: 32-bit depth words planted before the stencil clear to 0 (row 0), and the same words with
 * bits 26-31 set (the second row). */
static const uint32_t zs_planted[4] = {0x02000000u, 0x01f80000u, 0x00000000u, 0x01fc0000u};

/* Round 6, zpx: the values sisgl.dll's CPU pixel path stores (both classes alike), logged by the
 * scene through ZS_PLOG. Destination words are planted as 0x5C123456 and source words as
 * (0x30 + i) << 24 | 0x00ABCDEF before each operation; the stencil write mask is 0x0F. */
struct zs_pix { const char *scene, *tag; int i; uint32_t value; };
static const struct zs_pix zs_pix_expect[] = {
    {"zpx", "draw32", 0, 0x51123456u}, {"zpx", "draw32", 1, 0x52123456u}, {"zpx", "draw32", 2, 0x53123456u}, {"zpx", "draw32", 3, 0x54123456u},
    {"zpx", "read32", 0, 0x00000030u}, {"zpx", "read32", 1, 0x00000031u}, {"zpx", "read32", 2, 0x00000032u}, {"zpx", "read32", 3, 0x00000033u},
    {"zpx", "copy32", 0, 0x50123456u}, {"zpx", "copy32", 1, 0x51123456u}, {"zpx", "copy32", 2, 0x52123456u}, {"zpx", "copy32", 3, 0x53123456u},
    {"zpx", "rgba", 0, 0x5a123456u}, {"zpx", "rgba", 1, 0x5a123456u}, {"zpx", "rgba", 2, 0x5a123456u}, {"zpx", "rgba", 3, 0x5a123456u},
    {"zpx", "draw", 0, 0x51123456u}, {"zpx", "draw", 1, 0x52123456u}, {"zpx", "draw", 2, 0x53123456u}, {"zpx", "draw", 3, 0x54123456u},
    {"zpx", "read", 0, 0x00000030u}, {"zpx", "read", 1, 0x00000031u}, {"zpx", "read", 2, 0x00000032u}, {"zpx", "read", 3, 0x00000033u},
    {"zpx", "copy", 0, 0x50123456u}, {"zpx", "copy", 1, 0x51123456u}, {"zpx", "copy", 2, 0x52123456u}, {"zpx", "copy", 3, 0x53123456u},
};
static const unsigned char zs_sidx[4] = {0x11, 0x22, 0x33, 0x44};
static const unsigned char zs_rgba[16] = {0xff, 0, 0, 0xff, 0, 0xff, 0, 0xff, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

/* The raster position a quarter pixel into window pixel (x, y) in the default projection (Mesa
 * rounds the raster position, sisgl.dll truncates it). */
static void zs_rpos(ZS_TABLE, int x, int y)
{
    (void)tbl;
    glRasterPos2f(2.0f * ((float)x + 0.25f) / (float)ZS_W - 1.0f, 2.0f * ((float)y + 0.25f) / (float)ZS_H - 1.0f);
}
static void zs_plant(int x, int y, int source)
{
    for (int i = 0; i < 4; i++) *ZS_PIX(x + i % 2, y + i / 2) = source ? (uint32_t)(0x30 + i) << 24 | 0x00abcdefu : 0x5c123456u;
}
static void zs_plog(const char *scene, const char *tag, int x, int y)
{
    for (int i = 0; i < 4; i++) ZS_PLOG(scene, tag, i, *ZS_PIX(x + i % 2, y + i / 2));
}
/* Round 6: a pixel operation's effect on the 0x8B0C shadow. Stencil on with write mask 0x0F, one
 * draw (shadow 0x0FFFFFFF), then the operation with depth writes off: if it validates, the shadow
 * becomes 0xFF000000 (stencil on, depth not written). w_after draws with depth writes on. Round 7:
 * the raster position is set before the depth mask is turned off, because glRasterPos validates as
 * well (zpx_rpos; round 6 set it after and its zpx_draw/zpx_copy rows did not isolate the
 * operation); ops 3-5 are glReadPixels, 6 nothing (the control), 7 a raster position alone, 8
 * glWindowPos2iARB alone, 9 a raster position in GL_SELECT; round 8: 10 a raster position in
 * GL_FEEDBACK, 11 the feedback round trip alone (the control). */
static void zs_pixel_shadow(ZS_TABLE, int op)
{
    static unsigned selbuf[64];
    static float fbbuf[64];
    static unsigned char bits[8] = {0xa0, 0x50, 0xa0, 0x50, 0xa0, 0x50, 0xa0, 0x50};
    static unsigned rb[4];
    glDepthFunc(0x0207); glEnable(0x0B71); glEnable(0x0B90); glStencilFunc(0x0207, 0x5A, 0xFF);
    glStencilOp(0x1E01, 0x1E01, 0x1E01); glStencilMask(0x0F); glPixelStorei(0x0CF5, 1);
    mark("w_first"); tri(tbl, 0, 0, 0); glFinish();
    zs_plant(8, 8, 0); zs_plant(0, 0, 1);
    zs_rpos(tbl, 8, 8); glDepthMask(0);
    mark("w_op");
    if (op == 0) glDrawPixels(2, 2, 0x1901, 0x1401, zs_sidx);
    else if (op == 1) glCopyPixels(0, 0, 2, 2, 0x1802);
    else if (op == 2) glBitmap(4, 2, 0, 0, 0, 0, bits);
    /* Round 7: glReadPixels of stencil, depth and colour; op 6 calls nothing (the control: the
     * glDepthMask toggle alone does not validate). */
    else if (op == 7) zs_rpos(tbl, 8, 8);
    else if (op == 8) ZS_WINDOWPOS2I(8, 8);
    else if (op == 9) { glSelectBuffer(64, selbuf); glRenderMode(0x1C02); zs_rpos(tbl, 8, 8); glRenderMode(0x1C00); }
    /* Round 8: a raster position in GL_FEEDBACK; op 11 the same round trip without it (the control). */
    else if (op == 10) { glFeedbackBuffer(64, 0x0600, fbbuf); glRenderMode(0x1C01); zs_rpos(tbl, 8, 8); glRenderMode(0x1C00); }
    else if (op == 11) { glFeedbackBuffer(64, 0x0600, fbbuf); glRenderMode(0x1C01); glRenderMode(0x1C00); }
    else if (op != 6) glReadPixels(0, 0, 2, 2, op == 3 ? 0x1901 : op == 4 ? 0x1902 : 0x1908, op == 4 ? 0x1405 : 0x1401, rb);
    glFinish();
    glDepthMask(1);
    mark("w_after"); tri(tbl, 0, 0, 0); glFinish();
}

static int zs_orders(ZS_TABLE, const char *scene)
{
    if (!strcmp(scene, "zso_ds")) {
        glDepthFunc(0x0207); glEnable(0x0B71); glEnable(0x0B90); glStencilFunc(0x0207, 1, 0xFF);
        mark("a_ds"); tri(tbl, 0, 0, 0); glFinish();
        mark("a_dmask0"); glDepthMask(0); tri(tbl, 0, 0, 0); glFinish();
        mark("a_dmask1"); glDepthMask(1); tri(tbl, 0, 0, 0); glFinish();
        mark("a_smask"); glStencilMask(0x0F); tri(tbl, 0, 0, 0); glFinish();
        mark("a_soff"); glDisable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zso_sd")) {
        glDepthFunc(0x0207); glEnable(0x0B90); glStencilFunc(0x0207, 1, 0xFF);
        mark("b_s"); tri(tbl, 0, 0, 0); glFinish();
        mark("b_d"); glEnable(0x0B71); tri(tbl, 0, 0, 0); glFinish();
        mark("b_smask"); glStencilMask(0x0F); tri(tbl, 0, 0, 0); glFinish();
        mark("b_soff"); glDisable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        mark("b_doff_son"); glDisable(0x0B71); glEnable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zso_mask")) {
        glDepthFunc(0x0207); glStencilFunc(0x0207, 1, 0xFF);
        mark("c_mask_off"); glStencilMask(0x0F); tri(tbl, 0, 0, 0); glFinish();
        mark("c_son"); glEnable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        mark("c_mask33"); glStencilMask(0x33); tri(tbl, 0, 0, 0); glFinish();
        mark("c_don"); glEnable(0x0B71); tri(tbl, 0, 0, 0); glFinish();
        mark("c_dfunc"); glDepthFunc(0x0203); tri(tbl, 0, 0, 0); glFinish();
        mark("c_maskff"); glStencilMask(0xFF); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zso_nodraw")) {
        glDepthFunc(0x0207); glStencilFunc(0x0207, 1, 0xFF);
        glEnable(0x0B90); glDisable(0x0B90); glEnable(0x0B71);
        mark("d_toggle"); tri(tbl, 0, 0, 0); glFinish();
        glDisable(0x0B71); glEnable(0x0B90);
        mark("d_colorclear"); glClear(0x4000); glFinish();
        glDisable(0x0B90); glEnable(0x0B71);
        mark("d_after"); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zso_clr")) {
        /* The 3D clears once the low bits are zero (stencil enabled without depth writes, drawn). */
        glDepthFunc(0x0207); glEnable(0x0B90); glStencilFunc(0x0207, 1, 0xFF);
        mark("e_s"); tri(tbl, 0, 0, 0); glFinish();
        glEnable(0x0B71);
        mark("e_zs"); glClearDepth(0.5); glClearStencil(3); glClear(0x500); glFinish();
        mark("e_z"); glClear(0x100); glFinish();
        mark("e_st"); glClear(0x400); glFinish();
        mark("e_zs_mask"); glStencilMask(0x0F); glClear(0x500); glFinish();
        mark("e_z_mask"); glClear(0x100); glFinish();
        mark("e_draw"); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zso_clr0")) {
        /* The same clears in a context whose low bits are intact. */
        glDepthFunc(0x0207); glEnable(0x0B71); glEnable(0x0B90); glStencilFunc(0x0207, 1, 0xFF);
        mark("f_zs"); glClearDepth(0.5); glClearStencil(3); glClear(0x500); glFinish();
        mark("f_z"); glClear(0x100); glFinish();
        mark("f_st"); glClear(0x400); glFinish();
        mark("f_zs_mask"); glStencilMask(0x0F); glClear(0x500); glFinish();
        mark("f_z_mask"); glClear(0x100); glFinish();
        mark("f_draw"); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zso_clrmask")) {
        /* The 3D clears while the shadow's top byte (0xFF, forced) differs from the GL write mask. */
        glDepthFunc(0x0207); glStencilFunc(0x0207, 1, 0xFF); glStencilMask(0x33); glEnable(0x0B90);
        mark("h_s"); tri(tbl, 0, 0, 0); glFinish();
        glEnable(0x0B71);
        mark("h_zs_draw"); tri(tbl, 0, 0, 0); glFinish();
        mark("h_st0"); glClear(0x400); glFinish();
        mark("h_zs0"); glClear(0x500); glFinish();
        mark("h_st"); glClearStencil(3); glClear(0x400); glFinish();
        mark("h_zs"); glClear(0x500); glFinish();
        mark("h_z"); glClear(0x100); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zsel")) {
        /* The first-stencil-use calls made in GL_SELECT mode (the switch at 0x69077BB4 requires
         * GL_RENDER): what a later stencil clear and a stencil draw in GL_RENDER do. */
        static unsigned selbuf[64];
        glEnable(0x0B71); glDepthFunc(0x0207);
        mark("q_depth"); tri(tbl, 0, 0, 0); glFinish();
        glSelectBuffer(64, selbuf); glRenderMode(0x1C02); glClearStencil(5); glRenderMode(0x1C00);
        mark("q_sclear"); glClear(0x400); glFinish();
        mark("q_zsclear"); glClear(0x500); glFinish();
        glRenderMode(0x1C02); glEnable(0x0B90); glRenderMode(0x1C00);
        mark("q_sdraw"); glStencilFunc(0x0207, 1, 0xFF); tri(tbl, 0, 0, 0); glFinish();
        mark("q_sclear2"); glClear(0x400); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zpop")) {
        /* Round 6: glPopAttrib re-enabling a stencil test first enabled in GL_SELECT does not
         * switch the layout (Mesa's glPopAttrib does not go through glEnable either); a non-zero
         * glClearStencil in GL_RENDER then does. */
        static unsigned selbuf[64];
        glEnable(0x0B71); glDepthFunc(0x0207); glStencilFunc(0x0207, 1, 0xFF);
        mark("r_depth"); tri(tbl, 0, 0, 0); glFinish();
        glSelectBuffer(64, selbuf); glRenderMode(0x1C02); glEnable(0x0B90); glRenderMode(0x1C00);
        mark("r_sel"); tri(tbl, 0, 0, 0); glFinish();
        glPushAttrib(0x2000); glDisable(0x0B90);
        mark("r_off"); tri(tbl, 0, 0, 0); glFinish();
        glPopAttrib();
        mark("r_pop"); tri(tbl, 0, 0, 0); glFinish();
        glPushAttrib(0x400); glDisable(0x0B90); glPopAttrib();
        mark("r_pop2"); tri(tbl, 0, 0, 0); glFinish();
        mark("r_sclear"); glClearStencil(3); glClear(0x400); glFinish();
        mark("r_after"); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zpx")) {
        /* Round 6: what the pixel operations store as stencil, before the switch (32-bit layout)
         * and after it. */
        static unsigned rb[4];
        glEnable(0x0B71); glDepthFunc(0x0207); glPixelStorei(0x0CF5, 1);
        mark("v_depth"); tri(tbl, 0, 0, 0); glFinish();
        glStencilMask(0x0F);
        zs_plant(8, 8, 0); zs_plant(0, 0, 1);
        mark("v_draw32"); zs_rpos(tbl, 8, 8); glDrawPixels(2, 2, 0x1901, 0x1401, zs_sidx); glFinish();
        zs_plog("zpx", "draw32", 8, 8);
        mark("v_read32"); glReadPixels(0, 0, 2, 2, 0x1901, 0x1405, rb); glFinish();
        for (int i = 0; i < 4; i++) ZS_PLOG("zpx", "read32", i, rb[i]);
        zs_plant(12, 8, 0);
        mark("v_copy32"); zs_rpos(tbl, 12, 8); glCopyPixels(0, 0, 2, 2, 0x1802); glFinish();
        zs_plog("zpx", "copy32", 12, 8);
        glEnable(0x0B90); glStencilFunc(0x0207, 0x5A, 0xFF); glStencilOp(0x1E01, 0x1E01, 0x1E01); glDepthMask(0);
        zs_plant(16, 8, 0); zs_plant(20, 8, 0); zs_plant(24, 8, 0); zs_plant(0, 0, 1);
        mark("v_rgba"); zs_rpos(tbl, 16, 8); glDrawPixels(2, 2, 0x1908, 0x1401, zs_rgba); glFinish();
        zs_plog("zpx", "rgba", 16, 8);
        mark("v_draw"); zs_rpos(tbl, 20, 8); glDrawPixels(2, 2, 0x1901, 0x1401, zs_sidx); glFinish();
        zs_plog("zpx", "draw", 20, 8);
        mark("v_read"); glReadPixels(0, 0, 2, 2, 0x1901, 0x1405, rb); glFinish();
        for (int i = 0; i < 4; i++) ZS_PLOG("zpx", "read", i, rb[i]);
        mark("v_copy"); zs_rpos(tbl, 24, 8); glCopyPixels(0, 0, 2, 2, 0x1802); glFinish();
        zs_plog("zpx", "copy", 24, 8);
        glDepthMask(1);
        mark("v_after"); tri(tbl, 0, 0, 0); glFinish();
        return 1;
    }
    if (!strcmp(scene, "zpx_draw")) { zs_pixel_shadow(tbl, 0); return 1; }
    if (!strcmp(scene, "zpx_copy")) { zs_pixel_shadow(tbl, 1); return 1; }
    if (!strcmp(scene, "zpx_bitmap")) { zs_pixel_shadow(tbl, 2); return 1; }
    if (!strcmp(scene, "zpx_read")) { zs_pixel_shadow(tbl, 3); return 1; }
    if (!strcmp(scene, "zpx_readz")) { zs_pixel_shadow(tbl, 4); return 1; }
    if (!strcmp(scene, "zpx_readc")) { zs_pixel_shadow(tbl, 5); return 1; }
    if (!strcmp(scene, "zpx_none")) { zs_pixel_shadow(tbl, 6); return 1; }
    if (!strcmp(scene, "zpx_rpos")) { zs_pixel_shadow(tbl, 7); return 1; }
    if (!strcmp(scene, "zpx_wpos")) { zs_pixel_shadow(tbl, 8); return 1; }
    if (!strcmp(scene, "zpx_rpos_sel")) { zs_pixel_shadow(tbl, 9); return 1; }
    if (!strcmp(scene, "zpx_rpos_fb")) { zs_pixel_shadow(tbl, 10); return 1; }
    if (!strcmp(scene, "zpx_fb_none")) { zs_pixel_shadow(tbl, 11); return 1; }
    if (!strcmp(scene, "zso_trig")) {
        /* Which calls re-derive the top byte (stencil write mask): the shadow is first forced to
         * 0xFF000000 (stencil on, depth mask off) with the GL write mask at 0x0F, depth writes are
         * re-enabled, then one stencil call per step. */
#define ZSO_RESET() do { glDepthMask(0); tri(tbl, 0, 0, 0); glFinish(); glDepthMask(1); } while (0)
        glDepthFunc(0x0207); glEnable(0x0B71); glEnable(0x0B90); glStencilFunc(0x0207, 1, 0xFF);
        glStencilMask(0x0F);
        mark("g_first"); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_dmask1"); tri(tbl, 0, 0, 0); glFinish();
        mark("g_soff"); glDisable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        glEnable(0x0B90); ZSO_RESET(); mark("g_son"); glDisable(0x0B90); glEnable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_func"); glStencilFunc(0x0202, 1, 0xFF); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_op"); glStencilOp(0x1E00, 0x1E00, 0x1E01); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_clearval"); glClearStencil(1); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_same_mask"); glStencilMask(0x0F); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_sclear"); glClear(0x400); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_den"); glDisable(0x0B71); glEnable(0x0B71); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_same_func"); glStencilFunc(0x0202, 1, 0xFF); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_same_enable"); glEnable(0x0B90); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_popcolour"); glPushAttrib(0x4000); glPopAttrib(); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_pushstencil"); glPushAttrib(0x400); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_popstencil"); glPopAttrib(); tri(tbl, 0, 0, 0); glFinish();
        ZSO_RESET(); mark("g_popdepth"); glPushAttrib(0x100); glPopAttrib(); tri(tbl, 0, 0, 0); glFinish();
        glDisable(0x0B90); mark("g_off_mask33"); glStencilMask(0x33); tri(tbl, 0, 0, 0); glFinish();
#undef ZSO_RESET
        return 1;
    }
    if (!strcmp(scene, "zstop")) {
        /* Round 5: the stencil clear to 0 before the switch emits nothing; the ICD relies on bits
         * 26-31 of the 32-bit depth words being zero, so that the shift at the switch yields
         * stencil 0. Words planted with zero and with non-zero top bits, logged around it. */
        glEnable(0x0B71); glDepthFunc(0x0207);
        mark("p_depth"); tri(tbl, 0, 0, 0); glFinish();
        for (int i = 0; i < 4; i++) { *ZS_WORD(0, i) = zs_planted[i]; *ZS_WORD(1, i) = zs_planted[i] | 0xfc000000u; }
        for (int i = 0; i < 4; i++) ZS_LOG("before", i);
        mark("p_cs0"); glClearStencil(0); glClear(0x400); glFinish();
        for (int i = 0; i < 4; i++) ZS_LOG("cleared", i);
        mark("p_sten_on"); glEnable(0x0B90); glStencilFunc(0x0202, 0, 0xFF); tri(tbl, 0, 0, 0); glFinish();
        for (int i = 0; i < 4; i++) ZS_LOG("switched", i);
        return 1;
    }
    return 0;
}
