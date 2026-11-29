/* SPDX-License-Identifier: LGPL-2.1-or-later.
 * Native bounded WMF/EMF playback. Record identifiers, layouts and integer
 * reference-device mapping adapted from sdk/win32/gdi32/metafile.c; see
 * docs/design/native-metafile.md. No GDI handles or kernel services required. */
#include "metafile.h"
#include "clipstore.h"
#include "../../sdk/win32/gdi32/metafile_records.h"
#include "../paint/default_font.h" /* existing CiukiOS Sans, SIL OFL 1.1 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define COORD (1 << 24)
#define OBJECTS 256u
#define SAVES 16u
#define HOLES 16u
#define POINTS 4096u
#define RECORDS 65536u
#define WORK (32u << 20)
struct point { int x,y; };
struct box { int l,t,r,b; };
struct object { unsigned type,style; uint32_t color; int size,bold; };
struct state {
    int mode, wx,wy,ww,wh,vx,vy,vw,vh, x,y;
    unsigned pen,brush,font,align,fill,bkmode;
    uint32_t text,bk;
    int extra;
    unsigned rop2;
    struct box clip,holes[HOLES]; unsigned nholes;
};
struct player {
    struct state s,saved[SAVES]; unsigned depth;
    struct object objects[OBJECTS];
    uint32_t *px; unsigned w,h,work;
    int error,emf;
    int64_t fx,fy,fw,fh,dpmx,dpmy;
};
static unsigned u16(const uint8_t *p) { return p[0]|(unsigned)p[1]<<8; }
static uint32_t u32(const uint8_t *p) { return (uint32_t)u16(p)|(uint32_t)u16(p+2)<<16; }
static int i16(const uint8_t *p) { return (int16_t)u16(p); }
static int i32(const uint8_t *p) { return (int32_t)u32(p); }
static uint32_t rgb(const uint8_t *p) { return (uint32_t)p[0]<<16|(uint32_t)p[1]<<8|p[2]; }
static int min(int a,int b) { return a<b?a:b; }
static int max(int a,int b) { return a>b?a:b; }
static int absval(int v) { return v<0?-v:v; } /* only bounded/mapped coordinates */
static int bounded(struct player *p,int64_t v)
{
    if (v < -COORD || v > COORD) { p->error=-EFBIG; return 0; }
    return (int)v;
}
/* Rounding half away from zero, as the existing GDI reference mapper. */
static int64_t divide(int64_t a,int64_t b)
{
    if (!b) return 0;
    int64_t q=a/b,r=a%b;
    if (2*(r<0?-r:r)>=(b<0?-b:b)) q+=(a<0)==(b<0)?1:-1;
    return q;
}
static int spend(struct player *p,unsigned n)
{
    if (n>p->work) { p->error=-EFBIG; return 0; }
    p->work-=n; return 1;
}
static struct point point(struct player *p,int x,int y)
{
    struct state *s=&p->s;
    int64_t a=(int64_t)bounded(p,x)-s->wx,b=(int64_t)bounded(p,y)-s->wy;
    if (s->mode==7 || s->mode==8) {
        int vw=s->vw,vh=s->vh;
        if (s->mode==7) { /* same absolute scale on both axes */
            if ((int64_t)absval(vw)*absval(s->wh)>(int64_t)absval(vh)*absval(s->ww))
                vw=(vw<0?-1:1)*absval((int)divide((int64_t)vh*s->ww,s->wh));
            else vh=(vh<0?-1:1)*absval((int)divide((int64_t)vw*s->wh,s->ww));
        }
        a=divide(a*vw,s->ww); b=divide(b*vh,s->wh);
    } else if (s->mode>=2 && s->mode<=6) {
        static const int64_t per100m[]={0,0,1000000,10000000,393701,3937008,5669291};
        a=divide(a*p->dpmx,per100m[s->mode]); b=-divide(b*p->dpmy,per100m[s->mode]);
    }
    a=bounded(p,a+s->vx); b=bounded(p,b+s->vy);
    return (struct point){bounded(p,divide((a-p->fx)*p->w,p->fw)),
                          bounded(p,divide((b-p->fy)*p->h,p->fh))};
}
static struct box box(struct point a,struct point b)
{ return (struct box){min(a.x,b.x),min(a.y,b.y),max(a.x,b.x),max(a.y,b.y)}; }
static struct box intersect(struct box a,struct box b)
{ return (struct box){max(a.l,b.l),max(a.t,b.t),min(a.r,b.r),min(a.b,b.b)}; }
static int inside(struct box b,int x,int y) { return x>=b.l && y>=b.t && x<b.r && y<b.b; }
static void pixel(struct player *p,int x,int y,uint32_t color)
{
    if (!inside(p->s.clip,x,y) || x<0 || y<0 || x>=(int)p->w || y>=(int)p->h) return;
    for (unsigned k=0;k<p->s.nholes;k++) if (inside(p->s.holes[k],x,y)) return;
    p->px[(size_t)y*p->w+(unsigned)x]=color;
}
static uint32_t raster(unsigned table,uint32_t pattern,uint32_t source,uint32_t destination)
{
    uint32_t out=0;
    for(unsigned i=0;i<8;i++)if(table&(1u<<i))
        out|=(i&4?pattern:~pattern)&(i&2?source:~source)&(i&1?destination:~destination);
    return out&0xffffffu;
}
static void pen_pixel(struct player *p,int x,int y,uint32_t color)
{
    if(x<0||y<0||x>=(int)p->w||y>=(int)p->h)return;
    /* ROP2 indexes the two-variable pen/destination truth table. */
    unsigned table=(p->s.rop2?p->s.rop2:13)-1;
    pixel(p,x,y,raster(table|(table<<4),0,color,p->px[(size_t)y*p->w+(unsigned)x]));
}
static void fill(struct player *p,struct box b,uint32_t color)
{
    b=intersect(b,p->s.clip); b=intersect(b,(struct box){0,0,(int)p->w,(int)p->h});
    if (b.r<=b.l || b.b<=b.t || !spend(p,(unsigned)(b.r-b.l)*(unsigned)(b.b-b.t))) return;
    for (int y=b.t;y<b.b;y++) for (int x=b.l;x<b.r;x++) pixel(p,x,y,color);
}
static void paint_fill(struct player *p,struct box b,uint32_t color)
{
    b=intersect(b,p->s.clip);b=intersect(b,(struct box){0,0,(int)p->w,(int)p->h});
    if(b.r<=b.l||b.b<=b.t||!spend(p,(unsigned)(b.r-b.l)*(unsigned)(b.b-b.t)))return;
    for(int y=b.t;y<b.b;y++)for(int x=b.l;x<b.r;x++)pen_pixel(p,x,y,color);
}
static int length(struct player *p,int v,int vertical)
{
    struct point a=point(p,0,0),b=point(p,vertical?0:v,vertical?v:0);
    return absval(vertical?b.y-a.y:b.x-a.x);
}
static void segment(struct player *p,struct point a,struct point b,int include_last)
{
    struct object pen=p->objects[p->s.pen]; if (pen.style==5) return;
    int dx=absval(b.x-a.x),dy=absval(b.y-a.y),sx=a.x<b.x?1:-1,sy=a.y<b.y?1:-1,err=dx-dy;
    if (!spend(p,(unsigned)max(dx,dy)+1)) return;
    int thick=max(1,length(p,pen.size,0));
    if (thick>64) { p->error=-EFBIG; return; }
    if(thick>1 && p->s.rop2 && p->s.rop2!=13){p->error=-ENOTSUP;return;}
    unsigned step=0;
    for (;;) {
        if (!include_last && a.x==b.x && a.y==b.y) break;
        int draw=pen.style==0 || (pen.style==1 && step%8<5) || (pen.style==2 && step%3==0) ||
                 (pen.style==3 && (step%11<5 || step%11==8)) ||
                 (pen.style==4 && (step%14<5 || step%14==8 || step%14==11));
        if (thick==1) {
            if(draw)pen_pixel(p,a.x,a.y,pen.color);
            else if(p->s.bkmode==2)pixel(p,a.x,a.y,p->s.bk);
        } else paint_fill(p,(struct box){a.x-thick/2,a.y-thick/2,a.x+(thick+1)/2,a.y+(thick+1)/2},pen.color);
        step++;
        if (p->error || (a.x==b.x && a.y==b.y)) break;
        int e=2*err; if (e>-dy) { err-=dy; a.x+=sx; } if (e<dx) { err+=dx; a.y+=sy; }
    }
}
static void shape(struct player *p,struct box b,int ellipse)
{
    struct object brush=p->objects[p->s.brush];
    if (b.r<=b.l || b.b<=b.t) return;
    if (!ellipse) {
        if(p->s.rop2 && p->s.rop2!=13 && p->objects[p->s.pen].style>0 && p->objects[p->s.pen].style<5){p->error=-ENOTSUP;return;}
        if (brush.style!=1) {
            struct box interior=b;
            if(p->s.rop2 && p->s.rop2!=13 && p->objects[p->s.pen].style!=5)
                interior=(struct box){b.l+1,b.t+1,b.r-1,b.b-1};
            paint_fill(p,interior,brush.color);
        }
        struct point a={b.l,b.t},c={b.r-1,b.b-1};
        if(a.x==c.x||a.y==c.y){segment(p,a,c,1);return;}
        segment(p,a,(struct point){c.x,a.y},0);segment(p,(struct point){c.x,a.y},c,0);
        segment(p,c,(struct point){a.x,c.y},0);segment(p,(struct point){a.x,c.y},a,0);return;
    }
    int w=b.r-b.l,h=b.b-b.t;
    if (w<=0 || h<=0) return;
    /* Evaluate only visible rows/pixels. Coordinates wider than this bound
     * cannot overflow the integer ellipse equation. */
    if (w>8192 || h>8192) { p->error=-EFBIG; return; }
    struct box c=intersect(b,(struct box){0,0,(int)p->w,(int)p->h});
    int64_t ww=(int64_t)w*w,hh=(int64_t)h*h;
    struct object pen=p->objects[p->s.pen];
    if (pen.style!=5 && (pen.style || length(p,pen.size,0)>1)) { p->error=-ENOTSUP; return; }
    if (!spend(p,(unsigned)max(0,c.r-c.l)*(unsigned)max(0,c.b-c.t))) return;
    for (int y=c.t;y<c.b;y++) for (int x=c.l;x<c.r;x++) {
        int64_t dx=2*(x-b.l)+1-w,dy=2*(y-b.t)+1-h;
        if (dx*dx*hh+dy*dy*ww>ww*hh) continue;
        int edge=(dx+2)*(dx+2)*hh+dy*dy*ww>ww*hh || (dx-2)*(dx-2)*hh+dy*dy*ww>ww*hh ||
                 dx*dx*hh+(dy+2)*(dy+2)*ww>ww*hh || dx*dx*hh+(dy-2)*(dy-2)*ww>ww*hh;
        if (edge && pen.style!=5) pen_pixel(p,x,y,pen.color);
        else if (brush.style!=1) pen_pixel(p,x,y,brush.color);
    }
}
static void polygon(struct player *p,const struct point *v,unsigned n,int closed)
{
    if(closed && p->objects[p->s.brush].style!=1 && p->s.rop2 && p->s.rop2!=13) {p->error=-ENOTSUP;return;}
    if (closed && p->objects[p->s.brush].style!=1) {
        /* Independent crossings/winding scan, bounded by output size * vertices. */
        int lo=(int)p->h,hi=0;
        for (unsigned k=0;k<n;k++) { lo=min(lo,v[k].y); hi=max(hi,v[k].y); }
        lo=max(0,lo); hi=min((int)p->h,hi);
        int *crossings=malloc(n*2*sizeof(int));
        if (!crossings) { p->error=-ENOMEM; return; }
        int *directions=crossings+n;
        for (int y=lo;y<hi && !p->error;y++) {
            unsigned count=0;
            if (!spend(p,n)) break;
            for (unsigned i=0,j=n-1;i<n;j=i++) {
                if ((v[i].y<=y && v[j].y>y) || (v[j].y<=y && v[i].y>y)) {
                    int x=v[i].x+(int)(((int64_t)y-v[i].y)*(v[j].x-v[i].x)/(v[j].y-v[i].y));
                    unsigned at=count++;
                    while (at && crossings[at-1]>x) {
                        if (!spend(p,1)) break;
                        crossings[at]=crossings[at-1]; directions[at]=directions[at-1]; at--;
                    }
                    if (p->error) break;
                    crossings[at]=x; directions[at]=v[j].y>v[i].y?1:-1;
                }
            }
            int winding=0,start=0;
            for (unsigned k=0;k<count && !p->error;k++) {
                int before=winding; winding=p->s.fill==2?winding+directions[k]:!winding;
                if (!before && winding) start=crossings[k];
                if (before && !winding) paint_fill(p,(struct box){start,y,crossings[k],y+1},p->objects[p->s.brush].color);
            }
        }
        free(crossings);
    }
    for (unsigned k=1;k<n && !p->error;k++) segment(p,v[k-1],v[k],!closed && k==n-1);
    if (closed && n>1) segment(p,v[n-1],v[0],0);
}
static int round_inside(struct box b,int rw,int rh,int x,int y)
{
    if(!inside(b,x,y))return 0;
    if(x>=b.l+rw/2 && x<b.r-rw/2)return 1;
    if(y>=b.t+rh/2 && y<b.b-rh/2)return 1;
    int64_t dx=2*(x<(b.l+b.r)/2?x-b.l:x-(b.r-rw))+1-rw;
    int64_t dy=2*(y<(b.t+b.b)/2?y-b.t:y-(b.b-rh))+1-rh;
    int64_t ww=(int64_t)rw*rw,hh=(int64_t)rh*rh;
    return dx*dx*hh+dy*dy*ww<=ww*hh;
}
static int rounded(struct player *p,struct box b,int rw,int rh)
{
    rw=min(absval(rw),b.r-b.l);rh=min(absval(rh),b.b-b.t);
    if(b.r<=b.l||b.b<=b.t)return 0;
    if(!rw||!rh){shape(p,b,0);return p->error;}
    if(rw>8192||rh>8192)return -EFBIG;
    struct object pen=p->objects[p->s.pen],brush=p->objects[p->s.brush];
    if(pen.style!=5 && (pen.style || length(p,pen.size,0)>1))return -ENOTSUP;
    struct box visible=intersect(b,(struct box){0,0,(int)p->w,(int)p->h});
    if(!spend(p,(unsigned)max(0,visible.r-visible.l)*(unsigned)max(0,visible.b-visible.t)))return p->error;
    for(int y=visible.t;y<visible.b;y++)for(int x=visible.l;x<visible.r;x++)if(round_inside(b,rw,rh,x,y)) {
        int edge=!round_inside(b,rw,rh,x-1,y)||!round_inside(b,rw,rh,x+1,y)||
                 !round_inside(b,rw,rh,x,y-1)||!round_inside(b,rw,rh,x,y+1);
        if(edge && pen.style!=5)pen_pixel(p,x,y,pen.color);
        else if(brush.style!=1)pen_pixel(p,x,y,brush.color);
    }
    return p->error;
}
static int save(struct player *p,int restore)
{
    if (!restore) { if (p->depth==SAVES) return -EFBIG; p->saved[p->depth++]=p->s; return 0; }
    int at=restore<0?(int)p->depth+restore:restore-1;
    if (at<0 || (unsigned)at>=p->depth) return -EINVAL;
    p->s=p->saved[at]; p->depth=(unsigned)at; return 0;
}
static int select_object(struct player *p,unsigned slot,int stock)
{
    if (stock) {
        /* fx-pointprint c35: GDI's EMF recorder references stock objects (ENHMETA_STOCK_OBJECT | index, as Windows);
         * DC_BRUSH (18) and DC_PEN (19) take a fresh DC's colours, white and black (Microsoft, SetDCBrushColor and
         * SetDCPenColor), as the stock white brush and black pen; fx-pointprint c36: a changed DC colour is recorded as a created
         * solid brush/pen that is then selected (Wine 10.0 emfdc.c), which the creation records below play. */
        if (slot==18) slot=0;
        else if (slot==19) slot=7;
        if (slot<=5) p->s.brush=slot;
        else if (slot<=8) p->s.pen=slot;
        else if (slot>=10 && slot<=17) p->s.font=slot;
        else return -ENOTSUP;
        return 0;
    }
    if (slot>=OBJECTS || !p->objects[slot].type) return -EINVAL;
    switch (p->objects[slot].type) { case 1:p->s.pen=slot;break; case 2:p->s.brush=slot;break; case 3:p->s.font=slot;break; default:return -EINVAL; }
    return 0;
}
static int new_object(struct player *p,unsigned slot,unsigned type,unsigned style,uint32_t color,int size,int bold)
{
    if (slot<18 || slot>=OBJECTS || p->objects[slot].type) return -EINVAL;
    if ((type==1 && style>5) || (type==2 && style>1)) return -ENOTSUP;
    if(type==1 && style && style!=5 && size>1)return -ENOTSUP;
    p->objects[slot]=(struct object){type,style,color,bounded(p,size),bold}; return p->error;
}
static int delete_object(struct player *p,unsigned slot,int deselect)
{
    if (slot<18 || slot>=OBJECTS || !p->objects[slot].type) return -EINVAL;
    /* fx-pointprint c36: an EMF written by Windows' GDI deletes the DC brush/pen colour object while it is still selected
     * (SetDCBrushColor in an enhanced metafile; Wine 10.0 emfdc.c EMFDC_SetDCBrushColor). The enhanced player then selects
     * the default object, as gdi32's own player does; a Windows metafile still refuses to delete a selected object. */
    if (deselect) {
        if (p->s.pen==slot) p->s.pen=7;
        if (p->s.brush==slot) p->s.brush=0;
        if (p->s.font==slot) p->s.font=13;
    }
    if (p->s.pen==slot || p->s.brush==slot || p->s.font==slot) return -EINVAL;
    for (unsigned k=0;k<p->depth;k++) if (p->saved[k].pen==slot || p->saved[k].brush==slot || p->saved[k].font==slot) return -EINVAL;
    p->objects[slot].type=0; return 0;
}
static int clip(struct player *p,struct box r,int exclude)
{
    if (!exclude) p->s.clip=intersect(p->s.clip,r);
    else { if (p->s.nholes==HOLES) return -EFBIG; p->s.holes[p->s.nholes++]=r; }
    return 0;
}
static int text(struct player *p,int x,int y,const uint8_t *str,unsigned n,int wide,
                unsigned flags,struct box r,const uint8_t *dx,int dxwide)
{
    if (flags & ~6u || p->s.align & ~31u || p->s.extra<0) return -ENOTSUP;
    if ((p->s.align&6)==4 || (p->s.align&24)==16) return -EINVAL;
    if (n>4096) return -EFBIG;
    struct state old=p->s;
    if (flags&2) fill(p,r,p->s.bk);
    if (flags&4) p->s.clip=intersect(p->s.clip,r);
    struct object f=p->objects[p->s.font];
    int height=max(1,length(p,f.size,1));
    if (height>512) { p->s=old; return -EFBIG; }
    struct point origin=point(p,0,0),axes=point(p,absval(f.size),absval(f.size));
    if (axes.x<origin.x || axes.y<origin.y) { p->s=old; return -ENOTSUP; }
    const unsigned char *font=paint_default_font+(f.bold?3135:0);
    int *widths=malloc((n?n:1)*sizeof(*widths)),total=0;
    if (!widths) { p->s=old; return -ENOMEM; }
    for (unsigned k=0;k<n;k++) {
        unsigned c=wide?u16(str+2*k):str[k]; if (c<32 || c>126) { free(widths); p->s=old; return -ENOTSUP; }
        if (dx && (dxwide?i32(dx+4*k):i16(dx+2*k))<0) { free(widths); p->s=old; return -ENOTSUP; }
        widths[k]=dx?length(p,dxwide?i32(dx+4*k):i16(dx+2*k),0):max(1,length(p,(int)divide((int64_t)font[c-32]*absval(f.size),16)+p->s.extra,0));
        if (widths[k]>COORD-total) { free(widths); p->s=old; return -EFBIG; }
        total+=widths[k];
    }
    struct point at=point(p,(p->s.align&1)?p->s.x:x,(p->s.align&1)?p->s.y:y);
    if ((p->s.align&6)==6) at.x-=total/2; else if (p->s.align&2) at.x-=total;
    if ((p->s.align&24)==24) at.y-=height*3/4; else if (p->s.align&8) at.y-=height;
    if (p->s.bkmode==2 && !(flags&2)) fill(p,(struct box){at.x,at.y,at.x+total,at.y+height},p->s.bk);
    for (unsigned k=0;k<n && !p->error;k++) {
        unsigned c=wide?u16(str+2*k):str[k],base=95+(c-32)*32;
        int gw=max(1,length(p,(int)divide((int64_t)font[c-32]*absval(f.size),16),0));
        struct box b=intersect((struct box){at.x,at.y,at.x+gw,at.y+height},(struct box){0,0,(int)p->w,(int)p->h});
        if (!spend(p,(unsigned)max(0,b.r-b.l)*(unsigned)max(0,b.b-b.t))) break;
        for (int yy=b.t;yy<b.b;yy++) for (int xx=b.l;xx<b.r;xx++) {
            unsigned row=(unsigned)(yy-at.y)*16/(unsigned)height,col=(unsigned)(xx-at.x)*font[c-32]/(unsigned)gw;
            if (u16(font+base+row*2)&(0x8000u>>col)) pixel(p,xx,yy,p->s.text);
        }
        at.x+=widths[k];
    }
    p->s=old;
    if (p->s.align&1) { /* update the logical current position, respecting dx */
        int64_t advance=0;
        for (unsigned k=0;k<n;k++) advance+=dx?(dxwide?i32(dx+4*k):i16(dx+2*k)):divide((int64_t)font[(wide?u16(str+2*k):str[k])-32]*absval(f.size),16)+p->s.extra;
        p->s.x=bounded(p,(int64_t)p->s.x+advance);
    }
    free(widths);
    return p->error;
}
static int dib(struct player *p,const uint8_t *info,unsigned ni,const uint8_t *bits,unsigned nb,
               int x,int y,int w,int h,int sx,int sy,int sw,int sh,unsigned usage,uint32_t rop)
{
    if (usage) return -ENOTSUP;
    if (ni<40 || u32(info)<40 || u32(info)>ni) return -EINVAL;
    if (u32(info+16)>3) return -ENOTSUP;
    int iw=i32(info+4),ih=i32(info+8);
    if (iw<=0 || iw>(int)DU_META_SIDE || ih==0 || ih<-(int)DU_META_SIDE || ih>(int)DU_META_SIDE ||
        (uint64_t)iw*(unsigned)absval(ih)>DU_META_PIXELS) return -EFBIG;
    if (sx<0 || sy<0 || sw<=0 || sh<=0 || sw>iw-sx || sh>absval(ih)-sy) return -ENOTSUP;
    /* clip_dib_decode accepts one packed DIB. EMF uses independent offsets. */
    uint8_t *packed=NULL; const uint8_t *data=info; unsigned bytes=ni;
    if (bits) {
        if (ni>DU_META_BYTES-nb) return -EFBIG;
        packed=malloc(ni+nb); if (!packed) return -ENOMEM;
        memcpy(packed,info,ni); memcpy(packed+ni,bits,nb); data=packed; bytes=ni+nb;
    }
    uint32_t *pixels=NULL; unsigned dw=0,dh=0;
    int e=clip_dib_decode(data,bytes,&pixels,&dw,&dh); free(packed); if (e) return e;
    struct point a=point(p,x,y),b=point(p,bounded(p,(int64_t)x+w),bounded(p,(int64_t)y+h));
    struct box r=intersect(box(a,b),(struct box){0,0,(int)p->w,(int)p->h});
    if (a.x!=b.x && a.y!=b.y && spend(p,(unsigned)max(0,r.r-r.l)*(unsigned)max(0,r.b-r.t))) {
        for (int yy=r.t;yy<r.b;yy++) for (int xx=r.l;xx<r.r;xx++) {
            unsigned ix=(unsigned)((int64_t)(a.x<b.x?xx-a.x:a.x-1-xx)*sw/absval(b.x-a.x));
            unsigned iy=(unsigned)((int64_t)(a.y<b.y?yy-a.y:a.y-1-yy)*sh/absval(b.y-a.y));
            /* DIB source origin is bottom-left for positive heights. */
            unsigned source_y=ih>0?dh-(unsigned)sy-(unsigned)sh+iy:(unsigned)sy+iy;
            uint32_t source=pixels[(size_t)source_y*dw+(unsigned)sx+ix];
            pixel(p,xx,yy,raster((rop>>16)&255,p->objects[p->s.brush].color,source,p->px[(size_t)yy*p->w+(unsigned)xx]));
        }
    }
    free(pixels); return p->error;
}
static int wmf_record(struct player *p,unsigned f,const uint8_t *r,unsigned n)
{
#define NEED(k) do { if (n<(k)) return -EINVAL; } while (0)
#define S(k) i16(r+2*(k))
    struct state *s=&p->s;
    switch (f) {
    case M_SAVEDC:return save(p,0);
    case M_RESTOREDC:NEED(2);if (!S(0)) return -EINVAL;return save(p,S(0));
    case M_SETMAPMODE:NEED(2);if (S(0)<1 || S(0)>8) return -EINVAL;s->mode=S(0);break;
    case M_SETBKMODE:NEED(2);if (S(0)!=1 && S(0)!=2) return -EINVAL;s->bkmode=(unsigned)S(0);break;
    case M_SETROP2:NEED(2);if (S(0)<1 || S(0)>16) return -EINVAL;s->rop2=(unsigned)S(0);break;
    case M_SETPOLYFILLMODE:NEED(2);if (S(0)!=1 && S(0)!=2) return -EINVAL;s->fill=(unsigned)S(0);break;
    case M_SETSTRETCHBLTMODE:NEED(2);if (S(0)!=3) return -ENOTSUP;break;
    case M_SETTEXTCHAREXTRA:NEED(2);s->extra=S(0);break;
    case M_SETTEXTALIGN:NEED(2);s->align=u16(r);break;
    case M_SETBKCOLOR:NEED(4);if (r[3]) return -ENOTSUP;s->bk=rgb(r);break;
    case M_SETTEXTCOLOR:NEED(4);if (r[3]) return -ENOTSUP;s->text=rgb(r);break;
    case M_SETWINDOWORG:NEED(4);s->wx=S(1);s->wy=S(0);break;
    case M_SETWINDOWEXT:NEED(4);if (!S(1) || !S(0)) return -EINVAL;if (s->mode>=7) { s->ww=S(1);s->wh=S(0); }break;
    case M_SETVIEWPORTORG:NEED(4);s->vx=S(1);s->vy=S(0);break;
    case M_SETVIEWPORTEXT:NEED(4);if (!S(1) || !S(0)) return -EINVAL;if (s->mode>=7) { s->vw=S(1);s->vh=S(0); }break;
    case M_OFFSETWINDOWORG:NEED(4);s->wx=bounded(p,(int64_t)s->wx+S(1));s->wy=bounded(p,(int64_t)s->wy+S(0));break;
    case M_OFFSETVIEWPORTORG:NEED(4);s->vx=bounded(p,(int64_t)s->vx+S(1));s->vy=bounded(p,(int64_t)s->vy+S(0));break;
    case M_MOVETO:NEED(4);s->x=S(1);s->y=S(0);break;
    case M_LINETO:NEED(4);segment(p,point(p,s->x,s->y),point(p,S(1),S(0)),0);s->x=S(1);s->y=S(0);break;
    case M_RECTANGLE:case M_ELLIPSE:case M_INTERSECTCLIPRECT:case M_EXCLUDECLIPRECT: {
        NEED(8);struct box b=box(point(p,S(3),S(2)),point(p,S(1),S(0)));
        if (f==M_INTERSECTCLIPRECT || f==M_EXCLUDECLIPRECT) return clip(p,b,f==M_EXCLUDECLIPRECT);
        shape(p,b,f==M_ELLIPSE);break;
    }
    case M_SETPIXEL:NEED(8);if (r[3]) return -ENOTSUP;{ struct point a=point(p,S(3),S(2));pixel(p,a.x,a.y,rgb(r)); }break;
    case M_ROUNDRECT:NEED(12);return rounded(p,box(point(p,S(5),S(4)),point(p,S(3),S(2))),length(p,S(1),0),length(p,S(0),1));
    case M_PATBLT: {
        NEED(12);unsigned table=(u32(r)>>16)&255;
        /* PatBlt cannot read a source bitmap. Refuse source-dependent ROPs. */
        if((table&0x33u)!=((table>>2)&0x33u))return -EINVAL;
        struct box b=intersect(box(point(p,S(5),S(4)),point(p,S(5)+S(3),S(4)+S(2))),(struct box){0,0,(int)p->w,(int)p->h});
        if(!spend(p,(unsigned)max(0,b.r-b.l)*(unsigned)max(0,b.b-b.t)))return p->error;
        for(int y=b.t;y<b.b;y++)for(int x=b.l;x<b.r;x++)pixel(p,x,y,raster(table,p->objects[p->s.brush].color,0,p->px[(size_t)y*p->w+(unsigned)x]));
        break;
    }
    case M_POLYGON:case M_POLYLINE: {
        NEED(2);unsigned k=u16(r);if (!k || k>POINTS) return -EFBIG;if (k>(n-2)/4) return -EINVAL;
        struct point *v=malloc(k*sizeof(*v));if (!v) return -ENOMEM;
        for (unsigned i=0;i<k;i++) v[i]=point(p,S(1+2*i),S(2+2*i));
        polygon(p,v,k,f==M_POLYGON);free(v);break;
    }
    case M_TEXTOUT: {
        NEED(2);unsigned k=u16(r),at=2+((k+1)&~1u);if (at>n || n-at<4) return -EINVAL;
        return text(p,i16(r+at+2),i16(r+at),r+2,k,0,0,(struct box){0},NULL,0);
    }
    case M_EXTTEXTOUT: {
        NEED(8);unsigned k=u16(r+4),flags=u16(r+6),at=8;struct box b={0};
        if (flags&6) { NEED(16);b=box(point(p,S(4),S(5)),point(p,S(6),S(7)));at=16; }
        unsigned end=at+((k+1)&~1u);if (end>n) return -EINVAL;
        const uint8_t *dx=NULL;if (n>end) { if (k>(n-end)/2) return -EINVAL;dx=r+end; }
        return text(p,S(1),S(0),r+at,k,0,flags,b,dx,0);
    }
    case M_CREATEPENINDIRECT:case M_CREATEBRUSHINDIRECT:case M_CREATEFONTINDIRECT: {
        unsigned slot=18;while (slot<OBJECTS && p->objects[slot].type) slot++;if (slot==OBJECTS) return -EFBIG;
        if (f==M_CREATEPENINDIRECT) { NEED(10);if (r[9]) return -ENOTSUP;return new_object(p,slot,1,u16(r),rgb(r+6),S(1),0); }
        if (f==M_CREATEBRUSHINDIRECT) { NEED(8);if (r[5]) return -ENOTSUP;return new_object(p,slot,2,u16(r),rgb(r+2),0,0); }
        /* fx-pointprint c34: lfWidth (S(1)) is accepted and the bundled face keeps its own advances; Windows 98's stock
         * LOGFONTs carry their natural widths (SYSTEM_FONT 16x7), which GDI's recorder writes when the stock font is
         * selected again (docs/design/native-metafile.md). */
        NEED(18);if (S(2) || S(3) || r[10] || r[11] || r[12] || r[13]>1) return -ENOTSUP;
        return new_object(p,slot,3,0,0,S(0)?S(0):16,S(4)>=700);
    }
    case M_SELECTOBJECT:NEED(2);return select_object(p,u16(r)&0x8000?u16(r)&0x7fff:u16(r)+18,!!(u16(r)&0x8000));
    case M_DELETEOBJECT:NEED(2);return delete_object(p,u16(r)+18,0);
    case M_STRETCHDIB:NEED(22);return dib(p,r+22,n-22,NULL,0,S(10),S(9),S(8),S(7),S(6),S(5),S(4),S(3),u16(r+4),u32(r));
    case M_DIBSTRETCHBLT:NEED(20);return dib(p,r+20,n-20,NULL,0,S(9),S(8),S(7),S(6),S(5),S(4),S(3),S(2),0,u32(r));
    case M_DIBBITBLT:NEED(16);return dib(p,r+16,n-16,NULL,0,S(7),S(6),S(5),S(4),S(3),S(2),S(5),S(4),0,u32(r));
    case M_ESCAPE:
        /* [MS-WMF] META_ESCAPE_ENHANCED_METAFILE stores an EMF copy for
         * lossless round trips; the following WMF records draw the picture. */
        NEED(8);if (u16(r)!=15 || u16(r+2)<34 || u16(r+2)>n-4 || u32(r+4)!=0x43464d57u) return -ENOTSUP;
        break;
    default:return -ENOTSUP;
    }
    return p->error;
#undef S
#undef NEED
}
static int emf_record(struct player *p,unsigned f,const uint8_t *r,unsigned n)
{
#define NEED(k) do { if (n<(k)) return -EINVAL; } while (0)
#define L(k) i32(r+(k))
    struct state *s=&p->s;
    switch (f) {
    case E_SETMAPMODE:NEED(12);if (L(8)<1 || L(8)>8) return -EINVAL;s->mode=L(8);break;
    case E_SETWINDOWEXTEX:case E_SETVIEWPORTEXTEX:
        NEED(16);if (!L(8) || !L(12)) return -EINVAL;
        if (s->mode>=7) { if (f==E_SETWINDOWEXTEX) { s->ww=bounded(p,L(8));s->wh=bounded(p,L(12)); }
                         else { s->vw=bounded(p,L(8));s->vh=bounded(p,L(12)); } }break;
    case E_SETWINDOWORGEX:case E_SETVIEWPORTORGEX:
        NEED(16);if (f==E_SETWINDOWORGEX) { s->wx=bounded(p,L(8));s->wy=bounded(p,L(12)); }
                 else { s->vx=bounded(p,L(8));s->vy=bounded(p,L(12)); }break;
    case E_SETBKMODE:NEED(12);if (L(8)!=1 && L(8)!=2) return -EINVAL;s->bkmode=u32(r+8);break;
    case E_SETPOLYFILLMODE:NEED(12);if (L(8)!=1 && L(8)!=2) return -EINVAL;s->fill=u32(r+8);break;
    case E_SETROP2:NEED(12);if (L(8)<1 || L(8)>16) return -EINVAL;s->rop2=(unsigned)L(8);break;
    case E_SETSTRETCHBLTMODE:NEED(12);if (L(8)!=3) return -ENOTSUP;break;
    case E_SETTEXTALIGN:NEED(12);s->align=u32(r+8);break;
    case E_SETTEXTCOLOR:NEED(12);if (r[11]) return -ENOTSUP;s->text=rgb(r+8);break;
    case E_SETBKCOLOR:NEED(12);if (r[11]) return -ENOTSUP;s->bk=rgb(r+8);break;
    case E_SAVEDC:return save(p,0);
    case E_RESTOREDC:NEED(12);if (!L(8)) return -EINVAL;return save(p,L(8));
    case E_MOVETOEX:NEED(16);s->x=bounded(p,L(8));s->y=bounded(p,L(12));break;
    case E_LINETO:NEED(16);segment(p,point(p,s->x,s->y),point(p,L(8),L(12)),0);s->x=bounded(p,L(8));s->y=bounded(p,L(12));break;
    case E_SETPIXELV:NEED(20);if (r[19]) return -ENOTSUP;{ struct point a=point(p,L(8),L(12));pixel(p,a.x,a.y,rgb(r+16)); }break;
    case E_ROUNDRECT:NEED(32);return rounded(p,box(point(p,L(8),L(12)),point(p,L(16),L(20))),length(p,bounded(p,L(24)),0),length(p,bounded(p,L(28)),1));
    case E_RECTANGLE:case E_ELLIPSE:case E_INTERSECTCLIPRECT:case E_EXCLUDECLIPRECT: {
        NEED(24);struct box b=box(point(p,L(8),L(12)),point(p,L(16),L(20)));
        if (f==E_INTERSECTCLIPRECT || f==E_EXCLUDECLIPRECT) return clip(p,b,f==E_EXCLUDECLIPRECT);
        shape(p,b,f==E_ELLIPSE);break;
    }
    case E_POLYGON:case E_POLYLINE:case E_POLYGON16:case E_POLYLINE16: {
        NEED(28);unsigned k=u32(r+24),step=f>=E_POLYGON16?4:8;
        if (!k || k>POINTS) return -EFBIG;if (k>(n-28)/step) return -EINVAL;
        struct point *v=malloc(k*sizeof(*v));if (!v) return -ENOMEM;
        for (unsigned i=0;i<k;i++) { const uint8_t *q=r+28+i*step;v[i]=point(p,step==4?i16(q):i32(q),step==4?i16(q+2):i32(q+4)); }
        polygon(p,v,k,f==E_POLYGON || f==E_POLYGON16);free(v);break;
    }
    case E_CREATEPEN:NEED(28);if (r[27]) return -ENOTSUP;if (!u32(r+8) || u32(r+8)>OBJECTS-18) return -EINVAL;return new_object(p,u32(r+8)+17,1,u32(r+12),rgb(r+24),L(16),0);
    case E_CREATEBRUSHINDIRECT:NEED(24);if (r[19]) return -ENOTSUP;if (!u32(r+8) || u32(r+8)>OBJECTS-18) return -EINVAL;return new_object(p,u32(r+8)+17,2,u32(r+12),rgb(r+16),0,0);
    case E_EXTCREATEFONTINDIRECTW:
        /* fx-pointprint c34: lfWidth (L(16)) accepted as in the WMF record above */
        NEED(104);if (!u32(r+8) || u32(r+8)>OBJECTS-18) return -EINVAL;if (L(20) || L(24) || r[32] || r[33] || r[34] || r[35]>1) return -ENOTSUP;
        return new_object(p,u32(r+8)+17,3,0,0,L(12)?L(12):16,L(28)>=700);
    case E_SELECTOBJECT:NEED(12);if (!(u32(r+8)&0x80000000u) && (!u32(r+8) || u32(r+8)>OBJECTS-18)) return -EINVAL;return select_object(p,u32(r+8)&0x80000000u?u32(r+8)&0x7fffffffu:u32(r+8)+17,!!(u32(r+8)&0x80000000u));
    case E_DELETEOBJECT:NEED(12);if (!u32(r+8) || u32(r+8)>OBJECTS-18) return -EINVAL;return delete_object(p,u32(r+8)+17,1);
    case E_EXTTEXTOUTA:case E_EXTTEXTOUTW: {
        NEED(76);unsigned k=u32(r+44),offset=u32(r+48),flags=u32(r+52),dx=u32(r+72),wide=f==E_EXTTEXTOUTW;
        /* GM_COMPATIBLE text scaling must be unity; transforms need a later backend. */
        if (u32(r+24)!=1 || u32(r+28)!=0x3f800000u || u32(r+32)!=0x3f800000u) return -ENOTSUP;
        if (offset<76 || offset>n || k>(n-offset)/(wide?2:1) || (dx && (dx<76 || dx>n || k>(n-dx)/4))) return -EINVAL;
        struct box b=box(point(p,L(56),L(60)),point(p,L(64),L(68)));
        return text(p,L(36),L(40),r+offset,k,(int)wide,flags,b,dx?r+dx:NULL,1);
    }
    case E_STRETCHDIBITS: {
        NEED(80);unsigned off=u32(r+48),ni=u32(r+52),ob=u32(r+56),nb=u32(r+60);
        if (off<80 || off>n || ni>n-off || ob<80 || ob>n || nb>n-ob || (off<ob+nb && ob<off+ni)) return -EINVAL;
        return dib(p,r+off,ni,r+ob,nb,L(24),L(28),L(72),L(76),L(32),L(36),L(40),L(44),u32(r+64),u32(r+68));
    }
    case E_GDICOMMENT:NEED(12);if (u32(r+8)>n-12) return -EINVAL;
        if (u32(r+8)>=4 && u32(r+12)==0x2b464d45u) return -ENOTSUP;break; /* metadata, never drawing instructions */
    default:return -ENOTSUP;
    }
    return p->error;
#undef L
#undef NEED
}
/* Structural validation before any output allocation. The full stream must end
 * with EOF, and every record participates in the count/work bounds. */
