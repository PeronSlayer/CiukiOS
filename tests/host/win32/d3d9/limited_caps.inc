/* Exact caps and negative-state checks through the actual D3D7/8/9 COM APIs.
 * SPDX-License-Identifier: MIT */
extern unsigned d3d_native_driver(void);
/* fx-i740 round 7: the family's texturing from its boundary (mesa_common.inc):
 * the legacy texture-environment families (Savage 1, SiS 300 3, Rage 128 6,
 * Intel740 19), their unit count and whether they export texture_env_add. */
extern unsigned d3d_native_texture_units(void);
extern int d3d_native_legacy_texenv(void),d3d_native_texenv_add(void);
static int limited_texenv(void) { return d3d_native_legacy_texenv(); }
static int single_unit(void) { return d3d_native_texture_units()==1; }
/* The Intel740 (DRM family 19): WineD3D's legacy_i740 restriction, Intel's HAL
 * blend caps (no DESTALPHA, INVDESTALPHA or SRCALPHASAT; gfxdd32 0x1B3F). */
static int legacy_i740(void) { return d3d_native_driver()==19; }
/* fx-d3d89: without GL_NV_blend_square (GL 1.2/1.3) no SRCCOLOR/INVSRCCOLOR
 * source and no DESTCOLOR/INVDESTCOLOR destination factor (WineD3D
 * adapter_gl_get_wined3d_caps, ciuki-platform.patch). */
