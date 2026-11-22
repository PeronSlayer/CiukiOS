/* SPDX-License-Identifier: MIT
 * Image Viewer window on libdeskui: toolbar, painted image area, status bar. */
#include "viewer.h"
#include "l10n.h"
#include "../libdeskui/job.h"
#include "../libdeskui/recent.h"
#include "wallpaper.h"
#include "../libprint/print.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define TOOLBAR_Y 22
#define TOOLBAR_H 30
#define STATUS_H 20
#define AREA_BG 0x3c4b52u

static int fs_read(void *ctx, const char *path, uint8_t **data, size_t *size, size_t limit)
{
    (void)ctx;
    FILE *f = fopen(path, "rb");
    if (!f) return -errno;
    size_t cap = 65536, n = 0; uint8_t *buffer = malloc(cap);
    int err = buffer ? 0 : -ENOMEM;
    while (!err) {
        if (n == cap) {
            if (cap >= limit) { err = -EFBIG; break; }
            cap = cap * 2 > limit ? limit : cap * 2;
            uint8_t *grown = realloc(buffer, cap);
            if (!grown) { err = -ENOMEM; break; }
            buffer = grown;
        }
        size_t got = fread(buffer + n, 1, cap - n, f);
        n += got;
        if (!got) { if (ferror(f)) err = -EIO; break; }
    }
    fclose(f);
    if (err) { free(buffer); return err; }
    *data = buffer; *size = n;
    return 0;
}
static const struct viewer_fs native = { fs_read, du_posix_lister, NULL, du_posix_list_each };
const struct viewer_fs *viewer_native_fs(void) { return &native; }
static void clear_thumbs(struct viewer_app *a)
{ for(unsigned i=0;i<256;i++)viewer_free(&a->thumbs[i]);memset(a->thumb_state,0,sizeof(a->thumb_state)); }
static void invalidate_thumb(struct viewer_app *a,unsigned page)
{ viewer_free(&a->thumbs[page]);a->thumb_state[page]=0; }
static void clear_notes(struct viewer_app *a)
{
    for(unsigned i=0;i<a->note_count;i++)viewer_note_release(&a->notes[i]);
    a->note_count=0;a->selected=-1;free(a->stroke);a->stroke=NULL;a->stroke_points=0;
}
/* fx-bc-ax9: the Wang annotations of every page (TIFF tag 32932), editable
 * as Imaging keeps them. A block this Viewer cannot parse (the 16-bit form)
 * is kept whole and written back unchanged. */
static void load_notes(struct viewer_app *a)
{
    if(!a->document || a->pages<1)return;
    for(unsigned page=0;page<a->pages;page++) {
        const uint8_t *data;size_t size;unsigned count=0;
        if(viewer_tiff_tag(a->document,a->document_size,page,VIEWER_WANG_TAG,&data,&size) || !size)continue;
        int e=viewer_wang_read(data,size,page,a->notes+a->note_count,256-a->note_count,&count);
        if(!e) { a->note_count+=count;continue; }
        if(a->note_count==256)break;
        struct viewer_annotation *raw=&a->notes[a->note_count];
        memset(raw,0,sizeof(*raw));raw->page=page;raw->kind=VIEWER_NOTE_FOREIGN;raw->raw_page=1;raw->hidden=1;
        raw->wang=malloc(size);if(!raw->wang)continue;
        memcpy(raw->wang,data,size);raw->wang_size=size;a->note_count++;
    }
}

struct du_rect viewer_area(const struct viewer_app *a)
{
    const struct du_canvas *c = &a->ui->canvas;
    int thumbs=a->thumbnails && a->pages>1 ? 90 : 0;
    return (struct du_rect){2+thumbs, TOOLBAR_Y + TOOLBAR_H + 2, c->width - 4-thumbs, c->height - (TOOLBAR_Y + TOOLBAR_H + 4) - STATUS_H};
}
static int effective_zoom(const struct viewer_app *a)
{
    struct du_rect r = viewer_area(a);
    return a->zoom ? a->zoom : viewer_fit_percent(&a->image, r.w, r.h);
}
static void clamp_scroll(struct viewer_app *a)
{
    struct du_rect r = viewer_area(a); int z = effective_zoom(a);
    int max_x = a->image.width - (int)((int64_t)r.w * 100 / z), max_y = a->image.height - (int)((int64_t)r.h * 100 / z);
    if (a->scroll_x > max_x) a->scroll_x = max_x;
    if (a->scroll_y > max_y) a->scroll_y = max_y;
    if (a->scroll_x < 0) a->scroll_x = 0;
    if (a->scroll_y < 0) a->scroll_y = 0;
}
static void status(struct viewer_app *a)
{
    char text[256];
    if (a->loaded)
        snprintf(text, sizeof(text), _("%.80s   %d x %d %s   %d%%%s   %d of %u%s"), acc_basename(a->path), a->image.width, a->image.height,
                 a->image.format, effective_zoom(a), a->zoom ? "" : _(" (fit)"), a->index + 1, a->count,
                 a->rotation == 1 ? _("   rotated right") : a->rotation == 2 ? _("   rotated 180") : a->rotation == 3 ? _("   rotated left") : "");
    else snprintf(text, sizeof(text), "%s", a->error[0] ? a->error : _("Open an image with File > Open, or from Files."));
    if (a->loaded && a->pages>1) { size_t used=strlen(text);snprintf(text+used,sizeof(text)-used,_("   Page %u of %u"),a->page+1,a->pages); }
    struct du_widget *status_widget=du_get(a->ui,V_STATUS);
    if (strcmp(status_widget->text,text)) { du_set_text(status_widget,text); du_invalidate(a->ui,status_widget->box); }
    int many = a->count > 1;
    int ids[]={V_PREV,V_NEXT};
    for (unsigned i=0;i<2;i++) {
        struct du_widget *w=du_get(a->ui,ids[i]);
        if (w->disabled!=!many) { w->disabled=(uint8_t)!many;du_invalidate(a->ui,w->box); }
    }
    a->file_items[1].flags = a->file_items[2].flags = many ? 0 : DU_ITEM_DISABLED;
    a->file_items[11].flags = a->loaded && !a->loading ? 0 : DU_ITEM_DISABLED;
    a->file_items[12].flags=a->file_items[11].flags;
    unsigned wall = a->wallpaper && a->loaded ? 0 : DU_ITEM_DISABLED;
    a->file_items[6].flags = a->file_items[7].flags = a->file_items[8].flags = wall;   /* the three Set As Wallpaper rows, after Page Setup and Print */
    a->view_items[6].flags = a->view_items[7].flags = a->view_items[8].flags = a->loaded ? 0 : DU_ITEM_DISABLED;
    a->view_items[9].flags=a->loaded && a->page ? 0 : DU_ITEM_DISABLED;
    a->view_items[10].flags=a->loaded && a->page+1<a->pages ? 0 : DU_ITEM_DISABLED;
    a->view_items[11].flags=a->pages>1 ? (a->thumbnails ? DU_ITEM_CHECKED : 0) : DU_ITEM_DISABLED;
    for(unsigned i=0;i<12;i++)a->annotation_items[i].flags=a->loaded && !a->loading ? 0 : DU_ITEM_DISABLED;
    if(a->selected<0)a->annotation_items[9].flags=DU_ITEM_DISABLED;
    for(unsigned i=0;i<9;i++) {
        static const int tool[9]={-1,VIEWER_NOTE_FREEHAND,VIEWER_NOTE_LINE,VIEWER_NOTE_HIGHLIGHT,VIEWER_NOTE_RECT,VIEWER_NOTE_FILLED,VIEWER_NOTE_TEXT,VIEWER_NOTE_NOTE,VIEWER_NOTE_STAMP};
        if(a->annotate==tool[i] && a->loaded)a->annotation_items[i].flags|=DU_ITEM_CHECKED;
    }
}
void viewer_layout(struct viewer_app *a)
{
    struct du_canvas *c = &a->ui->canvas;
    /* Icon tool bar (Win98 Image Preview style): Open | Previous Next | Zoom Out Zoom In | Best Fit Actual Size. */
    static const int ids[7] = { V_OPEN, V_PREV, V_NEXT, V_OUT, V_IN, V_FIT, V_ACTUAL };
    static const int seps[7] = { 1, 0, 1, 0, 1, 0, 0 };
    du_get(a->ui, V_BAND)->box = (struct du_rect){0, TOOLBAR_Y, c->width, TOOLBAR_H};
    int x = 4, sep_index = 0;
    for (int i = 0; i < 7; i++) {
        du_get(a->ui, ids[i])->box = (struct du_rect){x, TOOLBAR_Y + 2, 28, TOOLBAR_H - 4}; x += 28;
        if (seps[i]) { du_get(a->ui, V_TSEP1 + sep_index)->box = (struct du_rect){x + 2, TOOLBAR_Y + 4, 2, TOOLBAR_H - 8}; x += 7; sep_index++; }
    }
    du_get(a->ui, V_STATUS)->box = (struct du_rect){0, c->height - STATUS_H, c->width, STATUS_H};
    struct du_widget *image=du_get(a->ui,V_IMAGE);if(image)image->box=(struct du_rect){2,TOOLBAR_Y+TOOLBAR_H+2,c->width-4,c->height-(TOOLBAR_Y+TOOLBAR_H+4)-STATUS_H};
}

static void resize_layout(struct du_ui *u, void *user)
{
    (void)u;
    struct viewer_app *a = user;
    viewer_layout(a); clamp_scroll(a); status(a);
}

/* The viewer's order of a folder's images: by name without regard to case (then exactly, so that the order is one). */
static int by_name(const void *x, const void *y)
{
    const char *a = *(char *const *)x, *b = *(char *const *)y;
    int r = strcasecmp(a, b);
    return r ? r : strcmp(a, b);
}
static void folder_clear(struct viewer_app *a)
{
    free(a->names); free(a->name_text); a->names = NULL; a->name_text = NULL; a->name_bytes = 0; a->count = 0; a->index = 0;
}
/* fx-bigfolders round 2: one listed entry. Only the images' names are kept, one after the other in a block that
 * doubles (about 14 bytes for a camera's name, against 784 for a du_file_entry): 50,000 images take under 1 MB with
 * their pointers. */
