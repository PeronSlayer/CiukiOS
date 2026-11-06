/* Real D3D8/9 conformance scenes shared by native and PE32 fixtures.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct xyz_vertex { float x, y, z; DWORD diffuse; float u, v; };

#define FF_CHECK(expr) do { if (FAILED(expr)) { output("FAIL fixed-function call: " #expr "\n"); goto fail; } } while (0)
#define FF_EXPECT(expr) do { if (!(expr)) { output("FAIL fixed-function expectation: " #expr "\n"); goto fail; } } while (0)

static HRESULT ff_fvf(Device *device, DWORD fvf) {
#if D3D_VERSION == 8
    return CALL(SetVertexShader, fvf);
#else
    return CALL(SetFVF, fvf);
#endif
}

static HRESULT ff_target(Device *device, Surface *target) {
#if D3D_VERSION == 8
    return CALL(SetRenderTarget, target, NULL);
#else
    HRESULT hr = CALL(SetDepthStencilSurface, NULL);
    return FAILED(hr) ? hr : CALL(SetRenderTarget, 0, target);
#endif
}

static HRESULT ff_texture(Device *device, unsigned w, unsigned h, DWORD usage, D3DFORMAT format, Texture **texture) {
#if D3D_VERSION == 8
    return CALL(CreateTexture, w, h, 1, usage, format, D3DPOOL_DEFAULT, texture);
#else
    return CALL(CreateTexture, w, h, 1, usage, format, D3DPOOL_DEFAULT, texture, NULL);
#endif
}

/* Every pixel, including untouched background, is checked. Half-integer edges
 * avoid boundary ambiguity; the asymmetric rectangle exposes either Y flip.
 * The integer-centre test below separately detects a missing half-pixel shift. */
static int ff_rectangle(Surface *surface, unsigned left, unsigned top, unsigned right, unsigned bottom,
        DWORD inside, DWORD outside) {
    D3DLOCKED_RECT lock;
    if (FAILED(DX(Surface, LockRect)(surface, &lock, NULL, D3DLOCK_READONLY))) return 0;
    int valid = lock.pBits && lock.Pitch >= 256;
    if (valid) for (unsigned y = 0; y < 64; ++y) for (unsigned x = 0; x < 64; ++x) {
        DWORD expected = x >= left && x < right && y >= top && y < bottom ? inside : outside;
        DWORD actual = ((DWORD *)((BYTE *)lock.pBits + y * lock.Pitch))[x] & 0xffffff;
        if (actual != expected && valid) {
            output("FAIL rectangle x="); hex(x); output(" y="); hex(y);
            output(" actual="); hex(actual); output(" expected="); hex(expected); output("\n");
            valid = 0;
        }
    }
    return SUCCEEDED(DX(Surface, UnlockRect)(surface)) && valid;
}

/* Use the version's viewport declaration (D3D8 has the same members). */
#if D3D_VERSION == 8
typedef D3DVIEWPORT8 FFViewport;
#else
typedef D3DVIEWPORT9 FFViewport;
#endif

