/* SPDX-License-Identifier: MIT
 * fx-sis315 round 12: the vendor extensions Mesa 6.5.3 lacks (lead decision R11-1). One shared
 * scene, included by lit_scenes.inc and run by the vendor-ICD harness and by the CiukiOS renderer
 * inside Mesa 6.5.3. The includer also provides LIT_PROC(name), the extension entry point of that
 * name (the harness: DrvGetProcAddress; the Mesa test: sis315_render_proc).
 *
 * zsgis: GL_SGIS_multitexture as sisgl.dll implements it (docs/design/sis315-3d-commands.md 9.1).
 * Two textured units; each mark draws one triangle whose texture coordinates come through one SGIS
 * call, so the digest's vertex words show which unit received them: glTexCoord after
 * glSelectTextureSGIS or glSelectTextureCoordSetSGIS (unit 0 in both), glMultiTexCoord2fSGIS and its
 * glMTexCoord2fSGIS alias with TEXTURE1_SGIS (0x835F), with the ARB token (ignored, an error) and
 * with TEXTURE0_SGIS; glSelectTextureSGIS choosing the unit glDisable acts on; the vertex-array
 * pointer of glMultiTexCoordPointerSGIS (not drawn). The errors are the ones the vendor harness
 * read with glGetError (zsgis3 of the round-12 investigation); the Mesa test checks them.
 * CiukiOS-written; it contains no vendor code or data. */

/* sisgl.dll's GL_EXTENSIONS, both classes [C:zext, the vendor harness log]; its WGL_* names are
 * the WGL front-end's (opengl32). The Mesa test checks that CiukiOS advertises every one but
 * GL_EXT_swap_control (the SiS 315 swap has no interval: report item R12-6). */