struct folder_scan { struct viewer_app *app; size_t room; int error; };
static int folder_emit(void *sink, const struct du_file_entry *e)
{
    struct folder_scan *s = sink; struct viewer_app *a = s->app;
    if (e->directory || !viewer_is_image_name(e->name)) return 0;
    size_t n = strlen(e->name) + 1;
    if (a->count == UINT32_MAX / sizeof(char *) || a->name_bytes > SIZE_MAX / 2 - n) return s->error = -E2BIG;
    if (a->name_bytes + n > s->room) {
        size_t room = s->room ? s->room * 2 : 4096;
        while (room < a->name_bytes + n) room *= 2;
        char *text = realloc(a->name_text, room);
        if (!text) return s->error = -ENOMEM;
        a->name_text = text; s->room = room;
    }
    memcpy(a->name_text + a->name_bytes, e->name, n); a->name_bytes += n; a->count++;
    return 0;
}
static void scan_folder(struct viewer_app *a)
{
    folder_clear(a);
    struct folder_scan scan = {a, 0, 0};
    int error = 0;
    if (a->fs->list_each) error = a->fs->list_each(a->fs->ctx, a->folder, folder_emit, &scan);
    else if (a->fs->list == du_posix_lister) error = du_posix_list_each(a->fs->ctx, a->folder, folder_emit, &scan);
    else if (a->fs->list) {
        /* a fixed-buffer lister fills the array it is given: it is asked again with a larger one, as the dialogs do */
        for (unsigned capacity = DU_FILE_ENTRIES;;) {
            struct du_file_entry *entries = calloc(capacity, sizeof(*entries));
            if (!entries) { error = -ENOMEM; break; }
            unsigned n = 0; error = a->fs->list(a->fs->ctx, a->folder, entries, capacity, &n);
            if (!error && n >= capacity && capacity < DU_FILE_LEGACY_MAX) { free(entries); capacity *= 4; continue; }
            for (unsigned i = 0; !error && i < n && i < capacity; i++) error = folder_emit(&scan, &entries[i]);
            free(entries); break;
        }
    }
    if (!error && a->count && !(a->names = malloc((size_t)a->count * sizeof(*a->names)))) error = -ENOMEM;
    if (error) { folder_clear(a); return; }   /* the folder cannot be read: no Next and Previous, as before */
    char *at = a->name_text;
    for (unsigned i = 0; i < a->count; i++) { a->names[i] = at; at += strlen(at) + 1; }
    if (a->count > 1) qsort(a->names, a->count, sizeof(*a->names), by_name);
    const char *base = acc_basename(a->path);
    for (unsigned i = 0; i < a->count; i++) if (!strcmp(a->names[i], base)) a->index = (int)i;
}
/* The one name of a document that is in no folder (a scan). */
static void folder_single(struct viewer_app *a, const char *name)
{
    folder_clear(a);
    size_t n = strlen(name) + 1;
    a->name_text = malloc(n); a->names = malloc(sizeof(*a->names));
    if (!a->name_text || !a->names) { folder_clear(a); return; }
    memcpy(a->name_text, name, n); a->name_bytes = n; a->names[0] = a->name_text; a->count = 1;
}

struct viewer_load { struct du_job job; struct viewer_app result; char path[VIEWER_PATH]; int error; };
static void load_image(void *arg)
{
    struct viewer_load *l=arg;
    l->error=viewer_open(&l->result,l->path);
}
void viewer_poll(struct viewer_app *a)
{
    struct viewer_load *l=a->loading;
    if (!l || !du_job_ready(&l->job)) return;
    du_job_finish(&l->job);
    viewer_free(&a->image); a->image=l->result.image;
    clear_thumbs(a);
    free(a->document);a->document=l->result.document;a->document_size=l->result.document_size;
    clear_notes(a);memcpy(a->notes,l->result.notes,sizeof(a->notes[0])*l->result.note_count);a->note_count=l->result.note_count;
    a->pages=l->result.pages;a->page=0;memset(a->page_rotation,0,sizeof(a->page_rotation));
    memset(a->edited,0,sizeof(a->edited));
    a->loaded=l->result.loaded; a->zoom=0; a->scroll_x=a->scroll_y=0; a->rotation=0;
    strcpy(a->path,l->result.path); strcpy(a->folder,l->result.folder); strcpy(a->error,l->result.error);
    /* the folder's names pass from the load to the window */
    free(a->names); free(a->name_text);
    a->names=l->result.names; a->name_text=l->result.name_text; a->name_bytes=l->result.name_bytes;
    a->count=l->result.count; a->index=l->result.index;
    free(l); a->loading=NULL;
    du_invalidate(a->ui,viewer_area(a)); status(a);
}

int viewer_open(struct viewer_app *a, const char *path)
{
    if(a->scanning)return -EBUSY;
    if (!path || strlen(path) >= sizeof(a->path)) return -ENAMETOOLONG;
    if (a->asynchronous) {
        if (a->loading) return -EBUSY;
        struct viewer_load *l=calloc(1,sizeof(*l)); if (!l) return -ENOMEM;
        l->result.fs=a->fs; strcpy(l->path,path);
        /* fx-bigfolders round 2: Next and Previous stay in the folder: the load takes a copy of its names (under 1 MB
         * for 50,000 images) and does not list the folder again, as the synchronous path never did. */
        if (a->folder[0] && a->count && !strncmp(a->path,path,strlen(a->folder)) &&
            (l->result.names=malloc((size_t)a->count*sizeof(*a->names))) && (l->result.name_text=malloc(a->name_bytes))) {
            memcpy(l->result.name_text,a->name_text,a->name_bytes);
            for (unsigned i=0;i<a->count;i++) l->result.names[i]=l->result.name_text+(a->names[i]-a->name_text);
            l->result.name_bytes=a->name_bytes; l->result.count=a->count; l->result.index=a->index;
            strcpy(l->result.path,a->path); strcpy(l->result.folder,a->folder);
        } else { free(l->result.names); l->result.names=NULL; }
        int error=du_job_start_ui(&l->job,load_image,l,a->ui);
        if (error) { folder_clear(&l->result); free(l); return error; }
        a->loading=l; return 0;
    }
    uint8_t *data = NULL; size_t size = 0;
    int err = a->fs->read(a->fs->ctx, path, &data, &size, VIEWER_MAX_FILE);
    struct viewer_image image;
    if (!err) err = viewer_decode(data, size, path, &image);
    unsigned pages=1;
    if(!err && !strcmp(image.format,"TIFF")) { int count=viewer_tiff_pages(data,size);if(count<0)err=count;else pages=(unsigned)count; }
    int same_folder = !strncmp(a->path, path, strlen(a->folder)) && a->folder[0];
    snprintf(a->path, sizeof(a->path), "%s", path);
    char *slash = strrchr(a->path, '/');
    char folder[VIEWER_PATH];
    if (slash == a->path) strcpy(folder, "/");
    else if (slash) snprintf(folder, sizeof(folder), "%.*s", (int)(slash - a->path), a->path);
    else strcpy(folder, ".");
    /* fx-bigfolders round 2: also when no list is held (viewer_detach releases it, a failed listing has none) */
    if (!same_folder || strcmp(folder, a->folder) || !a->names) { snprintf(a->folder, sizeof(a->folder), "%s", folder); scan_folder(a); }
    else for (unsigned i = 0; i < a->count; i++) if (!strcmp(a->names[i], acc_basename(a->path))) a->index = (int)i;
    viewer_free(&a->image); a->loaded = 0; a->zoom = 0; a->scroll_x = a->scroll_y = 0; a->rotation = 0;
    clear_thumbs(a);
    free(a->document);a->document=NULL;a->document_size=0;clear_notes(a);a->pages=a->page=0;memset(a->page_rotation,0,sizeof(a->page_rotation));
    memset(a->edited,0,sizeof(a->edited));
    if (err) {
        snprintf(a->error, sizeof(a->error), "%.80s: %s", acc_basename(path),
                 err == -EINVAL ? _("not a supported image (PNG, JPEG, BMP, GIF)") : err == -EFBIG ? _("the image is too large") :
                 err == -ENOMEM ? _("not enough memory") : err == -ENOENT ? _("the file was not found") : _("the file could not be read"));
        free(data);
    } else {
        a->image = image; a->document=data;a->document_size=size;a->pages=pages;a->loaded = 1; a->error[0] = 0; du_recent_add(path);
        if(!strcmp(image.format,"TIFF")) {
            load_notes(a);
            for(unsigned i=0;i<a->note_count;i++)if(!a->notes[i].page && !a->notes[i].hidden) { (void)viewer_page(a,0);break; }
        }
    }
    if (a->ui) { du_invalidate(a->ui,viewer_area(a)); status(a); }
    return err;
}