static HRESULT ff_rect_draw(Device *device, int xyz, int reverse, const FFViewport *vp, int centres) {
    struct vertex screen[6];
    struct xyz_vertex clip[6];
    const unsigned order[6] = {0, 1, 2, 2, 1, 3};
    const float edges[4][2] = {{13.5f,8.5f}, {29.5f,8.5f}, {13.5f,20.5f}, {29.5f,20.5f}};
    for (unsigned i = 0; i < 6; ++i) {
        unsigned index = order[reverse ? (i / 3 * 3 + (2 - i % 3)) : i];
        float x = edges[index][0] + (centres ? 0.5f : 0), y = edges[index][1] + (centres ? 0.5f : 0);
        screen[i] = (struct vertex){x,y,0.25f,1,0xff3366cc,0,0};
        clip[i] = (struct xyz_vertex){(x-vp->X)*2/vp->Width-1,1-(y-vp->Y)*2/vp->Height,0.25f,0xff3366cc,0,0};
    }
    HRESULT hr = ff_fvf(device, (xyz ? D3DFVF_XYZ : D3DFVF_XYZRHW) | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    if (FAILED(hr) || FAILED(hr = DX(Device, BeginScene)(device))) return hr;
    hr = CALL(DrawPrimitiveUP, D3DPT_TRIANGLELIST, 2, xyz ? (void *)clip : (void *)screen,
            xyz ? sizeof(clip[0]) : sizeof(screen[0]));
    HRESULT end = DX(Device, EndScene)(device);
    return FAILED(hr) ? hr : end;
}

static int ff_geometry(Device *device, Surface *surface) {
    const FFViewport full = {0,0,64,64,0,1}, vp = {8,4,48,40,0.2f,0.8f};
    D3DMATRIX identity = {0};
    identity._11=identity._22=identity._33=identity._44=1;
    FF_CHECK(CALL(SetTransform, D3DTS_WORLD, &identity));
    FF_CHECK(CALL(SetTransform, D3DTS_VIEW, &identity));
    FF_CHECK(CALL(SetTransform, D3DTS_PROJECTION, &identity));
    FF_CHECK(CALL(SetTexture, 0, NULL));
    FF_CHECK(CALL(SetTextureStageState, 0, D3DTSS_COLOROP, D3DTOP_DISABLE));
    FF_CHECK(CALL(SetRenderState, D3DRS_LIGHTING, FALSE));
    FF_CHECK(CALL(SetRenderState, D3DRS_ZENABLE, FALSE));
    FF_CHECK(CALL(SetRenderState, D3DRS_ALPHABLENDENABLE, FALSE));
    for (unsigned xyz = 0; xyz < 2; ++xyz) for (unsigned reverse = 0; reverse < 2; ++reverse)
        for (unsigned mode = D3DCULL_NONE; mode <= D3DCULL_CCW; ++mode) {
            FF_CHECK(CALL(SetViewport, &full));
            FF_CHECK(CALL(Clear, 0, NULL, D3DCLEAR_TARGET, 0xff000000, 1, 0));
            FF_CHECK(CALL(SetViewport, &vp));
            FF_CHECK(CALL(SetRenderState, D3DRS_CULLMODE, mode));
            FF_CHECK(ff_rect_draw(device, xyz, reverse, &vp, 0));
            int culled = mode == (unsigned)(reverse ? D3DCULL_CCW : D3DCULL_CW);
            FF_EXPECT(ff_rectangle(surface,14,9,30,21,culled ? 0 : 0x3366cc,0));
        }
    /* Matching XYZ/XYZRHW diagonal at integer screen coordinates. An omitted
     * half-pixel correction shifts diagonal coverage even when rectangles pass. */
    DWORD reference[64*2]; /* Exact coverage bits, two words per row. */
    for (unsigned xyz = 0; xyz < 2; ++xyz) {
        struct vertex s[3] = {{14,9,.25f,1,0xff3366cc,0,0},{30,9,.25f,1,0xff3366cc,0,0},{14,21,.25f,1,0xff3366cc,0,0}};
        struct xyz_vertex c[3];
        for (unsigned i=0;i<3;++i) c[i]=(struct xyz_vertex){(s[i].x-vp.X)*2/vp.Width-1,1-(s[i].y-vp.Y)*2/vp.Height,.25f,s[i].diffuse,0,0};
        FF_CHECK(CALL(SetViewport, &full));
        FF_CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET,0xff000000,1,0));
        FF_CHECK(CALL(SetViewport, &vp));
        FF_CHECK(CALL(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
        FF_CHECK(ff_fvf(device,(xyz?D3DFVF_XYZ:D3DFVF_XYZRHW)|D3DFVF_DIFFUSE|D3DFVF_TEX1));
        FF_CHECK(DX(Device,BeginScene)(device));
        HRESULT draw=CALL(DrawPrimitiveUP,D3DPT_TRIANGLELIST,1,xyz?(void *)c:(void *)s,xyz?sizeof(c[0]):sizeof(s[0]));
        FF_CHECK(DX(Device,EndScene)(device)); FF_CHECK(draw);
        D3DLOCKED_RECT lock;
        FF_CHECK(DX(Surface,LockRect)(surface,&lock,NULL,D3DLOCK_READONLY));
        int valid=1;
        for(unsigned y=0;y<64;++y) for(unsigned x=0;x<64;++x) {
            DWORD pixel=((DWORD *)((BYTE *)lock.pBits+y*lock.Pitch))[x]&0xffffff;
            if(pixel && pixel!=0x3366cc) valid=0;
            if(!xyz) {
                if(!(x%32)) reference[y*2+x/32]=0;
                if(pixel) reference[y*2+x/32] |= 1u<<(x%32);
            }
            else if(((reference[y*2+x/32]>>(x%32))&1)!=(pixel!=0)) valid=0;
        }
        FF_CHECK(DX(Surface,UnlockRect)(surface)); FF_EXPECT(valid);
    }
    FF_CHECK(CALL(SetViewport,&full));
    output("PASS fixed-function viewport XYZ/XYZRHW offset, integer centres, CW/CCW/none\n");
    return 1;
fail: return 0;
}

static int ff_alpha(Device *device, Direct3D *d3d) {
    const D3DFORMAT formats[] = {D3DFMT_A8R8G8B8,D3DFMT_A1R5G5B5,D3DFMT_A4R4G4B4};
    for (unsigned i=0;i<3;++i) {
        FF_CHECK(DX(,CheckDeviceFormat)(d3d,0,D3DDEVTYPE_HAL,D3DFMT_X8R8G8B8,0,D3DRTYPE_TEXTURE,formats[i]));
        FF_EXPECT(FAILED(DX(,CheckDeviceFormat)(d3d,0,D3DDEVTYPE_HAL,D3DFMT_X8R8G8B8,D3DUSAGE_RENDERTARGET,D3DRTYPE_TEXTURE,formats[i])));
        Texture *t=NULL;
        HRESULT hr=ff_texture(device,64,64,D3DUSAGE_RENDERTARGET,formats[i],&t);
        if(t) DX(Texture,Release)(t);
        FF_EXPECT(FAILED(hr));
        Surface *s=NULL;
#if D3D_VERSION == 8
        hr=CALL(CreateRenderTarget,64,64,formats[i],D3DMULTISAMPLE_NONE,TRUE,&s);
#else
        hr=CALL(CreateRenderTarget,64,64,formats[i],D3DMULTISAMPLE_NONE,0,TRUE,&s,NULL);
#endif
        if(s) DX(Surface,Release)(s);
        FF_EXPECT(FAILED(hr));
    }
    output("PASS fixed-function alpha formats sampleable; alpha targets queried and created are refused\n");
    return 1;
fail: return 0;
}

static int ff_npot(Device *device) {
    Caps caps;
    FF_CHECK(CALL(GetDeviceCaps,&caps));
    FF_EXPECT((caps.TextureCaps&D3DPTEXTURECAPS_POW2) && !(caps.TextureCaps&D3DPTEXTURECAPS_NONPOW2CONDITIONAL));
    for(unsigned i=0;i<2;++i) {
        Texture *t=NULL;
        HRESULT hr=ff_texture(device,i?3:320,i?2:200,0,D3DFMT_A8R8G8B8,&t);
        if(t) DX(Texture,Release)(t);
        FF_EXPECT(FAILED(hr));
    }
    Surface *s=NULL;
#if D3D_VERSION == 8
    FF_CHECK(CALL(CreateRenderTarget,63,47,D3DFMT_X8R8G8B8,D3DMULTISAMPLE_NONE,TRUE,&s));
#else
    FF_CHECK(CALL(CreateRenderTarget,63,47,D3DFMT_X8R8G8B8,D3DMULTISAMPLE_NONE,0,TRUE,&s,NULL));
#endif
    DX(Surface,Release)(s);
    output("PASS fixed-function POW2 caps/creation; arbitrary plain surface retained\n");
    return 1;
fail: return 0;
}

static int ff_rtt(Device *device, Surface *surface) {
    Texture *texture=NULL;
    Surface *target=NULL;
    int success=0;
    const FFViewport full={0,0,64,64,0,1}, vp={8,4,48,40,0,1};
    FF_CHECK(ff_texture(device,64,64,D3DUSAGE_RENDERTARGET,D3DFMT_X8R8G8B8,&texture));
    FF_CHECK(DX(Texture,GetSurfaceLevel)(texture,0,&target));
    FF_CHECK(ff_target(device,target));
    FF_CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET,0xff000000,1,0));
    FF_CHECK(CALL(SetViewport,&vp));
    FF_CHECK(ff_rect_draw(device,1,0,&vp,0));
    FF_CHECK(ff_target(device,surface));
    FF_CHECK(CALL(SetViewport,&full));
    FF_CHECK(CALL(SetTexture,0,(void *)texture));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG1,D3DTA_TEXTURE));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE));
