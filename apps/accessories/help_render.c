/* SPDX-License-Identifier: MIT
 * Bounded passive help layout. All drawing respects the canvas damage clip.
 * Text offsets remain those of the parser (including inline object bytes). */
#include "help.h"
#include "l10n.h"
#include "../desktop/theme.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static unsigned em(struct hf_style s) { return s.size<8 ? 8 : s.size>48 ? 48 : s.size; }
static int advance(unsigned char ch,struct hf_style s)
{
    if (ch=='\t') return (int)em(s)*2;
    char one[2]={(char)(ch>=32 && ch<127 ? ch : '?'),0};
    int font=s.flags&HF_MONO ? DESK_FONT_MONO : DESK_FONT_UI;
    int w=du_text_width_font(font,one)*(int)em(s)/16;
    return w>0 ? w : 1;
}
static void glyph(struct du_canvas *c,int x,int y,unsigned char ch,struct hf_style s,int link)
{
    if (ch<=32) return;
    /* Rasterize through the system font then scale by the authored em size.
     * This preserves style/size/color without requiring installed HLP faces. */
    uint32_t pixels[32*24]; for (unsigned i=0;i<32*24;i++) pixels[i]=0xffffff;
    struct du_canvas temp={0}; temp.pixels=pixels; temp.width=32; temp.height=24; temp.clip=(struct du_rect){0,0,32,24};
    char one[2]={(char)(ch<127 ? ch : '?'),0};
    int font=s.flags&HF_MONO ? DESK_FONT_MONO : DESK_FONT_UI;
    du_text_font(&temp,font,0,0,one,0);
    int w=du_text_width_font(font,one),size=(int)em(s),width=w*size/16;
    uint32_t color=link ? 0x007040 : s.color;
    for (int py=0;py<size;py++) for (int px=0;px<width;px++) {
        unsigned sample=(unsigned)(py*16/size)*32+(unsigned)(px*16/size);
        if (sample>=32*24 || pixels[sample]==0xffffff) continue;
        int italic=s.flags&HF_ITALIC ? (size-py)/5 : 0;
        du_fill(c,(struct du_rect){x+px+italic,y+py,1+(s.flags&HF_BOLD ? 1 : 0),1},color);
    }
    if ((s.flags&HF_UNDERLINE) || link) du_hline(c,x,y+size-1,width,color);
    if (s.flags&HF_STRIKE) du_hline(c,x,y+size/2,width,color);
}
static void image_draw(struct du_canvas *c,const struct hf_image *i,struct du_rect box)
{
    if (!i->rgba) {
        du_outline(c,box,0x9a3030);
        du_text_fit(c,box.x+3,box.y+3,box.w-6,i->alt[0] ? i->alt : _("Image unavailable"),0x9a3030);
        return;
    }
    struct du_rect visible=du_intersection(box,c->clip);
    visible=du_intersection(visible,(struct du_rect){0,0,c->width,c->height});
    for (int y=visible.y;y<visible.y+visible.h;y++) for (int x=visible.x;x<visible.x+visible.w;x++) {
        size_t sy=(size_t)(y-box.y)*i->height/(unsigned)box.h, sx=(size_t)(x-box.x)*i->width/(unsigned)box.w;
        const uint8_t *p=i->rgba+(sy*i->width+sx)*4;
        uint32_t *dst=&c->pixels[(size_t)y*c->width+x],bg=*dst; unsigned a=p[3];
        unsigned r=(p[0]*a+((bg>>16)&255)*(255-a)+127)/255;
        unsigned g=(p[1]*a+((bg>>8)&255)*(255-a)+127)/255;
        unsigned b=(p[2]*a+(bg&255)*(255-a)+127)/255;
        *dst=r<<16|g<<8|b;
    }
}
static int render_page(const struct hf_page *p,struct du_canvas *c,struct du_rect box,
                       size_t offset,int scroll,size_t seek,int *seek_y,int hx,int hy,size_t *hit,
                       int insertion,size_t selection_lo,size_t selection_hi)
{
    uint64_t nearest=UINT64_MAX;
    int x=0,y=0,line=20,found=0; unsigned run=0,image=0,link=0;
    struct hf_style style={0x202020,16,0};
    if (hit) *hit=SIZE_MAX;
    if (seek_y) *seek_y=0;
    if (box.w<8 || offset>p->length) return 0;
    size_t end=p->length; if (end-offset>HF_TEXT_LIMIT) end=offset+HF_TEXT_LIMIT;
    for (size_t at=offset;at<end;at++) {
        while (run<p->run_count && p->runs[run].position<=at) style=p->runs[run++].style;
        while (image<p->image_count && p->images[image].position<at) image++;
        while (link<p->link_count && p->links[link].end<=at) link++;
        int linked=link<p->link_count && p->links[link].start<=at && at<p->links[link].end;
        unsigned char ch=(unsigned char)p->text[at];
        const struct hf_image *im=image<p->image_count && p->images[image].position==at ? &p->images[image] : NULL;
        int w=im ? (int)(im->rgba ? im->display_width : 160) : advance(ch,style);
        int h=im ? (int)(im->rgba ? im->display_height : 24) : (int)em(style)+4;
        if (im && w>box.w) { h=h*box.w/w; w=box.w; if (!h) h=1; }
        if (!im && ch!=' ' && ch!='\n' && ch!='\t' && (at==offset || p->text[at-1]==' ' || p->text[at-1]=='\n')) {
            int word=w;
            for (size_t k=at+1;k<end && word<=box.w;k++) {
                unsigned char next=(unsigned char)p->text[k]; if (next<=32) break;
                word+=advance(next,style);
            }
            if (x && word<=box.w && x+word>box.w) { y+=line; x=0; line=20; }
        }
        if (ch!='\n' && x && x+w>box.w) { y+=line; x=0; line=20; }
        if (!found && at>=seek) { if (seek_y) *seek_y=y; found=1; }
        struct du_rect r={box.x+x,box.y+y-scroll,ch=='\n' ? 1 : w,h};
        if (hit && insertion) {
            int64_t dx=hx<r.x ? (int64_t)r.x-hx : hx>r.x+r.w ? (int64_t)hx-r.x-r.w : 0;
            int64_t dy=hy<r.y ? (int64_t)r.y-hy : hy>=r.y+r.h ? (int64_t)hy-(r.y+r.h-1) : 0;
            uint64_t distance=(uint64_t)dx*dx+(uint64_t)dy*dy;
            if (distance<nearest) { nearest=distance; *hit=at+(ch!='\n' && hx>=r.x+(r.w+1)/2); }
        } else if (hit && du_contains(r,hx,hy)) *hit=at;
        if (ch=='\n') {
            if (c && at>=selection_lo && at<selection_hi) du_fill(c,r,0x0a246a);
            y+=line; x=0; line=20; continue;
        }
        if (h>line) line=h;
        if (c && du_intersection(r,c->clip).h>0) {
            if (im) image_draw(c,im,r);
            else if (at>=selection_lo && at<selection_hi) {
                du_fill(c,r,0x0a246a);
                struct hf_style selected=style; selected.color=0xffffff;
                glyph(c,r.x,r.y,ch,selected,0);
            } else glyph(c,r.x,r.y,ch,style,linked);
        }
        x+=w;
    }
    if (!found && seek_y) *seek_y=y;
    return y+line;
}
int help_render_page(const struct hf_page *p,struct du_canvas *c,struct du_rect box,
                     size_t offset,int scroll,size_t seek,int *seek_y,int hx,int hy,size_t *hit)
{ return render_page(p,c,box,offset,scroll,seek,seek_y,hx,hy,hit,0,0,0); }
static struct du_rect body(const struct help_app *a)
{
    struct du_rect r=du_get(a->ui,H_TEXT)->box;
    r.x+=6; r.y+=4; r.w-=12; r.h-=8; return r;
}
void help_surface_update(struct help_app *a)
{
    struct du_widget *text=du_get(a->ui,H_TEXT),*sb=du_get(a->ui,H_PAGE_SCROLL);
    int external=a->topic==-2 && a->document;
    text->kind=external ? DU_CANVAS : DU_TEXTAREA; text->wheel_events=external;
    int was_hidden=sb->hidden,old_value=sb->value,old_total=sb->total,old_page=sb->page;
    sb->hidden=!external;
    if (was_hidden!=sb->hidden) du_invalidate(a->ui,sb->box);
    if (!external) return;
    struct du_rect r=body(a);
    a->page_height=help_render_page(&a->document->pages[a->external_page],NULL,r,a->external_offset,0,0,NULL,0,0,NULL);
    int max=a->page_height-r.h; if (max<0) max=0;
    if (a->page_scroll>max) a->page_scroll=max;
    if (a->page_scroll<0) a->page_scroll=0;
    sb->value=a->page_scroll; sb->total=a->page_height; sb->page=r.h;
    if (old_value!=sb->value || old_total!=sb->total || old_page!=sb->page) du_invalidate(a->ui,sb->box);
}
void help_surface_paint(struct du_ui *u,void *user)
{
    struct help_app *a=user; if (a->topic!=-2 || !a->document) return;
    struct du_canvas *c=&u->canvas; struct du_rect saved=c->clip,box=du_get(u,H_TEXT)->box;
    c->clip=du_intersection(saved,box); du_fill(c,box,0xffffff); du_edge(c,box,DU_SUNKEN);
    struct du_rect r=body(a); c->clip=du_intersection(saved,r);
    size_t lo,hi; du_ta_selection(&a->ta,&lo,&hi);
    render_page(&a->document->pages[a->external_page],c,r,a->external_offset,a->page_scroll,0,NULL,0,0,NULL,
                0,a->external_offset+lo,a->external_offset+hi);
    c->clip=saved;
}
static size_t selection_hit(struct help_app *a,int x,int y)
{
    size_t hit;
    render_page(&a->document->pages[a->external_page],NULL,body(a),a->external_offset,a->page_scroll,
                0,NULL,x,y,&hit,1,0,0);
    if (hit==SIZE_MAX || hit<a->external_offset) return 0;
    hit-=a->external_offset; return hit>a->ta.len ? a->ta.len : hit;
}
static void selection_reveal(struct help_app *a)
{
    int y; struct du_rect r=body(a);
    help_render_page(&a->document->pages[a->external_page],NULL,r,a->external_offset,0,
                     a->external_offset+a->ta.cursor,&y,0,0,NULL);
    if (y<a->page_scroll) a->page_scroll=y;
    else if (y+24>a->page_scroll+r.h) a->page_scroll=y+24-r.h;
}
void help_surface_event(struct help_app *a,const struct du_event *e)
{
    if (a->topic!=-2 || !a->document) return;
    if (e->type==DU_EV_CHANGE && e->id==H_PAGE_SCROLL) a->page_scroll=du_get(a->ui,H_PAGE_SCROLL)->value;
    else if (e->type==DU_EV_POINTER && e->id==H_TEXT) {
        if (e->index==DU_POINTER_WHEEL) a->page_scroll-=e->x*60;
        else if (e->index==DU_POINTER_DOWN && e->key==1) {
            size_t hit=selection_hit(a,e->x,e->y);
            du_ta_select(&a->ta,a->ui->modifiers&DU_SHIFT ? a->ta.anchor : hit,hit);
            a->page_select_origin=hit; a->page_select_dragged=0; a->ta.drag=DU_TA_DRAG_SELECT;
        } else if ((e->index==DU_POINTER_MOVE || e->index==DU_POINTER_UP) && e->key==1 && a->ta.drag==DU_TA_DRAG_SELECT) {
            size_t cursor=selection_hit(a,e->x,e->y);
            if (cursor!=a->page_select_origin) a->page_select_dragged=1;
            du_ta_select(&a->ta,a->ta.anchor,cursor);
            if (e->index==DU_POINTER_MOVE) {
                selection_reveal(a);
                help_surface_update(a); du_invalidate_widget(a->ui,H_TEXT); return;
            }
            a->ta.drag=DU_TA_DRAG_NONE;
            if (a->page_select_dragged || (a->ui->modifiers&DU_SHIFT)) {
                du_invalidate_widget(a->ui,H_TEXT); return;
            }
            size_t hit;
            struct hf_page *p=&a->document->pages[a->external_page];
            help_render_page(p,NULL,body(a),a->external_offset,a->page_scroll,0,NULL,e->x,e->y,&hit);
            for (unsigned i=0;i<p->link_count;i++) if (hit>=p->links[i].start && hit<p->links[i].end) {
                int error=help_follow(a,p->links[i].target);
                if (error) du_message(a->ui,H_D_INFO,_("CiukiOS Help"),_("This help link could not be opened."),DU_DLG_ICON_WARNING,NULL,0,0,0);
                return;
            }
        } else if (e->index==DU_POINTER_CANCEL) a->ta.drag=DU_TA_DRAG_NONE;
    } else if (e->type==DU_EV_KEY && e->id==H_TEXT) {
        if ((a->ui->modifiers&(DU_SHIFT|DU_CTRL)) || e->key==DU_KEY_LEFT || e->key==DU_KEY_RIGHT) {
            if (du_ta_key(&a->ta,e->key,a->ui->modifiers)) selection_reveal(a);
        } else if (e->key==DU_KEY_DOWN) a->page_scroll+=20;
        else if (e->key==DU_KEY_UP) a->page_scroll-=20;
        else if (e->key==DU_KEY_PGDN) a->page_scroll+=body(a).h;
        else if (e->key==DU_KEY_PGUP) a->page_scroll-=body(a).h;
        else if (e->key==DU_KEY_HOME) a->page_scroll=0;
        else if (e->key==DU_KEY_END) a->page_scroll=a->page_height;
    }
    help_surface_update(a); du_invalidate_widget(a->ui,H_TEXT); du_invalidate_widget(a->ui,H_PAGE_SCROLL);
}
struct popup { struct help_app *app; struct du_ui *ui; struct hf_document *document; unsigned page; int owned,scroll; };
static void popup_free(void *v)
{
    struct popup *p=v; struct help_app *a=p->app; p->ui->dirty=1;
    if (p->owned) hf_close(p->document);
    free(p);
    if (a->popup_only && a->quit) { a->popup_only=0; a->quit(a->host); }
}
static void popup_draw(struct du_ui *u)
{
    struct popup *p=u->dialog.state; struct du_rect r=u->dialog.box;
    struct du_canvas *c=&u->canvas; du_fill(c,r,0xffffdf); du_outline(c,r,0x202020);
    r.x+=8; r.y+=8; r.w-=16; r.h-=16; c->clip=du_intersection(c->clip,r);
    help_render_page(&p->document->pages[p->page],c,r,0,p->scroll,0,NULL,0,0,NULL);
}
static int popup_key(struct du_ui *u,unsigned code)
{
    struct popup *p=u->dialog.state;
    if (code==DU_KEY_DOWN || code==DU_KEY_PGDN) {
        int height=help_render_page(&p->document->pages[p->page],NULL,(struct du_rect){0,0,u->dialog.box.w-16,1},0,0,0,NULL,0,0,NULL);
        p->scroll+=code==DU_KEY_DOWN ? 20 : u->dialog.box.h-16;
        int max=height-u->dialog.box.h+16; if (max<0) max=0; if (p->scroll>max) p->scroll=max;
    } else if (code==DU_KEY_UP || code==DU_KEY_PGUP) { p->scroll-=code==DU_KEY_UP ? 20 : u->dialog.box.h-16; if (p->scroll<0) p->scroll=0; }
    else du_dialog_close(u);
    du_invalidate(u,u->dialog.box); return 1;
}
static int popup_press(struct du_ui *u,int button,int x,int y)
{ (void)button; (void)x; (void)y; du_dialog_close(u); return 1; }
int help_popup(struct help_app *a,struct hf_document *d,unsigned page,int owned)
{
    int e=hf_page_images(d,page); if (e) return e;
    struct popup *p=calloc(1,sizeof(*p)); if (!p) return -ENOMEM;
    *p=(struct popup){a,a->ui,d,page,owned,0};
    struct du_ui *u=a->ui;
    int w=u->canvas.width-24; if (w>400) w=400;
    if (w<32 || u->canvas.height<48) { free(p); return -EINVAL; }
    int h=help_render_page(&d->pages[page],NULL,(struct du_rect){0,0,w-16,1},0,0,0,NULL,0,0,NULL)+16;
    if (h>u->canvas.height-24) h=u->canvas.height-24;
    int x=u->mouse_x,y=u->mouse_y+16;
    if (x+w>u->canvas.width-8) x=u->canvas.width-w-8;
    if (y+h>u->canvas.height-8) y=u->canvas.height-h-8;
    if (x<8) x=8; if (y<8) y=8;
    int screen_position=a->popup_position_set;
    if (screen_position) { x=a->popup_x; y=a->popup_y+16; a->popup_position_set=0; }
    int popup_only=a->popup_only; a->popup_only=0;
    du_message(u,H_D_POPUP,"","",DU_DLG_ICON_NONE,NULL,0,0,0);
    a->popup_only=popup_only;
    u->dialog.popup=screen_position ? 2 : 1;
    u->dialog.box=(struct du_rect){x,y,w,h}; u->dialog.count=u->dialog.buttons=0;
    u->dialog.state=p; u->dialog.free_state=popup_free; u->dialog.on_draw=popup_draw;
    u->dialog.on_key=popup_key; u->dialog.on_press=popup_press;
    u->dirty=1; return 0;
}