static void rotate(struct viewer_app *a, int turns)
{
    if (!a->loaded) return;
    int r = viewer_rotate(&a->image, turns);
    if (r) { snprintf(a->error, sizeof(a->error), _("Not enough memory to rotate the picture.")); du_message(a->ui, V_D_INFO, _("Image Viewer"), a->error, DU_DLG_ICON_WARNING, NULL, 0, 0, 0); a->error[0] = 0; return; }
    a->rotation = (a->rotation + turns) & 3;
    a->page_rotation[a->page]=(unsigned)a->rotation;
    invalidate_thumb(a,a->page);
    a->scroll_x = a->scroll_y = 0;
    du_invalidate(a->ui, viewer_area(a)); status(a);
}
/* Set As Wallpaper uses the file as stored: the desktop decodes BMP, PNG, JPEG and GIF, and a rotation is only a view. */
static void set_wallpaper(struct viewer_app *a, int mode)
{
    if (!a->loaded || !a->wallpaper) return;
    if (!acc_wallpaper_supported(a->path)) {
        du_message(a->ui, V_D_INFO, _("Image Viewer"), _("The desktop can use BMP, PNG, JPEG and GIF pictures as wallpaper."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
        return;
    }
    int r = a->wallpaper(a->host, a->path, mode);
    char text[200];
    if (r) snprintf(text, sizeof(text), _("The wallpaper could not be set: %s."), r == -ENAMETOOLONG ? _("the file name is too long") : _("an error occurred"));
    else snprintf(text, sizeof(text), _("The picture is now the wallpaper (%s)%s."), mode == 0 ? _("centered") : mode == 1 ? _("tiled") : _("stretched"),
                  a->rotation ? _("; the rotation is not saved in the file") : "");
    du_message(a->ui, V_D_INFO, _("Image Viewer"), text, r ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO, NULL, 0, 0, 0);
}
static void request_open(struct viewer_app *a,const char *path)
{
    a->pending_exit=0;
    for(unsigned i=0;i<a->pages;i++)if(a->edited[i]) {
        if(strlen(path)>=sizeof(a->pending_open))return;
        strcpy(a->pending_open,path);(void)viewer_close(a);return;
    }
    viewer_open(a,path);
}
static void step(struct viewer_app *a, int direction)
{
    if (a->count < 2) return;
    int i = (a->index + direction + (int)a->count) % (int)a->count;
    char path[VIEWER_PATH];
    snprintf(path, sizeof(path), "%s%s%s", a->folder, strcmp(a->folder, "/") ? "/" : "", a->names[i]);
    request_open(a, path);
}
static void zoom(struct viewer_app *a, int z)
{
    if (!a->loaded) return;
    struct du_rect r = viewer_area(a);
    int old = effective_zoom(a);
    /* Keep the centre of the view in place. */
    int cx = a->scroll_x + (int)((int64_t)r.w * 50 / old), cy = a->scroll_y + (int)((int64_t)r.h * 50 / old);
    a->zoom = z;
    int nz = effective_zoom(a);
    a->scroll_x = cx - (int)((int64_t)r.w * 50 / nz); a->scroll_y = cy - (int)((int64_t)r.h * 50 / nz);
    clamp_scroll(a); du_invalidate(a->ui,viewer_area(a)); status(a);
}
/* Line pixels of a mark: a width x width square per step; a highlighter
 * keeps only the ink's channels of what is below (a transparent marker). */
static void note_dot(struct du_canvas *c,int x,int y,unsigned width,uint32_t color,unsigned highlight)
{
    int half=(int)(width ? width : 1)/2;
    struct du_rect r=du_intersection(c->clip,(struct du_rect){x-half,y-half,(int)(width ? width : 1),(int)(width ? width : 1)});
    for(int py=r.y;py<r.y+r.h;py++)for(int px=r.x;px<r.x+r.w;px++) {
        uint32_t *p=&c->pixels[(size_t)py*c->width+px];*p=highlight ? *p&color : color;
    }
}
static void note_line(struct du_canvas *c,int x0,int y0,int x1,int y1,unsigned width,uint32_t color,unsigned highlight)
{
    int dx=abs(x1-x0),dy=-abs(y1-y0),sx=x0<x1 ? 1 : -1,sy=y0<y1 ? 1 : -1,err=dx+dy;
    for(unsigned guard=0;guard<(1u<<15);guard++) {
        note_dot(c,x0,y0,width,color,highlight);
        if(x0==x1 && y0==y1)break;
        int e2=2*err;if(e2>=dy) { err+=dy;x0+=sx; }if(e2<=dx) { err+=dx;y0+=sy; }
    }
}
/* Even-odd scanline fill of a closed polygon (pixel centres). */
static void note_polygon_fill(struct du_canvas *c,const int32_t *p,unsigned n,uint32_t color,unsigned highlight)
{
    int top=p[1],bottom=p[1];
    for(unsigned i=1;i<n;i++) { if(p[2*i+1]<top)top=p[2*i+1];if(p[2*i+1]>bottom)bottom=p[2*i+1]; }
    if(top<c->clip.y)top=c->clip.y;if(bottom>=c->clip.y+c->clip.h)bottom=c->clip.y+c->clip.h-1;
    int *cross=malloc(sizeof(int)*(n+1));if(!cross)return;
    for(int y=top;y<=bottom;y++) {
        unsigned k=0;
        for(unsigned i=0;i<n;i++) {
            int x0=p[2*i],y0=p[2*i+1],x1=p[2*((i+1)%n)],y1=p[2*((i+1)%n)+1];
            if((y0<=y && y1>y) || (y1<=y && y0>y))cross[k++]=x0+(int)((int64_t)(y-y0)*(x1-x0)/(y1-y0));
        }
        for(unsigned i=1;i<k;i++)for(unsigned j=i;j && cross[j-1]>cross[j];j--) { int t=cross[j];cross[j]=cross[j-1];cross[j-1]=t; }
        for(unsigned i=0;i+1<k;i+=2) {
            int from=cross[i]<c->clip.x ? c->clip.x : cross[i],to=cross[i+1]>=c->clip.x+c->clip.w ? c->clip.x+c->clip.w-1 : cross[i+1];
            for(int x=from;x<=to;x++) { uint32_t *q=&c->pixels[(size_t)y*c->width+x];*q=highlight ? *q&color : color; }
        }
    }
    free(cross);
}
static void paint_annotation(struct viewer_image *image,const struct viewer_annotation *n)
{
    struct du_canvas c={.pixels=image->pixels,.width=image->width,.height=image->height,
        .clip={0,0,image->width,image->height}};
    if(n->hidden || n->kind==VIEWER_NOTE_FOREIGN)return;
    int left=n->x<n->x2 ? n->x : n->x2,top=n->y<n->y2 ? n->y : n->y2;
    int w=abs(n->x2-n->x)+1,h=abs(n->y2-n->y)+1;
    struct du_rect box=du_intersection(c.clip,(struct du_rect){left,top,w,h});
    const char *text=viewer_note_text(n);
    switch(n->kind) {
    case VIEWER_NOTE_LINE:
        if(n->width<2 && !n->highlight)acc_line(&c,n->x,n->y,n->x2,n->y2,n->color);
        else note_line(&c,n->x,n->y,n->x2,n->y2,n->width,n->color,n->highlight);
        break;
    case VIEWER_NOTE_RECT:
        if(n->width<2 && !n->highlight)du_outline(&c,(struct du_rect){left,top,w,h},n->color);
        else { note_line(&c,left,top,left+w-1,top,n->width,n->color,n->highlight);note_line(&c,left+w-1,top,left+w-1,top+h-1,n->width,n->color,n->highlight);
               note_line(&c,left+w-1,top+h-1,left,top+h-1,n->width,n->color,n->highlight);note_line(&c,left,top+h-1,left,top,n->width,n->color,n->highlight); }
        break;
    case VIEWER_NOTE_HIGHLIGHT: case VIEWER_NOTE_FILLED:
        for(int y=box.y;y<box.y+box.h;y++)for(int x=box.x;x<box.x+box.w;x++) {
            uint32_t *p=&c.pixels[(size_t)y*c.width+x];*p=n->kind==VIEWER_NOTE_HIGHLIGHT || n->highlight ? *p&n->color : n->color;
        }
        break;
    case VIEWER_NOTE_FREEHAND: case VIEWER_NOTE_POLYGON:
        for(unsigned i=0;i+1<n->points;i++)note_line(&c,n->point[2*i],n->point[2*i+1],n->point[2*i+2],n->point[2*i+3],n->width,n->color,n->highlight);
        if(n->kind==VIEWER_NOTE_POLYGON && n->points>2)note_line(&c,n->point[2*n->points-2],n->point[2*n->points-1],n->point[0],n->point[1],n->width,n->color,n->highlight);
        if(n->points==1)note_dot(&c,n->point[0],n->point[1],n->width,n->color,n->highlight);
        break;
    case VIEWER_NOTE_FILLED_POLYGON:
        if(n->points>2)note_polygon_fill(&c,n->point,n->points,n->color,n->highlight);
        break;
    case VIEWER_NOTE_NOTE:
        /* Attach-a-Note: the note colour behind its text colour. */
        du_fill(&c,box,n->color);
        c.clip=box;du_text_wrap(&c,(struct du_rect){left+2,top+2,w-4,h-4},text,n->color2);
        break;
    case VIEWER_NOTE_TEXT: case VIEWER_NOTE_STAMP:
        /* A stamp is one line from its corner; typed text wraps in its box. */
        if(n->kind==VIEWER_NOTE_STAMP || (n->x2==n->x && n->y2==n->y))du_text(&c,left,top,text,n->color);
        else { c.clip=box;du_text_wrap(&c,(struct du_rect){left,top,w,h},text,n->color); }
        break;
    default: break;
    }
}
/* The page as stored, turned to its view rotation, with or without its
 * annotations (Imaging keeps them apart from the image data in TIFF). */
static int render_page(const struct viewer_app *a,unsigned page,int notes,struct viewer_image *out,int *base_w,int *base_h)
{
    struct viewer_image im;int e=a->pages>1 ? viewer_tiff_page(a->document,a->document_size,page,&im) : viewer_decode(a->document,a->document_size,a->path,&im);
    if(e)return e;
    if(base_w) { *base_w=im.width;*base_h=im.height; }
    unsigned rotation=0;
    for(unsigned i=0;notes && !e && i<a->note_count;i++)if(a->notes[i].page==page && !a->notes[i].hidden && a->notes[i].kind!=VIEWER_NOTE_FOREIGN) {
        e=viewer_rotate(&im,(int)a->notes[i].rotation-(int)rotation);
        rotation=a->notes[i].rotation;if(!e)paint_annotation(&im,&a->notes[i]);
    }
    if(!e)e=viewer_rotate(&im,(int)a->page_rotation[page]-(int)rotation);
    if(e) { viewer_free(&im);return e; }
    *out=im;return 0;
}
int viewer_page(struct viewer_app *a,unsigned page)
{
    if(!a->loaded || a->loading || page>=a->pages || !a->document)return -EINVAL;
    struct viewer_image im;int e=render_page(a,page,1,&im,NULL,NULL);
    if(e)return e;
    if(page!=a->page)a->selected=-1;
    viewer_free(&a->image);a->image=im;a->page=page;a->rotation=(int)a->page_rotation[page];a->scroll_x=a->scroll_y=0;
    if(a->ui) { du_invalidate(a->ui,(struct du_rect){0,0,a->ui->canvas.width,a->ui->canvas.height});status(a); }
    return 0;
}
static int page_locked(const struct viewer_app *a,unsigned page)
{
    for(unsigned i=0;i<a->note_count;i++)if(a->notes[i].page==page && a->notes[i].raw_page)return 1;
    return 0;
}
int viewer_add_annotation(struct viewer_app *a,const struct viewer_annotation *note)
{
    if(!a->loaded || a->loading || a->note_count==256 || note->kind<VIEWER_NOTE_LINE || note->kind>VIEWER_NOTE_FILLED_POLYGON)return -EINVAL;
    if(note->x<0 || note->y<0 || note->x>=a->image.width || note->y>=a->image.height || note->x2<0 || note->y2<0 || note->x2>=a->image.width || note->y2>=a->image.height || !memchr(note->text,0,sizeof(note->text)))return -EINVAL;
    int points=note->kind==VIEWER_NOTE_FREEHAND || note->kind==VIEWER_NOTE_POLYGON || note->kind==VIEWER_NOTE_FILLED_POLYGON;
    if(points!=(note->points>0) || note->points>VIEWER_NOTE_POINTS || (note->points && !note->point) || note->raw_page || note->wang_size)return -EINVAL;
    for(unsigned i=0;i<note->points;i++)
        if(note->point[2*i]<0 || note->point[2*i+1]<0 || note->point[2*i]>=a->image.width || note->point[2*i+1]>=a->image.height)return -EINVAL;
    if(note->long_text && strlen(note->long_text)>=VIEWER_NOTE_TEXT_MAX)return -EINVAL;
    if(page_locked(a,a->page))return -ENOTSUP;
    struct viewer_annotation n;int e=viewer_note_copy(&n,note);if(e)return e;
    n.page=a->page;n.rotation=(unsigned)a->rotation;
    a->notes[a->note_count++]=n;paint_annotation(&a->image,&n);
    a->edited[a->page]=1;
    invalidate_thumb(a,a->page);
    if(a->ui)du_invalidate(a->ui,viewer_area(a));return 0;
}
int viewer_undo_annotation(struct viewer_app *a)
{
    unsigned i=a->note_count;while(i && (a->notes[i-1].page!=a->page || a->notes[i-1].raw_page))i--;
    if(!i)return -ENOENT;
    return viewer_delete_annotation(a,i-1);
}
int viewer_delete_annotation(struct viewer_app *a,unsigned index)
{
    if(index>=a->note_count || a->notes[index].page!=a->page || a->notes[index].raw_page)return -EINVAL;
    struct viewer_annotation saved=a->notes[index];
    memmove(a->notes+index,a->notes+index+1,(a->note_count-index-1)*sizeof(saved));a->note_count--;
    int e=viewer_page(a,a->page);
    if(!e) { viewer_note_release(&saved);a->edited[a->page]=1;invalidate_thumb(a,a->page);a->selected=-1; }
    else { memmove(a->notes+index+1,a->notes+index,(a->note_count-index)*sizeof(saved));a->notes[index]=saved;a->note_count++; }
    return e;
}
/* The note's frame size: the page as stored, turned by the note rotation. */
static void note_frame(const struct viewer_app *a,const struct viewer_annotation *n,int *w,int *h)
{
    int pw=a->rotation&1 ? a->image.height : a->image.width,ph=a->rotation&1 ? a->image.width : a->image.height;
    *w=n->rotation&1 ? ph : pw;*h=n->rotation&1 ? pw : ph;
}
int viewer_hit_annotation(const struct viewer_app *a,int x,int y)
{
    for(unsigned i=a->note_count;i--;) {
        const struct viewer_annotation *n=&a->notes[i];
        if(n->page!=a->page || n->hidden || n->raw_page)continue;
        struct viewer_annotation probe=*n;probe.point=NULL;probe.points=0;
        int32_t corner[4];int l,t,r,b;
        viewer_note_bounds(n,&l,&t,&r,&b);
        if(n->kind==VIEWER_NOTE_TEXT && n->x2==n->x && n->y2==n->y) { r=l+du_text_width(viewer_note_text(n));b=t+DU_ROW; }
        int w,h;note_frame(a,n,&w,&h);
        corner[0]=l;corner[1]=t;corner[2]=r;corner[3]=b;
        probe.kind=VIEWER_NOTE_RECT;probe.x=corner[0];probe.y=corner[1];probe.x2=corner[2];probe.y2=corner[3];
        viewer_note_turn(&probe,(int)a->rotation-(int)n->rotation,w,h);
        int pad=(int)(n->width>3 ? n->width : 3);
        if(x>=probe.x-pad && x<=probe.x2+pad && y>=probe.y-pad && y<=probe.y2+pad)return (int)i;
    }
    return -1;
}
int viewer_move_annotation(struct viewer_app *a,unsigned index,int dx,int dy)
{
    if(index>=a->note_count || a->notes[index].page!=a->page || a->notes[index].raw_page)return -EINVAL;
    struct viewer_annotation *n=&a->notes[index],saved;
    int e=viewer_note_copy(&saved,n);if(e)return e;
    int w,h;note_frame(a,n,&w,&h);
    viewer_note_turn(n,(int)a->rotation-(int)n->rotation,w,h);   /* edit in the view's frame */
    viewer_note_move(n,dx,dy);
    /* A selected mark moves on the page, as Select Annotations drags it. */
    int l,t,r,b;viewer_note_bounds(n,&l,&t,&r,&b);
    if(r<0 || b<0 || l>=a->image.width || t>=a->image.height) e=-ERANGE;
    if(!e) {
        /* Keep paint order: a turned note joins the end, as the last edit. */
        struct viewer_annotation moved=*n;
        memmove(a->notes+index,a->notes+index+1,(a->note_count-index-1)*sizeof(moved));a->notes[a->note_count-1]=moved;
        e=viewer_page(a,a->page);
        if(e) { memmove(a->notes+index+1,a->notes+index,(a->note_count-index-1)*sizeof(moved));a->notes[index]=moved; }
        else { a->selected=(int)a->note_count-1;viewer_note_release(&saved);a->edited[a->page]=1;invalidate_thumb(a,a->page);return 0; }
    }
    viewer_note_release(&a->notes[index]);a->notes[index]=saved;return e;
}
void viewer_print_release(void *ctx)
{
    struct viewer_app *a=ctx;
    if(a) { free(a->document);viewer_free(&a->image);for(unsigned i=0;i<a->note_count;i++)viewer_note_release(&a->notes[i]);free(a); }
}
void *viewer_print_snapshot(const struct viewer_app *a)
{
    if(!a->loaded || a->loading) { errno=EINVAL;return NULL; }
    struct viewer_app *copy=malloc(sizeof(*copy));if(!copy)return NULL;
    *copy=*a;copy->ui=NULL;copy->document=NULL;memset(&copy->image,0,sizeof(copy->image));
    copy->stroke=NULL;copy->stroke_points=0;
    /* The snapshot owns its annotations: the document may change meanwhile. */
    for(unsigned i=0;i<a->note_count;i++)if(viewer_note_copy(&copy->notes[i],&a->notes[i])) {
        copy->note_count=i;copy->document=NULL;viewer_print_release(copy);return NULL;
    }
    if(a->document) {
        copy->document=malloc(a->document_size);
        if(copy->document)memcpy(copy->document,a->document,a->document_size);
    } else {
        copy->image=a->image;copy->image.pixels=malloc((size_t)a->image.width*a->image.height*4);
        if(copy->image.pixels)memcpy(copy->image.pixels,a->image.pixels,(size_t)a->image.width*a->image.height*4);
    }
    if((a->document && !copy->document) || (!a->document && !copy->image.pixels)) { viewer_print_release(copy);return NULL; }
    return copy;
}
int viewer_print_render(void *ctx,FILE *f,unsigned driver,const struct cp_page *p)
{
    struct viewer_app *a=ctx;
    if(!a || !f || !p || driver==CP_TEXT || driver>CP_PCL) { errno=EINVAL;return -1; }
    unsigned w=p->landscape ? p->height : p->width,h=p->landscape ? p->width : p->height;
    if(!w || !h || w>10000 || h>10000 || p->left>=w || p->right>=w-p->left || p->top>=h || p->bottom>=h-p->top ||
       (p->last && p->first>p->last) || p->first>a->pages) { errno=EINVAL;return -1; }
    unsigned paper=p->width==612 ? p->height==792 ? 2 : p->height==1008 ? 3 : 0 : p->width==595 && p->height==842 ? 26 : 0;
    if(driver==CP_PCL && !paper) { errno=EINVAL;return -1; }
    if(driver==CP_POSTSCRIPT)fprintf(f,"%%!PS-Adobe-3.0\n<< /PageSize [%u %u] >> setpagedevice\n",w,h);
    for(unsigned page=0;page<a->pages;page++) {
        if((p->first && page+1<p->first) || (p->last && page+1>p->last))continue;
        if(a->document) { int e=viewer_page(a,page);if(e) { errno=-e;return -1; } }
        const struct viewer_image *im=&a->image;unsigned dw=w-p->left-p->right,dh=h-p->top-p->bottom;
        if((uint64_t)dw*im->height>(uint64_t)dh*im->width)dw=(unsigned)((uint64_t)dh*im->width/im->height);
        else dh=(unsigned)((uint64_t)dw*im->height/im->width);
        if(!dw || !dh) { errno=EINVAL;return -1; }
        if(driver==CP_POSTSCRIPT) {
            fprintf(f,"%%%%Page: %u %u\ngsave %u %u translate %u %u scale\n%d %d 8 [%d 0 0 -%d 0 %d]\n{currentfile %u string readhexstring pop} false 3 colorimage\n",
                    page+1,page+1,p->left,h-p->top-dh,dw,dh,im->width,im->height,im->width,im->height,im->height,(unsigned)im->width*3);
            for(int y=0;y<im->height;y++) {
                for(int x=0;x<im->width;x++)fprintf(f,"%06x",im->pixels[(size_t)y*im->width+x]&0xffffffu);
                fputc('\n',f);
            }
            fputs("grestore showpage\n",f);  /* l10n-ignore */
        } else {
            dw=dw*75/72;dh=dh*75/72;unsigned rowbytes=(dw+7)/8;
            uint8_t *row=malloc(rowbytes);if(!row)return -1;
            fprintf(f,"\033E\033&l%uO\033&l%uA\033*p%ux%uY\033*t75R\033*r%uS\033*r%uT\033*r1A\033*b0M",p->landscape,paper,p->left*300/72,p->top*300/72,dw,dh);
            for(unsigned y=0;y<dh;y++) {
                memset(row,0,rowbytes);unsigned sy=(unsigned)((uint64_t)y*im->height/dh);
                for(unsigned x=0;x<dw;x++) {
                    uint32_t c=im->pixels[(size_t)sy*im->width+(unsigned)((uint64_t)x*im->width/dw)];
                    if((c>>16&255)*299+(c>>8&255)*587+(c&255)*114<128000)row[x/8]|=(uint8_t)(128u>>(x%8));
                }
                fprintf(f,"\033*b%uW",rowbytes);fwrite(row,1,rowbytes,f);
            }
            free(row);fputs("\033*rC\f\033E",f);
        }
        if(ferror(f)) { errno=EIO;return -1; }
        long length=ftell(f);if(length<0 || (unsigned long)length>CP_MAX_BYTES) { errno=length<0 ? EIO : EFBIG;return -1; }
    }
    if(driver==CP_POSTSCRIPT)fputs("%%EOF\n",f);
    return ferror(f) ? (errno=EIO,-1) : 0;
}
/* fx-bc-ax9: TIFF keeps the annotations editable, as Imaging does: each
 * page's raster without marks (turned as viewed) and its marks in tag 32932,
 * in that raster's coordinates. Other formats burn the marks in. */
struct save_work { const struct viewer_app *a;int base_w,base_h; };
static int save_page(void *ctx,unsigned page,struct viewer_image *out)
{ struct save_work *w=ctx;return render_page(w->a,page,0,out,&w->base_w,&w->base_h); }
static int save_notes(void *ctx,unsigned page,uint8_t **blob,size_t *size)
{
    struct save_work *w=ctx;const struct viewer_app *a=w->a;
    struct viewer_annotation *marks=calloc(256,sizeof(*marks));if(!marks)return -ENOMEM;
    unsigned count=0;int e=0;
    for(unsigned i=0;!e && i<a->note_count;i++)if(a->notes[i].page==page) {
        e=viewer_note_copy(&marks[count],&a->notes[i]);if(e)break;
        struct viewer_annotation *n=&marks[count++];
        if(!n->raw_page) {
            int fw=n->rotation&1 ? w->base_h : w->base_w,fh=n->rotation&1 ? w->base_w : w->base_h;
            viewer_note_turn(n,(int)a->page_rotation[page]-(int)n->rotation,fw,fh);
        }
    }
    if(!e)e=viewer_wang_write(marks,count,page,blob,size);
    for(unsigned i=0;i<count;i++)viewer_note_release(&marks[i]);
    free(marks);return e;
}
int viewer_save_document(struct viewer_app *a,const char *path)
{
    if(!a->loaded || a->loading)return -EINVAL;
    if(!a->document)return viewer_export(&a->image,path,VIEWER_TIFF,90);
    struct save_work work={a,0,0};
    return viewer_export_pages_wang(path,a->pages,save_page,save_notes,&work);
}
int viewer_close(struct viewer_app *a)
{
    if(a->scanning){a->scan_cancel=1;return 0;}
    for(unsigned i=0;i<a->pages;i++)if(a->edited[i]) {
        if(!a->ui->dialog.kind) {
            const char *choices[]={C_("dialog:viewer-changes","Save &As..."),C_("dialog:viewer-changes","&Discard"),_("Cancel")};
            du_message(a->ui,V_D_CHANGES,_("Image Viewer"),_("Save the annotations before continuing?\nTIFF saves every page and keeps the annotations editable.\nPNG, BMP and JPEG save the current page with the annotations burned in.\nThe original document is kept."),DU_DLG_ICON_QUESTION,choices,3,0,2);
        }
        return 0;
    }
    return 1;
}
static struct viewer_image *thumbnail(struct viewer_app *a,unsigned page)
{
    if(a->thumb_state[page])return a->thumb_state[page]==1 ? &a->thumbs[page] : NULL;
    a->thumb_state[page]=2;
    struct viewer_app *work=malloc(sizeof(*work));if(!work)return NULL;
    *work=*a;work->ui=NULL;memset(&work->image,0,sizeof(work->image));
    int e=viewer_page(work,page);struct viewer_image *im=&work->image,*out=&a->thumbs[page];
    if(!e) {
        out->width=im->width;out->height=im->height;
        if(out->width>78) { out->height=(int)((int64_t)out->height*78/out->width);out->width=78; }
        if(out->height>57) { out->width=(int)((int64_t)out->width*57/out->height);out->height=57; }
        if(out->width<1)out->width=1;if(out->height<1)out->height=1;
        out->pixels=malloc((size_t)out->width*out->height*4);
        if(out->pixels) {
            for(int y=0;y<out->height;y++)for(int x=0;x<out->width;x++)out->pixels[(size_t)y*out->width+x]=im->pixels[(size_t)((int64_t)y*im->height/out->height)*im->width+(int64_t)x*im->width/out->width];
            a->thumb_state[page]=1;
        }
    }
    viewer_free(im);free(work);return a->thumb_state[page]==1 ? out : NULL;
}

void viewer_paint(struct du_ui *u, void *user)
{
    struct viewer_app *a = user; struct du_canvas *c = &u->canvas;
    struct du_rect area = viewer_area(a), frame = {area.x - 2, area.y - 2, area.w + 4, area.h + 4};
    du_edge(c, frame, DU_SUNKEN);
    du_fill(c, area, AREA_BG);
    struct du_rect saved=c->clip;
    c->clip = du_intersection(saved,area);
    if (a->loaded) {
        viewer_blit(c, area, &a->image, effective_zoom(a), a->scroll_x, a->scroll_y);
        /* The selected mark's bounds, dotted, as Select Annotations shows it. */
        if (a->selected >= 0 && (unsigned)a->selected < a->note_count && a->notes[a->selected].page == a->page) {
            const struct viewer_annotation *n = &a->notes[a->selected];
            struct viewer_annotation probe = *n; probe.point = NULL; probe.points = 0; probe.kind = VIEWER_NOTE_RECT;
            viewer_note_bounds(n, &probe.x, &probe.y, &probe.x2, &probe.y2);
            if ((n->kind == VIEWER_NOTE_TEXT || n->kind == VIEWER_NOTE_STAMP) && n->x2 == n->x && n->y2 == n->y) {
                probe.x2 = probe.x + du_text_width(viewer_note_text(n)); probe.y2 = probe.y + DU_ROW;
            }
            int pw = a->rotation & 1 ? a->image.height : a->image.width, ph = a->rotation & 1 ? a->image.width : a->image.height;
            viewer_note_turn(&probe, a->rotation - (int)n->rotation, n->rotation & 1 ? ph : pw, n->rotation & 1 ? pw : ph);
            int z = effective_zoom(a);
            int64_t dw = (int64_t)a->image.width * z / 100, dh = (int64_t)a->image.height * z / 100;
            if (dw < 1) dw = 1;
            if (dh < 1) dh = 1;
            int ox = dw < area.w ? area.x + (int)(area.w - dw) / 2 : area.x - (int)((int64_t)a->scroll_x * z / 100);
            int oy = dh < area.h ? area.y + (int)(area.h - dh) / 2 : area.y - (int)((int64_t)a->scroll_y * z / 100);
            int x0 = ox + (int)((int64_t)probe.x * dw / a->image.width) - 2, y0 = oy + (int)((int64_t)probe.y * dh / a->image.height) - 2;
            int x1 = ox + (int)((int64_t)(probe.x2 + 1) * dw / a->image.width) + 2, y1 = oy + (int)((int64_t)(probe.y2 + 1) * dh / a->image.height) + 2;
            du_dotted(c, (struct du_rect){x0, y0, x1 - x0, y1 - y0});
        }
    }
    else {
        const char *line1 = a->error[0] ? _("The image cannot be shown.") : _("CiukiOS Image Viewer");
        const char *line2 = a->error[0] ? a->error : _("PNG, JPEG, BMP and GIF pictures");
        du_text(c, area.x + (area.w - du_text_width(line1)) / 2, area.y + area.h / 2 - 12, line1, 0xffffffu);
        du_text(c, area.x + (area.w - du_text_width(line2)) / 2, area.y + area.h / 2 + 4, line2, 0xdbe5e7u);
    }
    c->clip = saved;
    if(a->thumbnails && a->pages>1 && a->document) {
        unsigned start=a->page>1 ? a->page-1 : 0,visible=(unsigned)(area.h/82);
        for(unsigned i=start;i<a->pages && i<start+visible;i++) {
            struct viewer_image *small=thumbnail(a,i);
            struct du_rect r={3,area.y+(int)(i-start)*82,84,76};
            du_fill(c,r,i==a->page ? DU_SELECT : DU_FACE);
            if(small) { struct du_rect preview={r.x+3,r.y+3,r.w-6,r.h-19};viewer_blit(c,preview,small,100,0,0); }
            char number[16];snprintf(number,sizeof(number),"%u",i+1);du_text(c,r.x+4,r.y+61,number,i==a->page ? DU_SELECT_INK : DU_INK);
        }
    }
}

int viewer_select_source(struct viewer_app *a,const char *url)
{
    if(a->scanning||a->loading)return -EBUSY;
    if(!url||strlen(url)>=sizeof(a->source_url))return -EINVAL;
    int twain=!strcmp(url,"twain:");
    if(twain?!a->twain_select:!a->scan_io.open)return -ENODEV;
    a->scanning=1;a->scan_cancel=0;
    int e=twain?a->twain_select(a->host):scan_select(&a->scanner,url,&a->scan_io);if(!e&&a->scan_cancel)e=-ECANCELED;a->scanning=0;
    if(!e)strcpy(a->source_url,url);return e;
}
int viewer_acquire(struct viewer_app *a)
{
    if(a->scanning||a->loading)return -EBUSY;
    for(unsigned i=0;i<a->pages;i++)if(a->edited[i])return -EBUSY;
    int twain=!strcmp(a->source_url,"twain:");
    if(twain?!a->twain_acquire:!a->scan_io.open)return -ENODEV;
    a->scanning=1;a->scan_cancel=0;
    if(a->ui)du_set_text(du_get(a->ui,V_STATUS),_("Scanning... Press Escape to cancel."));
    uint8_t *data=NULL;size_t bytes=0;int e=twain?a->twain_acquire(a->host,&data,&bytes):scan_acquire(&a->scanner,&a->scan_io,&data,&bytes);
    struct viewer_image image={0};unsigned pages=1;
    if(!e&&a->scan_cancel)e=-ECANCELED;
    if(!e)e=viewer_decode(data,bytes,"Scan",&image)  /* l10n-ignore */;
    if(!e&&!strcmp(image.format,"TIFF")) { int n=viewer_tiff_pages(data,bytes);if(n<0)e=n;else pages=(unsigned)n; }
    if(!e) {
        viewer_free(&a->image);clear_thumbs(a);free(a->document);
        a->image=image;a->document=data;a->document_size=bytes;a->loaded=1;
        clear_notes(a);a->pages=pages;a->page=0;a->rotation=a->zoom=a->scroll_x=a->scroll_y=0;
        memset(a->page_rotation,0,sizeof(a->page_rotation));memset(a->edited,0,sizeof(a->edited));a->edited[0]=1;
        strcpy(a->path,_("Untitled Scan"));folder_single(a,_("Untitled Scan"));
        a->error[0]=0;a->index=0;
    }else { free(data);viewer_free(&image); }
    a->scanning=0;if(a->ui){status(a);du_invalidate(a->ui,viewer_area(a));}return e;
}
static const struct du_menu_item file_template[] = {
    {NC_("menu:viewer-file", "&Open..."), V_M_OPEN, 0x18, DU_CTRL, 0}, {NC_("menu:viewer-file", "&Previous Image"), V_M_PREV, DU_KEY_PGUP, 0, DU_ITEM_DISABLED},
    {NC_("menu:viewer-file", "&Next Image"), V_M_NEXT, DU_KEY_PGDN, 0, DU_ITEM_DISABLED}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:viewer-file", "Page Set&up..."), V_M_PAGESETUP, 0, 0, 0}, {NC_("menu:viewer-file", "&Print..."), V_M_PRINT, 0x19, DU_CTRL, 0},
    {NC_("menu:viewer-file", "Set As Wallpaper (&Centered)"), V_M_WALL_CENTER, 0, 0, DU_ITEM_DISABLED}, {NC_("menu:viewer-file", "Set As Wallpaper (&Tiled)"), V_M_WALL_TILE, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:viewer-file", "Set As Wallpaper (&Stretched)"), V_M_WALL_STRETCH, 0, 0, DU_ITEM_DISABLED}, {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:viewer-file", "E&xit"), V_M_EXIT, 0, 0, 0}, {NC_("menu:viewer-file", "Save &As..."), V_M_SAVE_AS, 0x1f, DU_CTRL | DU_SHIFT, DU_ITEM_DISABLED}, {NC_("menu:viewer-file", "Save All Pages as &TIFF..."),V_M_SAVE_TIFF,0,0,DU_ITEM_DISABLED},
    {NC_("menu:viewer-file", "Select &Source..."),V_M_SOURCE,0,0,0},{NC_("menu:viewer-file", "&Acquire"),V_M_ACQUIRE,0,0,0} };
static const struct du_menu_item view_template[] = {
    {NC_("menu:viewer-view", "Zoom &In"), V_M_IN, 0, 0, 0}, {NC_("menu:viewer-view", "Zoom &Out"), V_M_OUT, 0, 0, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:viewer-view", "&Best Fit"), V_M_FIT, 0, 0, 0}, {NC_("menu:viewer-view", "&Actual Size"), V_M_ACTUAL, 0, 0, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:viewer-view", "Rotate &Right"), V_M_RIGHT, 0x13, DU_CTRL, DU_ITEM_DISABLED}, {NC_("menu:viewer-view", "Rotate &Left"), V_M_LEFT, 0x26, DU_CTRL, DU_ITEM_DISABLED},
    {NC_("menu:viewer-view", "Rotate &180 Degrees"), V_M_TURN, 0, 0, DU_ITEM_DISABLED},
    {NC_("menu:viewer-view", "Previous &Page"),V_M_PPAGE,DU_KEY_PGUP,DU_CTRL,DU_ITEM_DISABLED},{NC_("menu:viewer-view", "Next P&age"),V_M_NPAGE,DU_KEY_PGDN,DU_CTRL,DU_ITEM_DISABLED},
    {NC_("menu:viewer-view", "Page &Thumbnails"),V_M_THUMBS,0,0,DU_ITEM_DISABLED} };
