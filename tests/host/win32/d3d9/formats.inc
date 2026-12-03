/* API enumeration and independent texture input patterns. SPDX-License-Identifier: MIT */
static const struct texture_case { unsigned format; const char *name; unsigned bytes; DWORD value; } texture_cases[]={
    {21,"A8R8G8B8",4,0x80a0c0e0},{22,"X8R8G8B8",4,0x00a0c0e0},
    {23,"R5G6B5",2,0xa61c},{24,"X1R5G5B5",2,0x531c},
    {25,"A1R5G5B5",2,0xd31c},{26,"A4R4G4B4",2,0x8ace},
    {MAKEFOURCC('D','X','T','1'),"DXT1",8,0},
    {MAKEFOURCC('D','X','T','2'),"DXT2",16,0},
    {MAKEFOURCC('D','X','T','3'),"DXT3",16,0},
    {MAKEFOURCC('D','X','T','4'),"DXT4",16,0},
    {MAKEFOURCC('D','X','T','5'),"DXT5",16,0}
};
static const struct texture_case *texture_case(void) {
    for(unsigned i=0;i<ARRAY_SIZE(texture_cases);i++)
        if(texture_cases[i].format==d3d_texture_format)return &texture_cases[i];
    assert(!"unknown texture input format");return NULL;
}
static int compressed_texture(void) { return texture_case()->format>0xffff; }
/* fx-d3dsav: inputs WineD3D samples with texture alpha: the alpha RGB formats
 * and DXT1-5, which it uploads as the RGBA S3TC GL formats (DXT1 included). */
static int alpha_texture(void) {
    return d3d_texture_format==21 || d3d_texture_format==25 || d3d_texture_format==26 || compressed_texture();
}
static void fill_texture(void *bits,int pitch) {
    const struct texture_case *c=texture_case();
    unsigned rows=compressed_texture()?2:8, width=compressed_texture()?2:8;
    assert(bits && pitch>=(int)(width*c->bytes));
    for(unsigned y=0;y<rows;y++)for(unsigned x=0;x<width;x++) {
        BYTE *p=(BYTE *)bits+y*pitch+x*c->bytes;
        if(!compressed_texture())memcpy(p,&c->value,c->bytes);
        else {
            /* Solid RGB565 red; zero indices. DXT2/3 have explicit alpha,
             * DXT4/5 endpoint alpha. These are input blocks, not a codec. */
            memset(p,0,c->bytes);
            if(c->bytes==16) {
                if(c->format==MAKEFOURCC('D','X','T','2') || c->format==MAKEFOURCC('D','X','T','3'))memset(p,0xff,8);
                else p[0]=p[1]=0xff;
                p+=8;
            }
            p[1]=0xf8;
        }
    }
}
static void check_texture(const void *bits,int pitch) {
    BYTE expected[256]={0};fill_texture(expected,32);
    unsigned rows=compressed_texture()?2:8, width=compressed_texture()?2:8;
    assert(bits && pitch>=(int)(width*texture_case()->bytes));
    for(unsigned y=0;y<rows;y++)
        assert(!memcmp((const BYTE *)bits+y*pitch,expected+y*32,width*texture_case()->bytes));
}
#if D3D_VERSION == 7
/* fx-d3dsav: DirectDraw describes a locked DXTn surface by its linear size
 * (DDSD_LINEARSIZE, Wine dlls/ddraw/surface.c as Windows), not a row pitch:
 * the inputs' 8x8 texture has two rows of 4x4 blocks. */
