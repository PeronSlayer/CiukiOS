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
 * row for k = 1, both outside the triangle) and ZS_LOG(when, i). GL constants are written as numbers
 * because the harness has no GL headers. CiukiOS-written; it contains no vendor code or data.
 *
 * zs_expect: what sisgl.dll emits in each mark (both classes 0x400 and 0x800 alike), as parsed by
 * zs_summary in test_sis315_vendor.py and by the Mesa test: packets is the number of 2D and 3D
 * packets; state the last 0x8B0C before the first 3D packet or 3D clear block; clear the 0x8B0C the
 * first 3D clear block writes itself; bit11 is 0x8B04 bit 11 in that block. ZS_VENDOR_ONLY rows are
 * the vendor's words that CiukiOS does not send (the verifier refuses them; the report says why). */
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
    {"zsel", "q_sdraw", 1, 0xffffffffu, ZS_NOCLEAR, 0, ZS_VENDOR_ONLY},
    {"zsel", "q_sclear2", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zstop", "p_depth", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
    {"zstop", "p_cs0", 0, ZS_NONE, ZS_NOCLEAR, 0, 0},
    {"zstop", "p_sten_on", 1, 0xffffffffu, ZS_NOCLEAR, 0, 0},
};
static const char *const zs_scenes[] = {"zso_ds", "zso_sd", "zso_mask", "zso_nodraw", "zso_clr", "zso_clr0",
                                        "zso_clrmask", "zso_trig", "zsel", "zstop"};
/* zstop: 32-bit depth words planted before the stencil clear to 0 (row 0), and the same words with
 * bits 26-31 set (the second row). */
static const uint32_t zs_planted[4] = {0x02000000u, 0x01f80000u, 0x00000000u, 0x01fc0000u};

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