/* The Imaging annotation tools (fx-bc-ax9 adds selection, freehand lines,
 * filled rectangles, Attach-a-Note, rubber stamps and deletion). */
static const struct du_menu_item annotation_template[]={
    {NC_("menu:viewer-annotation", "&Select Annotations"),V_M_SELECT,0,0,0},{NC_("menu:viewer-annotation", "&Freehand Line"),V_M_FREEHAND,0,0,0},
    {NC_("menu:viewer-annotation", "&Line"),V_M_LINE,0,0,0},{NC_("menu:viewer-annotation", "&Highlight"),V_M_HIGHLIGHT,0,0,0},
    {NC_("menu:viewer-annotation", "&Rectangle"),V_M_RECT,0,0,0},{NC_("menu:viewer-annotation", "Fille&d Rectangle"),V_M_FILLED,0,0,0},
    {NC_("menu:viewer-annotation", "&Text..."),V_M_TEXT,0,0,0},{NC_("menu:viewer-annotation", "Attach-a-&Note..."),V_M_NOTE,0,0,0},
    {NC_("menu:viewer-annotation", "Rubber Stam&p..."),V_M_STAMP,0,0,0},{NC_("menu:viewer-annotation", "D&elete Annotation"),V_M_DELETE_NOTE,DU_KEY_DELETE,0,0},
    {NC_("menu:viewer-annotation", "&Undo Annotation"),V_M_UNDO_NOTE,0x2c,DU_CTRL,0},{NC_("menu:viewer-annotation", "&Color..."),V_M_COLOR,0,0,0}};
