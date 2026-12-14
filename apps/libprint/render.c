/* SPDX-License-Identifier: MIT */
#include "internal.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
static unsigned pcl_paper(const struct cp_page *p)
{
    if(p->width==612 && p->height==792)return 2;
    if(p->width==612 && p->height==1008)return 3;
    if(p->width==595 && p->height==842)return 26;
    return 0;
}
/* The paper source of a submission (print.h): the caller's, else the printer's default from its extension record;
 * a text-only printer has no trays. */
static unsigned source_of(const char *r,const struct cp_config *c,unsigned printer,unsigned driver,const struct cp_submit_options *o)
{
    if(driver==CP_TEXT)return CP_SOURCE_AUTO;
    if(o && o->source<CP_SOURCES)return o->source;
    struct cp_ext *x=malloc(sizeof(*x));if(!x)return CP_SOURCE_AUTO;
    unsigned source=CP_SOURCE_AUTO;
    if(!cp_ext_load(r,x)){const struct cp_ext_entry *e=cp_ext_for(x,c,printer);if(e)source=e->source;}
    free(x);return source;
}
/* fx-pointprint c29: the printer's driver for this submission. CP_BOUND when the printer is bound to an installed Windows
 * driver (Point and Print, Have Disk): the document is then spooled as EMF for that driver to render (bound_emf below), as
 * every GDI application's output reaches a Windows 98 printer driver; an unreadable binding refuses (EILSEQ), and a
 * producer-side host hook (cp_bound_driver_host), when linked, still decides. */
#define CP_BOUND 0x100u
static int options(const char *r,unsigned *printer,const struct cp_page *p,struct cp_page *out,unsigned *driver,const struct cp_submit_options *o,unsigned *source)
{
    struct cp_config *c=malloc(sizeof(*c));if(!c)return -1;int e=cp_config_load(r,c);
    if(!e && *printer==CP_PRINTERS){if(cp_config_has_default(c))*printer=c->default_printer;else{errno=ENODEV;e=-1;}}   /* no printer is installed */
    if(!e && (*printer>=CP_PRINTERS || !c->printers[*printer].present)){errno=EINVAL;e=-1;}
    int bound=0;
    if(!e){
        struct cp_binding b;
        if(!cp_binding_get(r,*printer,c->printers[*printer].name,&b)){bound=1;if(cp_bound_driver_host)e=cp_bound_driver_host(r,*printer,&b);}
        else if(errno!=ENOENT)e=-1;
    }
    if(!e){*out=p?*p:c->printers[*printer].page;*driver=c->printers[*printer].driver;if(!cp_page_valid(out) || (!bound && *driver==CP_PCL && !pcl_paper(out))){errno=EINVAL;e=-1;}}
    if(!e)*source=bound?CP_SOURCE_AUTO:source_of(r,c,*printer,*driver,o);
    if(!e && bound)*driver=CP_BOUND;
    free(c);return e;
}
static int bound_text(const char *,unsigned,const char *,const unsigned char *,size_t,const struct cp_page *,const char *);
static int bound_image(const char *,unsigned,const char *,const uint32_t *,unsigned,unsigned,const struct cp_page *,const char *);
static int bound_doc(const char *,unsigned,const char *,const struct cp_doc *,const struct cp_page *,const char *);
/* PostScript setpagedevice and PCL commands for the paper source (print.h). PLRM 3rd ed. 6.2 (ManualFeed,
 * MediaPosition; PPD InputSlot Upper/Lower/Manual), HP PCL 5 Technical Reference "Paper Source" Esc & l # H:
 * 1 main (upper) tray, 2 manual feed, 4 alternate (lower) tray. */
static void ps_source(FILE *f,unsigned source)
{
    if(source==CP_SOURCE_MANUAL)fputs("<< /ManualFeed true >> setpagedevice\n",f);
    else if(source==CP_SOURCE_UPPER)fputs("<< /MediaPosition 0 >> setpagedevice\n",f);
    else if(source==CP_SOURCE_LOWER)fputs("<< /MediaPosition 1 >> setpagedevice\n",f);
}
static void pcl_source(FILE *f,unsigned source)
{
    if(source==CP_SOURCE_UPPER)fputs("\033&l1H",f);
    else if(source==CP_SOURCE_MANUAL)fputs("\033&l2H",f);
    else if(source==CP_SOURCE_LOWER)fputs("\033&l4H",f);
}
/* Page boundaries of the stream being written: [start, end) byte ranges of the printed pages, so that an
 * uncollated multi-copy job can repeat each page where it stands (CP_SUBMIT uncollated, print.h). */
