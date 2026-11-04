/* SPDX-License-Identifier: MIT
 * Image Viewer window on libdeskui: toolbar, painted image area, status bar. */
#include "viewer.h"
#include "../libdeskui/job.h"
#include "../libdeskui/recent.h"
#include "wallpaper.h"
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
static const struct viewer_fs native = { fs_read, du_posix_lister, NULL };
const struct viewer_fs *viewer_native_fs(void) { return &native; }

struct du_rect viewer_area(const struct viewer_app *a)
{
    const struct du_canvas *c = &a->ui->canvas;
    return (struct du_rect){2, TOOLBAR_Y + TOOLBAR_H + 2, c->width - 4, c->height - (TOOLBAR_Y + TOOLBAR_H + 4) - STATUS_H};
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
        snprintf(text, sizeof(text), "%.80s   %d x %d %s   %d%%%s   %d of %u%s", acc_basename(a->path), a->image.width, a->image.height,
                 a->image.format, effective_zoom(a), a->zoom ? "" : " (fit)", a->index + 1, a->count,
                 a->rotation == 1 ? "   rotated right" : a->rotation == 2 ? "   rotated 180" : a->rotation == 3 ? "   rotated left" : "");
    else snprintf(text, sizeof(text), "%s", a->error[0] ? a->error : "Open an image with File > Open, or from Files.");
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
    unsigned wall = a->wallpaper && a->loaded ? 0 : DU_ITEM_DISABLED;
    a->file_items[6].flags = a->file_items[7].flags = a->file_items[8].flags = wall;   /* the three Set As Wallpaper rows, after Page Setup and Print */
    a->view_items[6].flags = a->view_items[7].flags = a->view_items[8].flags = a->loaded ? 0 : DU_ITEM_DISABLED;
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
}

static void resize_layout(struct du_ui *u, void *user)
{
    (void)u;
    struct viewer_app *a = user;
    viewer_layout(a); clamp_scroll(a); status(a);
}

static int by_name(const void *x, const void *y) { return strcasecmp(x, y); }
static void scan_folder(struct viewer_app *a)
{
    a->count = 0; a->index = 0;
    if (!a->fs->list) return;
    if (!a->entries) a->entries = calloc(DU_FILE_ENTRIES, sizeof(*a->entries));
    unsigned n = 0;
    if (!a->entries || a->fs->list(a->fs->ctx, a->folder, a->entries, DU_FILE_ENTRIES, &n)) n = 0;
    for (unsigned i = 0; i < n && a->count < VIEWER_FOLDER; i++)
        if (!a->entries[i].directory && viewer_is_image_name(a->entries[i].name) && strlen(a->entries[i].name) < sizeof(a->names[0]))
            strcpy(a->names[a->count++], a->entries[i].name);
    qsort(a->names, a->count, sizeof(a->names[0]), by_name);
    const char *base = acc_basename(a->path);
    for (unsigned i = 0; i < a->count; i++) if (!strcmp(a->names[i], base)) a->index = (int)i;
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
    a->loaded=l->result.loaded; a->zoom=0; a->scroll_x=a->scroll_y=0; a->rotation=0;
    strcpy(a->path,l->result.path); strcpy(a->folder,l->result.folder); strcpy(a->error,l->result.error);
    memcpy(a->names,l->result.names,sizeof(a->names)); a->count=l->result.count; a->index=l->result.index;
    free(l->result.entries); free(l); a->loading=NULL;
    du_invalidate(a->ui,viewer_area(a)); status(a);
}

int viewer_open(struct viewer_app *a, const char *path)
{
    if (!path || strlen(path) >= sizeof(a->path)) return -ENAMETOOLONG;
    if (a->asynchronous) {
        if (a->loading) return -EBUSY;
        struct viewer_load *l=calloc(1,sizeof(*l)); if (!l) return -ENOMEM;
        l->result.fs=a->fs; strcpy(l->path,path);
        int error=du_job_start_ui(&l->job,load_image,l,a->ui);
        if (error) { free(l); return error; }
        a->loading=l; return 0;
    }
    uint8_t *data = NULL; size_t size = 0;
    int err = a->fs->read(a->fs->ctx, path, &data, &size, VIEWER_MAX_FILE);
    struct viewer_image image;
    if (!err) err = viewer_decode(data, size, path, &image);
    free(data);
    int same_folder = !strncmp(a->path, path, strlen(a->folder)) && a->folder[0];
    snprintf(a->path, sizeof(a->path), "%s", path);
    char *slash = strrchr(a->path, '/');
    char folder[VIEWER_PATH];
    if (slash == a->path) strcpy(folder, "/");
    else if (slash) snprintf(folder, sizeof(folder), "%.*s", (int)(slash - a->path), a->path);
    else strcpy(folder, ".");
    if (!same_folder || strcmp(folder, a->folder)) { snprintf(a->folder, sizeof(a->folder), "%s", folder); scan_folder(a); }
    else for (unsigned i = 0; i < a->count; i++) if (!strcmp(a->names[i], acc_basename(a->path))) a->index = (int)i;
    viewer_free(&a->image); a->loaded = 0; a->zoom = 0; a->scroll_x = a->scroll_y = 0; a->rotation = 0;
    if (err) {
        snprintf(a->error, sizeof(a->error), "%.80s: %s", acc_basename(path),
                 err == -EINVAL ? "not a supported image (PNG, JPEG, BMP, GIF)" : err == -EFBIG ? "the image is too large" :
                 err == -ENOMEM ? "not enough memory" : err == -ENOENT ? "the file was not found" : "the file could not be read");
    } else { a->image = image; a->loaded = 1; a->error[0] = 0; du_recent_add(path); }
    if (a->ui) { du_invalidate(a->ui,viewer_area(a)); status(a); }
    return err;
}

