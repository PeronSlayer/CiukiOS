/* Pure Wine FFP checks for limits not represented by the two-TMU fixtures.
 * These call the production helper and perform no GL or transport operations.
 * SPDX-License-Identifier: MIT */
static void legacy_texenv_checks(void) {
    struct wined3d_adapter_gl adapter={0};
    struct wined3d_gl_info *info=&adapter.gl_info;
    struct fragment_caps caps;
    info->limits.ffp_textures=1;
    assert(wined3d_ffp_legacy_texenv(info));
    ffp_fragment_pipeline.get_caps(&adapter.a,&caps);
    assert(caps.max_blend_stages==1 && caps.max_textures==1 && caps.TextureOpCaps==0x100f);
    info->supported[ARB_TEXTURE_ENV_ADD]=TRUE;
    ffp_fragment_pipeline.get_caps(&adapter.a,&caps);
    assert(caps.TextureOpCaps==0x104f);
    DWORD tss[WINED3D_HIGHEST_TEXTURE_STATE+1]={0};
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_MODULATE;
    tss[WINED3D_TSS_ALPHA_OP]=WINED3D_TOP_MODULATE;
    tss[WINED3D_TSS_COLOR_ARG1]=tss[WINED3D_TSS_ALPHA_ARG1]=WINED3DTA_TEXTURE;
    tss[WINED3D_TSS_COLOR_ARG2]=tss[WINED3D_TSS_ALPHA_ARG2]=WINED3DTA_CURRENT;
    tss[WINED3D_TSS_RESULT_ARG]=WINED3DTA_CURRENT;
    struct wined3d_format rgb={.red_size=8,.green_size=8,.blue_size=8};
    struct wined3d_texture texture={0};texture.resource.format=&rgb;
    GLenum mode;
    assert(wined3d_ffp_legacy_texenv_mode(info,tss,&texture,1,FALSE,FALSE,&mode)==WINED3DERR_TOOMANYOPERATIONS);
    assert(wined3d_ffp_legacy_texenv_mode(info,tss,&texture,0,FALSE,FALSE,&mode)==S_OK && mode==GL_MODULATE);
    tss[WINED3D_TSS_ALPHA_OP]=WINED3D_TOP_SELECT_ARG2;
    assert(wined3d_ffp_legacy_texenv_mode(info,tss,&texture,0,FALSE,FALSE,&mode)==S_OK && mode==GL_MODULATE);
    texture.async.color_key_flags=WINED3D_CKEY_SRC_BLT;
    assert(wined3d_ffp_legacy_texenv_mode(info,tss,&texture,0,TRUE,FALSE,&mode)==WINED3DERR_UNSUPPORTEDALPHAOPERATION);
    assert(wined3d_ffp_legacy_texenv_mode(info,tss,&texture,0,TRUE,TRUE,&mode)==S_OK && mode==GL_MODULATE);
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_SELECT_ARG1;
    assert(wined3d_ffp_legacy_texenv_mode(info,tss,&texture,0,TRUE,FALSE,&mode)==S_OK && mode==GL_REPLACE);
    assert(wined3d_ffp_legacy_texenv_mode(info,tss,&texture,0,TRUE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDALPHAOPERATION);
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_DISABLE;
    tss[WINED3D_TSS_ALPHA_OP]=WINED3D_TOP_DOTPRODUCT3;
    assert(wined3d_ffp_legacy_texenv_mode(info,tss,&texture,1,FALSE,FALSE,&mode)==S_OK && mode==0);
    info->supported[EXT_TEXTURE_ENV_COMBINE]=TRUE;
    assert(!wined3d_ffp_legacy_texenv(info));
    puts("PASS one-TMU caps, disabled stages and original color-key alpha equations");
}