static int validate(const uint8_t *b,size_t n,int emf,unsigned *start)
{
    if (n>DU_META_BYTES) return -EFBIG;
    if (emf) {
        if (n<88 || u32(b)!=E_HEADER || u32(b+4)<88 || (u32(b+4)&3) || u32(b+4)>n ||
            u32(b+40)!=0x464d4520u || u32(b+48)!=n || u16(b+56)>OBJECTS-17) return -EINVAL;
        *start=u32(b+4);
    } else {
        if (n<18 || (u16(b)!=1 && u16(b)!=2) || u16(b+2)!=9 || (u16(b+4)!=0x100 && u16(b+4)!=0x300) ||
            n%2 || u32(b+6)!=n/2 || u16(b+10)>OBJECTS-18) return -EINVAL;
        *start=18;
    }
    size_t at=*start;unsigned count=emf?1:0;
    while (at<n) {
        if (++count>RECORDS) return -EFBIG;
        unsigned head=emf?8:6;
        if (n-at<head) return -EINVAL;
        uint32_t size=u32(b+at+(emf?4:0)),f=emf?u32(b+at):u16(b+at+4);
        if (!emf) { if (size>(n-at)/2) return -EINVAL;size*=2; }
        if (size<head || size>n-at || (emf && size%4)) return -EINVAL;
        if (f==(emf?E_EOF:M_EOF)) {
            if (at+size!=n || (emf && (size<20 || count!=u32(b+52))) || (!emf && size!=6)) return -EINVAL;
            return 0;
        }
        at+=size;
    }
    return -EINVAL;
}
static int dimensions(int64_t w,int64_t h,unsigned *ow,unsigned *oh)
{
    if (w<=0 || h<=0) return -EINVAL;
    if (w>8192 || h>8192) return -EFBIG;
    unsigned step=1;
    while ((w+step-1)/step>DU_META_SIDE || (h+step-1)/step>DU_META_SIDE ||
           (uint64_t)((w+step-1)/step)*((h+step-1)/step)>DU_META_PIXELS) step++;
    *ow=(unsigned)((w+step-1)/step);*oh=(unsigned)((h+step-1)/step);return 0;
}
int du_metafile_render(unsigned format,const void *bytes,size_t n,int mode,int xext,int yext,
                       uint32_t **pixels,unsigned *width,unsigned *height)
{
    if (!pixels || !width || !height) return -EINVAL;
    *pixels=NULL;*width=*height=0;
    const uint8_t *b=bytes;int emf=format==14,place=0,px=0,py=0,pw=0,ph=0,units=0;
    if (!b || (format!=0 && format!=3 && format!=14)) return -EINVAL;
    if (n>DU_META_BYTES) return -EFBIG;
    if (format==3) { if (n<12) return -EINVAL;mode=i32(b);xext=i32(b+4);yext=i32(b+8);b+=12;n-=12; }
    if (!mode) mode=8;
    if (mode<1 || mode>8 || xext < -COORD || xext>COORD || yext < -COORD || yext>COORD) return -EINVAL;
    if (!emf && n>=22 && u32(b)==0x9ac6cdd7u) {
        unsigned checksum=0;for (unsigned k=0;k<10;k++) checksum^=u16(b+2*k);
        if (checksum!=u16(b+20) || !u16(b+14)) return -EINVAL;
        px=i16(b+6);py=i16(b+8);pw=i16(b+10)-px;ph=i16(b+12)-py;units=(int)u16(b+14);
        if (pw<=0 || ph<=0) return -EINVAL;
        place=1;b+=22;n-=22;
    }
    unsigned start=0;int e=validate(b,n,emf,&start);if (e) return e;
    struct player *p=calloc(1,sizeof(*p));if (!p) return -ENOMEM;
    p->emf=emf;p->work=WORK;
    for (unsigned k=0;k<=5;k++) p->objects[k]=(struct object){2,k==5?1:0,k==0?0xffffff:k==1?0xc0c0c0:k==2?0x808080:k==3?0x404040:0,0,0};
    for (unsigned k=6;k<=8;k++) p->objects[k]=(struct object){1,k==8?5:0,k==6?0xffffff:0,0,0};
    /* fx-pointprint c36: Windows 98's stock fonts, as gdi32's table (font.c stock_specs, GDI.EXE of Windows 98 SE): the
     * LOGFONT height (0 takes the preview's 16) and weight; SYSTEM_FONT (the font of a fresh DC) is 16 high and bold. Slot
     * 15 is DEFAULT_PALETTE, never selected as a font. */
    static const struct { int size,bold; } stock_font[8]={{12,0},{12,0},{12,0},{16,1},{16,0},{16,0},{15,0},{-11,0}};
    for (unsigned k=10;k<=17;k++) p->objects[k]=(struct object){3,0,0,stock_font[k-10].size,stock_font[k-10].bold};
    p->s=(struct state){.mode=emf?1:mode,.ww=1,.wh=1,.vw=1,.vh=1,.pen=7,.brush=0,.font=13,.bk=0xffffff,.bkmode=2,.fill=1};
    p->dpmx=p->dpmy=377953; /* 96 dpi, pixels per 100 m */
    int64_t natural_w=0,natural_h=0;
    if (emf) {
        int64_t dx=i32(b+72),dy=i32(b+76),mx=i32(b+80),my=i32(b+84);
        if (dx<=0 || dy<=0 || mx<=0 || my<=0 || dx>COORD || dy>COORD || mx>COORD || my>COORD) { e=-EINVAL;goto done; }
        p->dpmx=dx*100000/mx;p->dpmy=dy*100000/my;
        if (p->dpmx>COORD || p->dpmy>COORD) { e=-EFBIG;goto done; }
        int64_t l=i32(b+24),t=i32(b+28),r=i32(b+32),bottom=i32(b+36);
        if (l < -COORD || t < -COORD || r>COORD || bottom>COORD || r<l || bottom<t) { e=-EINVAL;goto done; }
        p->fx=divide(l*dx,mx*100);p->fy=divide(t*dy,my*100);
        p->fw=divide((r-l)*dx,mx*100);p->fh=divide((bottom-t)*dy,my*100);
        natural_w=divide((r-l)*96,2540);natural_h=divide((bottom-t)*96,2540);
        if (!p->fw || !p->fh) {
            p->fx=i32(b+8);p->fy=i32(b+12);p->fw=(int64_t)i32(b+16)-p->fx+1;p->fh=(int64_t)i32(b+20)-p->fy+1;
            natural_w=p->fw;natural_h=p->fh;
        }
    } else {
        int wx=place?px:0,wy=place?py:0,ww=place?pw:0,wh=place?ph:0,effective=mode,found_mode=0;
        /* Find the producer's initial logical rectangle, even when mapping
         * records precede the first shape. No drawing inference or handles. */
        for (size_t at=start;at<n;) {
            unsigned size=u32(b+at)*2,f=u16(b+at+4);const uint8_t *r=b+at+6;
            if (!found_mode && f==M_SETMAPMODE && size>=8) {
                effective=i16(r);found_mode=1;if (effective<1 || effective>8) { e=-EINVAL;goto done; }
            }
            if (!place && f==M_SETWINDOWORG && size>=10) { wx=i16(r+2);wy=i16(r); }
            if (!place && f==M_SETWINDOWEXT && size>=10) { ww=i16(r+2);wh=i16(r);break; }
            at+=size;
        }
        if (!ww || !wh) { ww=xext;wh=yext; }
        if (!ww || !wh) { e=-ENOTSUP;goto done; }
        if (place) { natural_w=divide((int64_t)pw*96,units);natural_h=divide((int64_t)ph*96,units); }
        else if (xext>0 && yext>0) {
            static const int units_inch[]={0,96,254,2540,100,1000,1440,2540,2540};
            natural_w=divide((int64_t)xext*96,units_inch[mode]);natural_h=divide((int64_t)yext*96,units_inch[mode]);
        } else {
            natural_w=absval(ww);natural_h=absval(wh);
            if (effective<7) {
                static const int units_inch[]={0,96,254,2540,100,1000,1440};
                natural_w=divide(natural_w*96,units_inch[effective]);natural_h=divide(natural_h*96,units_inch[effective]);
            } else if (mode==7 && xext<0 && yext<0) natural_h=divide(natural_w*-(int64_t)yext,-(int64_t)xext);
        }
        e=dimensions(natural_w>0?natural_w:1,natural_h>0?natural_h:1,&p->w,&p->h);if (e) goto done;
        p->s.mode=effective;
        if (effective>=7) { p->s.wx=wx;p->s.wy=wy;p->s.ww=ww;p->s.wh=wh;p->s.vw=(int)p->w;p->s.vh=(int)p->h;p->fw=p->w;p->fh=p->h; }
        else {
            p->s.wx=wx;p->s.wy=wy;p->fx=0;p->fy=0;
            static const int units_inch[]={0,96,254,2540,100,1000,1440};
            p->fw=divide((int64_t)ww*96,units_inch[effective]);p->fh=divide((int64_t)wh*96,units_inch[effective]);
            if (effective!=1) p->fh=-p->fh;
        }
    }
    if (!p->w) { e=dimensions(natural_w,natural_h,&p->w,&p->h);if (e) goto done; }
    if (!p->fw || !p->fh || p->fx < -COORD || p->fx>COORD || p->fy < -COORD || p->fy>COORD ||
        p->fw < -COORD || p->fw>COORD || p->fh < -COORD || p->fh>COORD) { e=-EFBIG;goto done; }
    p->s.clip=(struct box){0,0,(int)p->w,(int)p->h};
    p->px=malloc((size_t)p->w*p->h*4);if (!p->px) { e=-ENOMEM;goto done; }
    for (size_t k=0;k<(size_t)p->w*p->h;k++) p->px[k]=0xffffff;
    for (size_t at=start;at<n;) {
        unsigned size=emf?u32(b+at+4):u32(b+at)*2,f=emf?u32(b+at):u16(b+at+4);
        if (f==(emf?E_EOF:M_EOF)) break;
        e=emf?emf_record(p,f,b+at,size):wmf_record(p,f,b+at+6,size-6);
        /* Handlers that return directly (for example clipping) must not hide
         * the sticky coordinate/work limit error, even just before EOF. */
        if (!e) e=p->error;
        if (e) break;
        at+=size;
    }
    if (!e) { *pixels=p->px;*width=p->w;*height=p->h;p->px=NULL; }
done:
    free(p->px);free(p);return e;
}
int du_palette_preview(const void *bytes,size_t n,uint32_t **pixels,unsigned *width,unsigned *height)
{
    if (!pixels || !width || !height) return -EINVAL;
    *pixels=NULL;*width=*height=0;const uint8_t *b=bytes;
    if (!b || n<4 || u16(b)!=0x300) return -EINVAL;
    unsigned count=u16(b+2);if (!count || count>256 || n!=4+4*count) return -EINVAL;
    for (unsigned k=0;k<count;k++) { if (b[7+4*k]&~7u) return -EINVAL; if (b[7+4*k]&2) return -ENOTSUP; }
    unsigned cols=count<16?count:16,rows=(count+15)/16,w=cols*20,h=rows*20;
    uint32_t *out=malloc((size_t)w*h*4);if (!out) return -ENOMEM;
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
        unsigned k=y/20*16+x/20;
        out[(size_t)y*w+x]=k>=count?0xffffff:x%20==0 || y%20==0?0x808080:rgb(b+4+4*k);
    }
    *pixels=out;*width=w;*height=h;return 0;
}