static const struct du_menu_item help_template[] = { {NC_("menu:viewer-help", "&About Image Viewer"), V_M_ABOUT, 0, 0, 0} };

int viewer_attach(struct viewer_app *a, struct du_ui *u, const struct viewer_fs *fs)
{
    a->ui = u; a->fs = fs ? fs : &native; u->event = viewer_event; u->user = a; u->paint = viewer_paint; u->layout = resize_layout;
    memcpy(a->file_items, file_template, sizeof(file_template));
    memcpy(a->view_items, view_template, sizeof(view_template));
    memcpy(a->help_items, help_template, sizeof(help_template));
    memcpy(a->annotation_items,annotation_template,sizeof(annotation_template));a->ink=0xff0000;
    for (unsigned i = 0; i < 15; i++) if (a->file_items[i].label[0]) a->file_items[i].label = C_("menu:viewer-file", a->file_items[i].label);
    for (unsigned i = 0; i < 12; i++) if (a->view_items[i].label[0]) a->view_items[i].label = C_("menu:viewer-view", a->view_items[i].label);
    for (unsigned i = 0; i < 12; i++) a->annotation_items[i].label = C_("menu:viewer-annotation", a->annotation_items[i].label);
    a->selected=-1;
    a->help_items[0].label = C_("menu:viewer-help", a->help_items[0].label);
    a->menus[0] = (struct du_menu){C_("menu:viewer-bar", "&File"), a->file_items, 15};
    a->menus[1] = (struct du_menu){C_("menu:viewer-bar", "&View"), a->view_items, 12};
    a->menus[2] = (struct du_menu){C_("menu:viewer-bar", "&Annotation"),a->annotation_items,12};
    a->menus[3] = (struct du_menu){C_("menu:viewer-bar", "&Help"), a->help_items, 1};
    u->menus = a->menus; u->menu_count = 4;
    struct du_rect zero = {0, 0, 0, 0};
    du_add(u, DU_TOOLBAR, V_BAND, zero, "");
    static const struct { int id; const char *icon, *tip; } tools[7] = {
        {V_OPEN, "document-open", N_("Open")}, {V_PREV, "go-previous", N_("Previous Image")}, {V_NEXT, "go-next", N_("Next Image")},
        {V_OUT, "list-remove", N_("Zoom Out")}, {V_IN, "list-add", N_("Zoom In")},
        {V_FIT, "view-fullscreen", N_("Best Fit")}, {V_ACTUAL, "image-x-generic", N_("Actual Size")} };
    for (int i = 0; i < 7; i++) {
        struct du_widget *b = du_add(u, DU_TOOLBUTTON, tools[i].id, zero, "");
        b->icon = du_icon_argb(tools[i].icon, 22); b->icon_size = b->icon ? 22 : 0;
        du_set_tip(b, _(tools[i].tip));
    }
    du_add(u, DU_SEPARATOR, V_TSEP1, zero, ""); du_add(u, DU_SEPARATOR, V_TSEP2, zero, ""); du_add(u, DU_SEPARATOR, V_TSEP3, zero, "");
    du_add(u, DU_STATUS, V_STATUS, zero, "");
    du_add(u,DU_CANVAS,V_IMAGE,zero,"");
    viewer_layout(a); status(a);
    u->focus = -1;
    return 0;
}
void viewer_detach(struct viewer_app *a) {
    if (a->loading) {
        du_job_finish(&a->loading->job); viewer_free(&a->loading->result.image);
        free(a->loading->result.document);clear_notes(&a->loading->result);
        folder_clear(&a->loading->result); free(a->loading); a->loading=NULL;
    }
    viewer_free(&a->image); folder_clear(a);
    clear_thumbs(a);clear_notes(a);
    free(a->document);a->document=NULL;
}