static int lock_pitch(const DDSURFACEDESC2 *lock) {
    if(!(lock->dwFlags&DDSD_LINEARSIZE))return lock->lPitch;
    assert(compressed_texture() && lock->dwLinearSize==2*2*texture_case()->bytes);
    return (int)(lock->dwLinearSize/2);
}
static HRESULT CALLBACK enum_format(DDPIXELFORMAT *p,void *data) {
    unsigned *count=data;(*count)++;
    if(p->dwFlags&DDPF_ZBUFFER) {
        printf("D3D7 depth bits=%u zmask=%08x stencil_bits=%u stencil_mask=%08x\n",
            (unsigned)p->dwZBufferBitDepth,(unsigned)p->dwZBitMask,
            (unsigned)p->dwStencilBitDepth,(unsigned)p->dwStencilBitMask);
        return D3DENUMRET_OK;
    }
    if((p->dwFlags&DDPF_FOURCC) && p->dwFourCC>=MAKEFOURCC('D','X','T','1') &&
        p->dwFourCC<=MAKEFOURCC('D','X','T','5'))assert(d3d_native_s3tc());
    printf("D3D7 format flags=%08x bits=%u R/Z=%08x G/stencil=%08x B=%08x A=%08x fourcc=%08x\n",
        (unsigned)p->dwFlags,(unsigned)p->dwRGBBitCount,(unsigned)p->dwRBitMask,
        (unsigned)p->dwGBitMask,(unsigned)p->dwBBitMask,(unsigned)p->dwRGBAlphaBitMask,(unsigned)p->dwFourCC);
    return D3DENUMRET_OK;
}
static DDPIXELFORMAT input_format(void) {
    DDPIXELFORMAT p={.dwSize=sizeof(p),.dwFlags=DDPF_RGB};
    switch(d3d_texture_format) {
        case 21:p.dwFlags|=DDPF_ALPHAPIXELS;p.dwRGBAlphaBitMask=0xff000000; /* fall through */
        case 22:p.dwRGBBitCount=32;p.dwRBitMask=0xff0000;p.dwGBitMask=0xff00;p.dwBBitMask=0xff;break;
        case 23:p.dwRGBBitCount=16;p.dwRBitMask=0xf800;p.dwGBitMask=0x7e0;p.dwBBitMask=0x1f;break;
        case 25:p.dwFlags|=DDPF_ALPHAPIXELS;p.dwRGBAlphaBitMask=0x8000; /* fall through */
        case 24:p.dwRGBBitCount=16;
            p.dwRBitMask=0x7c00;p.dwGBitMask=0x3e0;p.dwBBitMask=0x1f;break;
        case 26:p.dwRGBBitCount=16;p.dwFlags|=DDPF_ALPHAPIXELS;p.dwRGBAlphaBitMask=0xf000;
            p.dwRBitMask=0xf00;p.dwGBitMask=0xf0;p.dwBBitMask=0xf;break;
        default:assert(compressed_texture());p.dwFlags=DDPF_FOURCC;p.dwFourCC=d3d_texture_format;break;
    }
    return p;
}
#else
static void formats(TYPE(IDirect3D) *d3d,D3DFORMAT color) {
    for(unsigned i=0;i<ARRAY_SIZE(texture_cases);i++) {
        HRESULT hr=DX(,CheckDeviceFormat)(d3d,0,D3DDEVTYPE_HAL,color,0,D3DRTYPE_TEXTURE,texture_cases[i].format);
        printf("D3D%d texture %s query=%08x\n",D3D_VERSION,texture_cases[i].name,(unsigned)hr);
        assert(hr==D3D_OK || hr==D3DERR_NOTAVAILABLE);
        if(texture_cases[i].format>0xffff && !d3d_native_s3tc())assert(hr==D3DERR_NOTAVAILABLE);
    }
    static const struct { D3DFORMAT format;const char *name; } depths[]={
        {D3DFMT_D16,"D16"},{D3DFMT_D15S1,"D15S1"},{D3DFMT_D24X8,"D24X8"},
        {D3DFMT_D24S8,"D24S8"},{D3DFMT_D24X4S4,"D24X4S4"},{D3DFMT_D32,"D32"}};
    for(unsigned i=0;i<ARRAY_SIZE(depths);i++) {
        HRESULT hr=DX(,CheckDeviceFormat)(d3d,0,D3DDEVTYPE_HAL,color,D3DUSAGE_DEPTHSTENCIL,D3DRTYPE_SURFACE,depths[i].format);
        HRESULT pair=DX(,CheckDepthStencilMatch)(d3d,0,D3DDEVTYPE_HAL,color,color,depths[i].format);
        printf("D3D%d depth %s query=%08x pair=%08x\n",D3D_VERSION,depths[i].name,(unsigned)hr,(unsigned)pair);
        assert(hr==D3D_OK || hr==D3DERR_NOTAVAILABLE);
        assert(pair==D3D_OK || pair==D3DERR_NOTAVAILABLE);
        if(depths[i].format==D3DFMT_D16)assert(hr==D3D_OK && pair==D3D_OK);
    }
    TYPE(D3DCAPS) caps;CHECK(DX(,GetDeviceCaps)(d3d,0,D3DDEVTYPE_HAL,&caps));
    /* fx-d3dsav round 2: windowed rendering through the GPU window region;
     * full-screen gamma only where the family's lease takes the ramp in
     * hardware (Savage). */
    assert(!!(caps.Caps2&D3DCAPS2_FULLSCREENGAMMA)==(d3d_native_driver()==1));
#if D3D_VERSION == 8
    /* fx-d3dsav round 6 (as scene.c): only where the family renders windows */
    assert(!!(caps.Caps2&D3DCAPS2_CANRENDERWINDOWED)==d3d_native_window_rendering());
#endif
    puts("PASS format enumeration and exposed capability restrictions");
}
#endif
