/* Pure Wine FFP checks for limits not represented by the two-TMU fixtures.
 * These call the production helper and perform no GL or transport operations.
 * SPDX-License-Identifier: MIT */
/* fx-gtatexenv: the environment the draw applies (wined3d_ffp_legacy_texenv_draw).
 * ValidateDevice is unchanged; a rejected pair keeps its texture whenever an
 * equation reads it (upstream's usage rule, context_gl.c
 * context_update_fixed_function_usage_map, except that an equation whose
 * operation is DISABLE reads nothing: upstream marks such a stage used
 * through its default ALPHAARG1 = TEXTURE), with the legacy environment
 * nearest the colour equation. */
static int legacy_reads(DWORD op,DWORD a1,DWORD a2,DWORD a0) {
    a1&=WINED3DTA_SELECTMASK;a2&=WINED3DTA_SELECTMASK;a0&=WINED3DTA_SELECTMASK;
    return op!=WINED3D_TOP_DISABLE && ((a1==WINED3DTA_TEXTURE && op!=WINED3D_TOP_SELECT_ARG2)
        || (a2==WINED3DTA_TEXTURE && op!=WINED3D_TOP_SELECT_ARG1)
        || (a0==WINED3DTA_TEXTURE && (op==WINED3D_TOP_MULTIPLY_ADD || op==WINED3D_TOP_LERP)));
}
static HRESULT legacy_draw(const struct wined3d_gl_info *info,const DWORD *tss,const struct wined3d_texture *texture,
        unsigned stage,BOOL key,BOOL blend,GLenum *mode) {
    GLenum validated=0xdead;
    HRESULT hr=wined3d_ffp_legacy_texenv_draw(info,tss,texture,stage,key,blend,FALSE,mode);
    /* ValidateDevice's answer and environment are the draw's for an accepted pair */
    assert(wined3d_ffp_legacy_texenv_mode(info,tss,texture,stage,key,blend,&validated)==hr);
    assert(FAILED(hr) || validated==*mode);
    return hr;
}
static void legacy_draw_checks(void) {
    struct wined3d_adapter_gl adapter={0};
    struct wined3d_gl_info *info=&adapter.gl_info;
    info->limits.ffp_textures=2;
    struct wined3d_format rgb={.red_size=8,.green_size=8,.blue_size=8};
    struct wined3d_format rgba={.red_size=8,.green_size=8,.blue_size=8,.alpha_size=8};
    struct wined3d_format alpha8={.alpha_size=8};
    struct wined3d_texture t_rgb={0},t_rgba={0},t_alpha={0};
    t_rgb.resource.format=&rgb;t_rgba.resource.format=&rgba;t_alpha.resource.format=&alpha8;
    DWORD tss[WINED3D_HIGHEST_TEXTURE_STATE+1]={0};
    GLenum mode;
    tss[WINED3D_TSS_RESULT_ARG]=WINED3DTA_CURRENT;
    /* Trial upd14m boot 206: color=4:2:0 alpha=2:2:0 on an alpha texture,
     * blending and alpha test: rejected, drawn GL_MODULATE (was: disabled). */
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_MODULATE;
    tss[WINED3D_TSS_COLOR_ARG1]=WINED3DTA_TEXTURE;tss[WINED3D_TSS_COLOR_ARG2]=WINED3DTA_DIFFUSE;
    tss[WINED3D_TSS_ALPHA_OP]=WINED3D_TOP_SELECT_ARG1;
    tss[WINED3D_TSS_ALPHA_ARG1]=WINED3DTA_TEXTURE;tss[WINED3D_TSS_ALPHA_ARG2]=WINED3DTA_DIFFUSE;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDALPHAOPERATION && mode==GL_MODULATE);
    assert(legacy_draw(info,tss,&t_rgb,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDALPHAOPERATION && mode==GL_MODULATE);
    assert(legacy_draw(info,tss,NULL,0,FALSE,TRUE,&mode)==S_OK && !mode); /* nothing bound: pass-through */
    /* Unused alpha (no consumer of fragment alpha): exact, no rejection. */
    assert(wined3d_ffp_legacy_texenv_draw(info,tss,&t_rgba,0,FALSE,FALSE,TRUE,&mode)==S_OK && mode==GL_MODULATE);
    /* SELECTARG1(TEXTURE) colour, modulated alpha: GL_REPLACE (the texture's colour and alpha). */
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_SELECT_ARG1;tss[WINED3D_TSS_ALPHA_OP]=WINED3D_TOP_MODULATE;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDALPHAOPERATION && mode==GL_REPLACE);
    /* BLENDTEXTUREALPHA with modulated alpha: GL_DECAL; on an alpha-only
     * texture (DECAL undefined in GL 1.x) GL_MODULATE. */
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_BLEND_TEXTURE_ALPHA;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDALPHAOPERATION && mode==GL_DECAL);
    assert(legacy_draw(info,tss,&t_alpha,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDCOLOROPERATION && mode==GL_MODULATE);
    /* ADD: GL_ADD with texture_env_add, else GL_MODULATE. */
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_ADD;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDCOLOROPERATION && mode==GL_MODULATE);
    info->supported[ARB_TEXTURE_ENV_ADD]=TRUE;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==S_OK && mode==GL_ADD);
    tss[WINED3D_TSS_ALPHA_OP]=WINED3D_TOP_SELECT_ARG1;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDALPHAOPERATION && mode==GL_ADD);
    info->supported[ARB_TEXTURE_ENV_ADD]=FALSE;
    /* A colour operation no legacy environment has: GL_MODULATE. */
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_MODULATE_2X;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDCOLOROPERATION && mode==GL_MODULATE);
    /* Colour from the diffuse, alpha from the texture: the alpha equation
     * reads the texture, so it stays enabled (GL_MODULATE). */
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_SELECT_ARG2;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDALPHAOPERATION && mode==GL_MODULATE);
    /* Neither equation reads it: disabled, as before. */
    tss[WINED3D_TSS_ALPHA_OP]=WINED3D_TOP_SELECT_ARG2;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==S_OK && !mode);
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_MODULATE;tss[WINED3D_TSS_COLOR_ARG1]=WINED3DTA_TFACTOR;
    assert(legacy_draw(info,tss,&t_rgba,0,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDCOLORARG && !mode);
    /* Stage 1 reading the diffuse: rejected argument, texture kept. */
    tss[WINED3D_TSS_COLOR_ARG1]=WINED3DTA_TEXTURE;tss[WINED3D_TSS_ALPHA_OP]=WINED3D_TOP_MODULATE;
    tss[WINED3D_TSS_ALPHA_ARG2]=WINED3DTA_CURRENT;
    assert(legacy_draw(info,tss,&t_rgba,1,FALSE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDCOLORARG && mode==GL_MODULATE);
    /* Every colour/alpha operation and argument pair on stages 0 and 1 for
     * RGB, RGBA and alpha-only textures: an accepted pair draws the
     * validator's environment; a rejected one keeps its texture exactly
     * when an equation reads it, with the colour equation's environment. */
    static const DWORD args[]={WINED3DTA_DIFFUSE,WINED3DTA_CURRENT,WINED3DTA_TEXTURE,WINED3DTA_TFACTOR,
        WINED3DTA_TEXTURE|WINED3DTA_COMPLEMENT};
    const struct wined3d_texture *textures[]={&t_rgb,&t_rgba,&t_alpha};
    unsigned rejected=0,counts[5]={0};
    for(unsigned add=0;add<2;add++)
    for(unsigned stage=0;stage<2;stage++)
    for(unsigned t=0;t<3;t++)
    for(DWORD color=WINED3D_TOP_DISABLE;color<=WINED3D_TOP_LERP;color++)
    for(DWORD alpha=WINED3D_TOP_DISABLE;alpha<=WINED3D_TOP_LERP;alpha++)
    for(unsigned c=0;c<25;c++)
    for(unsigned a=0;a<25;a++) {
        info->supported[ARB_TEXTURE_ENV_ADD]=add;
        tss[WINED3D_TSS_COLOR_OP]=color;tss[WINED3D_TSS_ALPHA_OP]=alpha;
        tss[WINED3D_TSS_COLOR_ARG1]=args[c/5];tss[WINED3D_TSS_COLOR_ARG2]=args[c%5];
        tss[WINED3D_TSS_ALPHA_ARG1]=args[a/5];tss[WINED3D_TSS_ALPHA_ARG2]=args[a%5];
        tss[WINED3D_TSS_COLOR_ARG0]=tss[WINED3D_TSS_ALPHA_ARG0]=WINED3DTA_CURRENT;
        const struct wined3d_format *f=textures[t]->resource.format;
        HRESULT hr=legacy_draw(info,tss,textures[t],stage,FALSE,TRUE,&mode);
        assert(!mode || mode==GL_REPLACE || mode==GL_MODULATE || mode==GL_DECAL || (mode==GL_ADD && add));
        if(SUCCEEDED(hr)) continue;
        rejected++;
        int reads_color=legacy_reads(color,tss[WINED3D_TSS_COLOR_ARG1],tss[WINED3D_TSS_COLOR_ARG2],WINED3DTA_CURRENT);
        int reads_alpha=legacy_reads(alpha,tss[WINED3D_TSS_ALPHA_ARG1],tss[WINED3D_TSS_ALPHA_ARG2],WINED3DTA_CURRENT);
        GLenum expected=0;
        if(reads_color) expected=color==WINED3D_TOP_SELECT_ARG1 || color==WINED3D_TOP_SELECT_ARG2?GL_REPLACE:
            color==WINED3D_TOP_ADD && add?GL_ADD:color==WINED3D_TOP_BLEND_TEXTURE_ALPHA && f->red_size?GL_DECAL:GL_MODULATE;
        else if(reads_alpha) expected=GL_MODULATE;
        if(mode!=expected) fprintf(stderr,"legacy draw stage=%u color=%lx:%lx:%lx alpha=%lx:%lx:%lx texture=%u hr=%08x mode=%x expected=%x\n",
            stage,(unsigned long)color,(unsigned long)tss[WINED3D_TSS_COLOR_ARG1],(unsigned long)tss[WINED3D_TSS_COLOR_ARG2],
            (unsigned long)alpha,(unsigned long)tss[WINED3D_TSS_ALPHA_ARG1],(unsigned long)tss[WINED3D_TSS_ALPHA_ARG2],t,(unsigned)hr,mode,expected);
        assert(mode==expected);
        counts[!mode?0:mode==GL_REPLACE?1:mode==GL_MODULATE?2:mode==GL_DECAL?3:4]++;
    }
    info->supported[ARB_TEXTURE_ENV_ADD]=FALSE;
    /* Review r1 Low 2: the choice uses the application's stage states. A
     * stage-0 colour-keyed RGB texture that neither its colour nor its own
     * alpha reads draws untextured, as before the fix (no key cut-out). */
    struct wined3d_texture t_key=t_rgb;
    t_key.async.color_key_flags=WINED3D_CKEY_SRC_BLT;
    tss[WINED3D_TSS_COLOR_OP]=WINED3D_TOP_SELECT_ARG1;
    tss[WINED3D_TSS_COLOR_ARG1]=WINED3DTA_DIFFUSE;tss[WINED3D_TSS_COLOR_ARG2]=WINED3DTA_CURRENT;
    tss[WINED3D_TSS_ALPHA_OP]=WINED3D_TOP_DISABLE;
    tss[WINED3D_TSS_ALPHA_ARG1]=WINED3DTA_TEXTURE;tss[WINED3D_TSS_ALPHA_ARG2]=WINED3DTA_CURRENT;
    assert(legacy_draw(info,tss,&t_key,0,TRUE,TRUE,&mode)==WINED3DERR_UNSUPPORTEDALPHAOPERATION && !mode);
    printf("PASS legacy draw environments: rejected=%u none=%u replace=%u modulate=%u decal=%u add=%u\n",
        rejected,counts[0],counts[1],counts[2],counts[3],counts[4]);
}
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
    legacy_draw_checks();
}