static void save_dialog(struct viewer_app *a)
{
    static const struct du_file_filter types[] = {
        {N_("Bitmap (*.bmp)"), "*.bmp"}, {N_("PNG (*.png)"), "*.png"}, {N_("JPEG (*.jpg;*.jpeg;*.jpe)"), "*.jpg;*.jpeg;*.jpe"}, {N_("TIFF, all pages (*.tif;*.tiff)"),"*.tif;*.tiff"}
    };
    static const char *const names[] = {"Picture.bmp", "Picture.png", "Picture.jpg","Document.tif"};
    static const char *const extensions[] = {"bmp", "png", "jpg","tif"};
    unsigned f = (unsigned)a->export_format;
    static struct du_file_filter filter;   /* the dialog keeps the pointer while it is open */
    filter = (struct du_file_filter){_(types[f].label), types[f].pattern};
    struct du_file_options o = {.folder = a->folder[0] ? a->folder : "/", .name = names[f],
        .flags = DU_FILE_SAVE | DU_FILE_OVERWRITE_PROMPT | DU_FILE_PATH_MUST_EXIST,
        .title = _("Save Picture As"), .filters = &filter, .filter_count = 1, .default_ext = extensions[f],
        .lister = a->fs->list, .lister_ctx = a->fs->ctx, .list_each = a->fs->list_each};
    if (du_file_open(a->ui, V_D_SAVE, &o))
        du_message(a->ui, V_D_INFO, _("Save Picture"), _("The destination folder cannot be opened."), DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
}

static int quality_accept(struct du_ui *u, int button, void *ctx)
{
    if (button) return 0;
    struct viewer_app *a = ctx;
    const char *s = u->dialog.items[2].text;
    unsigned quality = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9' || quality > 100) return 1;
        quality = quality * 10 + (unsigned)(*p - '0');
    }
    if (quality < 1 || quality > 100) return 1;
    a->jpeg_quality = (int)quality;
    return 0;
}