#if D3D_VERSION == 8
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_MINFILTER,D3DTEXF_POINT));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_MAGFILTER,D3DTEXF_POINT));
#else
    FF_CHECK(CALL(SetSamplerState,0,D3DSAMP_MINFILTER,D3DTEXF_POINT));
    FF_CHECK(CALL(SetSamplerState,0,D3DSAMP_MAGFILTER,D3DTEXF_POINT));
#endif
    FF_CHECK(ff_fvf(device,D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1));
    FF_CHECK(DX(Device,BeginScene)(device));
    HRESULT draw=CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,quad,sizeof(quad[0]));
    FF_CHECK(DX(Device,EndScene)(device)); FF_CHECK(draw);
    FF_EXPECT(ff_rectangle(surface,14,9,30,21,0x3366cc,0));
    output("PASS fixed-function asymmetric XYZ render-to-texture -> XYZRHW sampling\n");
    success=1;
fail:
    ff_target(device,surface); CALL(SetTexture,0,NULL);
    if(target) DX(Surface,Release)(target);
    if(texture) DX(Texture,Release)(texture);
    return success;
}

static int ff_states(Device *device, Surface *surface, int stage_only) {
    Caps caps; DWORD passes=0;
    const FFViewport full={0,0,64,64,0,1};
    if (!stage_only) {
    FF_CHECK(CALL(GetDeviceCaps,&caps));
    /* DX8/9 headers omit the legacy DX7 FOGFLAT name (bit 0x40000). */
    FF_EXPECT(!(caps.ShadeCaps&(0x40000u|D3DPSHADECAPS_FOGGOURAUD)));
    FF_EXPECT(!(caps.LineCaps&D3DLINECAPS_FOG) && !caps.MaxActiveLights && !caps.VertexProcessingCaps);
    FF_CHECK(CALL(SetRenderState,D3DRS_FOGENABLE,TRUE));
    FF_EXPECT(FAILED(CALL(ValidateDevice,&passes)));
    FF_CHECK(CALL(SetRenderState,D3DRS_FOGENABLE,FALSE));
    FF_CHECK(ff_fvf(device,D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX1));
    FF_CHECK(CALL(SetRenderState,D3DRS_LIGHTING,TRUE));
    FF_EXPECT(FAILED(CALL(ValidateDevice,&passes)));
    FF_CHECK(CALL(SetRenderState,D3DRS_LIGHTING,FALSE));
    FF_CHECK(CALL(SetRenderState,D3DRS_SPECULARENABLE,TRUE));
    FF_EXPECT(FAILED(CALL(ValidateDevice,&passes)));
    FF_CHECK(CALL(SetRenderState,D3DRS_SPECULARENABLE,FALSE));
    FF_CHECK(ff_fvf(device,D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1));
    FF_CHECK(CALL(SetRenderState,D3DRS_LIGHTING,TRUE));
    FF_CHECK(CALL(ValidateDevice,&passes)); /* POSITIONT is already lit. */
    }
    FF_CHECK(CALL(SetRenderState,D3DRS_LIGHTING,FALSE));
    FF_CHECK(CALL(SetRenderState,D3DRS_ZENABLE,FALSE));
    FF_CHECK(CALL(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG1,D3DTA_TFACTOR));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_ALPHAARG1,D3DTA_TFACTOR));
    FF_CHECK(CALL(SetRenderState,D3DRS_TEXTUREFACTOR,0xff2468ac));
    FF_CHECK(CALL(SetTexture,0,NULL));
    if (!stage_only) { FF_CHECK(CALL(ValidateDevice,&passes)); FF_EXPECT(passes==1); }
    FF_CHECK(ff_fvf(device,D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1));
    FF_CHECK(CALL(SetViewport,&full));
    FF_CHECK(DX(Device,BeginScene)(device));
    HRESULT draw=CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,quad,sizeof(quad[0]));
    FF_CHECK(DX(Device,EndScene)(device)); FF_CHECK(draw);
    FF_EXPECT(ff_rectangle(surface,0,0,64,64,0x2468ac,0));
    if (stage_only) { output("PASS fixed-function texture-factor without bound texture\n"); return 1; }
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_ADD));
    FF_EXPECT(FAILED(CALL(ValidateDevice,&passes)));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));
    FF_CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_MODULATE));
    FF_EXPECT(FAILED(CALL(ValidateDevice,&passes)));
    FF_CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_COUNT2));
    FF_EXPECT(FAILED(CALL(ValidateDevice,&passes)));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_TEXCOORDINDEX,1));
    FF_EXPECT(FAILED(CALL(ValidateDevice,&passes)));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_TEXCOORDINDEX,0));
    /* NULL texture + COLORARG1=TEXTURE terminates the cascade, including
     * otherwise unsupported later stages (Microsoft Texture Blending). */
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLORARG1,D3DTA_TEXTURE));
    FF_CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_MODULATE));
    FF_CHECK(CALL(ValidateDevice,&passes));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_DISABLE));
    FF_CHECK(CALL(ValidateDevice,&passes));
    FF_CHECK(CALL(SetTextureStageState,1,D3DTSS_COLOROP,D3DTOP_DISABLE));
