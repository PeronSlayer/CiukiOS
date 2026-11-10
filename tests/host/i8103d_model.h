/* Independent decoder of the emitted i810 wire subset. Host only.
 * Memory is the logical CPU aperture view through X-major fences. Physical
 * GTT-page swizzling is not emulated; the separate owner fixture audits ring,
 * fence, GTT ownership and restoration operations.
 * It never calls render3d_scalar_slice or the production packet encoder.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <math.h>
struct model_vertex { double x,y,z,w,u[2],v[2]; uint32_t color; };
struct model_map { uint32_t base,pitch,w,h,format,levels,filter,coords; };
struct model_state {
    uint32_t dest,depth,pitch,width,height,lcs,b1,b2,alpha,blend,vf,texels;
    uint32_t color[3],alphac[3];
    struct model_map map[2];
    const uint32_t *vertices;
    unsigned count,stride;
};
static double ieee_value(uint32_t bits)
{ float value; memcpy(&value,&bits,4); return value; }
static unsigned model_pitch(unsigned code)
{ return code<3 ? 512u<<code : 0; }
static bool model_compare(unsigned a,unsigned b,unsigned fn)
{
    switch (fn) {
    case 1:return false; case 2:return a<b; case 3:return a==b; case 4:return a<=b;
    case 5:return a>b; case 6:return a!=b; case 7:return a>=b; case 8:return true;
    default:return false;
    }
}
static uint32_t model_decode565(uint16_t p)
{
    unsigned r=(p>>11)&31,g=(p>>5)&63,b=p&31;
    return 0xff000000u|((r*8+r/4)<<16)|((g*4+g/16)<<8)|(b*8+b/4);
}
static uint16_t model_encode565(uint32_t c)
{ return (uint16_t)((((c>>16)&255)/8)*2048+(((c>>8)&255)/4)*32+(c&255)/8); }
static bool model_resource(const struct render3d_resource *r,uint32_t address,unsigned pitch)
{
    if (!r) return false;
    unsigned size=524288u;
    while (size<pitch*((r->height+15u)&~15u)) size*=2;
    return address==((r->offset+4096+size-1)&~(size-1)) &&
        pitch==(r->width<=256 ? 512u : r->width<=512 ? 1024u : 2048u);
}
static int model_decode(const uint32_t *p,size_t words,struct render3d_resource *const r[R3D_REFS],
                        struct model_state *out)
{
    struct model_state s={0};
    if (!p || !words || (words&1) || words>I8103D_WORDS) return -EINVAL;
    bool flush=false,report=false,dv=false,rect=false;
    for (size_t i=0;i<words;) {
        uint32_t v=p[i++];
        if (!v) continue;
        if (v==0x02000001) { if (flush) return -EINVAL; flush=true; continue; }
        if (v==0x03800000) { if (!flush || report) return -EINVAL; report=true; continue; }
        if (flush) return -EINVAL;
        if (v==0x0a800000 || v==0x0b000000) {
            if (i>=words) return -EINVAL;
            uint32_t b=p[i++]; unsigned pitch=model_pitch(b&4095u);
            if (!model_resource(r[v==0x0b000000 ? 1 : 0],b&~4095u,pitch)) return -EINVAL;
            if (v==0x0a800000) { s.dest=b&~4095u; s.pitch=pitch; }
            else s.depth=b&~4095u;
        } else if (v==0x7d850000) {
            if (i>=words || p[i++]!=0x200) return -EINVAL;
            dv=true;
        } else if (v==0x7d830000) {
            if (i>=words || p[i++]) return -EINVAL;
        } else if (v==0x7d800003) {
            if (words-i<4 || p[i] || p[i+1] || p[i+3]) return -EINVAL;
            s.width=(p[i+2]&65535)+1; s.height=(p[i+2]>>16)+1;
            if (!r[0] || s.width!=r[0]->width || s.height!=r[0]->height) return -EINVAL;
            rect=true; i+=4;
        } else if (v==0x7d000002) {
            if (words-i<3) return -EINVAL;
            unsigned u=p[i]>>28; if (u>1) return -EINVAL;
            struct model_map *m=s.map+u;
            unsigned code=p[i]&15;
            if (code<2 || code>8 || (p[i]&~(0x10000000u|0x07e00000u|15u)) ||
                (p[i]&0x07000000u)!=0x02000000u || !(p[i+1]&0x80000000u) ||
                (p[i+1]&~0x800f000fu)) return -EINVAL;
            m->pitch=8u<<code; m->format=(p[i]>>21)&3;
            m->w=1u<<(p[i+1]&15); m->h=1u<<((p[i+1]>>16)&15); m->base=p[i+2];
            const struct render3d_resource *t=r[u ? 4 : 2];
            if (!t || m->base!=t->offset+4096 || m->w!=t->width || m->h!=t->height ||
                m->w>1024 || m->h>1024 || m->pitch<m->w*2) return -EINVAL;
            i+=3;
        } else if ((v&0xff000000u)==0x7f000000u) {
            if (s.vertices || (v&0x00fc0000u)) return -EINVAL;
            unsigned n=(v&0x3ffffu)+1,units=(s.vf>>8)&3;
            if (units>2 || !s.vf) return -EINVAL;
            s.stride=5+units*2;
            if (n>s.stride*768 || n%(s.stride*3) || words-i<n) return -EINVAL;
            s.vertices=p+i; s.count=n/s.stride; i+=n;
            for (unsigned j=0;j<s.count;j++) {
                const uint32_t *a=s.vertices+j*s.stride;
                double x=ieee_value(a[0])+.5,y=ieee_value(a[1])+.5,z=ieee_value(a[2]),w=ieee_value(a[3]);
                if (!isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(w) ||
                    x<0 || y<0 || x>s.width || y>s.height || z<0 || z>1 || w<1.0/256 || w>256) return -EINVAL;
                for (unsigned k=5;k<s.stride;k++) {
                    double atex=ieee_value(a[k]);
                    if (!isfinite(atex) || atex < -16 || atex>16) return -EINVAL;
                }
            }
        } else if ((v&0xff000000u)==0x60000000u || (v&0xff000000u)==0x61000000u) {
            unsigned u=(v>>20)&3; if (u>2) return -EINVAL;
            if ((v&0xff000000u)==0x60000000u) s.color[u]=v;
            else s.alphac[u]=v;
        } else if ((v&0xff000000u)==0x62000000u) s.lcs=v;
        else if ((v&0xff000000u)==0x63000000u) s.b1=v;
        else if ((v&0xff000000u)==0x64000000u) s.b2=v;
        else if ((v&0xff000000u)==0x74000000u) s.alpha=v;
        else if ((v&0xff000000u)==0x68000000u) s.blend=v;
        else if ((v&0xff000000u)==0x67000000u) { /* pixelization; geometry tested below */ }
        else if (v==0x66002b62u) { /* all AA enables explicitly disabled */ }
        else if (v==0x7c800002) { /* scissor disabled */ }
        else if ((v&0xfffffcffu)==0x65000044u) s.vf=v;
        else if ((v&0xffff0000u)==0x7c000000u) s.texels=v;
        else if ((v&0xfffe0000u)==0x7c200000u) { /* zero LOD bias */ if (v&127) return -EINVAL; }
        else if ((v&0xfffe0000u)==0x7c180000u) {
            unsigned u=(v>>16)&1; s.map[u].levels=(v&15)+1;
            if (!r[u ? 4 : 2] || s.map[u].levels!=r[u ? 4 : 2]->levels) return -EINVAL;
        } else if ((v&0xfffe0000u)==0x7c100000u) s.map[(v>>16)&1].filter=v;
        else if ((v&0xfffe0000u)==0x7c080000u) s.map[(v>>16)&1].coords=v;
        else return -EINVAL;
    }
    if (!flush || !report || !dv || !rect || !s.dest || !s.lcs || !s.b1 || !s.b2 ||
        !s.vf || !s.alpha || !s.blend || ((s.b1&1 || s.b2&1) && !s.depth)) return -EINVAL;
    unsigned units=(s.vf>>8)&3;
    for (unsigned u=0;u<units;u++) {
        struct model_map *m=s.map+u;
        unsigned total=0,h=m->h;
        for (unsigned l=0;l<m->levels;l++) { total+=h*m->pitch; h=h>1 ? h/2 : 1; }
        const struct render3d_resource *t=r[u ? 4 : 2];
        if (!m->base || !m->levels || !m->filter || !m->coords ||
            total>t->reserved-8192 || !(s.texels&(u ? 0x4000u : 0x40u))) return -EINVAL;
    }
    for (unsigned u=0;u<3;u++) if (!s.color[u] || !s.alphac[u]) return -EINVAL;
    *out=s; return 0;
}
static uint32_t model_texel(const uint8_t *mem,const struct model_map *m,unsigned level,int x,int y)
{
    unsigned offset=0,w=m->w,h=m->h;
    for (unsigned l=0;l<level;l++) { offset+=h*m->pitch; w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1; }
    if ((m->coords&3)==0) x=(x%(int)w+(int)w)%(int)w;
    else { if (x<0) x=0; if (x>=(int)w) x=(int)w-1; }
    if ((m->coords&48)==0) y=(y%(int)h+(int)h)%(int)h;
    else { if (y<0) y=0; if (y>=(int)h) y=(int)h-1; }
    uint16_t p; memcpy(&p,mem+m->base+offset+(unsigned)y*m->pitch+(unsigned)x*2,2);
    if (m->format==0) return model_decode565(p);
    if (m->format==3) return ((uint32_t)(p>>8)<<24)|(p&255)*0x010101u;
    return ((p>>12)*17u<<24)|(((p>>8)&15)*17u<<16)|(((p>>4)&15)*17u<<8)|(p&15)*17u;
}
static uint32_t model_mix(uint32_t a,uint32_t b,double f)
{
    uint32_t out=0;
    for (unsigned k=0;k<32;k+=8) out|=(unsigned)floor(((a>>k)&255)*(1-f)+((b>>k)&255)*f+.5)<<k;
    return out;
}
static uint32_t model_sample(const uint8_t *mem,const struct model_map *m,double u,double v,unsigned level)
{
    unsigned w=m->w>>level,h=m->h>>level; if (!w) w=1; if (!h) h=1;
    if (!(m->filter&1)) return model_texel(mem,m,level,(int)floor(u*w),(int)floor(v*h));
    double x=u*w-.5,y=v*h-.5; int ix=(int)floor(x),iy=(int)floor(y);
    return model_mix(model_mix(model_texel(mem,m,level,ix,iy),model_texel(mem,m,level,ix+1,iy),x-ix),
        model_mix(model_texel(mem,m,level,ix,iy+1),model_texel(mem,m,level,ix+1,iy+1),x-ix),y-iy);
}
static uint32_t model_arg(unsigned selector,uint32_t diffuse,uint32_t current,const uint32_t tex[2],unsigned shift)
{
    uint32_t c=selector==0 ? 0xffffffffu : selector==12 ? diffuse : selector==20 ? current :
        selector==24 ? tex[0] : selector==28 ? tex[1] : 0;
    return c>>shift&255;
}
static uint32_t model_combine(const struct model_state *s,uint32_t diffuse,const uint32_t tex[2])
{
    uint32_t current=diffuse;
    for (unsigned u=0;u<3;u++) {
        uint32_t result=0;
        for (unsigned shift=0;shift<32;shift+=8) {
            bool alpha=shift==24; uint32_t p=alpha ? s->alphac[u] : s->color[u];
            unsigned sel1=(p>>(alpha ? 13 : 12))&31,sel2=(p>>6)&31;
            unsigned a=model_arg(sel1,diffuse,current,tex,shift),b=model_arg(sel2,diffuse,current,tex,shift),op=p&31,c=0;
            if (op==1) c=a;
            else if (op==2) c=b;
            else if (op==3) c=(a*b+127)/255;
            else if (op==6) c=a+b>255 ? 255 : a+b;
            else if (op==16 || op==17) { unsigned f=tex[op-16]>>24; c=(a*f+b*(255-f)+127)/255; }
            result|=c<<shift;
        }
        current=result;
    }
    return current;
}
static unsigned model_factor(unsigned selector,uint32_t src,uint32_t dst,unsigned shift)
{
    switch (selector) {
    case 1:return 0; case 2:return 255; case 3:return src>>shift&255;
    case 4:return 255-(src>>shift&255); case 5:return src>>24; case 6:return 255-(src>>24);
    case 9:return dst>>shift&255; case 10:return 255-(dst>>shift&255); default:return 0;
    }
}
static double model_edge(const struct model_vertex *a,const struct model_vertex *b,double x,double y)
{ return (b->x-a->x)*(y-a->y)-(b->y-a->y)*(x-a->x); }
static bool model_top(const struct model_vertex *a,const struct model_vertex *b)
{ return b->y<a->y || (b->y==a->y && b->x>a->x); }
/* fx-trust-hw: red 5-bit levels added to 3D fragments while set: a numeric
 * difference, no fault. */
