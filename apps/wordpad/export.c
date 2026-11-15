/* SPDX-License-Identifier: MIT
 * Word 6 and Windows Write export. Microsoft Word 6 Binary File Format,
 * Windows 3.1 SDK .WRI Write File Format, and MS-CFB (references in wordpad.md).
 * A failed conversion never publishes a partial or silently stripped file.
 */
#include "rich.h"
#include "image.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#define EX_LIMIT (64u*1024u*1024u)
struct bytes { uint8_t *p; size_t n,cap; int error; };
struct property { uint32_t from,to; uint8_t p[128]; unsigned n,pic; };
struct properties { struct property *p; unsigned n,cap; };
static void w16(uint8_t *p,unsigned n) { p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8); }
static void w32(uint8_t *p,uint32_t n) { w16(p,n);w16(p+2,n>>16); }
static size_t add(struct bytes *b,const void *p,size_t n)
{
    size_t at=b->n;
    if (b->error) return at;
    if (n>EX_LIMIT-b->n) { b->error=-EFBIG;return at; }
    if (b->n+n>b->cap) {
        size_t cap=b->cap ? b->cap : 4096;
        while (cap<b->n+n) cap*=2;
        uint8_t *q=realloc(b->p,cap); if (!q) { b->error=-ENOMEM;return at; }
        b->p=q;b->cap=cap;
    }
    if (p) memcpy(b->p+b->n,p,n);else memset(b->p+b->n,0,n);
    b->n+=n;return at;
}
static void align(struct bytes *b,unsigned n) { (void)add(b,NULL,(n-b->n%n)%n); }
static int prop(struct properties *v,uint32_t from,uint32_t to,const uint8_t *p,unsigned n,int merge)
{
    if (from==to) return 0;
    if (n>sizeof(v->p[0].p)) return -EFBIG;
    if (merge && v->n && v->p[v->n-1].to==from && v->p[v->n-1].n==n && !memcmp(v->p[v->n-1].p,p,n)) { v->p[v->n-1].to=to;return 0; }
    if (v->n==v->cap) {
        unsigned cap=v->cap ? v->cap*2 : 32;
        if ((size_t)cap*sizeof(*v->p)>EX_LIMIT) return -EFBIG;
        struct property *q=realloc(v->p,(size_t)cap*sizeof(*q));if (!q) return -ENOMEM;
        v->p=q;v->cap=cap;
    }
    struct property *q=&v->p[v->n++];q->from=from;q->to=to;q->n=n;q->pic=0;memcpy(q->p,p,n);return 0;
}
static int ansi(const struct wp_doc *d,size_t at,uint8_t *out)
{
    size_t end=wp_next(d,at); const uint8_t *s=(const uint8_t *)d->text+at; unsigned u=*s;
    if (end-at>1) { u=*s & (end-at==2 ? 31u : end-at==3 ? 15u : 7u); for (size_t i=1;i<end-at;i++) u=(u<<6)|(s[i]&63u); }
    if (u<128 || (u>=160 && u<=255)) { *out=(uint8_t)u;return 0; }
    for (unsigned i=128;i<160;i++) if (wp_cp1252(i)==u) { *out=(uint8_t)i;return 0; }
    return -EILSEQ;
}
static unsigned chprop(const struct wp_doc *d,const struct wp_cattr *a,uint8_t *p,int word)
{
    if (a->size>255 || (!word && (a->flags&WP_STRIKE || a->color))) return 0;
    if (!word) {
        memset(p,0,6);p[0]=1;p[1]=(uint8_t)((a->font<<2)|(a->flags&3));p[2]=(uint8_t)a->size;p[3]=!!(a->flags&WP_UNDERLINE);return 6;
    }
    unsigned n=0;
    p[n++]=85;p[n++]=!!(a->flags&WP_BOLD);p[n++]=86;p[n++]=!!(a->flags&WP_ITALIC);
    p[n++]=87;p[n++]=!!(a->flags&WP_STRIKE);p[n++]=94;p[n++]=!!(a->flags&WP_UNDERLINE);
    p[n++]=93;w16(p+n,a->font);n+=2;p[n++]=99;p[n++]=(uint8_t)a->size;
    if (a->color) {
        static const uint32_t palette[]={0,0,0x0000ff,0x00ffff,0x00ff00,0xff00ff,0xff0000,0xffff00,0xffffff,0x000080,0x008080,0x008000,0x800080,0x800000,0x808000,0x808080,0xc0c0c0};
        unsigned color=0;for (unsigned i=1;i<17;i++) if (palette[i]==d->colors[a->color]) { color=i;break; }
        if (!color) return 0;
        p[n++]=98;p[n++]=(uint8_t)color;
    }
    return n;
}
static unsigned paprop(const struct wp_pattr *a,uint8_t *p,int word)
{
    if (!word) {
        /* Write has no native bullet, colour or strike-through property. */
        if (a->bullet) return 0;
        unsigned n=22+a->ntabs*4;memset(p,0,n);p[0]=61;p[2]=30;p[1]=a->align;
        w16(p+4,(unsigned)a->right);w16(p+6,(unsigned)a->left);w16(p+8,(unsigned)a->first);w16(p+10,240);
        for (unsigned i=0;i<a->ntabs;i++) { w16(p+22+i*4,(unsigned)a->tabs[i]);p[24+i*4]=a->tab_align[i]; }
        return n;
    }
    unsigned n=2;p[0]=p[1]=0; /* style Normal */
    p[n++]=5;p[n++]=a->align;
    p[n++]=17;w16(p+n,(unsigned)a->left);n+=2;p[n++]=16;w16(p+n,(unsigned)a->right);n+=2;
    p[n++]=19;w16(p+n,(unsigned)a->first);n+=2;
    p[n++]=15;p[n++]=(uint8_t)(2+3*a->ntabs);p[n++]=0;p[n++]=a->ntabs;
    for (unsigned i=0;i<a->ntabs;i++) { w16(p+n,(unsigned)a->tabs[i]);n+=2; }
    for (unsigned i=0;i<a->ntabs;i++) p[n++]=a->tab_align[i];
    if (a->bullet) { p[n++]=12;p[n++]=84;memset(p+n,0,84);p[n]=23;p[n+1]=1;w16(p+n+6,0xb7);n+=84; }
    return n;
}
/* Word 6 uses WMF picture presentations. Raster presentations use a
 * standard META_STRETCHDIB with a bottom-up RGB24 DIB (MS-WMF 2.3.1.6). */