struct marks { long (*v)[2]; unsigned n,cap; int open,failed; };
static void mark_begin(struct marks *m,FILE *f)
{
    if(m->failed)return;
    if(m->n==m->cap){
        unsigned cap=m->cap?m->cap*2:16;long (*v)[2]=realloc(m->v,cap*sizeof(*v));
        if(!v){m->failed=1;return;}m->v=v;m->cap=cap;
    }
    m->v[m->n][0]=ftell(f);m->open=1;
}
static void mark_end(struct marks *m,FILE *f)
{
    if(m->failed || !m->open)return;
    m->v[m->n++][1]=ftell(f);m->open=0;
}
static int copy_range(FILE *dst,FILE *src,long from,long to)
{
    unsigned char buf[1024];
    if(fseek(src,from,SEEK_SET))return -1;
    while(from<to){
        size_t want=(size_t)(to-from)<sizeof(buf)?(size_t)(to-from):sizeof(buf);
        size_t got=fread(buf,1,want,src);if(!got || fwrite(buf,1,got,dst)!=got)return -1;from+=(long)got;
    }
    return 0;
}
/* The stream of *f with every page repeated `copies` times in place; *f/temp become the new stream. 0 or -1. */
static int uncollate(const char *r,FILE **f,char *temp,size_t cap,struct marks *m,unsigned copies)
{
    if(m->failed){errno=ENOMEM;return -1;}
    if(!m->n)return 0;
    char out_temp[CP_PATH+96];FILE *out=cp_tempfile(r,out_temp,sizeof(out_temp));if(!out)return -1;
    fflush(*f);fseek(*f,0,SEEK_END);long size=ftell(*f);
    int e=copy_range(out,*f,0,m->v[0][0]);
    for(unsigned i=0;!e && i<m->n;i++)for(unsigned c=0;!e && c<copies;c++)e=copy_range(out,*f,m->v[i][0],m->v[i][1]);
    if(!e)e=copy_range(out,*f,m->v[m->n-1][1],size);
    if(e || ferror(out) || fflush(out)){int saved=errno;cp_tempclose(out,out_temp);errno=saved?saved:EIO;return -1;}
    cp_tempclose(*f,temp);*f=out;snprintf(temp,cap,"%s",out_temp);return 0;
}
static int selected(const struct cp_page *p,unsigned n){return (!p->first || n>=p->first) && (!p->last || n<=p->last);}
static void geometry(const struct cp_page *p,unsigned *w,unsigned *h){*w=p->landscape?p->height:p->width;*h=p->landscape?p->width:p->height;}
static void ps_begin(FILE *f,const struct cp_page *p,unsigned w,unsigned h,unsigned source)
{fprintf(f,"%%!PS-Adobe-3.0\n<< /PageSize [%u %u] >> setpagedevice\n",w,h);ps_source(f,source);fputs("/Courier findfont 10 scalefont setfont\n",f);(void)p;}
static void ps_line(FILE *f,const char *line,unsigned n,unsigned x,unsigned y)
{
    fprintf(f,"%u %u moveto (",x,y);
    for(unsigned i=0;i<n;i++){unsigned c=(unsigned char)line[i];if(c=='(' || c==')' || c=='\\')fputc('\\',f);fputc((int)c,f);}fputs(") show\n",f); /* l10n-ignore: PostScript operators and font names */
}
static int finish(FILE *f,const char *temp,const char *r,unsigned printer,const char *title,const struct cp_page *p,const char *target)
{
    int id=-1;if(!ferror(f) && !fflush(f))id=cp_submit_file(r,printer,title,temp,p,target);cp_tempclose(f,temp);return id;
}
/* finish() for a paginated stream: an uncollated multi-copy job is rewritten page by page and queued once. */
static int finish_pages(FILE *f,char *temp,size_t cap,const char *r,unsigned printer,const char *title,const struct cp_page *p,const char *target,
                        const struct cp_submit_options *o,struct marks *m)
{
    struct cp_page page=*p;
    if(o && o->uncollated && page.copies>1){
        if(uncollate(r,&f,temp,cap,m,page.copies)){int saved=errno;cp_tempclose(f,temp);free(m->v);errno=saved;return -1;}
        page.copies=1;
    }
    free(m->v);return finish(f,temp,r,printer,title,&page,target);
}
int cp_submit_text(const char *r,unsigned printer,const char *title,const void *v,size_t bytes,const struct cp_page *p,const char *target)
{return cp_submit_text_ex(r,printer,title,v,bytes,p,target,NULL);}
int cp_submit_text_ex(const char *r,unsigned printer,const char *title,const void *v,size_t bytes,const struct cp_page *p,const char *target,const struct cp_submit_options *opts)
{
    if((!v && bytes)||bytes>CP_MAX_BYTES){errno=EINVAL;return -1;}
    struct cp_page page;unsigned driver,w,h,source;if(options(r,&printer,p,&page,&driver,opts,&source))return -1;geometry(&page,&w,&h);
    if(page.left+page.right>=w || page.top+page.bottom+12>h){errno=EINVAL;return -1;}
    if(driver==CP_BOUND)return bound_text(r,printer,title,v,bytes,&page,target);
    unsigned cols=(w-page.left-page.right)/6,rows=(h-page.top-page.bottom)/12;
    if(!cols || cols>408 || !rows){errno=EINVAL;return -1;}
    char temp[CP_PATH+96];FILE *f=cp_tempfile(r,temp,sizeof(temp));if(!f)return -1;
    if(driver==CP_POSTSCRIPT)ps_begin(f,&page,w,h,source);
    if(driver==CP_PCL){fprintf(f,"\033E\033&l%uO\033&l%uA",page.landscape,pcl_paper(&page));pcl_source(f,source);fputs("\033&l6D\033&l0E\033&u300D\033(s0p10h12v0s0b3T",f);}
    struct marks marks={0};
    const unsigned char *s=v;size_t at=0;unsigned number=1,row=0;int active=selected(&page,number),any=0;
    if(active)mark_begin(&marks,f);
    while(at<bytes || (!bytes && !any)){
        char line[409];unsigned n=0;int eject=0;
        while(at<bytes && n<cols){unsigned c=s[at++];if(c=='\r'){if(at<bytes && s[at]=='\n')at++;break;}if(c=='\n')break;if(c=='\f'){eject=1;break;}if(c=='\t'){unsigned spaces=8-n%8;while(spaces-- && n<cols)line[n++]=' ';}else line[n++]=(char)(c>=32 && c<127?c:'?');}
        if(active){
            if(driver==CP_POSTSCRIPT)ps_line(f,line,n,page.left,h-page.top-10-row*12);
            else if(driver==CP_PCL){fprintf(f,"\033*p%ux%uY",page.left*300/72,(page.top+10+row*12)*300/72);fwrite(line,1,n,f);}
            else{if(!row){for(unsigned t=0;t<page.top/12;t++)fputs("\r\n",f);}for(unsigned x=0;x<page.left/6;x++)fputc(' ',f);fwrite(line,1,n,f);fputs("\r\n",f);}
        }
        row++;any=1;
        if(row>=rows || eject){if(active){fputs(driver==CP_POSTSCRIPT?"showpage\n":"\f",f);mark_end(&marks,f);}number++;row=0;active=selected(&page,number);if(active)mark_begin(&marks,f);}
    }
    if(row && active){fputs(driver==CP_POSTSCRIPT?"showpage\n":"\f",f);mark_end(&marks,f);}
    if(driver==CP_POSTSCRIPT)fputs("%%EOF\n",f);if(driver==CP_PCL)fputs("\033E",f);
    return finish_pages(f,temp,sizeof(temp),r,printer,title,&page,target,opts,&marks);
}
static int render_image(FILE *,unsigned,const uint32_t *,unsigned,unsigned,const struct cp_page *,unsigned);
int cp_submit_image(const char *r,unsigned printer,const char *title,const uint32_t *pixels,unsigned width,unsigned height,const struct cp_page *p,const char *target)
{return cp_submit_image_ex(r,printer,title,pixels,width,height,p,target,NULL);}
int cp_submit_image_ex(const char *r,unsigned printer,const char *title,const uint32_t *pixels,unsigned width,unsigned height,const struct cp_page *p,const char *target,const struct cp_submit_options *opts)
{
    if(!pixels || !width || !height || width>4096 || height>4096 || (uint64_t)width*height>CP_MAX_BYTES/4){errno=EINVAL;return -1;}
    struct cp_page page;unsigned driver,w,h,source;if(options(r,&printer,p,&page,&driver,opts,&source))return -1;
    if(driver==CP_BOUND)return bound_image(r,printer,title,pixels,width,height,&page,target);
    if(driver==CP_TEXT){errno=EINVAL;return -1;}geometry(&page,&w,&h);
    if(page.left+page.right>=w || page.top+page.bottom>=h){errno=EINVAL;return -1;}
    unsigned dw=w-page.left-page.right,dh=h-page.top-page.bottom;
    if((uint64_t)dw*height>(uint64_t)dh*width)dw=(unsigned)((uint64_t)dh*width/height);else dh=(unsigned)((uint64_t)dw*height/width);
    if(!dw || !dh){errno=EINVAL;return -1;}
    char temp[CP_PATH+96];FILE *f=cp_tempfile(r,temp,sizeof(temp));if(!f)return -1;
    if(render_image(f,driver,pixels,width,height,&page,source)){cp_tempclose(f,temp);return -1;}
    return finish(f,temp,r,printer,title,&page,target);
}