#if D3D_VERSION == 9
    RECT rect={11,7,27,19};
    FF_CHECK(CALL(SetScissorRect,&rect));
    FF_CHECK(CALL(SetRenderState,D3DRS_SCISSORTESTENABLE,FALSE));
    FF_CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET,0xff000000,1,0));
    FF_CHECK(CALL(SetRenderState,D3DRS_SCISSORTESTENABLE,TRUE));
    FF_CHECK(DX(Device,BeginScene)(device));
    draw=CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,quad,sizeof(quad[0]));
    FF_CHECK(DX(Device,EndScene)(device)); FF_CHECK(draw);
    FF_EXPECT(ff_rectangle(surface,11,7,27,19,0xffffff,0));
    FF_CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET,0xff3366cc,1,0));
    FF_EXPECT(ff_rectangle(surface,11,7,27,19,0x3366cc,0));
    rect.right=rect.left;
    FF_CHECK(CALL(SetScissorRect,&rect));
    FF_CHECK(DX(Device,BeginScene)(device));
    draw=CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,quad,sizeof(quad[0]));
    FF_CHECK(DX(Device,EndScene)(device)); FF_CHECK(draw);
    FF_EXPECT(ff_rectangle(surface,11,7,27,19,0x3366cc,0));
    FF_CHECK(CALL(SetRenderState,D3DRS_SCISSORTESTENABLE,FALSE));
    FF_CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET,0xff000000,1,0));
    const FFViewport offset={8,4,48,40,0,1};
    FF_CHECK(CALL(SetViewport,&offset));
    rect=(RECT){3,2,27,19};
    FF_CHECK(CALL(SetScissorRect,&rect));
    FF_CHECK(CALL(SetRenderState,D3DRS_SCISSORTESTENABLE,TRUE));
    FF_CHECK(DX(Device,BeginScene)(device));
    draw=CALL(DrawPrimitiveUP,D3DPT_TRIANGLESTRIP,2,quad,sizeof(quad[0]));
    FF_CHECK(DX(Device,EndScene)(device)); FF_CHECK(draw);
    FF_EXPECT(ff_rectangle(surface,8,4,27,19,0xffffff,0));
    FF_CHECK(CALL(SetViewport,&full));
    FF_CHECK(CALL(SetRenderState,D3DRS_SCISSORTESTENABLE,FALSE));