extern int d3d_native_blend_square(void),d3d_native_blend_factor(void);
static void check_texture_caps(DWORD ops,DWORD stages,DWORD textures,DWORD src,DWORD dst,
        DWORD alpha,DWORD raster,DWORD filter) {
    printf("D3D%d CAPS driver=%u ops=%08x stages=%u textures=%u src=%08x dst=%08x alpha=%08x raster=%08x filter=%08x\n",
        D3D_VERSION,d3d_native_driver(),(unsigned)ops,(unsigned)stages,(unsigned)textures,
        (unsigned)src,(unsigned)dst,(unsigned)alpha,(unsigned)raster,(unsigned)filter);
#if D3D_VERSION == 9
    /* fx-d3d89 round 2 (W3 refined): D3DPBLENDCAPS_BLENDFACTOR (Direct3D 9)
     * only where the blender has a hardware constant colour: OpenGL 1.4, or
     * the R200 renderer below it (r200_state.c blend_factor ->
     * R200_BLEND_GL_CONST_COLOR, r200BlendColor -> RB3D_BLENDCOLOR). */
    assert(!!(src&D3DPBLENDCAPS_BLENDFACTOR)==d3d_native_blend_factor() &&
           !!(dst&D3DPBLENDCAPS_BLENDFACTOR)==d3d_native_blend_factor());
#endif
    if(!limited_texenv())return;
    DWORD expected=D3DTEXOPCAPS_DISABLE|D3DTEXOPCAPS_SELECTARG1|D3DTEXOPCAPS_SELECTARG2|
        D3DTEXOPCAPS_MODULATE|D3DTEXOPCAPS_BLENDTEXTUREALPHA;
    if(d3d_native_texenv_add())expected|=D3DTEXOPCAPS_ADD;
    assert(ops==expected && stages==d3d_native_texture_units() && textures==d3d_native_texture_units());
    DWORD blend=D3DPBLENDCAPS_ZERO|D3DPBLENDCAPS_ONE|D3DPBLENDCAPS_SRCCOLOR|
        D3DPBLENDCAPS_INVSRCCOLOR|D3DPBLENDCAPS_SRCALPHA|D3DPBLENDCAPS_INVSRCALPHA|
        D3DPBLENDCAPS_DESTALPHA|D3DPBLENDCAPS_INVDESTALPHA|D3DPBLENDCAPS_DESTCOLOR|
        D3DPBLENDCAPS_INVDESTCOLOR;
    DWORD expected_src=blend|D3DPBLENDCAPS_SRCALPHASAT|D3DPBLENDCAPS_BOTHSRCALPHA|D3DPBLENDCAPS_BOTHINVSRCALPHA;
    DWORD expected_dst=blend;
    if(d3d_native_driver()==1) {
        expected_src&=~(D3DPBLENDCAPS_SRCCOLOR|D3DPBLENDCAPS_INVSRCCOLOR|D3DPBLENDCAPS_SRCALPHASAT);
        expected_dst&=~(D3DPBLENDCAPS_DESTCOLOR|D3DPBLENDCAPS_INVDESTCOLOR);
    }
    if(!d3d_native_blend_square()) {
        expected_src&=~(D3DPBLENDCAPS_SRCCOLOR|D3DPBLENDCAPS_INVSRCCOLOR);
        expected_dst&=~(D3DPBLENDCAPS_DESTCOLOR|D3DPBLENDCAPS_INVDESTCOLOR);
    }
    if(legacy_i740()) {
        expected_src&=~(D3DPBLENDCAPS_DESTALPHA|D3DPBLENDCAPS_INVDESTALPHA|D3DPBLENDCAPS_SRCALPHASAT);
        expected_dst&=~(D3DPBLENDCAPS_DESTALPHA|D3DPBLENDCAPS_INVDESTALPHA);
    }
    assert(src==expected_src && dst==expected_dst && alpha==0xff);
    assert((raster&(D3DPRASTERCAPS_FOGVERTEX|D3DPRASTERCAPS_FOGTABLE))==
        (D3DPRASTERCAPS_FOGVERTEX|D3DPRASTERCAPS_FOGTABLE));
    assert((filter&(D3DPTFILTERCAPS_MINFPOINT|D3DPTFILTERCAPS_MINFLINEAR|
        D3DPTFILTERCAPS_MAGFPOINT|D3DPTFILTERCAPS_MAGFLINEAR|D3DPTFILTERCAPS_MIPFPOINT|D3DPTFILTERCAPS_MIPFLINEAR))==
        (D3DPTFILTERCAPS_MINFPOINT|D3DPTFILTERCAPS_MINFLINEAR|
        D3DPTFILTERCAPS_MAGFPOINT|D3DPTFILTERCAPS_MAGFLINEAR|D3DPTFILTERCAPS_MIPFPOINT|D3DPTFILTERCAPS_MIPFLINEAR));
}
static void expect_validation(SceneDevice *device,HRESULT expected) {
    static unsigned calls;
    DWORD passes=0xdeadbeef;
    HRESULT hr=CALL(ValidateDevice,&passes);
    calls++;
    if(hr!=expected)fprintf(stderr,"ValidateDevice %u got %08x expected %08x\n",calls,(unsigned)hr,(unsigned)expected);
    assert(hr==expected);
    assert(passes==(SUCCEEDED(hr)?1:0xdeadbeef));
}
static void limited_validation(SceneDevice *device) {
    if(!limited_texenv())return;
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    expect_validation(device,D3D_OK);
    const DWORD unsupported[]={D3DTOP_MODULATE2X,D3DTOP_MODULATE4X,D3DTOP_ADDSIGNED,
        D3DTOP_ADDSIGNED2X,D3DTOP_SUBTRACT,D3DTOP_ADDSMOOTH,D3DTOP_BLENDDIFFUSEALPHA,
        D3DTOP_BLENDFACTORALPHA,D3DTOP_DOTPRODUCT3,D3DTOP_BUMPENVMAP};
    for(unsigned i=0;i<sizeof(unsupported)/sizeof(*unsupported);i++) {
        CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,unsupported[i]));
        expect_validation(device,D3DERR_UNSUPPORTEDCOLOROPERATION);
    }
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_ADD));
    expect_validation(device,d3d_native_texenv_add()?D3D_OK:D3DERR_UNSUPPORTEDCOLOROPERATION);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG1,D3DTA_TEXTURE|D3DTA_COMPLEMENT));
    expect_validation(device,D3DERR_UNSUPPORTEDCOLORARG);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG1,D3DTA_TEXTURE|D3DTA_ALPHAREPLICATE));
    expect_validation(device,D3DERR_UNSUPPORTEDCOLORARG);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG1,D3DTA_TFACTOR));
    expect_validation(device,D3DERR_UNSUPPORTEDCOLORARG);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG1,D3DTA_TEXTURE));
#if D3D_VERSION >= 8
    CHECK(CALL(SetTextureStageState,0,D3DTSS_RESULTARG,D3DTA_TEMP));
    expect_validation(device,D3DERR_UNSUPPORTEDCOLORARG);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_RESULTARG,D3DTA_CURRENT));