int cp_render_image(FILE *f,unsigned driver,const uint32_t *pixels,unsigned width,unsigned height,const struct cp_page *p)
{return render_image(f,driver,pixels,width,height,p,CP_SOURCE_AUTO);}
static int render_image(FILE *f,unsigned driver,const uint32_t *pixels,unsigned width,unsigned height,const struct cp_page *p,unsigned source)
{
    if(driver==CP_TEXT || driver>CP_PCL || !pixels || !width || !height || !cp_page_valid(p) ||
       (driver==CP_PCL && !pcl_paper(p))){errno=ENOTSUP;return -1;}
    unsigned w,h;geometry(p,&w,&h);
    unsigned dw=w-p->left-p->right,dh=h-p->top-p->bottom;
    if((uint64_t)dw*height>(uint64_t)dh*width)dw=(unsigned)((uint64_t)dh*width/height);else dh=(unsigned)((uint64_t)dw*height/width);
    if(!dw || !dh){errno=EINVAL;return -1;}
    if(selected(p,1)){
        if(driver==CP_POSTSCRIPT){
            ps_begin(f,p,w,h,source);fprintf(f,"gsave %u %u translate %u %u scale\n%u %u 8 [%u 0 0 -%u 0 %u]\n{currentfile %u string readhexstring pop} false 3 colorimage\n",p->left,h-p->top-dh,dw,dh,width,height,width,height,height,width*3);
            for(unsigned y=0;y<height;y++){for(unsigned x=0;x<width;x++)fprintf(f,"%06x",pixels[(size_t)y*width+x]&0xffffffu);fputc('\n',f);}fputs("grestore showpage\n%%EOF\n",f);
        }else{
            /* PCL 5 standard 75 dpi raster, fit in the printable point bounds. */
            dw=dw*75/72;dh=dh*75/72;
            fprintf(f,"\033E\033&l%uO\033&l%uA",p->landscape,pcl_paper(p));pcl_source(f,source);
            fprintf(f,"\033*p%ux%uY\033*t75R\033*r%uS\033*r%uT\033*r1A\033*b0M",p->left*300/72,p->top*300/72,dw,dh);
            unsigned rowbytes=(dw+7)/8;unsigned char row[319];
            for(unsigned y=0;y<dh;y++){
                memset(row,0,rowbytes);unsigned sy=(unsigned)((uint64_t)y*height/dh);
                for(unsigned x=0;x<dw;x++){uint32_t c=pixels[(size_t)sy*width+(unsigned)((uint64_t)x*width/dw)];unsigned lum=((c>>16&255)*299+(c>>8&255)*587+(c&255)*114)/1000;if(lum<128)row[x/8]|=(unsigned char)(128u>>(x%8));}
                fprintf(f,"\033*b%uW",rowbytes);fwrite(row,1,rowbytes,f);
            }
            fputs("\033*rC\f\033E",f);
        }
    }
    if(ferror(f)){errno=EIO;return -1;}return 0;
}

/* ---- G28b: formatted documents ------------------------------------------------------------------------------------------ */