#endif
    output("PASS fixed-function fog/lighting/stage validation, no-texture factor, scissor draw/clear/empty\n");
    return 1;
fail: return 0;
}

/* The first vertex of a D3D fan face is the outer vertex, not its hub.
 * Nonuniform colors also distinguish adjacent strip faces and line segments. */
static int ff_pixel(Surface *surface, unsigned x, unsigned y, DWORD expected) {
    D3DLOCKED_RECT lock;
    if (FAILED(DX(Surface,LockRect)(surface,&lock,NULL,D3DLOCK_READONLY))) return 0;
    DWORD actual=((DWORD *)((BYTE *)lock.pBits+y*lock.Pitch))[x]&0xffffff;
    int valid=actual==expected;
    if(!valid) { output("FAIL pixel x="); hex(x); output(" y="); hex(y);
        output(" actual="); hex(actual); output(" expected="); hex(expected); output("\n"); }
    return SUCCEEDED(DX(Surface,UnlockRect)(surface)) && valid;
}

static HRESULT ff_draw(Device *device, D3DPRIMITIVETYPE type, unsigned count,
        const struct vertex *vertices, unsigned vertex_count, int indexed) {
    /* Reverse storage and index it back: the provoking vertex must follow
     * the index sequence rather than the physical vertex-buffer order. */
    struct vertex reverse[8];
    WORD indices[8];
    if(vertex_count>8) return D3DERR_INVALIDCALL;
    for(unsigned i=0;i<vertex_count;++i) {
        reverse[vertex_count-1-i]=vertices[i]; indices[i]=vertex_count-1-i;
    }
    HRESULT hr=DX(Device,BeginScene)(device);
    if(FAILED(hr)) return hr;
    hr=indexed ? CALL(DrawIndexedPrimitiveUP,type,0,vertex_count,count,indices,D3DFMT_INDEX16,reverse,sizeof(reverse[0])) :
        CALL(DrawPrimitiveUP,type,count,vertices,sizeof(vertices[0]));
    HRESULT end=DX(Device,EndScene)(device);
    return FAILED(hr)?hr:end;
}