static unsigned model_color_bias;
static void model_render(const struct model_state *s,uint8_t *mem,uint64_t *fragments)
{
    for (unsigned first=0;first<s->count;first+=3) {
        struct model_vertex v[3]={0};
        for (unsigned j=0;j<3;j++) {
            const uint32_t *a=s->vertices+(first+j)*s->stride;
            v[j]=(struct model_vertex){.x=ieee_value(a[0])+.5,.y=ieee_value(a[1])+.5,
                .z=ieee_value(a[2])*65535,.w=ieee_value(a[3]),.color=a[4]};
            for (unsigned u=0;u<(s->stride-5)/2;u++) { v[j].u[u]=ieee_value(a[5+2*u]); v[j].v[u]=ieee_value(a[6+2*u]); }
        }
        double area=model_edge(v,v+1,v[2].x,v[2].y);
        if (!area) continue;
        if (area<0) { struct model_vertex swap=v[1]; v[1]=v[2]; v[2]=swap; area=-area; }
        unsigned x0=(unsigned)floor(fmin(v[0].x,fmin(v[1].x,v[2].x))),x1=(unsigned)ceil(fmax(v[0].x,fmax(v[1].x,v[2].x)));
        unsigned y0=(unsigned)floor(fmin(v[0].y,fmin(v[1].y,v[2].y))),y1=(unsigned)ceil(fmax(v[0].y,fmax(v[1].y,v[2].y)));
        for (unsigned y=y0;y<y1;y++) for (unsigned x=x0;x<x1;x++) {
            double a=model_edge(v+1,v+2,x+.5,y+.5),b=model_edge(v+2,v,x+.5,y+.5),c=model_edge(v,v+1,x+.5,y+.5);
            if (a<0 || b<0 || c<0 || (!a && !model_top(v+1,v+2)) ||
                (!b && !model_top(v+2,v)) || (!c && !model_top(v,v+1))) continue;
            double f[3]={a/area,b/area,c/area};
            unsigned z=(unsigned)floor(v[0].z*f[0]+v[1].z*f[1]+v[2].z*f[2]+.5);
            uint16_t oldz=0; if (s->depth) memcpy(&oldz,mem+s->depth+y*s->pitch+x*2,2);
            if ((s->b1&1) && !model_compare(z,oldz,(s->lcs>>16)&15)) continue;
            uint32_t diffuse=0,tex[2]={0};
            for (unsigned k=0;k<32;k+=8) diffuse|=(unsigned)floor(((v[0].color>>k)&255)*f[0]+
                ((v[1].color>>k)&255)*f[1]+((v[2].color>>k)&255)*f[2]+.5)<<k;
            for (unsigned u=0;u<(s->stride-5)/2;u++) {
                double w=0,su=0,sv=0;
                for (unsigned j=0;j<3;j++) { w+=f[j]*v[j].w; su+=f[j]*v[j].w*v[j].u[u]; sv+=f[j]*v[j].w*v[j].v[u]; }
                const struct model_map *m=s->map+u;
                double lod=0;
                unsigned mip=(m->filter>>6)&3;
                if (mip) {
                    double rho=0;
                    for (unsigned axis=0;axis<2;axis++) {
                        double delta[3]={axis ? (v[2].x-v[1].x)/area : (v[1].y-v[2].y)/area,
                            axis ? (v[0].x-v[2].x)/area : (v[2].y-v[0].y)/area,0};
                        delta[2]=-delta[0]-delta[1];
                        double nw=0,nu=0,nv=0;
                        for (unsigned j=0;j<3;j++) {
                            nw+=(f[j]+delta[j])*v[j].w;
                            nu+=(f[j]+delta[j])*v[j].w*v[j].u[u];
                            nv+=(f[j]+delta[j])*v[j].w*v[j].v[u];
                        }
                        if (nw>0) rho=fmax(rho,fmax(fabs(nu/nw-su/w)*m->w,fabs(nv/nw-sv/w)*m->h));
                    }
                    if (rho>1) lod=fmin(log2(rho),m->levels-1);
                }
                unsigned level=(unsigned)floor(lod+(mip==3 ? 0 : .5));
                tex[u]=model_sample(mem,m,su/w,sv/w,level);
                if (mip==3 && level+1<m->levels)
                    tex[u]=model_mix(tex[u],model_sample(mem,m,su/w,sv/w,level+1),lod-level);
            }
            uint32_t color=model_combine(s,diffuse,tex);
            if ((s->b1&16) && !model_compare(color>>24,s->alpha&255,(s->alpha>>9)&15)) continue;
            if (s->b1&4) {
                uint16_t old; memcpy(&old,mem+s->dest+y*s->pitch+x*2,2);
                uint32_t dst=model_decode565(old),result=0;
                for (unsigned k=0;k<32;k+=8) {
                    unsigned value=(((color>>k)&255)*model_factor((s->blend>>6)&15,color,dst,k)+
                        ((dst>>k)&255)*model_factor(s->blend&15,color,dst,k)+127)/255;
                    result|=(value>255 ? 255 : value)<<k;
                }
                color=result;
            }
            uint16_t packed=model_encode565(color);
            if (model_color_bias) {
                unsigned red=packed>>11; red=red>=16 ? red-model_color_bias : red+model_color_bias;
                packed=(uint16_t)((packed&0x07ffu)|(red<<11));
            }
            memcpy(mem+s->dest+y*s->pitch+x*2,&packed,2);
            if (s->b2&1) { uint16_t depth=(uint16_t)z; memcpy(mem+s->depth+y*s->pitch+x*2,&depth,2); }
            (*fragments)++;
        }
    }
}