static int is_source(const struct viewer_app *a, const char *path)
{
    if (!strcasecmp(a->path, path)) return 1;
    struct stat src, dst;
    return !stat(a->path, &src) && !stat(path, &dst) && src.st_ino &&
           src.st_dev == dst.st_dev && src.st_ino == dst.st_ino;
}

void viewer_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct viewer_app *a = user;
    int id = e->id;
    if(a->scanning) {
        if((e->type==DU_EV_KEY&&e->key==DU_KEY_ESC)||(e->type==DU_EV_ACTIVATE&&id==V_M_EXIT))a->scan_cancel=1;
        return;
    }
    int old_x=a->scroll_x,old_y=a->scroll_y;
    switch (e->type) {
    case DU_EV_DIALOG:
        if(id==V_D_SOURCE&&!e->index&&e->text) {
            int r=viewer_select_source(a,e->text);
            du_message(u,V_D_INFO,_("Select Source"),r?ciuki_strerror(-r):_("The scanner source is selected. Use File > Acquire to scan."),r?DU_DLG_ICON_WARNING:DU_DLG_ICON_INFO,NULL,0,0,0);
            break;
        }
        if((id==V_D_FORMAT && e->index==3) || ((id==V_D_SAVE || id==V_D_QUALITY) && e->index==1)) { a->pending_open[0]=0;a->pending_exit=0; }
        if(id==V_D_CHANGES) {
            if(e->index==2) { a->pending_open[0]=0;a->pending_exit=0; }
            else if(e->index==1) {
                memset(a->edited,0,sizeof(a->edited));
                if(a->pending_open[0]) { char path[VIEWER_PATH];strcpy(path,a->pending_open);a->pending_open[0]=0;viewer_open(a,path); }
                else if(a->quit)a->quit(a->host);
            } else if(!e->index)viewer_event(u,&(struct du_event){.type=DU_EV_ACTIVATE,.id=a->pages>1 ? V_M_SAVE_TIFF : V_M_SAVE_AS},a);
            break;
        }
        if(id==V_D_COLOR && !e->index) { uint32_t color;if(!du_color_parse(e->text,&color))a->ink=color; }
        if(id==V_D_TEXT && !e->index && e->text && strlen(e->text)<sizeof(a->notes[0].text)) {
            struct viewer_annotation note={.kind=VIEWER_NOTE_TEXT,.x=a->mark_x,.y=a->mark_y,.x2=a->mark_x,.y2=a->mark_y,.color=a->ink};
            strcpy(note.text,e->text);(void)viewer_add_annotation(a,&note);
        }
        /* Attach-a-Note fills the dragged box (light yellow, black text);
         * a rubber stamp is its text at the point. */
        if((id==V_D_NOTE || id==V_D_STAMP) && !e->index && e->text && e->text[0] && strlen(e->text)<sizeof(a->notes[0].text)) {
            struct viewer_annotation note={.kind=id==V_D_NOTE ? VIEWER_NOTE_NOTE : VIEWER_NOTE_STAMP,.x=a->mark_x,.y=a->mark_y,
                .x2=id==V_D_NOTE ? a->moved_x : a->mark_x,.y2=id==V_D_NOTE ? a->moved_y : a->mark_y,
                .color=id==V_D_NOTE ? 0xffff80 : a->ink,.color2=0};
            strcpy(note.text,e->text);(void)viewer_add_annotation(a,&note);
        }
        if (id == V_D_FORMAT && e->index >= 0 && e->index < 3 && a->loaded && !a->loading) {
            static const enum viewer_export_format formats[] = {VIEWER_PNG, VIEWER_JPEG, VIEWER_BMP};
            a->export_format = formats[e->index];
            if (a->export_format == VIEWER_JPEG) {
                char quality[8]; snprintf(quality, sizeof(quality), "%d", a->jpeg_quality ? a->jpeg_quality : 90);
                du_input_box(u, V_D_QUALITY, _("JPEG Quality"), _("Quality (1-100). Higher quality makes a larger file.\nJPEG is lossy; choose PNG to keep exact picture colours."), quality);
                u->dialog.accept = quality_accept; u->dialog.accept_ctx = a;
            } else save_dialog(a);
        }
        if (id == V_D_QUALITY && !e->index && a->loaded && !a->loading) save_dialog(a);
        if (id == V_D_SAVE && !e->index && e->text && e->text[0] && a->loaded && !a->loading) {
            const char *error = NULL;
            int err = 0;
            if (!viewer_export_matches(e->text, a->export_format))
                error = _("The file extension does not match the selected format.\nUse .bmp, .png, .jpg/.jpeg/.jpe or .tif/.tiff for that format.");
            else if (is_source(a, e->text))
                error = _("Choose a different file name to keep the original picture intact.");
            else err = a->export_format==VIEWER_TIFF ? viewer_save_document(a,e->text) : viewer_export(&a->image, e->text, a->export_format, a->jpeg_quality);
            if (err || error) du_message(u, V_D_INFO, _("Save Picture"), error ? error : ciuki_strerror(-err), DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
            else {
                du_recent_add(e->text);
                if(a->export_format==VIEWER_TIFF)memset(a->edited,0,sizeof(a->edited));else a->edited[a->page]=0;
                if(a->pending_open[0] || a->pending_exit) {
                    if(viewer_close(a)) {
                        if(a->pending_open[0]) { char path[VIEWER_PATH];strcpy(path,a->pending_open);a->pending_open[0]=0;viewer_open(a,path); }
                        else if(a->quit)a->quit(a->host);
                    }
                }
            }
        }
        if (id == V_D_OPEN && !e->index && e->text && e->text[0]) request_open(a, e->text);
        break;
    case DU_EV_DROPFILES: {
        /* fx-19 WM_DROPFILES: show the first dropped picture. */
        char path[VIEWER_PATH];
        if (!u->dialog.kind && du_drop_file(0, path, sizeof(path)) > 0 && path[0]) request_open(a, path);
        break;
    }
    case DU_EV_ACTIVATE:
        switch (id) {
        case V_M_SOURCE:du_input_box(u,V_D_SOURCE,_("Select Source"),a->twain_select?_("Enter twain: for an installed TWAIN source, or an eSCL scanner URL."):_("Network scanner address (eSCL), for example http://192.168.1.20/eSCL"),a->source_url);break;
        case V_M_ACQUIRE: {
            int r=viewer_acquire(a);
            if(r)du_message(u,V_D_INFO,_("Acquire"),r==-EBUSY?_("Save the current document before acquiring another image."):r==-ENODEV?_("Select a scanner source first."):ciuki_strerror(-r),DU_DLG_ICON_WARNING,NULL,0,0,0);
            break;
        }
        case V_M_PPAGE: if(a->page)(void)viewer_page(a,a->page-1);break;
        case V_M_NPAGE: if(a->page+1<a->pages)(void)viewer_page(a,a->page+1);break;
        case V_M_THUMBS: a->thumbnails=!a->thumbnails;viewer_layout(a);du_invalidate(u,(struct du_rect){0,0,u->canvas.width,u->canvas.height});break;
        case V_M_LINE: case V_M_RECT: case V_M_HIGHLIGHT: case V_M_TEXT:a->annotate=id-V_M_LINE+1;break;
        case V_M_SELECT:a->annotate=-1;break;
        case V_M_FREEHAND:a->annotate=VIEWER_NOTE_FREEHAND;break;
        case V_M_FILLED:a->annotate=VIEWER_NOTE_FILLED;break;
        case V_M_NOTE:a->annotate=VIEWER_NOTE_NOTE;break;
        case V_M_STAMP:a->annotate=VIEWER_NOTE_STAMP;break;
        case V_M_DELETE_NOTE: if(a->selected>=0)(void)viewer_delete_annotation(a,(unsigned)a->selected);break;
        case V_M_UNDO_NOTE: (void)viewer_undo_annotation(a);break;
        case V_M_COLOR:du_color_dialog(u,V_D_COLOR,a->ink,NULL,0);break;
        case V_M_SAVE_AS:
            if (a->loaded && !a->loading) {
                const char *formats[] = {"&PNG", "&JPEG...", "&BMP", _("Cancel")};  /* l10n-ignore */
                du_message(u, V_D_FORMAT, _("Save Picture Format"), _("Save the displayed picture as:\nPNG and BMP keep exact colours. JPEG is smaller and lossy.\nUse File > Save All Pages as TIFF for a multipage document."), DU_DLG_ICON_NONE, formats, 4, 0, 3);
            }
            break;
        case V_M_SAVE_TIFF:if(a->loaded && !a->loading) { a->export_format=VIEWER_TIFF;save_dialog(a); }break;
        case V_M_OPEN: case V_OPEN: {
            /* fx-bigfolders round 2: the folder's stream when the host has one (du_file_dialog takes a du_lister only) */
            struct du_file_options o = {.title = _("Open"), .folder = a->folder[0] ? a->folder : "/", .name = "",
                                        .lister = a->fs->list, .lister_ctx = a->fs->ctx, .list_each = a->fs->list_each};
            du_file_open(u, V_D_OPEN, &o); break;
        }
        case V_M_PREV: case V_PREV: step(a, -1); break;
        case V_M_NEXT: case V_NEXT: step(a, 1); break;
        case V_M_IN: case V_IN: zoom(a, viewer_zoom_step(effective_zoom(a), 1)); break;
        case V_M_OUT: case V_OUT: zoom(a, viewer_zoom_step(effective_zoom(a), -1)); break;
        case V_M_FIT: case V_FIT: zoom(a, 0); break;
        case V_M_ACTUAL: case V_ACTUAL: zoom(a, 100); break;
        case V_M_RIGHT: case V_M_LEFT: case V_M_TURN: rotate(a, id == V_M_RIGHT ? 1 : id == V_M_LEFT ? 3 : 2); break;
        case V_M_WALL_CENTER: case V_M_WALL_TILE: case V_M_WALL_STRETCH:
            set_wallpaper(a, id == V_M_WALL_CENTER ? 0 : id == V_M_WALL_TILE ? 1 : 2); break;
        case V_M_EXIT: a->pending_exit=1;if(viewer_close(a) && a->quit)a->quit(a->host); break;
        case V_M_PAGESETUP: case V_M_PRINT: if (a->printing && (id==V_M_PAGESETUP || a->loaded)) a->printing(a->host,id==V_M_PAGESETUP); break;
        case V_M_ABOUT:
            if (du_about(u, _("Image Viewer"), _("Pictures: stb_image v2.30, stb_image_write v1.16\n(MIT or Public Domain). Viewer code: MIT.")))
            du_message(u, V_D_INFO, _("About Image Viewer"), _("CiukiOS Image Viewer - Classic computing, one woof at a time.\n"
                       "Decoding: stb_image v2.30; export: stb_image_write v1.16\n(MIT or Public Domain). Viewer code: MIT."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
            break;
        default: break;
        }
        if (id >= V_PREV) u->focus = -1;
        break;
    case DU_EV_POINTER: {
        if(id!=V_IMAGE || !a->loaded || a->loading)return;
        struct du_rect r=viewer_area(a);
        if(e->index==DU_POINTER_DOWN && a->thumbnails && a->pages>1 && e->x<r.x) {
            unsigned start=a->page>1 ? a->page-1 : 0;
            if(e->y>=r.y) { unsigned page=start+(unsigned)(e->y-r.y)/82;if(page<a->pages)(void)viewer_page(a,page); }
            return;
        }
        if(!a->annotate)return;
        int z=effective_zoom(a);int64_t dw=(int64_t)a->image.width*z/100,dh=(int64_t)a->image.height*z/100;
        if(dw<1)dw=1;if(dh<1)dh=1;
        int ox=dw<r.w ? r.x+(int)(r.w-dw)/2 : r.x-(int)((int64_t)a->scroll_x*z/100);
        int oy=dh<r.h ? r.y+(int)(r.h-dh)/2 : r.y-(int)((int64_t)a->scroll_y*z/100);
        if(e->index==DU_POINTER_DOWN && (e->x<ox || e->y<oy || (int64_t)e->x>=ox+dw || (int64_t)e->y>=oy+dh))return;
        int x=(int)((int64_t)(e->x-ox)*a->image.width/dw),y=(int)((int64_t)(e->y-oy)*a->image.height/dh);
        if(x<0)x=0;if(y<0)y=0;if(x>=a->image.width)x=a->image.width-1;if(y>=a->image.height)y=a->image.height-1;
        if(e->index==DU_POINTER_DOWN && e->key==1) {
            a->mark_x=a->moved_x=x;a->mark_y=a->moved_y=y;a->dragging=1;
            if(a->annotate<0) { a->selected=viewer_hit_annotation(a,x,y);du_invalidate(u,viewer_area(a)); }
            if(a->annotate==VIEWER_NOTE_FREEHAND) {
                free(a->stroke);a->stroke=malloc(VIEWER_NOTE_POINTS*8);a->stroke_points=0;
                if(a->stroke) { a->stroke[0]=x;a->stroke[1]=y;a->stroke_points=1; }
            }
        }
        else if(e->index==DU_POINTER_CANCEL) { a->dragging=0;free(a->stroke);a->stroke=NULL;a->stroke_points=0; }
        else if(e->index==DU_POINTER_MOVE && a->dragging) {
            if(a->annotate==VIEWER_NOTE_FREEHAND && a->stroke && a->stroke_points<VIEWER_NOTE_POINTS &&
               (a->stroke[2*a->stroke_points-2]!=x || a->stroke[2*a->stroke_points-1]!=y)) {
                a->stroke[2*a->stroke_points]=x;a->stroke[2*a->stroke_points+1]=y;a->stroke_points++;
            }
        }
        else if(e->index==DU_POINTER_UP && a->dragging) {
            a->dragging=0;a->moved_x=x;a->moved_y=y;
            if(a->annotate<0) {
                if(a->selected>=0 && (x!=a->mark_x || y!=a->mark_y))(void)viewer_move_annotation(a,(unsigned)a->selected,x-a->mark_x,y-a->mark_y);
            } else if(a->annotate==VIEWER_NOTE_TEXT)du_input_box(u,V_D_TEXT,_("Text Annotation"),_("Text to place on the page (up to 127 characters)."),"");
            else if(a->annotate==VIEWER_NOTE_NOTE)du_input_box(u,V_D_NOTE,_("Attach-a-Note"),_("Text of the note (up to 127 characters)."),"");
            else if(a->annotate==VIEWER_NOTE_STAMP)du_input_box(u,V_D_STAMP,_("Rubber Stamp"),_("Stamp text (up to 127 characters)."),_("Approved"));
            else if(a->annotate==VIEWER_NOTE_FREEHAND) {
                if(a->stroke && a->stroke_points<VIEWER_NOTE_POINTS && (a->stroke[2*a->stroke_points-2]!=x || a->stroke[2*a->stroke_points-1]!=y)) {
                    a->stroke[2*a->stroke_points]=x;a->stroke[2*a->stroke_points+1]=y;a->stroke_points++;
                }
                if(a->stroke) {
                    struct viewer_annotation note={.kind=VIEWER_NOTE_FREEHAND,.x=a->mark_x,.y=a->mark_y,.x2=a->mark_x,.y2=a->mark_y,.color=a->ink,
                        .width=2,.points=a->stroke_points,.point=a->stroke};
                    (void)viewer_add_annotation(a,&note);
                }
                free(a->stroke);a->stroke=NULL;a->stroke_points=0;
            }
            else { struct viewer_annotation note={.kind=(unsigned)a->annotate,.x=a->mark_x,.y=a->mark_y,.x2=x,.y2=y,.color=a->annotate==VIEWER_NOTE_HIGHLIGHT ? 0xffff00 : a->ink};(void)viewer_add_annotation(a,&note); }
        }
        break;
    }
    case DU_EV_KEY: {
        struct du_rect r = viewer_area(a); int z = effective_zoom(a);
        int big = a->loaded && ((int64_t)a->image.width * z / 100 > r.w || (int64_t)a->image.height * z / 100 > r.h);
        int pan = (int)((int64_t)32 * 100 / z);
        if (e->ch == '+' || e->ch == '=' || e->key == 0x4e) zoom(a, viewer_zoom_step(z, 1));
        else if (e->ch == '-' || e->key == 0x4a) zoom(a, viewer_zoom_step(z, -1));
        else if (e->ch == 'f' || e->ch == 'F') zoom(a, 0);
        else if (e->ch == 'r' || e->ch == 'R') rotate(a, 1);
        else if (e->ch == 'l' || e->ch == 'L') rotate(a, 3);
        else if (e->ch == '1') zoom(a, 100);
        else if (e->key == DU_KEY_PGUP || (!big && e->key == DU_KEY_LEFT)) step(a, -1);
        else if (e->key == DU_KEY_PGDN || e->ch == ' ' || (!big && e->key == DU_KEY_RIGHT)) step(a, 1);
        else if (big && (e->key == DU_KEY_LEFT || e->key == DU_KEY_RIGHT || e->key == DU_KEY_UP || e->key == DU_KEY_DOWN)) {
            a->scroll_x += e->key == DU_KEY_LEFT ? -pan : e->key == DU_KEY_RIGHT ? pan : 0;
            a->scroll_y += e->key == DU_KEY_UP ? -pan : e->key == DU_KEY_DOWN ? pan : 0;
            clamp_scroll(a);
        } else if (e->key == DU_KEY_HOME) { a->scroll_x = a->scroll_y = 0; }
        else if (e->key == DU_KEY_DELETE && a->selected >= 0) (void)viewer_delete_annotation(a, (unsigned)a->selected);
        else return;
        break;
    }
    default: return;
    }
    if (old_x!=a->scroll_x || old_y!=a->scroll_y) {
        int z=effective_zoom(a);
        int dx=(int)((int64_t)old_x*z/100)-(int)((int64_t)a->scroll_x*z/100);
        int dy=(int)((int64_t)old_y*z/100)-(int)((int64_t)a->scroll_y*z/100);
        du_scroll(u,viewer_area(a),dx,dy);
    }
    status(a);
}