#endif
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_ADD));
    expect_validation(device,D3DERR_UNSUPPORTEDALPHAOPERATION);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE|D3DTA_COMPLEMENT));
    expect_validation(device,D3DERR_UNSUPPORTEDALPHAARG);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));
    expect_validation(device,D3DERR_UNSUPPORTEDALPHAOPERATION); /* MODULATE color, replaced alpha. */
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));
    int alpha=alpha_texture();
    expect_validation(device,alpha?D3D_OK:D3DERR_UNSUPPORTEDALPHAOPERATION);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
    expect_validation(device,alpha?D3DERR_UNSUPPORTEDALPHAOPERATION:D3D_OK);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_CURRENT));
    expect_validation(device,alpha?D3DERR_UNSUPPORTEDALPHAOPERATION:D3D_OK);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_BLENDTEXTUREALPHA));
    expect_validation(device,D3D_OK);
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState,1,D3DTSS_COLORARG2,D3DTA_DIFFUSE));
    /* fx-i740 round 7: one unit: any second stage is too many operations */
    expect_validation(device,single_unit()?D3DERR_TOOMANYOPERATIONS:D3DERR_UNSUPPORTEDCOLORARG);
    CHECK(CALL(SetTextureStageState,1,D3DTSS_COLORARG2,D3DTA_CURRENT));
    expect_validation(device,single_unit()?D3DERR_TOOMANYOPERATIONS:D3D_OK);
    CHECK(CALL(SetTextureStageState,2,D3DTSS_COLOROP,D3DTOP_MODULATE));
    expect_validation(device,D3DERR_TOOMANYOPERATIONS);
    CHECK(CALL(SetTextureStageState,2,D3DTSS_COLOROP,D3DTOP_DISABLE));
    /* one unit: the blend checks below run on the one stage */
    if(single_unit()) CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    CHECK(CALL(SetRenderState,STATE(ALPHABLENDENABLE),TRUE));
    CHECK(CALL(SetRenderState,STATE(SRCBLEND),D3DBLEND_SRCALPHASAT));
    expect_validation(device,d3d_native_driver()==1 || legacy_i740()?D3DERR_CONFLICTINGRENDERSTATE:D3D_OK);
    CHECK(CALL(SetRenderState,STATE(SRCBLEND),D3DBLEND_SRCALPHA));
    if(legacy_i740()) {
        /* legacy_i740: the destination-alpha factors on either side */
        CHECK(CALL(SetRenderState,STATE(DESTBLEND),D3DBLEND_DESTALPHA));
        expect_validation(device,D3DERR_CONFLICTINGRENDERSTATE);
        CHECK(CALL(SetRenderState,STATE(DESTBLEND),D3DBLEND_INVDESTALPHA));
        expect_validation(device,D3DERR_CONFLICTINGRENDERSTATE);
        CHECK(CALL(SetRenderState,STATE(DESTBLEND),D3DBLEND_INVSRCALPHA));
        CHECK(CALL(SetRenderState,STATE(SRCBLEND),D3DBLEND_INVDESTALPHA));
        expect_validation(device,D3DERR_CONFLICTINGRENDERSTATE);
        CHECK(CALL(SetRenderState,STATE(SRCBLEND),D3DBLEND_SRCALPHA));
    }
    CHECK(CALL(SetRenderState,STATE(DESTBLEND),D3DBLEND_DESTCOLOR));
    expect_validation(device,d3d_native_driver()==1 || !d3d_native_blend_square()?D3DERR_CONFLICTINGRENDERSTATE:D3D_OK);
    CHECK(CALL(SetRenderState,STATE(SRCBLEND),D3DBLEND_BOTHSRCALPHA));
    expect_validation(device,D3D_OK); /* DESTBLEND is overridden. */
    CHECK(CALL(SetRenderState,STATE(SRCBLEND),D3DBLEND_SRCALPHA));
    CHECK(CALL(SetRenderState,STATE(DESTBLEND),D3DBLEND_INVSRCALPHA));
    CHECK(CALL(SetRenderState,STATE(ALPHABLENDENABLE),FALSE));
    CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    /* Later operations after the first disabled color stage are ignored. */
    CHECK(CALL(SetTextureStageState,2,D3DTSS_COLOROP,D3DTOP_DOTPRODUCT3));
    expect_validation(device,D3D_OK);
    CHECK(CALL(SetTextureStageState,2,D3DTSS_COLOROP,D3DTOP_DISABLE));
    puts("PASS legacy texture caps, operation/argument/coupling/stage validation");
}