void cp_doc_free(struct cp_doc *d)
{
    for (unsigned i = 0; i < d->nimages; i++) free(d->images[i].pixels);
    free(d->images); free(d->ops); free(d->text); free(d->plain);
    memset(d, 0, sizeof(*d));
}
/* The Windows-1252 byte of the next UTF-8 character of s (advancing *i), or '?' when the page code has none. */
static unsigned cp1252_next(const unsigned char *s, size_t n, size_t *i)
{
    static const struct { unsigned cp, byte; } special[] = {{0x20ac, 0x80}, {0x201a, 0x82}, {0x0192, 0x83}, {0x201e, 0x84}, {0x2026, 0x85}, {0x2020, 0x86}, {0x2021, 0x87},
        {0x02c6, 0x88}, {0x2030, 0x89}, {0x0160, 0x8a}, {0x2039, 0x8b}, {0x0152, 0x8c}, {0x017d, 0x8e}, {0x2018, 0x91}, {0x2019, 0x92}, {0x201c, 0x93}, {0x201d, 0x94},
        {0x2022, 0x95}, {0x2013, 0x96}, {0x2014, 0x97}, {0x02dc, 0x98}, {0x2122, 0x99}, {0x0161, 0x9a}, {0x203a, 0x9b}, {0x0153, 0x9c}, {0x017e, 0x9e}, {0x0178, 0x9f}};
    unsigned c = s[*i], len = c < 0x80 ? 1 : c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1, cp = c;
    if (len > 1 && *i + len <= n) { cp = c & (0xffu >> (len + 1)); for (unsigned k = 1; k < len; k++) cp = cp << 6 | (s[*i + k] & 63); }
    else if (len > 1) len = 1;
    *i += len;
    if (cp < 0x80 || (cp >= 0xa0 && cp <= 0xff)) return cp;
    for (unsigned k = 0; k < sizeof(special) / sizeof(*special); k++) if (special[k].cp == cp) return special[k].byte;
    return '?';
}
static void ps_text(FILE *f, const char *s, size_t n)
{
    const unsigned char *u = (const unsigned char *)s;
    fputc('(', f);
    for (size_t i = 0; i < n;) {
        unsigned b = cp1252_next(u, n, &i);
        if (b >= 0x80 && b < 0xa0) {   /* ISOLatin1Encoding has nothing here: the nearest plain form */
            const char *r = b == 0x91 || b == 0x92 ? "'" : b == 0x93 || b == 0x94 ? "\"" : b == 0x96 || b == 0x97 ? "-" : b == 0x95 ? "\267" : b == 0x85 ? "..." : "?";
            for (; *r; r++) { unsigned c = (unsigned char)*r; if (c >= 0x80) fprintf(f, "\\%03o", c); else fputc((int)c, f); }
        } else if (b == '(' || b == ')' || b == '\\') { fputc('\\', f); fputc((int)b, f); }
        else if (b < 32 || b >= 127) fprintf(f, "\\%03o", b);
        else fputc((int)b, f);
    }
    fputc(')', f);
}
static void pt2(FILE *f, int twips)   /* twips as points with two decimals */
{
    int a = twips < 0 ? -twips : twips;
    fprintf(f, "%s%d.%02d", twips < 0 ? "-" : "", a / 20, (a % 20) * 5);
}
static unsigned image_step(const struct cp_image *im)
{
    unsigned step = 1;
    while ((uint64_t)(im->width / step) * (im->height / step) > 1200000u) step++;
    return step;
}
static int doc_valid(const struct cp_doc *d)
{
    if (!d->pages || d->pages > 100000 || (d->nops && !d->ops)) return 0;
    uint32_t last = 1;
    for (unsigned i = 0; i < d->nops; i++) {
        const struct cp_op *o = &d->ops[i];
        if (o->page < last || o->page > d->pages) return 0;
        last = o->page;
        if (o->kind == CP_OP_TEXT && ((uint64_t)o->offset + o->length > d->text_bytes || o->family > 2 || o->size < 2 || o->size > 1000)) return 0;
        if (o->kind == CP_OP_IMAGE && (o->offset >= d->nimages || !d->images[o->offset].pixels || !d->images[o->offset].width || !d->images[o->offset].height)) return 0;
        if (o->kind > CP_OP_IMAGE) return 0;
    }
    return 1;
}
static void pcl_image(FILE *f, const struct cp_image *im, int x, int y, int w, int h)
{
    unsigned dw = (unsigned)((int64_t)w * 75 / 1440), dh = (unsigned)((int64_t)h * 75 / 1440);
    if (!dw || !dh || dw > 600) return;
    fprintf(f, "\033*p%dx%dY\033*t75R\033*r%uS\033*r%uT\033*r1A\033*b0M", (int)((int64_t)x * 300 / 1440), (int)((int64_t)y * 300 / 1440), dw, dh);
    unsigned rowbytes = (dw + 7) / 8; unsigned char row[75];
    if (rowbytes > sizeof(row)) { fputs("\033*rC", f); return; }
    for (unsigned yy = 0; yy < dh; yy++) {
        memset(row, 0, rowbytes);
        unsigned sy = (unsigned)((uint64_t)yy * im->height / dh);
        for (unsigned xx = 0; xx < dw; xx++) {
            uint32_t c = im->pixels[(size_t)sy * im->width + (unsigned)((uint64_t)xx * im->width / dw)];
            unsigned lum = ((c >> 16 & 255) * 299 + (c >> 8 & 255) * 587 + (c & 255) * 114) / 1000;
            if (lum < 128) row[xx / 8] |= (unsigned char)(128u >> (xx % 8));
        }
        fprintf(f, "\033*b%uW", rowbytes); fwrite(row, 1, rowbytes, f);
    }
    fputs("\033*rC", f);
}
int cp_submit_doc(const char *r, unsigned printer, const char *title, const struct cp_doc *d, const struct cp_page *p, const char *target)
{ return cp_submit_doc_ex(r, printer, title, d, p, target, NULL); }
int cp_submit_doc_ex(const char *r, unsigned printer, const char *title, const struct cp_doc *d, const struct cp_page *p, const char *target, const struct cp_submit_options *opts)
{
    if (!d || !doc_valid(d)) { errno = EINVAL; return -1; }
    struct cp_page page; unsigned driver, w, h, source;
    if (options(r, &printer, p, &page, &driver, opts, &source)) return -1;
    if (driver == CP_BOUND) return bound_doc(r, printer, title, d, &page, target);
    if (driver == CP_TEXT) {
        if (!d->plain) { errno = EINVAL; return -1; }
        return cp_submit_text_ex(r, printer, title, d->plain, d->plain_bytes, &page, target, opts);
    }
    geometry(&page, &w, &h);
    char temp[CP_PATH + 96]; FILE *f = cp_tempfile(r, temp, sizeof(temp));
    if (!f) return -1;
    static const char *const ps_face[3][4] = {{"Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique"}, /* l10n-ignore: PostScript operators and font names */
                                              {"Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic"},
                                              {"Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique"}}; /* l10n-ignore: PostScript operators and font names */
    static const unsigned pcl_face[3] = {4148, 4101, 3};
    if (driver == CP_POSTSCRIPT) {
        fprintf(f, "%%!PS-Adobe-3.0\n<< /PageSize [%u %u] >> setpagedevice\n", w, h); ps_source(f, source);
        fputs("/relatin { exch findfont dup length dict begin { 1 index /FID ne {def} {pop pop} ifelse } forall /Encoding ISOLatin1Encoding def currentdict end definefont pop } def\n", f);
        for (unsigned fam = 0; fam < 3; fam++) for (unsigned st = 0; st < 4; st++) fprintf(f, "/%s /F%u relatin\n", ps_face[fam][st], fam * 4 + st);
    } else { fprintf(f, "\033E\033&l%uO\033&l%uA", page.landscape, pcl_paper(&page)); pcl_source(f, source); fputs("\033&l6D\033&l0E\033&u300D\033(19U", f); }
    unsigned i = 0; int any = 0;
    struct marks marks = {0};
    for (unsigned pg = 1; pg <= d->pages; pg++) {
        int active = selected(&page, pg);
        if (active) mark_begin(&marks, f);
        unsigned cur_font = ~0u, cur_size = 0; uint32_t cur_rgb = 0xffffffffu;
        int open = 0;
        for (; i < d->nops && d->ops[i].page == pg; i++) {
            const struct cp_op *o = &d->ops[i];
            if (!active) continue;
            open = 1;
            if (o->kind == CP_OP_TEXT) {
                unsigned st = (o->flags & 1 ? 1u : 0u) | (o->flags & 2 ? 2u : 0u), font = o->family * 4 + st;
                if (driver == CP_POSTSCRIPT) {
                    if (font != cur_font || o->size != cur_size) { fprintf(f, "/F%u findfont ", font); fprintf(f, "%u.%u scalefont setfont\n", o->size / 2u, (o->size % 2u) * 5u); cur_font = font; cur_size = o->size; }
                    if (o->rgb != cur_rgb) { fprintf(f, "%.3f %.3f %.3f setrgbcolor\n", (o->rgb >> 16 & 255) / 255.0, (o->rgb >> 8 & 255) / 255.0, (o->rgb & 255) / 255.0); cur_rgb = o->rgb; }
                    pt2(f, o->x); fputc(' ', f); pt2(f, (int)(h * 20) - o->y); fputs(" moveto ", f);
                    ps_text(f, d->text + o->offset, o->length); fputs(" show\n", f);
                } else {
                    fprintf(f, "\033(s%dp%u.%uv%us%ub%uT", o->family == 2 ? 0 : 1, o->size / 2u, (o->size % 2u) * 5u, (o->flags & 2) != 0, (o->flags & 1) ? 3 : 0, pcl_face[o->family]);
                    fprintf(f, "\033*p%dx%dY", (int)((int64_t)o->x * 300 / 1440), (int)((int64_t)o->y * 300 / 1440));
                    const unsigned char *u = (const unsigned char *)d->text + o->offset;
                    for (size_t k = 0; k < o->length;) { unsigned b = cp1252_next(u, o->length, &k); fputc((int)b, f); }
                }
            } else if (o->kind == CP_OP_RULE) {
                if (driver == CP_POSTSCRIPT) {
                    fprintf(f, "%.3f %.3f %.3f setrgbcolor ", (o->rgb >> 16 & 255) / 255.0, (o->rgb >> 8 & 255) / 255.0, (o->rgb & 255) / 255.0); cur_rgb = o->rgb;
                    pt2(f, o->x); fputc(' ', f); pt2(f, (int)(h * 20) - o->y - o->h); fputc(' ', f); pt2(f, o->w); fputc(' ', f); pt2(f, o->h); fputs(" rectfill\n", f);
                } else {
                    unsigned rw = (unsigned)((int64_t)o->w * 300 / 1440), rh = (unsigned)((int64_t)o->h * 300 / 1440);
                    fprintf(f, "\033*p%dx%dY\033*c%uA\033*c%uB\033*c0P", (int)((int64_t)o->x * 300 / 1440), (int)((int64_t)o->y * 300 / 1440), rw ? rw : 1, rh ? rh : 1);
                }
            } else {
                const struct cp_image *im = &d->images[o->offset];
                if (driver == CP_POSTSCRIPT) {
                    unsigned step = image_step(im), iw = im->width / step, ih = im->height / step;
                    if (!iw || !ih) continue;
                    fputs("gsave ", f); pt2(f, o->x); fputc(' ', f); pt2(f, (int)(h * 20) - o->y - o->h); fputs(" translate ", f); pt2(f, o->w); fputc(' ', f); pt2(f, o->h);
                    fprintf(f, " scale\n%u %u 8 [%u 0 0 -%u 0 %u]\n{currentfile %u string readhexstring pop} false 3 colorimage\n", iw, ih, iw, ih, ih, iw * 3);
                    for (unsigned y = 0; y < ih; y++) { for (unsigned x = 0; x < iw; x++) fprintf(f, "%06x", im->pixels[(size_t)(y * step) * im->width + x * step] & 0xffffffu); fputc('\n', f); }
                    fputs("grestore\n", f);
                    cur_rgb = 0xffffffffu;
                } else pcl_image(f, im, o->x, o->y, o->w, o->h);
            }
        }
        if (active) { fputs(driver == CP_POSTSCRIPT ? "showpage\n" : "\f", f); any = 1; mark_end(&marks, f); }
        (void)open;
    }
    if (driver == CP_POSTSCRIPT) fputs("%%EOF\n", f); else fputs("\033E", f);
    if (!any) { /* the page range selected nothing: still a valid, empty job */ }
    return finish_pages(f, temp, sizeof(temp), r, printer, title, &page, target, opts, &marks);
}

