/* SPDX-License-Identifier: MIT */
#include "fonts.h"
#include "../libdeskui/font_scripts.h"
#include "l10n.h"
#include <ciuki/font.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#if defined(__CIUKIOS__) && !defined(__linux__)
#include "../control/fonts_service.h"
#include "../../sdk/libreg/transport.h"
#endif

#define FACES 128
struct face { char family[64], path[260]; unsigned style; };
struct editor_fonts {
    struct face faces[FACES]; unsigned count;
    struct ciuki_font_face *active;
    unsigned em, ascent;
    const struct cn_fs *fs;
    char settings[CN_PATH];
    int initial;
};
static void add(struct editor_fonts *f, const char *path)
{
    if (f->count==FACES || strlen(path)>=260) return;
    struct ciuki_font_face *face=NULL; struct ciuki_font_metrics m;
    struct ciuki_font_classification classification;
    if (ciuki_font_open(path,&face)) return;
    int ok=!ciuki_font_get_metrics(face,&m) && !ciuki_font_get_classification(face,&classification);
    unsigned glyph=0;
    if (ok) {
        static const char required[]="Aa0 ";
        for (unsigned i=0;i<sizeof(required)-1;i++)
            if (ciuki_font_lookup(face,(unsigned char)required[i],&glyph) || !glyph) ok=0;
    }
    ciuki_font_close(face);
    if (!ok || !m.family[0] || strlen(m.family)>=64) return;
    unsigned style=(classification.weight>=600 ? DU_FONT_BOLD : 0) | (classification.selection&1 ? DU_FONT_ITALIC : 0);
    for (unsigned i=0;i<f->count;i++)
        if (!strcasecmp(f->faces[i].family,m.family) && f->faces[i].style==style) return;
    struct face *out=&f->faces[f->count++];
    strcpy(out->family,m.family); strcpy(out->path,path); out->style=style;
}
static void scan(struct editor_fonts *f, const char *dir)
{
    DIR *d=opendir(dir); if (!d) return;
    struct dirent *e;
    /* Bound work even for an adversarial directory. */
    for (unsigned i=0;i<1024 && (e=readdir(d));i++) {
        size_t n=strlen(e->d_name);
        if (n<4 || strcasecmp(e->d_name+n-4,".ttf")) continue;
        char path[260]; int k=snprintf(path,sizeof(path),"%s/%s",dir,e->d_name);
        if (k>0 && (size_t)k<sizeof(path)) add(f,path);
    }
    closedir(d);
}
#if defined(__CIUKIOS__) && !defined(__linux__)
static struct reg_remote broker={.fd=-1};
static uint32_t exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    size_t size=0; int e=reg_remote_win32(&broker,in,n,out,cap,&size);
    *used=(uint32_t)size; return e ? 1062u : 0;
}
static int native_path(const char *in,char *out,size_t cap)
{
    unsigned drive=(unsigned char)in[0]|32;
    if (drive<'a' || drive>'z' || in[1]!=':' || (in[2]!='/' && in[2]!='\\')) return -EINVAL;
    int n=drive=='c' ? snprintf(out,cap,"%s",in+2) : snprintf(out,cap,"/mnt/%c%s",drive,in+2);
    if (n<0 || (size_t)n>=cap) return -ENAMETOOLONG;
    for (char *p=out;*p;p++) if (*p=='\\') *p='/';
    return 0;
}
static void registrations(struct editor_fonts *f)
{
    struct cp_font_entry *entries=calloc(FACES,sizeof(*entries));
    if (!entries) return;
    struct cp_font_services s={.registry=exchange,.native_path=native_path};
    int n=cp_font_service_catalog(&s,entries,FACES);
    for (int i=0;i<n;i++) add(f,entries[i].path);
    free(entries); reg_remote_close(&broker);
}
#endif
static unsigned families(void *ctx,const char **out,unsigned cap)
{
    struct editor_fonts *f=ctx; unsigned n=0;
    for (unsigned i=0;i<f->count && n<cap;i++) {
        unsigned j=0; while (j<n && strcasecmp(out[j],f->faces[i].family)) j++;
        if (j==n) out[n++]=f->faces[i].family;
    }
    return n;
}
static unsigned catalog(void *ctx,struct du_font_face *out,unsigned capacity)
{
    struct editor_fonts *f=ctx; const char *names[32];
    unsigned n=families(ctx,names,capacity<32 ? capacity : 32);
    for (unsigned i=0;i<n;i++) {
        out[i]=(struct du_font_face){.family=names[i],.sources=DU_FONT_SCREEN};
        for (unsigned j=0;j<f->count;j++) if (!strcasecmp(f->faces[j].family,names[i])) {
            struct ciuki_font_face *face=NULL;
            if (!ciuki_font_open(f->faces[j].path,&face)) { out[i].scripts=du_face_scripts(face); ciuki_font_close(face); }
            break;
        }
    }
    return n;
}
static unsigned width(void *ctx,const char *s,size_t n)
{
    struct editor_fonts *f=ctx; int32_t w=64;
    if (ciuki_font_measure(f->active,f->em,s,n,&w)) return 1;
    return w>0 ? (unsigned)(w+32)/64 : 1;
}
static void draw(void *ctx,struct du_canvas *c,int x,int baseline,const char *s,size_t n,uint32_t colour)
{
    struct editor_fonts *f=ctx; char ch[5];
    if (n>4) return;
    memcpy(ch,s,n);ch[n]=0;
    (void)du_text_face(c,f->active,f->em,x,baseline,ch,colour);
}
static int match(struct editor_fonts *f,const struct du_font_choice *c)
{
    for (unsigned i=0;i<f->count;i++)
        if (!strcasecmp(f->faces[i].family,c->family) && f->faces[i].style==c->style) return (int)i;
    return -1;
}
static int supported(void *ctx,const char *family,unsigned style)
{
    struct du_font_choice c={.style=style};
    snprintf(c.family,sizeof(c.family),"%s",family);
    return match(ctx,&c)>=0;
}
static int apply(void *ctx,struct du_textarea *ta,struct du_font_choice *c)
{
    struct editor_fonts *f=ctx;
    if (c->points<6 || c->points>72 || c->style>3) return -EINVAL;
    int at=match(f,c);
    if (at<0 && f->initial) {
        /* Missing saved family/style: use an actual installed regular face. */
        strcpy(c->family,"Liberation Mono"); c->style=0; at=match(f,c);  /* l10n-ignore */
        if (at<0 && f->count) at=0;
        if (at>=0) { strcpy(c->family,f->faces[at].family); c->style=f->faces[at].style; }
    }
    if (at<0) return -ENOENT;
    struct ciuki_font_face *next=NULL;struct ciuki_font_size_metrics m;
    unsigned em=c->points*256u/3u;
    if (ciuki_font_open(f->faces[at].path,&next)) return -errno;
    if (ciuki_font_get_size_metrics(next,em,&m)) {ciuki_font_close(next);return -EINVAL;}
    if (!f->initial && f->settings[0]) {
        char text[160];du_font_format(text,sizeof(text),c);
        int error=f->fs->save(f->fs->ctx,f->settings,text,strlen(text));
        if (error) {ciuki_font_close(next);return error;}
    }
    ciuki_font_close(f->active);f->active=next;f->em=em;
    f->ascent=m.ascent>0 ? (unsigned)(m.ascent+63)/64 : 1;
    unsigned height=f->ascent+(m.descent<0 ? (unsigned)(-m.descent+63)/64 : 0)+(m.line_gap>0 ? (unsigned)(m.line_gap+63)/64 : 0)+2;
    if (height<3) height=3;
    struct du_ta_font font={f,height,f->ascent,width(f," ",1),width,draw};
    du_ta_set_font(ta,&font);
    f->initial=0;return 0;
}
static void sample(struct du_canvas *c,struct du_rect box,const struct du_font_choice *choice,void *ctx)
{
    struct editor_fonts *f=ctx;int at=match(f,choice);
    if (at<0 || choice->points<6 || choice->points>72) {du_text(c,box.x,box.y,_("Style unavailable"),DU_GRAY);return;}
    struct ciuki_font_face *face=NULL;
    if (!ciuki_font_open(f->faces[at].path,&face)) {
        struct du_rect old=c->clip;c->clip=du_intersection(old,box);
        du_text_face(c,face,choice->points*256u/3u,box.x,box.y+box.h*3/4,"AaBbYyZz",DU_INK);
        c->clip=old;ciuki_font_close(face);
    }
}
int cn_fonts_setup(struct cn_app *a,const char *directory,const char *settings)
{
    struct editor_fonts *f=calloc(1,sizeof(*f));if (!f) return -ENOMEM;
    f->fs=a->fs;f->initial=1;
    if (directory) scan(f,directory);
    else {
        scan(f,"/System/fonts");
#if defined(__CIUKIOS__) && !defined(__linux__)
        registrations(f);
#endif
    }
    if (!f->count) {free(f);return -ENOENT;}
    a->font_choice=(struct du_font_choice){.family="Inconsolata",.points=9};
    if (settings && strlen(settings)<sizeof(f->settings)) {
        strcpy(f->settings,settings);char text[160];size_t n=0;struct du_font_choice saved;
        if (!f->fs->load(f->fs->ctx,settings,text,sizeof(text)-1,&n)) {
            text[n]=0;
            if (!du_font_parse(text,&saved) && saved.points>=6 && saved.points<=72 && saved.style<=3) a->font_choice=saved;
        }
    }
    static const struct cn_font_ops ops={families,apply,sample,supported,catalog};
    a->fonts=&ops;a->font_ctx=f;return 0;
}
void cn_fonts_shutdown(struct cn_app *a)
{
    struct editor_fonts *f=a->font_ctx;
    if (f) {ciuki_font_close(f->active);free(f);}
    a->fonts=NULL;a->font_ctx=NULL;
}