static void rotate(struct viewer_app *a, int turns)
{
    if (!a->loaded) return;
    int r = viewer_rotate(&a->image, turns);
    if (r) { snprintf(a->error, sizeof(a->error), "Not enough memory to rotate the picture."); du_message(a->ui, V_D_INFO, "Image Viewer", a->error, DU_DLG_ICON_WARNING, NULL, 0, 0, 0); a->error[0] = 0; return; }
    a->rotation = (a->rotation + turns) & 3;
    a->scroll_x = a->scroll_y = 0;
    du_invalidate(a->ui, viewer_area(a)); status(a);
}
/* Set As Wallpaper uses the file as stored: the desktop decodes BMP, PNG, JPEG and GIF, and a rotation is only a view. */
static void set_wallpaper(struct viewer_app *a, int mode)
{
    if (!a->loaded || !a->wallpaper) return;
    if (!acc_wallpaper_supported(a->path)) {
        du_message(a->ui, V_D_INFO, "Image Viewer", "The desktop can use BMP, PNG, JPEG and GIF pictures as wallpaper.", DU_DLG_ICON_INFO, NULL, 0, 0, 0);
        return;
    }
    int r = a->wallpaper(a->host, a->path, mode);
    char text[200];
    if (r) snprintf(text, sizeof(text), "The wallpaper could not be set: %s.", r == -ENAMETOOLONG ? "the file name is too long" : "an error occurred");
    else snprintf(text, sizeof(text), "The picture is now the wallpaper (%s)%s.", mode == 0 ? "centered" : mode == 1 ? "tiled" : "stretched",
                  a->rotation ? "; the rotation is not saved in the file" : "");
    du_message(a->ui, V_D_INFO, "Image Viewer", text, r ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO, NULL, 0, 0, 0);
}
static void step(struct viewer_app *a, int direction)
{
    if (a->count < 2) return;
    int i = (a->index + direction + (int)a->count) % (int)a->count;
    char path[VIEWER_PATH];
    snprintf(path, sizeof(path), "%s%s%s", a->folder, strcmp(a->folder, "/") ? "/" : "", a->names[i]);
    viewer_open(a, path);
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

void viewer_paint(struct du_ui *u, void *user)
{
    struct viewer_app *a = user; struct du_canvas *c = &u->canvas;
    struct du_rect area = viewer_area(a), frame = {area.x - 2, area.y - 2, area.w + 4, area.h + 4};
    du_edge(c, frame, DU_SUNKEN);
    du_fill(c, area, AREA_BG);
    struct du_rect saved=c->clip;
    c->clip = du_intersection(saved,area);
    if (a->loaded) viewer_blit(c, area, &a->image, effective_zoom(a), a->scroll_x, a->scroll_y);
    else {
        const char *line1 = a->error[0] ? "The image cannot be shown." : "CiukiOS Image Viewer";
        const char *line2 = a->error[0] ? a->error : "PNG, JPEG, BMP and GIF pictures";
        du_text(c, area.x + (area.w - du_text_width(line1)) / 2, area.y + area.h / 2 - 12, line1, 0xffffffu);
        du_text(c, area.x + (area.w - du_text_width(line2)) / 2, area.y + area.h / 2 + 4, line2, 0xdbe5e7u);
    }
    c->clip = saved;
}

static const struct du_menu_item file_template[] = {
    {"&Open...", V_M_OPEN, 0x18, DU_CTRL, 0}, {"&Previous Image", V_M_PREV, DU_KEY_PGUP, 0, DU_ITEM_DISABLED},
    {"&Next Image", V_M_NEXT, DU_KEY_PGDN, 0, DU_ITEM_DISABLED}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {"Page Set&up...", V_M_PAGESETUP, 0, 0, 0}, {"&Print...", V_M_PRINT, 0x19, DU_CTRL, 0},
    {"Set As Wallpaper (&Centered)", V_M_WALL_CENTER, 0, 0, DU_ITEM_DISABLED}, {"Set As Wallpaper (&Tiled)", V_M_WALL_TILE, 0, 0, DU_ITEM_DISABLED},
    {"Set As Wallpaper (&Stretched)", V_M_WALL_STRETCH, 0, 0, DU_ITEM_DISABLED}, {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {"E&xit", V_M_EXIT, 0, 0, 0}, {"Save &As...", V_M_SAVE_AS, 0x1f, DU_CTRL | DU_SHIFT, DU_ITEM_DISABLED} };
static const struct du_menu_item view_template[] = {
    {"Zoom &In", V_M_IN, 0, 0, 0}, {"Zoom &Out", V_M_OUT, 0, 0, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {"&Best Fit", V_M_FIT, 0, 0, 0}, {"&Actual Size", V_M_ACTUAL, 0, 0, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {"Rotate &Right", V_M_RIGHT, 0x13, DU_CTRL, DU_ITEM_DISABLED}, {"Rotate &Left", V_M_LEFT, 0x26, DU_CTRL, DU_ITEM_DISABLED},
    {"Rotate &180 Degrees", V_M_TURN, 0, 0, DU_ITEM_DISABLED} };
static const struct du_menu_item help_template[] = { {"&About Image Viewer", V_M_ABOUT, 0, 0, 0} };

int viewer_attach(struct viewer_app *a, struct du_ui *u, const struct viewer_fs *fs)
{
    a->ui = u; a->fs = fs ? fs : &native; u->event = viewer_event; u->user = a; u->paint = viewer_paint; u->layout = resize_layout;
    memcpy(a->file_items, file_template, sizeof(file_template));
    memcpy(a->view_items, view_template, sizeof(view_template));
    memcpy(a->help_items, help_template, sizeof(help_template));
    a->menus[0] = (struct du_menu){"&File", a->file_items, 12};
    a->menus[1] = (struct du_menu){"&View", a->view_items, 9};
    a->menus[2] = (struct du_menu){"&Help", a->help_items, 1};
    u->menus = a->menus; u->menu_count = 3;
    struct du_rect zero = {0, 0, 0, 0};
    du_add(u, DU_TOOLBAR, V_BAND, zero, "");
    static const struct { int id; const char *icon, *tip; } tools[7] = {
        {V_OPEN, "document-open", "Open"}, {V_PREV, "go-previous", "Previous Image"}, {V_NEXT, "go-next", "Next Image"},
        {V_OUT, "list-remove", "Zoom Out"}, {V_IN, "list-add", "Zoom In"},
        {V_FIT, "view-fullscreen", "Best Fit"}, {V_ACTUAL, "image-x-generic", "Actual Size"} };
    for (int i = 0; i < 7; i++) {
        struct du_widget *b = du_add(u, DU_TOOLBUTTON, tools[i].id, zero, "");
        b->icon = du_icon_argb(tools[i].icon, 22); b->icon_size = b->icon ? 22 : 0;
        du_set_tip(b, tools[i].tip);
    }
    du_add(u, DU_SEPARATOR, V_TSEP1, zero, ""); du_add(u, DU_SEPARATOR, V_TSEP2, zero, ""); du_add(u, DU_SEPARATOR, V_TSEP3, zero, "");
    du_add(u, DU_STATUS, V_STATUS, zero, "");
    viewer_layout(a); status(a);
    u->focus = -1;
    return 0;
}
void viewer_detach(struct viewer_app *a) {
    if (a->loading) {
        du_job_finish(&a->loading->job); viewer_free(&a->loading->result.image);
        free(a->loading->result.entries); free(a->loading); a->loading=NULL;
    }
    viewer_free(&a->image); free(a->entries); a->entries = NULL;
}

static void save_dialog(struct viewer_app *a)
{
    static const struct du_file_filter types[] = {
        {"Bitmap (*.bmp)", "*.bmp"}, {"PNG (*.png)", "*.png"}, {"JPEG (*.jpg;*.jpeg;*.jpe)", "*.jpg;*.jpeg;*.jpe"}
    };
    static const char *const names[] = {"Picture.bmp", "Picture.png", "Picture.jpg"};
    static const char *const extensions[] = {"bmp", "png", "jpg"};
    unsigned f = (unsigned)a->export_format;
    struct du_file_options o = {.folder = a->folder[0] ? a->folder : "/", .name = names[f],
        .flags = DU_FILE_SAVE | DU_FILE_OVERWRITE_PROMPT | DU_FILE_PATH_MUST_EXIST,
        .title = "Save Picture As", .filters = &types[f], .filter_count = 1, .default_ext = extensions[f],
        .lister = a->fs->list, .lister_ctx = a->fs->ctx};
    if (du_file_open(a->ui, V_D_SAVE, &o))
        du_message(a->ui, V_D_INFO, "Save Picture", "The destination folder cannot be opened.", DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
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
    int old_x=a->scroll_x,old_y=a->scroll_y;
    switch (e->type) {
    case DU_EV_DIALOG:
        if (id == V_D_FORMAT && e->index >= 0 && e->index < 3 && a->loaded && !a->loading) {
            static const enum viewer_export_format formats[] = {VIEWER_PNG, VIEWER_JPEG, VIEWER_BMP};
            a->export_format = formats[e->index];
            if (a->export_format == VIEWER_JPEG) {
                char quality[8]; snprintf(quality, sizeof(quality), "%d", a->jpeg_quality ? a->jpeg_quality : 90);
                du_input_box(u, V_D_QUALITY, "JPEG Quality", "Quality (1-100). Higher quality makes a larger file.\nJPEG is lossy; choose PNG to keep exact picture colours.", quality);
                u->dialog.accept = quality_accept; u->dialog.accept_ctx = a;
            } else save_dialog(a);
        }
        if (id == V_D_QUALITY && !e->index && a->loaded && !a->loading) save_dialog(a);
        if (id == V_D_SAVE && !e->index && e->text && e->text[0] && a->loaded && !a->loading) {
            const char *error = NULL;
            int err = 0;
            if (!viewer_export_matches(e->text, a->export_format))
                error = "The file extension does not match the selected format.\nChoose Save As again and use .bmp, .png or .jpg/.jpeg/.jpe for that format.";
            else if (is_source(a, e->text))
                error = "Choose a different file name to keep the original picture intact.";
            else err = viewer_export(&a->image, e->text, a->export_format, a->jpeg_quality);
            if (err || error) du_message(u, V_D_INFO, "Save Picture", error ? error : strerror(-err), DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
            else du_recent_add(e->text);
        }
        if (id == V_D_OPEN && !e->index && e->text && e->text[0]) viewer_open(a, e->text);
        break;
    case DU_EV_DROPFILES: {
        /* fx-19 WM_DROPFILES: show the first dropped picture. */
        char path[VIEWER_PATH];
        if (!u->dialog.kind && du_drop_file(0, path, sizeof(path)) > 0 && path[0]) viewer_open(a, path);
        break;
    }
    case DU_EV_ACTIVATE:
        switch (id) {
        case V_M_SAVE_AS:
            if (a->loaded && !a->loading) {
                static const char *const formats[] = {"&PNG", "&JPEG...", "&BMP", "Cancel"};
                du_message(u, V_D_FORMAT, "Save Picture Format", "Save the displayed picture as:\nPNG and BMP keep exact colours. JPEG is smaller and lossy.", DU_DLG_ICON_NONE, formats, 4, 0, 3);
            }
            break;
        case V_M_OPEN: case V_OPEN: du_file_dialog(u, V_D_OPEN, 0, "Open", a->folder[0] ? a->folder : "/", "", a->fs->list, a->fs->ctx); break;
        case V_M_PREV: case V_PREV: step(a, -1); break;
        case V_M_NEXT: case V_NEXT: step(a, 1); break;
        case V_M_IN: case V_IN: zoom(a, viewer_zoom_step(effective_zoom(a), 1)); break;
        case V_M_OUT: case V_OUT: zoom(a, viewer_zoom_step(effective_zoom(a), -1)); break;
        case V_M_FIT: case V_FIT: zoom(a, 0); break;
        case V_M_ACTUAL: case V_ACTUAL: zoom(a, 100); break;
        case V_M_RIGHT: case V_M_LEFT: case V_M_TURN: rotate(a, id == V_M_RIGHT ? 1 : id == V_M_LEFT ? 3 : 2); break;
        case V_M_WALL_CENTER: case V_M_WALL_TILE: case V_M_WALL_STRETCH:
            set_wallpaper(a, id == V_M_WALL_CENTER ? 0 : id == V_M_WALL_TILE ? 1 : 2); break;
        case V_M_EXIT: if (a->quit) a->quit(a->host); break;
        case V_M_PAGESETUP: case V_M_PRINT: if (a->printing && (id==V_M_PAGESETUP || a->loaded)) a->printing(a->host,id==V_M_PAGESETUP); break;
        case V_M_ABOUT:
            du_message(u, V_D_INFO, "About Image Viewer", "CiukiOS Image Viewer - Classic computing, one woof at a time.\n"
                       "Decoding: stb_image v2.30; export: stb_image_write v1.16\n(MIT or Public Domain). Viewer code: MIT.", DU_DLG_ICON_INFO, NULL, 0, 0, 0);
            break;
        default: break;
        }
        if (id >= V_PREV) u->focus = -1;
        break;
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