static const char *const sgis_vendor_extensions[] = {
    "GL_ARB_depth_texture",
    "GL_ARB_multisample",
    "GL_ARB_multitexture",
    "GL_ARB_point_parameters",
    "GL_ARB_shadow",
    "GL_ARB_texture_border_clamp",
    "GL_ARB_texture_compression",
    "GL_ARB_texture_cube_map",
    "GL_ARB_texture_env_add",
    "GL_ARB_texture_env_combine",
    "GL_ARB_texture_env_crossbar",
    "GL_ARB_texture_env_dot3",
    "GL_ARB_texture_mirrored_repeat",
    "GL_ARB_transpose_matrix",
    "GL_ARB_vertex_program",
    "GL_ARB_window_pos",
    "GL_EXT_abgr",
    "GL_EXT_bgra",
    "GL_EXT_blend_color",
    "GL_EXT_blend_minmax",
    "GL_EXT_blend_subtract",
    "GL_EXT_compiled_vertex_array",
    "GL_EXT_draw_range_elements",
    "GL_EXT_fog_coord",
    "GL_EXT_multi_draw_arrays",
    "GL_EXT_packed_pixels",
    "GL_EXT_polygon_offset",
    "GL_EXT_rescale_normal",
    "GL_EXT_secondary_color",
    "GL_EXT_separate_specular_color",
    "GL_EXT_shadow_funcs",
    "GL_EXT_stencil_wrap",
    "GL_EXT_swap_control",
    "GL_EXT_texture3D",
    "GL_EXT_texture_edge_clamp",
    "GL_EXT_texture_env_add",
    "GL_EXT_texture_env_combine",
    "GL_EXT_texture_env_dot3",
    "GL_EXT_texture_lod_bias",
    "GL_EXT_texture_object",
    "GL_EXT_vertex_array",
    "GL_KTX_buffer_region",
    "GL_NV_blend_square",
    "GL_SGIS_multitexture",
    "GL_SGIS_texture_edge_clamp",
    "GL_SGIS_texture_lod",
    "GL_SGIX_depth_texture",
    "GL_SGIX_shadow",
    "GL_SUN_multi_draw_arrays",
    "GL_WIN_swap_hint",
    "WGL_ARB_extensions_string",
    "WGL_ARB_pbuffer",
    "WGL_ARB_pixel_format",
    "WGL_ARB_render_texture",
    "WGL_EXT_extensions_string",
    "WGL_EXT_pixel_format",
    "WGL_EXT_swap_control",
};
typedef void (LIT_CALL *sgis_i)(GLenum);
typedef void (LIT_CALL *sgis_iff)(GLenum, GLfloat, GLfloat);
typedef void (LIT_CALL *sgis_ptr)(GLenum, GLint, GLenum, GLsizei, const void *);
static const float sgis_tc[3][2] = {{0.125f, 0.25f}, {0.375f, 0.5f}, {0.625f, 0.75f}};
static const float sgis_pos[3][3] = {{-0.5f, -0.5f, 0.0f}, {0.5f, -0.5f, 0.0f}, {0.0f, 0.5f, 0.0f}};
static void sgis_tri(LIT_TABLE, unsigned k)
{
    sgis_iff mtc = (sgis_iff)LIT_PROC("glMultiTexCoord2fSGIS"), mtc2 = (sgis_iff)LIT_PROC("glMTexCoord2fSGIS");
    (void)tbl;
    glBegin(4);
    for (int i = 0; i < 3; i++) {
        glColor4f(0.5f, 0.25f, 0.75f, 1.0f);
        switch (k) {
        case 0: case 1: case 6: case 7: glTexCoord2f(sgis_tc[i][0], sgis_tc[i][1]); break;
        case 2: mtc(0x835F, sgis_tc[i][0], sgis_tc[i][1]); break;
        case 3: mtc2(0x835F, sgis_tc[i][0], sgis_tc[i][1]); break;
        case 4: mtc(0x84C1, sgis_tc[i][0], sgis_tc[i][1]); break;   /* the ARB token: ignored */
        case 5: mtc(0x835E, sgis_tc[i][0], sgis_tc[i][1]); break;
        }
        glVertex3f(sgis_pos[i][0], sgis_pos[i][1], sgis_pos[i][2]);
    }
    glEnd();
    if (k == 4) LIT_EXPECT_ERROR(0x0500);
}
static int run_sgis(LIT_TABLE, const char *scene)
{
    static uint32_t texels[16];
    static unsigned tex[2];
    sgis_i sel, selc;
    sgis_iff mtc;
    sgis_ptr mtp;
    char name[16];
    if (strcmp(scene, "zsgis")) return 0;
    sel = (sgis_i)LIT_PROC("glSelectTextureSGIS");
    selc = (sgis_i)LIT_PROC("glSelectTextureCoordSetSGIS");
    mtc = (sgis_iff)LIT_PROC("glMultiTexCoord2fSGIS");
    mtp = (sgis_ptr)LIT_PROC("glMultiTexCoordPointerSGIS");
    for (int i = 0; i < 16; i++) texels[i] = 0xFF000000u | (uint32_t)i * 0x00101010u;
    glGenTextures(2, tex);
    for (int u = 0; u < 2; u++) {
        LIT_ACT(0x84C0 + u); glBindTexture(0x0DE1, tex[u]);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 4, 4, 4, 0, 0x1908, 0x1401, texels); glEnable(0x0DE1);
    }
    LIT_ACT(0x84C0);
    sgis_tri(tbl, 5); glFinish();   /* the textures in place */
    for (unsigned k = 0; k < 8; k++) {
        sel(0x835E); selc(0x835E);
        if (k == 0) sel(0x835F);
        if (k == 1) selc(0x835F);
        if (k == 6) { sel(0x835F); glDisable(0x0DE1); sel(0x835E); }   /* unit 1 off through SGIS */
        if (k == 7) {
            static const float tc2[3][2] = {{0.875f, 0.125f}, {0.875f, 0.25f}, {0.875f, 0.375f}};
            mtp(0x835F, 2, 0x1406, 0, tc2);   /* no effect on either unit */
        }
        snprintf(name, sizeof name, "g%u", k);
        mark(name); sgis_tri(tbl, k); glFinish();
        if (k == 6) { sel(0x835F); glEnable(0x0DE1); sel(0x835E); }
        glTexCoord2f(0.0f, 0.0f); mtc(0x835F, 0.0f, 0.0f);
    }
    /* the errors */
    sel(0x8360); LIT_EXPECT_ERROR(0x0502);   /* a third unit: GL_INVALID_OPERATION */
    sel(0x83C7); LIT_EXPECT_ERROR(0x0500);   /* the registry's token: GL_INVALID_ENUM */
    sel(0x84C1); LIT_EXPECT_ERROR(0x0500);
    selc(0x8360); LIT_EXPECT_ERROR(0x0502);
    mtc(0x8360, 0.0f, 0.0f); LIT_EXPECT_ERROR(0x0500);
    mtp(0x8360, 2, 0x1406, 0, sgis_tc); LIT_EXPECT_ERROR(0);
    mtp(0x835F, 5, 0x1406, 0, sgis_tc); LIT_EXPECT_ERROR(0x0501);
    glBegin(4); sel(0x835F); glEnd(); LIT_EXPECT_ERROR(0x0502);
    for (int u = 1; u >= 0; u--) { LIT_ACT(0x84C0 + u); glDisable(0x0DE1); }
    return 1;
}