static int ff_flat(Device *device, Surface *surface) {
    const FFViewport full={0,0,64,64,0,1};
    static const struct vertex strip[6]={
        {4,4,.25f,1,0xffff0000,0,0}, {60,4,.25f,1,0xff00ff00,0,0},
        {4,60,.25f,1,0xff0000ff,0,0}, {60,60,.25f,1,0xffffff00,0,0},
        {4,60,.25f,1,0xffff00ff,0,0}, {60,4,.25f,1,0xff00ffff,0,0}};
    static const struct vertex fan[4]={
        {4,4,.25f,1,0xffff0000,0,0},{60,4,.25f,1,0xff00ff00,0,0},
        {60,60,.25f,1,0xffffff00,0,0},{4,60,.25f,1,0xff0000ff,0,0}};
    static const struct vertex lines[4]={
        {4,12,.25f,1,0xffff0000,0,0},{28,12,.25f,1,0xff00ff00,0,0},
        {28,36,.25f,1,0xff0000ff,0,0},{52,36,.25f,1,0xffffff00,0,0}};
    FF_CHECK(CALL(SetViewport,&full));
    FF_CHECK(CALL(SetTexture,0,NULL));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_DISABLE));
    FF_CHECK(CALL(SetRenderState,D3DRS_LIGHTING,FALSE));
    FF_CHECK(CALL(SetRenderState,D3DRS_ZENABLE,FALSE));
    FF_CHECK(CALL(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
    FF_CHECK(CALL(SetRenderState,D3DRS_SHADEMODE,D3DSHADE_FLAT));
    FF_CHECK(ff_fvf(device,D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1));
    DWORD passes;
    FF_CHECK(CALL(ValidateDevice,&passes));
    for(int indexed=0;indexed<2;++indexed) {
        for(unsigned type=D3DPT_POINTLIST;type<=D3DPT_TRIANGLEFAN;++type) {
            const struct vertex *v=type<=D3DPT_LINESTRIP?lines:type==D3DPT_TRIANGLEFAN?fan:strip;
            unsigned n=type==D3DPT_TRIANGLELIST?6:4;
            unsigned count=type==D3DPT_POINTLIST?4:type==D3DPT_LINESTRIP?3:2;
            FF_CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET,0xff000000,1,0));
            FF_CHECK(ff_draw(device,type,count,v,n,indexed));
            if(type==D3DPT_POINTLIST) {
                FF_EXPECT(ff_pixel(surface,4,12,0xff0000));
                FF_EXPECT(ff_pixel(surface,28,12,0x00ff00));
            } else if(type==D3DPT_LINELIST) {
                FF_EXPECT(ff_pixel(surface,12,12,0xff0000));
                FF_EXPECT(ff_pixel(surface,40,36,0x0000ff));
            } else if(type==D3DPT_LINESTRIP) {
                FF_EXPECT(ff_pixel(surface,12,12,0xff0000));
                FF_EXPECT(ff_pixel(surface,28,20,0x00ff00));
                FF_EXPECT(ff_pixel(surface,40,36,0x0000ff));
            } else if(type==D3DPT_TRIANGLEFAN) {
                FF_EXPECT(ff_pixel(surface,40,12,0x00ff00));
                FF_EXPECT(ff_pixel(surface,12,40,0xffff00));
            } else {
                FF_EXPECT(ff_pixel(surface,12,12,0xff0000));
                FF_EXPECT(ff_pixel(surface,52,40,type==D3DPT_TRIANGLESTRIP?0x00ff00:0xffff00));
            }
        }
        /* The odd strip triangle keeps its winding after decomposition. */
        FF_CHECK(CALL(SetRenderState,D3DRS_CULLMODE,D3DCULL_CCW));
        FF_CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET,0xff000000,1,0));
        FF_CHECK(ff_draw(device,D3DPT_TRIANGLESTRIP,2,strip,4,indexed));
        FF_EXPECT(ff_pixel(surface,12,12,0xff0000));
        FF_EXPECT(ff_pixel(surface,52,40,0x00ff00));
        FF_CHECK(CALL(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
    }
    FF_CHECK(CALL(SetRenderState,D3DRS_SHADEMODE,D3DSHADE_GOURAUD));
    output("PASS fixed-function D3D flat provoking vertices: all six topologies, indexed and direct, strip winding\n");
    return 1;
fail: return 0;
}