/* ---- fx-pointprint c29: native documents for a printer bound to a Windows driver ----------------------------------------
 * Windows 98 sends every GDI application's output through the printer's driver (Windows 98 Resource Kit, ch. 11, "Enhanced
 * Metafile Spooling": non-PostScript output spools as EMF that the spooler plays through the driver). A native producer's
 * text, picture or formatted document for a bound printer is therefore drawn as standard enhanced-metafile pages ([MS-EMF]
 * records, the CiukiOS spool framing of apps/libprint/emf.c) and queued with cp_submit_emf; the spooler renders them with the
 * installed driver (cp_bound_render, w16render.c), never with the native PCL/PostScript/text writers above. Logical units
 * are twips of the paper (1/1440 inch, the page drawn upright, landscape included), the EMF reference device the page
 * itself; text is drawn in TrueType face names a Windows 98 driver maps to its device fonts or GDI renders for it. */
struct emfw { unsigned char *b; size_t n, cap, start; uint32_t records; int failed; };
static void ew_bytes(struct emfw *e, const void *p, size_t n)
{
    if (e->failed) return;
    if (n > CP_MAX_BYTES - e->n) { e->failed = EFBIG; return; }
    if (e->n + n > e->cap) {
        size_t cap = e->cap ? e->cap : 65536; while (cap < e->n + n) cap *= 2;
        unsigned char *b = realloc(e->b, cap); if (!b) { e->failed = ENOMEM; return; }
        e->b = b; e->cap = cap;
    }
    if (p) memcpy(e->b + e->n, p, n); else memset(e->b + e->n, 0, n);
    e->n += n;
}
static void ew32(struct emfw *e, uint32_t v) { unsigned char b[4] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24)}; ew_bytes(e, b, 4); }
static void ew_put32(struct emfw *e, size_t at, uint32_t v) { if (!e->failed) for (int k = 0; k < 4; k++) e->b[at + k] = (unsigned char)(v >> (8 * k)); }
static void ew_record(struct emfw *e, uint32_t type, const uint32_t *v, unsigned count)
{ ew32(e, type); ew32(e, 8 + 4 * count); for (unsigned k = 0; k < count; k++) ew32(e, v[k]); e->records++; }
/* EMR_HEADER ([MS-EMF] 2.3.4.2): bounds, frame (0.01 mm), " EMF", version 0x10000, bytes, records, handles, the reference
 * device in pixels (here twips) and in millimetres. */
