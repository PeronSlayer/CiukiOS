/* SPDX-License-Identifier: MIT
 * xf86-video-nouveau 1.0.1 hwdefs/nv01_2d.xml.h and nv04_exa.c.
 * Included behind the PFIFO/RAMHT/ctxdma model, independent of verify.c.
 * State methods update the channel context; launches actually write pixels.
 */
#ifndef NV30_DDX_MODEL_H
#define NV30_DDX_MODEL_H
static int nv40gm_ddx_group(uint32_t cls)
{
    switch (cls) {
    case 0x42: case 0x62: return 0;
    case 0x12: return 1;
    case 0x72: return 2;
    case 0x43: return 3;
    case 0x44: return 4;
    case 0x19: return 5;
    case 0x4a: return 6;
    case 0x5f: case 0x9f: return 7;
    case 0x61: case 0x8a: return 8;
    case 0x52: case 0x9e: case 0x39e: case 0x309e: return 10;
    case 0x77: case 0x63: case 0x89: case 0x389: case 0x3089: return 9;
    default: return -1;
    }
}
static uint32_t nv40gm_ddx_cpp(uint32_t fmt)
{
    switch (fmt) {
    case 1: return 1;
    case 2: case 3: case 4: case 5: return 2;
    case 6: case 7: case 8: case 9: case 10: case 11: return 4;
    default: return 0;
    }
}
static uint32_t nv40gm_ddx_ref(struct nv40gm *g, int chid, uint32_t h)
{
    uint32_t inst, engine;
    if (nv40gm_ramht(g, chid, h, &inst, &engine)) {
        nv40gm_fail(g, "DDX reference absent from channel RAMHT", h, chid);
        return 0;
    }
    if (engine == 1 && (nv40gm_ri32(g, inst) & 0xffff) == 0x30)
        return 0; /* NV01_NULL */
    return inst;
}
static uint8_t *nv40gm_ddx_pixel(struct nv40gm *g, int chid, uint32_t *s, int src, uint32_t x, uint32_t y)
{
    uint32_t cpp = nv40gm_ddx_cpp(s[0x300/4]);
    uint32_t pitch = src ? s[0x304/4] & 0xffff : s[0x304/4] >> 16;
    uint32_t dma = s[(src ? 0x184 : 0x188)/4], off = s[(src ? 0x308 : 0x30c)/4];
    (void)chid;
    if (!cpp || (uint64_t)(x+1)*cpp > pitch)
        return NULL;
    return nv40gm_ctxdma(g,dma,(uint64_t)off+(uint64_t)y*pitch+(uint64_t)x*cpp,cpp);
}
static uint32_t nv40gm_ddx_rop(uint32_t rop, uint32_t p, uint32_t s, uint32_t d)
{
    uint32_t v=0;
    for (unsigned i=0;i<8;i++)
        if ((rop>>i)&1)
            v |= (i&4?p:~p) & (i&2?s:~s) & (i&1?d:~d);
    return v;
}
static void nv40gm_ddx_notify(struct nv40gm *g, uint32_t dma)
{
    if (!dma) return;
    uint8_t *n=nv40gm_ctxdma(g,dma,0,16);
    if (!n) { nv40gm_fail(g,"DDX notifier outside DMA",dma,0);return; }
    uint32_t w[4]={(uint32_t)g->now_ns,(uint32_t)(g->now_ns>>32),0,0};
    memcpy(n,w,16);g->ddx_notifies++;
}
static void nv40gm_ddx_draw(struct nv40gm *g,int chid,int dg,uint32_t m)
{
    uint32_t *r=g->ddx[chid][dg].r, *s=g->ddx[chid][0].r;
    if (r[(dg==6?0x198:0x19c)/4]!=g->ddx[chid][0].inst) {
        nv40gm_fail(g,"DDX surface context mismatch",dg,m);return;
    }
    uint32_t size=r[(dg==6?m:0x308)/4], point=r[(dg==6?m-4:0x304)/4];
    uint32_t x=dg==6?point>>16:point&0xffff,y=dg==6?point&0xffff:point>>16;
    uint32_t w=dg==6?size>>16:size&0xffff,h=dg==6?size&0xffff:size>>16;
    uint32_t cpp=nv40gm_ddx_cpp(s[0x300/4]),op=r[0x2fc/4];
    if (!cpp || (op!=1 && op!=3)) {nv40gm_fail(g,"DDX unsupported operation/format",op,cpp);return;}
    uint32_t *pat=g->ddx[chid][4].r,*rop=g->ddx[chid][3].r;
    if (op==1 && (r[(dg==6?0x18c:0x190)/4]!=g->ddx[chid][3].inst ||
                 r[(dg==6?0x188:0x18c)/4]!=g->ddx[chid][4].inst)) {
        nv40gm_fail(g,"DDX ROP/pattern context mismatch",dg,0);return;
    }
    uint32_t sx=r[0x300/4]&0xffff,sy=r[0x300/4]>>16;
    /* Snapshot the source rectangle: overlapping blits are memmove-like. */
    uint8_t *copy=dg==7 && w && h?malloc((size_t)w*h*cpp):NULL;
    if(dg==7 && w && h && !copy){nv40gm_fail(g,"DDX model allocation",w,h);return;}
    if(copy) for(uint32_t j=0;j<h;j++) for(uint32_t i=0;i<w;i++) {
        uint8_t *p=nv40gm_ddx_pixel(g,chid,s,1,sx+i,sy+j);
        if(!p){free(copy);nv40gm_fail(g,"DDX source unreachable",sx+i,sy+j);return;}
        memcpy(copy+((size_t)j*w+i)*cpp,p,cpp);
    }
    for(uint32_t j=0;j<h;j++) for(uint32_t i=0;i<w;i++) {
        if(dg==7 && r[0x188/4]) {
            uint32_t *clip=g->ddx[chid][5].r,cx=clip[0x300/4]&65535,cy=clip[0x300/4]>>16;
            if(r[0x188/4]!=g->ddx[chid][5].inst){free(copy);nv40gm_fail(g,"DDX clip context mismatch",dg,0);return;}
            if(x+i<cx||y+j<cy||x+i>=cx+(clip[0x304/4]&65535)||y+j>=cy+(clip[0x304/4]>>16))continue;
        }
        uint8_t *p=nv40gm_ddx_pixel(g,chid,s,0,x+i,y+j);
        if(!p){free(copy);nv40gm_fail(g,"DDX destination unreachable",x+i,y+j);return;}
        uint32_t v=r[0x3fc/4],d=0;
        if(copy)memcpy(&v,copy+((size_t)j*w+i)*cpp,cpp);
        if(op==1) {
            uint32_t px=x+i,py=y+j,k=pat[0x308/4]==1?px&63:pat[0x308/4]==2?py&63:(py&7)*8+(px&7);
            uint32_t bits=pat[(0x318+4*(k/32))/4],b=(bits>>(k%32))&1;
            if(pat[0x304/4]==2)b=(bits>>((k&~7u)+(7-(k&7))))&1;
            memcpy(&d,p,cpp);v=nv40gm_ddx_rop(rop[0x300/4],pat[(0x310+4*b)/4],v,d);
        }
        memcpy(p,&v,cpp);
    }
    free(copy);
    if(dg==6)g->ddx_solids++;else g->ddx_copies++;
}
static uint32_t nv40gm_ddx_argb(uint32_t v,uint32_t fmt)
{
    if(fmt==1||fmt==2)return (fmt==1?((v&0x8000)?0xff000000:0):0xff000000)|
        (((v>>10)&31)*255/31)<<16|(((v>>5)&31)*255/31)<<8|(v&31)*255/31;
    if(fmt==7)return 0xff000000|(((v>>11)&31)*255/31)<<16|(((v>>5)&63)*255/63)<<8|(v&31)*255/31;
    if(fmt==8||fmt==9)return (fmt==9?v<<24:0xff000000)|((v&255)*0x10101);
    return fmt==4?v|0xff000000:v;
}
static uint32_t nv40gm_ddx_pack(uint32_t v,uint32_t fmt)
{
    if(fmt==1)return v&255;
    if(fmt==4)return ((v>>19)&31)<<11|((v>>10)&63)<<5|((v>>3)&31);
    if(fmt==2||fmt==3||fmt==5)return ((v>>19)&31)<<10|((v>>11)&31)<<5|((v>>3)&31)|(fmt==2&&v&0x80000000?0x8000:0);
    return v;
}
static uint32_t nv40gm_ddx_sample(struct nv40gm *g,uint32_t *r,int x,int y)
{
    unsigned w=r[0x400/4]&65535,h=r[0x400/4]>>16,fmt=r[0x300/4],cpp=fmt==3||fmt==4?4:fmt==8||fmt==9?1:2;
    x=x<0?0:x>=(int)w?(int)w-1:x;y=y<0?0:y>=(int)h?(int)h-1:y;
    uint64_t at=(uint64_t)r[0x408/4]+(uint64_t)y*(r[0x404/4]&65535)+(uint64_t)x*cpp;
    uint32_t v=0;
    if(fmt==5||fmt==6) { /* packed YUY2/UYVY */
        at-=(x&1)*2;
        uint8_t *p=nv40gm_ctxdma(g,r[0x184/4],at,4);
        if(!p){nv40gm_fail(g,"SIFM YUV source unreachable",x,y);return 0;}
        int yy=p[(fmt==5?0:1)+2*(x&1)]-16,u=p[fmt==5?1:0]-128,vv=p[fmt==5?3:2]-128;
        int c[3]={(298*yy+409*vv+128)>>8,(298*yy-100*u-208*vv+128)>>8,(298*yy+516*u+128)>>8};
        v=0xff000000;for(int k=0;k<3;k++){unsigned n=c[k]<0?0:c[k]>255?255:c[k];v|=n<<(16-8*k);}return v;
    }
    uint8_t *p=nv40gm_ctxdma(g,r[0x184/4],at,cpp);
    if(!p){nv40gm_fail(g,"SIFM source unreachable",x,y);return 0;}
    memcpy(&v,p,cpp);return nv40gm_ddx_argb(v,fmt);
}
static void nv40gm_ddx_sifm(struct nv40gm *g,int chid,uint32_t *r)
{
    int swz=r[0x198/4]==g->ddx[chid][10].inst && g->ddx[chid][10].inst;
    uint32_t *s=g->ddx[chid][swz?10:0].r;
    if(!swz && r[0x198/4]!=g->ddx[chid][0].inst) {
        nv40gm_fail(g,"SIFM destination context mismatch",0,0);return;
    }
    if(r[0x304/4]!=3){nv40gm_fail(g,"SIFM operation not modelled",r[0x304/4],0);return;}
    unsigned cx=r[0x308/4]&65535,cy=r[0x308/4]>>16,cw=r[0x30c/4]&65535,ch=r[0x30c/4]>>16;
    unsigned ox=r[0x310/4]&65535,oy=r[0x310/4]>>16,ow=r[0x314/4]&65535,oh=r[0x314/4]>>16;
    unsigned x0=cx>ox?cx:ox,y0=cy>oy?cy:oy,x1=cx+cw<ox+ow?cx+cw:ox+ow,y1=cy+ch<oy+oh?cy+ch:oy+oh;
    if(!(r[0x400/4]&65535)||!(r[0x400/4]>>16))return;
    unsigned cpp=nv40gm_ddx_cpp(s[0x300/4]&255);
    if(!cpp){nv40gm_fail(g,"SIFM unknown surface format",s[0x300/4],0);return;}
    for(unsigned y=y0;y<y1;y++)for(unsigned x=x0;x<x1;x++) {
        double u=(r[0x40c/4]&65535)/16.0+(double)(x-ox)*(int32_t)r[0x318/4]/1048576.;
        double v=(r[0x40c/4]>>16)/16.0+(double)(y-oy)*(int32_t)r[0x31c/4]/1048576.;
        uint32_t pixel;
        if(r[0x404/4]&0x1000000) {
            if((r[0x404/4]&0x30000)!=0x10000){u-=.5;v-=.5;}
            int ix=(int)floor(u),iy=(int)floor(v);double a=u-ix,b=v-iy;
            uint32_t p[4]={nv40gm_ddx_sample(g,r,ix,iy),nv40gm_ddx_sample(g,r,ix+1,iy),nv40gm_ddx_sample(g,r,ix,iy+1),nv40gm_ddx_sample(g,r,ix+1,iy+1)};
            pixel=0;for(int k=0;k<4;k++){
                double q=(((p[0]>>(8*k))&255)*(1-a)+((p[1]>>(8*k))&255)*a)*(1-b)+
                         (((p[2]>>(8*k))&255)*(1-a)+((p[3]>>(8*k))&255)*a)*b;
                pixel|=(uint32_t)lrint(q)<<(8*k);
            }
        } else pixel=nv40gm_ddx_sample(g,r,(int)floor(u),(int)floor(v));
        uint8_t *p;
        if(swz) {
            unsigned lw=(s[0x300/4]>>16)&255,lh=s[0x300/4]>>24;
            if(lw>12||lh>12){nv40gm_fail(g,"SIFM swizzle dimensions",lw,lh);return;}
            unsigned w=1u<<lw,h=1u<<lh;
            p=nv40gm_ctxdma(g,s[0x184/4],(uint64_t)s[0x304/4]+gr3d_swz(x,y,w,h)*cpp,cpp);
        } else p=nv40gm_ddx_pixel(g,chid,s,0,x,y);
        if(!p){nv40gm_fail(g,"SIFM destination unreachable",x,y);return;}
        pixel=nv40gm_ddx_pack(pixel,s[0x300/4]&255);memcpy(p,&pixel,cpp);
    }
    g->ddx_scaled++;
}
static int nv40gm_ddx_known(int g,uint32_t m)
{
    if(m==0x100||m==0x104||m==0x180)return 1;
    if(g==0)return m==0x184||m==0x188||(m>=0x300&&m<=0x30c);
    if(g==10)return m==0x184||m==0x300||m==0x304;
    if(g==1||g==2||g==3)return m==0x300;
    if(g==4)return m>=0x300&&m<=0x31c;
    if(g==5)return m==0x300||m==0x304;
    if(g==6)return m==0x184||m==0x188||m==0x18c||m==0x198||m==0x2fc||m==0x300||m==0x304||m==0x3fc||(m>=0x400&&m<=0x4fc);
    if(g==7)return (m>=0x120&&m<=0x134)||(m>=0x184&&m<=0x190)||m==0x19c||m==0x2fc||(m>=0x300&&m<=0x308);
    if(g==8)return (m>=0x188&&m<=0x19c)||m==0x2fc||(m>=0x300&&m<=0x30c)||m>=0x400;
    if(g==9)return (m>=0x184&&m<=0x198)||m==0x2fc||(m>=0x300&&m<=0x31c)||(m>=0x400&&m<=0x40c);
    return 0;
}
static void nv40gm_ddx_method(struct nv40gm *g,int chid,uint32_t cls,uint32_t m,uint32_t data)
{
    int dg=nv40gm_ddx_group(cls);
    if(dg<0 || chid<0 || chid>=NV40GM_CHANNELS){nv40gm_fail(g,"DDX undefined class/channel",cls,chid);return;}
    uint32_t *r=g->ddx[chid][dg].r;
    if(m&3 || m>=0x2000 || !nv40gm_ddx_known(dg,m) ||
       (cls==0x5f && m>=0x120 && m<=0x134)){nv40gm_fail(g,"DDX undefined method",cls,m);return;}
    if(m==0x100)return; /* explicitly defined NOP */
    if(m==0x104){nv40gm_ddx_notify(g,r[0x180/4]);return;}
    if(dg==7 && m>=0x120 && m<=0x134) {
        struct nv40gm_ddx_state *b=&g->ddx[chid][dg];
        switch(m) {
        case 0x120:b->flip_read=data;break;
        case 0x124:b->flip_write=data;break;
        case 0x128:b->flip_max=data;break;
        case 0x12c:b->flip_write=b->flip_write==b->flip_max?0:b->flip_write+1;break;
        case 0x134:b->flip_head=data;b->flip_pending=1;break;
        case 0x130:
            /* Deterministic virtual vblank on the selected head. No GPU
             * memory write or PFIFO reference-counter update is involved. */
            if(b->flip_pending) {
                g->now_ns+=16666667;
                b->flip_read=b->flip_read==b->flip_max?0:b->flip_read+1;
                b->flip_pending=0;
            }
            if(b->flip_read==b->flip_write)
                nv40gm_fail(g,"BLIT flip wait has no pending vblank",b->flip_read,b->flip_write);
            break;
        }
        r[m/4]=data;return;
    }
    if(m>=0x180 && m<0x200){r[m/4]=nv40gm_ddx_ref(g,chid,data);return;}
    if(dg==8 && m>=0x400) {
        uint32_t *s=g->ddx[chid][0].r,fmt=r[0x300/4],cpp=fmt<=3?2:4;
        if(r[0x19c/4]!=g->ddx[chid][0].inst){nv40gm_fail(g,"IFC surface context mismatch",0,0);return;}
        uint32_t iw=r[0x30c/4]&0xffff,words=(iw*cpp+3)/4,pos=r[0x4fc/4]++;
        if(!words){nv40gm_fail(g,"DDX IFC empty input",iw,0);return;}
        uint32_t row=pos/words,start=(pos%words)*4/cpp;
        for(uint32_t k=0;k<4/cpp;k++) {
            uint32_t x=start+k,y=row;
            if(x>=(r[0x308/4]&0xffff)||y>=(r[0x308/4]>>16))continue;
            if(r[0x188/4]) {
                uint32_t *clip=g->ddx[chid][5].r,cx=clip[0x300/4]&65535,cy=clip[0x300/4]>>16;
                if(r[0x188/4]!=g->ddx[chid][5].inst){nv40gm_fail(g,"IFC clip context mismatch",0,0);return;}
                uint32_t px=(r[0x304/4]&65535)+x,py=(r[0x304/4]>>16)+y;
                if(px<cx||py<cy||px>=cx+(clip[0x304/4]&65535)||py>=cy+(clip[0x304/4]>>16))continue;
            }
            uint8_t *p=nv40gm_ddx_pixel(g,chid,s,0,(r[0x304/4]&0xffff)+x,(r[0x304/4]>>16)+y);
            if(!p){nv40gm_fail(g,"DDX IFC destination unreachable",x,y);return;}
            uint32_t dc=nv40gm_ddx_cpp(s[0x300/4]),v=data>>(k*cpp*8);
            v=nv40gm_ddx_pack(nv40gm_ddx_argb(v,fmt==1?7:fmt==2?1:fmt==3?2:fmt==4?3:4),s[0x300/4]);
            memcpy(p,&v,dc);
        }
        g->ddx_uploads++;return;
    }
    if(m>=0x500){nv40gm_fail(g,"DDX unknown method",cls,m);return;}
    r[m/4]=dg==1 && m==0x300?data&0x7f800000u:data;
    if(dg==8 && m==0x30c)r[0x4fc/4]=0;
    if((dg==6 && m>=0x404 && (m&7)==4)||(dg==7 && m==0x308))
        nv40gm_ddx_draw(g,chid,dg,m);
    if(dg==9 && m==0x40c)
        nv40gm_ddx_sifm(g,chid,r);
}
#endif