static int ff_fill(Device *device, Surface *surface) {
    const FFViewport full={0,0,64,64,0,1};
    const struct vertex triangle[3]={
        {4,4,.25f,1,0xffff0000,0,0},{60,4,.25f,1,0xffff0000,0,0},{4,60,.25f,1,0xffff0000,0,0}};
    const unsigned modes[]={D3DFILL_WIREFRAME,D3DFILL_SOLID,D3DFILL_POINT,D3DFILL_SOLID};
    FF_CHECK(CALL(SetViewport,&full));
    FF_CHECK(CALL(SetTexture,0,NULL));
    FF_CHECK(CALL(SetTextureStageState,0,D3DTSS_COLOROP,D3DTOP_DISABLE));
    FF_CHECK(CALL(SetRenderState,D3DRS_LIGHTING,FALSE));
    FF_CHECK(CALL(SetRenderState,D3DRS_ZENABLE,FALSE));
    FF_CHECK(CALL(SetRenderState,D3DRS_CULLMODE,D3DCULL_NONE));
    FF_CHECK(ff_fvf(device,D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1));
    for(unsigned i=0;i<4;++i) {
        DWORD passes;
        FF_CHECK(CALL(SetRenderState,D3DRS_FILLMODE,modes[i]));
        FF_CHECK(CALL(ValidateDevice,&passes));
        FF_CHECK(CALL(Clear,0,NULL,D3DCLEAR_TARGET,0xff000000,1,0));
        FF_CHECK(ff_draw(device,D3DPT_TRIANGLELIST,1,triangle,3,i&1));
        FF_EXPECT(ff_pixel(surface,12,12,modes[i]==D3DFILL_SOLID?0xff0000:0));
        FF_EXPECT(ff_pixel(surface,20,4,modes[i]==D3DFILL_POINT?0:0xff0000));
        FF_EXPECT(ff_pixel(surface,4,4,0xff0000));
    }
    output("PASS fixed-function wireframe, point, solid, and fill-state restoration\n");
    return 1;
fail: return 0;
}

#if D3D_VERSION == 9
static int ff_bias(Device *device) {
    Caps caps;
    DWORD passes;
    const float values[]={1000.0f,-1000.0f};
    FF_CHECK(CALL(GetDeviceCaps,&caps));
    FF_EXPECT(!(caps.RasterCaps&(D3DPRASTERCAPS_SLOPESCALEDEPTHBIAS|D3DPRASTERCAPS_DEPTHBIAS)));
    for(unsigned state=0;state<2;++state) for(unsigned i=0;i<2;++i) {
        union { float f; DWORD bits; } value;
        value.f=values[i];
        FF_CHECK(CALL(SetRenderState,state?D3DRS_DEPTHBIAS:D3DRS_SLOPESCALEDEPTHBIAS,value.bits));
        FF_EXPECT(FAILED(CALL(ValidateDevice,&passes)));
        FF_CHECK(CALL(SetRenderState,state?D3DRS_DEPTHBIAS:D3DRS_SLOPESCALEDEPTHBIAS,0));
        FF_CHECK(CALL(ValidateDevice,&passes));
    }
    /* Negative zero is also zero bias. */
    FF_CHECK(CALL(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,0x80000000));
    FF_CHECK(CALL(ValidateDevice,&passes));
    FF_CHECK(CALL(SetRenderState,D3DRS_SLOPESCALEDEPTHBIAS,0));
    output("PASS fixed-function unsupported depth biases: caps cleared, nonzero rejected, zero restored\n");
    return 1;
fail: return 0;
}
#endif

#undef FF_CHECK
#undef FF_EXPECT