static void ew_page_begin(struct emfw *e, unsigned w, unsigned h)
{
    e->start = e->n; e->records = 1;
    uint32_t tw = w * 20u, th = h * 20u;
    uint32_t v[20] = {0, 0, tw - 1, th - 1, 0, 0, w * 3528u / 100u, h * 3528u / 100u, 0x464d4520u, 0x10000u, 0, 0, 16, 0, 0, 0, tw, th, w * 254u / 720u, h * 254u / 720u};
    ew32(e, 1); ew32(e, 88); for (unsigned k = 0; k < 20; k++) ew32(e, v[k]);
}
static void ew_page_end(struct emfw *e)
{
    uint32_t eof[3] = {0, 16, 20}; ew_record(e, 14, eof, 3);
    ew_put32(e, e->start + 48, (uint32_t)(e->n - e->start)); ew_put32(e, e->start + 52, e->records);
}
/* EMR_EXTCREATEFONTINDIRECTW (332 bytes: ihFont, LOGFONTW, the ENUMLOGFONTEXDV tail zero). */
static void ew_font(struct emfw *e, uint32_t index, int32_t height, int weight, int italic, unsigned pitch, const char *face)
{
    ew32(e, 82); ew32(e, 332); ew32(e, index); ew32(e, (uint32_t)height); ew32(e, 0); ew32(e, 0); ew32(e, 0); ew32(e, (uint32_t)weight);
    unsigned char flags[8] = {(unsigned char)(italic ? 1 : 0), 0, 0, 0, 0, 0, 0, (unsigned char)pitch}; ew_bytes(e, flags, 8);
    unsigned char name[64] = {0}; for (unsigned k = 0; k < 31 && face[k]; k++) name[2 * k] = (unsigned char)face[k];
    ew_bytes(e, name, 64); ew_bytes(e, NULL, 332 - 104); e->records++;
}
/* EMR_EXTTEXTOUTW of UTF-16 code units (the layout gdi32/printing.c writes: GM_COMPATIBLE, scale 1.0, no Dx array). */
static void ew_text(struct emfw *e, int32_t x, int32_t y, const uint16_t *u, unsigned n)
{
    uint32_t pad = (2 * n + 3) & ~3u;
    ew32(e, 84); ew32(e, 76 + pad); for (int k = 0; k < 4; k++) ew32(e, 0);
    ew32(e, 1); ew32(e, 0x3f800000u); ew32(e, 0x3f800000u); ew32(e, (uint32_t)x); ew32(e, (uint32_t)y); ew32(e, n); ew32(e, 76);
    ew32(e, 0); for (int k = 0; k < 4; k++) ew32(e, 0); ew32(e, 0);
    for (unsigned k = 0; k < n; k++) { unsigned char c[2] = {(unsigned char)u[k], (unsigned char)(u[k] >> 8)}; ew_bytes(e, c, 2); }
    ew_bytes(e, NULL, pad - 2 * n); e->records++;
}
/* EMR_STRETCHDIBITS of a 24-bpp top-down DIB, SRCCOPY, DIB_RGB_COLORS, sampled every `step` source pixels. */
static void ew_image(struct emfw *e, int32_t x, int32_t y, int32_t cx, int32_t cy, const uint32_t *pixels, unsigned width, unsigned height, unsigned step)
{
    unsigned iw = width / step, ih = height / step;
    if (!iw || !ih) return;
    uint32_t stride = (iw * 3u + 3u) & ~3u, data = stride * ih;
    if ((uint64_t)data + 128u > CP_MAX_BYTES) { e->failed = EFBIG; return; }
    uint32_t head[18] = {0, 0, 0, 0, (uint32_t)x, (uint32_t)y, 0, 0, iw, ih, 80, 40, 120, data, 0, 0x00cc0020u, (uint32_t)cx, (uint32_t)cy};
    ew32(e, 81); ew32(e, 120 + data); for (unsigned k = 0; k < 18; k++) ew32(e, head[k]);
    uint32_t info[10] = {40, iw, (uint32_t)-(int32_t)ih, 1u | 24u << 16, 0, data, 0, 0, 0, 0}; for (unsigned k = 0; k < 10; k++) ew32(e, info[k]);
    unsigned char *row = malloc(stride); if (!row) { e->failed = ENOMEM; return; }
    for (unsigned yy = 0; yy < ih; yy++) {
        memset(row, 0, stride);
        for (unsigned xx = 0; xx < iw; xx++) {
            uint32_t c = pixels[(size_t)(yy * step) * width + xx * step];
            row[3 * xx] = (unsigned char)c; row[3 * xx + 1] = (unsigned char)(c >> 8); row[3 * xx + 2] = (unsigned char)(c >> 16);
        }
        ew_bytes(e, row, stride);
    }
    free(row); e->records++;
}
/* Queues the pages as an EMF job; a document whose page range selects nothing has nothing to print (EINVAL). */
static int ew_submit(struct emfw *e, const char *r, unsigned printer, const char *title, const struct cp_page *page, const char *target)
{
    int id = -1;
    if (e->failed) errno = e->failed;
    else if (!e->n) errno = EINVAL;
    else id = cp_submit_emf_hooked(r, printer, title, e->b, e->n, page, target);   /* c30: options() asked the hook */
    int saved = errno; free(e->b); memset(e, 0, sizeof(*e)); errno = saved; return id;
}
/* UTF-8 (or plain bytes) to UTF-16 code units of the Basic Multilingual Plane; other characters become '?'. */
static unsigned utf16_of(const unsigned char *s, size_t n, uint16_t *out, unsigned cap)
{
    unsigned k = 0;
    for (size_t i = 0; i < n && k < cap;) {
        unsigned c = s[i], len = c < 0x80 ? 1 : c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1, cp = c;
        if (len > 1 && i + len <= n) { cp = c & (0xffu >> (len + 1)); for (unsigned j = 1; j < len; j++) cp = cp << 6 | (s[i + j] & 63); }
        else if (len > 1) { len = 1; cp = '?'; }
        i += len; out[k++] = (uint16_t)(cp < 0x10000u && (cp < 0xd800u || cp > 0xdfffu) ? cp : '?');
    }
    return k;
}
/* Text: the native layout (6 x 12 point cells, tab stops every 8 columns, form feed ends a page) in 10-point Courier New. */
static int bound_text(const char *r, unsigned printer, const char *title, const unsigned char *s, size_t bytes, const struct cp_page *page, const char *target)
{
    unsigned w, h; geometry(page, &w, &h);
    unsigned cols = (w - page->left - page->right) / 6, rows = (h - page->top - page->bottom) / 12;
    if (!cols || cols > 408 || !rows) { errno = EINVAL; return -1; }
    struct emfw e = {0};
    size_t at = 0; unsigned number = 1, row = 0; int any = 0, open = 0;
    while (!e.failed && (at < bytes || (!bytes && !any))) {
        char line[409]; unsigned n = 0; int eject = 0;
        while (at < bytes && n < cols) {
            unsigned c = s[at++];
            if (c == '\r') { if (at < bytes && s[at] == '\n') at++; break; }
            if (c == '\n') break;
            if (c == '\f') { eject = 1; break; }
            if (c == '\t') { unsigned spaces = 8 - n % 8; while (spaces-- && n < cols) line[n++] = ' '; }
            else line[n++] = (char)(c >= 32 && c < 127 ? c : '?');
        }
        if (selected(page, number)) {
            if (!open) {
                ew_page_begin(&e, w, h); open = 1;
                uint32_t transparent = 1, black = 0, select = 1; ew_record(&e, 18, &transparent, 1); ew_record(&e, 24, &black, 1);
                ew_font(&e, 1, -200, 400, 0, 0x31, "Courier New"); ew_record(&e, 37, &select, 1);   /* l10n-ignore: font face name */
            }
            uint16_t u[409]; for (unsigned k = 0; k < n; k++) u[k] = (uint8_t)line[k];
            if (n) ew_text(&e, (int32_t)(page->left * 20u), (int32_t)((page->top + row * 12u) * 20u), u, n);
        }
        row++; any = 1;
        if (row >= rows || eject) { if (open) { ew_page_end(&e); open = 0; } number++; row = 0; }
    }
    if (open) ew_page_end(&e);
    return ew_submit(&e, r, printer, title, page, target);
}
/* A picture: fitted in the margins with its aspect, as the native writers place it, sampled to at most 1.2 Mpixel. */
static int bound_image(const char *r, unsigned printer, const char *title, const uint32_t *pixels, unsigned width, unsigned height, const struct cp_page *page, const char *target)
{
    unsigned w, h; geometry(page, &w, &h);
    if (page->left + page->right >= w || page->top + page->bottom >= h) { errno = EINVAL; return -1; }
    unsigned dw = w - page->left - page->right, dh = h - page->top - page->bottom;
    if ((uint64_t)dw * height > (uint64_t)dh * width) dw = (unsigned)((uint64_t)dh * width / height); else dh = (unsigned)((uint64_t)dw * height / width);
    if (!dw || !dh) { errno = EINVAL; return -1; }
    struct emfw e = {0};
    if (selected(page, 1)) {
        struct cp_image im = {(uint32_t *)pixels, width, height};
        ew_page_begin(&e, w, h);
        ew_image(&e, (int32_t)(page->left * 20u), (int32_t)(page->top * 20u), (int32_t)(dw * 20u), (int32_t)(dh * 20u), pixels, width, height, image_step(&im));
        ew_page_end(&e);
    }
    return ew_submit(&e, r, printer, title, page, target);
}
/* A formatted document: text at its baseline (TA_BASELINE) in Arial, Times New Roman or Courier New, rules as filled
 * rectangles without an outline, pictures stretched to their rectangle. */