static int picture_meta(const struct wp_pic *pic,struct bytes *out,int *x,int *y)
{
    if(pic->objkind || pic->objlen)return -ENOTSUP; /* do not strip an OLE object */
    if(pic->kind==WP_PIC_WMF) { *x=pic->meta_x;*y=pic->meta_y;add(out,pic->data,pic->len);return out->error; }
    uint32_t *pixels=NULL;unsigned w=0,h=0;
    int e=wp_image_decode(pic->kind,pic->data,pic->len,&pixels,&w,&h);if(e)return e;
    if((pic->pw && pic->pw!=w) || (pic->ph && pic->ph!=h) || !w || !h || w>32767 || h>32767) { free(pixels);return -EFBIG; }
    *x=(int)w;*y=(int)h;size_t stride=((size_t)w*3+3)&~3u,dib=40+stride*h;
    size_t start=add(out,NULL,80+dib);if(out->error) { free(pixels);return out->error; }
    uint8_t *p=out->p+start;w16(p,1);w16(p+2,9);w16(p+4,0x300);w32(p+6,(uint32_t)((80+dib)/2));w32(p+12,(uint32_t)((28+dib)/2));
    w32(p+18,4);w16(p+22,0x103);w16(p+24,1);
    w32(p+26,5);w16(p+30,0x20b);
    w32(p+36,5);w16(p+40,0x20c);w16(p+42,h);w16(p+44,w);
    w32(p+46,(uint32_t)((28+dib)/2));w16(p+50,0x0f43);w32(p+52,0x00cc0020);
    w16(p+58,h);w16(p+60,w);w16(p+66,h);w16(p+68,w);
    uint8_t *d=p+74;w32(d,40);w32(d+4,w);w32(d+8,h);w16(d+12,1);w16(d+14,24);w32(d+20,(uint32_t)(stride*h));
    for(unsigned row=0;row<h;row++)for(unsigned col=0;col<w;col++) {
        uint32_t color=pixels[(size_t)(h-1-row)*w+col];uint8_t *rgb=d+40+stride*row+3*col;
        rgb[0]=(uint8_t)color;rgb[1]=(uint8_t)(color>>8);rgb[2]=(uint8_t)(color>>16);
    }
    w32(d+dib,3);free(pixels);return 0;
}
static int picture_record(const struct wp_pic *pic,struct bytes *b,int word)
{
    struct bytes meta={0};int x=0,y=0,e=picture_meta(pic,&meta,&x,&y);
    int gw=pic->goalw ? pic->goalw : pic->pw ? (int)pic->pw*15 : 1440;
    int gh=pic->goalh ? pic->goalh : pic->ph ? (int)pic->ph*15 : 1440;
    if(!e && (gw<=0 || gh<=0 || gw>32767 || gh>32767 || x<-32768 || x>32767 || y<-32768 || y>32767))e=-EFBIG;
    if(!e) {
        unsigned header=word ? 58 : 40;uint8_t p[58]={0};
        unsigned mode=pic->kind==WP_PIC_WMF && pic->meta_mode>=1 && pic->meta_mode<=8 ? (unsigned)pic->meta_mode : 1;
        if(word) { w32(p,(uint32_t)(header+meta.n));w16(p+4,header);w16(p+6,mode);w16(p+8,(unsigned)x);w16(p+10,(unsigned)y);w16(p+28,(unsigned)gw);w16(p+30,(unsigned)gh);w16(p+32,pic->scalex*10);w16(p+34,pic->scaley*10); }
        else { w16(p,mode);w16(p+2,(unsigned)x);w16(p+4,(unsigned)y);w16(p+10,(unsigned)gw);w16(p+12,(unsigned)gh);w16(p+30,header);w32(p+32,(uint32_t)meta.n);w16(p+36,pic->scalex*10);w16(p+38,pic->scaley*10); }
        add(b,p,header);add(b,meta.p,meta.n);e=b->error;
    }
    free(meta.p);return e;
}
static int text(const struct wp_doc *d,struct bytes *b,struct properties *chars,struct properties *paras,int word)
{
    uint32_t start=(uint32_t)b->n,ps=start;unsigned pi=0,graphic=0;
    for (size_t at=0;at<d->len;) {
        struct wp_cattr a=wp_attr_of(d,at);struct wp_pic *picture=wp_pic_at(d,at);
        if(picture)for(unsigned i=0;i<d->npics;i++)if(d->pics[i]==picture) { a.pic=(uint16_t)(i+1);break; }
        uint8_t ch,p[128];unsigned np=chprop(d,&a,p,word);
        if (!np) return -ENOTSUP;
        int e=0;size_t next=wp_next(d,at);uint32_t from=(uint32_t)b->n;
        if(a.pic) {
            if(a.pic>d->npics || !d->pics[a.pic-1])return -EINVAL;
            if(word) {
                ch=1;add(b,&ch,1);p[np++]=117;p[np++]=1;p[np++]=68;p[np++]=4;w32(p+np,0);np+=4;
                e=prop(chars,from,(uint32_t)b->n,p,np,0);if(e)return e;chars->p[chars->n-1].pic=a.pic;
            } else {
                if((at && d->text[at-1]!='\n') || (next<d->len && d->text[next]!='\n'))return -ENOTSUP;
                e=picture_record(d->pics[a.pic-1],b,0);if(e)return e;graphic=1;
                e=prop(chars,from,(uint32_t)b->n,p,np,0);if(e)return e;
            }
            at=next;continue;
        }
        e=ansi(d,at,&ch);if (e) return e;
        if (!word && ch==WP_SOFT_BREAK) return -ENOTSUP;
        if (ch=='\n') { ch='\r';add(b,&ch,1);if (!word) { ch='\n';add(b,&ch,1); } }
        else add(b,&ch,1);
        e=prop(chars,from,(uint32_t)b->n,p,np,1);if (e) return e;
        if (d->text[at]=='\n') {
            np=paprop(&d->paras[pi++].a,p,word);if (!np) return -ENOTSUP;
            if(graphic && !word)p[16]|=0x10;graphic=0;
            e=prop(paras,ps,(uint32_t)b->n,p,np,0);if (e) return e;ps=(uint32_t)b->n;
        }
        at=wp_next(d,at);
    }
    uint8_t mark[2]={'\r','\n'},p[128];uint32_t from=(uint32_t)b->n;
    add(b,mark,word ? 1 : 2);
    struct wp_cattr a=wp_attr_at(d,d->len);unsigned n=chprop(d,&a,p,word);if (!n) return -ENOTSUP;
    int e=prop(chars,from,(uint32_t)b->n,p,n,1);if (e) return e;
    n=paprop(&d->paras[pi].a,p,word);if (!n) return -ENOTSUP;
    if(graphic && !word)p[16]|=0x10;
    return prop(paras,ps,(uint32_t)b->n,p,n,0);
}
/* Pack Word FKPs and their PLCFBTE (Word 6 uses a 16-bit page number). */
static int fkps(struct bytes *b,const struct properties *v,int paragraph,uint32_t *fc,uint32_t *cb)
{
    struct bytes bounds={0},pages={0};unsigned i=0;
    while (i<v->n && !b->error) {
        uint8_t page[512]={0};unsigned count=0,end=510,bx=paragraph ? 7 : 1;
        unsigned first=i;uint32_t base=(uint32_t)(b->n/512);
        if (base>65535) { b->error=-EFBIG;break; }
        uint8_t pn[2];w16(pn,base);add(&pages,pn,2);uint8_t bound[4];w32(bound,v->p[i].from);add(&bounds,bound,4);
        for (;i<v->n;i++) {
            const struct property *p=&v->p[i];unsigned bytes=(p->n+2)&~1u;
            unsigned next=(end-bytes)&~1u;
            if (4*(count+2)+bx*(count+1)>next) break;
            end=next;page[end]=(uint8_t)(paragraph ? (p->n+2)/2 : p->n);memcpy(page+end+1,p->p,p->n);
            w32(page+4*count,p->from);count++;
        }
        if (!count) { b->error=-EFBIG;break; }
        w32(page+4*count,v->p[i-1].to);
        /* Revisit packed records in their allocation order. */
        end=510;
        for (unsigned k=0;k<count;k++) { end=(end-((v->p[first+k].n+2)&~1u))&~1u;page[4*(count+1)+bx*k]=(uint8_t)(end/2); }
        page[511]=(uint8_t)count;add(b,page,512);
    }
    uint8_t last[4];w32(last,v->p[v->n-1].to);add(&bounds,last,4);
    *fc=(uint32_t)b->n;add(b,bounds.p,bounds.n);add(b,pages.p,pages.n);*cb=(uint32_t)(bounds.n+pages.n);align(b,512);
    int e=bounds.error ? bounds.error : pages.error;free(bounds.p);free(pages.p);return e;
}
static int compound(struct bytes *b,char **out,size_t *len)
{
    if (b->n<4096) add(b,NULL,4096-b->n);align(b,512);if (b->error) return b->error;
    uint32_t data=(uint32_t)(b->n/512),nf=1,nd=0;
    for (;;) { uint32_t next=(data+1+nf+nd+127)/128,dif=next>109 ? (next-109+126)/127 : 0;if (nf==next && nd==dif) break;nf=next;nd=dif; }
    size_t size=(size_t)(1+data+1+nf+nd)*512;if (size>EX_LIMIT) return -EFBIG;
    uint8_t *p=calloc(1,size);if (!p) return -ENOMEM;
    memcpy(p,"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1",8);w16(p+24,0x3e);w16(p+26,3);w16(p+28,0xfffe);w16(p+30,9);w16(p+32,6);
    w32(p+44,nf);w32(p+48,data);w32(p+56,4096);w32(p+60,0xfffffffeu);w32(p+68,nd ? data+1+nf : 0xfffffffeu);w32(p+72,nd);
    for (unsigned i=0;i<109;i++) w32(p+76+4*i,i<nf ? data+1+i : UINT32_MAX);
    memcpy(p+512,b->p,b->n);
    uint8_t *dir=p+512+(size_t)data*512;
    const char *names[]={"Root Entry","WordDocument"}; /* l10n-ignore: OLE stream name */
    for (unsigned i=0;i<2;i++) {
        uint8_t *q=dir+128*i;for (unsigned j=0;names[i][j];j++) w16(q+2*j,(unsigned char)names[i][j]);
        w16(q+64,(unsigned)(strlen(names[i])+1)*2);q[66]=(uint8_t)(i ? 2 : 5);q[67]=1;
        w32(q+68,UINT32_MAX);w32(q+72,UINT32_MAX);w32(q+76,i ? UINT32_MAX : 1);
        w32(q+116,i ? 0 : 0xfffffffeu);w32(q+120,i ? (uint32_t)b->n : 0);
    }
    uint8_t *fat=dir+512;
    for (uint32_t i=0;i<nf*128;i++) w32(fat+4*i,i<data ? (i+1<data ? i+1 : 0xfffffffeu) : i==data ? 0xfffffffeu : i<data+1+nf ? 0xfffffffdu : i<data+1+nf+nd ? 0xfffffffcu : UINT32_MAX);
    for (uint32_t d=0;d<nd;d++) {
        uint8_t *q=fat+(size_t)(nf+d)*512;
        for (unsigned i=0;i<127;i++) { uint32_t index=109+d*127+i;w32(q+4*i,index<nf ? data+1+index : UINT32_MAX); }
        w32(q+508,d+1<nd ? data+1+nf+d+1 : 0xfffffffeu);
    }
    *out=(char *)p;*len=size;return 0;
}
int wp_word_write(const struct wp_doc *d,char **out,size_t *len)
{
    *out=NULL;*len=0;
    if (d->has_page && !wp_page_valid(&d->page)) return -EINVAL;
    struct bytes b={0};struct properties c={0},p={0};add(&b,NULL,512);
    int e=text(d,&b,&c,&p,1);uint32_t end=(uint32_t)b.n;
    for(unsigned i=0;!e && i<c.n;i++)if(c.p[i].pic) {
        struct property *v=&c.p[i];align(&b,2);w32(v->p+v->n-4,(uint32_t)b.n);
        e=picture_record(d->pics[v->pic-1],&b,1);
    }
    align(&b,512);
    uint32_t cc=0,cl=0,pc=0,pl=0;
    if (!e) e=fkps(&b,&c,0,&cc,&cl);
    if (!e) e=fkps(&b,&p,1,&pc,&pl);
    uint32_t fonts=(uint32_t)b.n;add(&b,NULL,2);
    for (unsigned i=0;i<d->nfonts;i++) {
        uint8_t head[6]={0};size_t n=strlen(d->fonts[i].name)+1;head[0]=(uint8_t)(5+n);head[1]=(uint8_t)((d->fonts[i].family==WP_SERIF ? 1 : d->fonts[i].family==WP_MONO ? 3 : 2)<<4);w16(head+2,400);
        add(&b,head,6);add(&b,d->fonts[i].name,n);
    }
    uint32_t fontlen=(uint32_t)b.n-fonts;
    uint32_t sections=0;
    if (d->has_page) {
        const struct wp_page_setup *page=&d->page;
        uint8_t sepx[22]={20,0,162,(uint8_t)page->landscape};
        int values[]={page->landscape ? page->paper_h : page->paper_w,
                      page->landscape ? page->paper_w : page->paper_h,
                      page->left,page->right,page->top,page->bottom};
        for (unsigned i=0;i<6;i++) { sepx[4+3*i]=(uint8_t)(164+i);w16(sepx+5+3*i,(unsigned)values[i]); }
        uint32_t offset=(uint32_t)add(&b,sepx,sizeof(sepx));
        uint8_t plc[20]={0};w32(plc+4,end-512);w32(plc+10,offset);w32(plc+16,UINT32_MAX);
        sections=(uint32_t)add(&b,plc,sizeof(plc));
    }
    if (!b.error) { w16(b.p+fonts,fontlen-2);w16(b.p,0xa5dc);w16(b.p+2,101);w16(b.p+6,0x409);w32(b.p+24,512);w32(b.p+28,end);w32(b.p+0x34,end-512);w32(b.p+184,cc);w32(b.p+188,cl);w32(b.p+192,pc);w32(b.p+196,pl);w32(b.p+208,fonts);w32(b.p+212,fontlen); }
    if (!b.error && sections) { w32(b.p+0x88,sections);w32(b.p+0x8c,20); }
    if (!e) e=b.error;if (!e) e=compound(&b,out,len);
    free(b.p);free(c.p);free(p.p);return e;
}
static int write_pages(struct bytes *b,const struct properties *v)
{
    unsigned i=0;
    while (i<v->n && !b->error) {
        unsigned first=i,count=0,used=4;
        while (i<v->n && used+7+v->p[i].n<=127) { used+=7+v->p[i].n;i++;count++; }
        if (!count) return -EFBIG;
        uint8_t page[128]={0};w32(page,v->p[first].from);unsigned at=4+6*count;
        for (unsigned k=0;k<count;k++) { const struct property *p=&v->p[first+k];w32(page+4+6*k,p->to);w16(page+8+6*k,at-4);page[at++]=(uint8_t)p->n;memcpy(page+at,p->p,p->n);at+=p->n; }
        page[127]=(uint8_t)count;add(b,page,128);
    }
    return b->error;
}
int wp_write_write(const struct wp_doc *d,char **out,size_t *len)
{
    *out=NULL;*len=0;
    if (d->has_page && !wp_page_valid(&d->page)) return -EINVAL;
    struct bytes b={0};struct properties c={0},p={0};add(&b,NULL,128);
    int e=text(d,&b,&c,&p,0);uint32_t end=(uint32_t)b.n;align(&b,128);
    if (!e) e=write_pages(&b,&c);unsigned para=(unsigned)(b.n/128);
    if (!e) e=write_pages(&b,&p);unsigned section=(unsigned)(b.n/128);
    if (d->has_page) {
        const struct wp_page_setup *page=&d->page;
        unsigned w=(unsigned)(page->landscape ? page->paper_h : page->paper_w);
        unsigned h=(unsigned)(page->landscape ? page->paper_w : page->paper_h);
        uint8_t sep[128]={0};sep[0]=16;
        w16(sep+3,h);w16(sep+5,w);w16(sep+7,65535);w16(sep+9,(unsigned)page->top);
        w16(sep+11,h-(unsigned)page->top-(unsigned)page->bottom);
        w16(sep+13,(unsigned)page->left);w16(sep+15,w-(unsigned)page->left-(unsigned)page->right);
        add(&b,sep,sizeof(sep));
    }
    unsigned setb=(unsigned)(b.n/128);
    if (d->has_page) {
        /* Windows 3.1 SDK, Write File Format 8.3.3: one real section
         * descriptor and a dummy descriptor whose fcSep is -1. */
        uint8_t table[128]={0};w16(table,2);w16(table+2,2);
        w32(table+4,end-128);w32(table+10,section*128);
        w32(table+14,end-128);w32(table+20,UINT32_MAX);
        add(&b,table,sizeof(table));
    }
    unsigned fonts=(unsigned)(b.n/128);
    uint8_t count[2];w16(count,d->nfonts);add(&b,count,2);
    for (unsigned i=0;i<d->nfonts;i++) {
        size_t n=strlen(d->fonts[i].name)+2;
        if (b.n%128+n+2>128) { uint8_t marker[2]={255,255};add(&b,marker,2);align(&b,128); }
        uint8_t head[3];w16(head,(unsigned)n);head[2]=(uint8_t)((d->fonts[i].family==WP_SERIF ? 1 : d->fonts[i].family==WP_MONO ? 3 : 2)<<4);add(&b,head,3);add(&b,d->fonts[i].name,n-1);
    }
    align(&b,128);
    if (b.n/128>65535) e=-EFBIG;
    if (!e) e=b.error;
    if (!e) {
        w16(b.p,0xbe31);w16(b.p+4,0xab00);w32(b.p+14,end);w16(b.p+18,para);
        for (unsigned at=20;at<=28;at+=2) w16(b.p+at,fonts);
        w16(b.p+20,section);w16(b.p+22,section);w16(b.p+24,setb);
        w16(b.p+96,(unsigned)(b.n/128));*out=(char *)b.p;*len=b.n;b.p=NULL;
    }
    free(b.p);free(c.p);free(p.p);return e;
}