static int bound_doc(const char *r, unsigned printer, const char *title, const struct cp_doc *d, const struct cp_page *page, const char *target)
{
    static const char *const face[3] = {"Arial", "Times New Roman", "Courier New"};   /* l10n-ignore: font face names */
    static const unsigned pitch[3] = {0x22, 0x12, 0x31};      /* VARIABLE_PITCH|FF_SWISS, VARIABLE_PITCH|FF_ROMAN, FIXED_PITCH|FF_MODERN */
    unsigned w, h; geometry(page, &w, &h);
    struct emfw e = {0};
    uint16_t *u = malloc(1024 * sizeof(*u)); if (!u) return -1;
    unsigned i = 0;
    for (unsigned pg = 1; pg <= d->pages && !e.failed; pg++) {
        int active = selected(page, pg);
        if (active) {
            ew_page_begin(&e, w, h);
            uint32_t transparent = 1, baseline = 24, null_pen = 0x80000008u; ew_record(&e, 18, &transparent, 1); ew_record(&e, 22, &baseline, 1);
            ew_record(&e, 37, &null_pen, 1);
        }
        uint32_t font_key = ~0u, rgb = ~0u;
        for (; i < d->nops && d->ops[i].page == pg; i++) {
            const struct cp_op *o = &d->ops[i];
            if (!active) continue;
            if (o->kind == CP_OP_TEXT) {
                uint32_t key = (uint32_t)o->family << 24 | (uint32_t)(o->flags & 3u) << 16 | o->size;
                if (key != font_key) {
                    uint32_t one = 1;
                    if (font_key != ~0u) { uint32_t stock = 0x8000000du; ew_record(&e, 37, &stock, 1); ew_record(&e, 40, &one, 1); }   /* SYSTEM_FONT, then delete */
                    ew_font(&e, 1, -(int32_t)(o->size * 10u), o->flags & 1 ? 700 : 400, (o->flags & 2) != 0, pitch[o->family], face[o->family]);
                    ew_record(&e, 37, &one, 1); font_key = key;
                }
                if (o->rgb != rgb) { uint32_t c = (o->rgb >> 16 & 255) | (o->rgb & 0xff00u) | (o->rgb & 255) << 16; ew_record(&e, 24, &c, 1); rgb = o->rgb; }
                unsigned n = utf16_of((const unsigned char *)d->text + o->offset, o->length, u, 1024);
                if (n) ew_text(&e, o->x, o->y, u, n);
            } else if (o->kind == CP_OP_RULE) {
                uint32_t c = (o->rgb >> 16 & 255) | (o->rgb & 0xff00u) | (o->rgb & 255) << 16, brush[4] = {2, 0, c, 0}, two = 2;
                ew_record(&e, 39, brush, 4); ew_record(&e, 37, &two, 1);
                uint32_t box[4] = {(uint32_t)o->x, (uint32_t)o->y, (uint32_t)(o->x + (o->w ? o->w : 1)), (uint32_t)(o->y + (o->h ? o->h : 1))};
                ew_record(&e, 43, box, 4);
                uint32_t white = 0x80000000u; ew_record(&e, 37, &white, 1); ew_record(&e, 40, &two, 1);
            } else {
                const struct cp_image *im = &d->images[o->offset];
                ew_image(&e, o->x, o->y, o->w, o->h, im->pixels, im->width, im->height, image_step(im));
            }
        }
        if (active) ew_page_end(&e);
    }
    free(u);
    return ew_submit(&e, r, printer, title, page, target);
}
