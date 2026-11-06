/* SPDX-License-Identifier: MIT
 * Image Viewer: shows PNG, JPEG, BMP, GIF, TIFF and raw square XRGB images (the
 * desktop's portrait and wallpaper caches), with zoom, fit, scrolling and the
 * previous/next image of the folder, as the 0.8 viewer. Decoding: stb_image
 * (third_party/stb). Scaling and drawing are integer-only. */
#ifndef CIUKI_ACC_VIEWER_H
#define CIUKI_ACC_VIEWER_H
#include "acc.h"
#include "scan.h"
#include <stdio.h>
#define VIEWER_MAX_SIDE 8192
#define VIEWER_MAX_PIXELS (4096u * 4096u)
#define VIEWER_MAX_FILE (32u << 20)
#define VIEWER_PATH 512
#define VIEWER_FOLDER 256
struct viewer_image { uint32_t *pixels; int width, height; char format[8]; };
/* Decodes a file's bytes; 0 or a negative errno-like code (-EINVAL unsupported, -EFBIG too large, -ENOMEM). */
int viewer_decode(const uint8_t *data, size_t size, const char *name, struct viewer_image *);
int viewer_tiff_pages(const uint8_t *,size_t); /* count, or -errno */
int viewer_tiff_page(const uint8_t *,size_t,unsigned page,struct viewer_image *);
void viewer_free(struct viewer_image *);
/* Rotates the picture clockwise by quarter_turns (1 = 90 degrees right, 2 = 180, 3 = 90 degrees left; any integer, modulo 4).
 * 0, or -ENOMEM with the picture unchanged. */
int viewer_rotate(struct viewer_image *, int quarter_turns);
int viewer_save_bmp(const struct viewer_image *, const char *path);
enum viewer_export_format { VIEWER_BMP, VIEWER_PNG, VIEWER_JPEG, VIEWER_TIFF };
/* Save displayed RGB pixels via a synced/closed sibling stage and the shared
 * backup/restore publisher. Explicit format must match the extension. JPEG 1..100. */
int viewer_export(const struct viewer_image *, const char *path, enum viewer_export_format, int jpeg_quality);
int viewer_export_matches(const char *path, enum viewer_export_format);
/* The callback hands over one malloc-owned rendered page at a time. */
int viewer_export_pages(const char *,unsigned,int (*)(void *,unsigned,struct viewer_image *),void *);
int viewer_is_image_name(const char *name);
/* Zoom in percent; 0 means best fit. */
int viewer_zoom_step(int zoom, int direction);
/* Scales (nearest, integer) the visible part of an image into a canvas rectangle. */
void viewer_blit(struct du_canvas *, struct du_rect area, const struct viewer_image *, int zoom_percent, int scroll_x, int scroll_y);
int viewer_fit_percent(const struct viewer_image *, int area_w, int area_h);

struct viewer_fs {
    /* Reads a whole file (malloc'd); 0 or -errno. */
    int (*read)(void *ctx, const char *path, uint8_t **data, size_t *size, size_t limit);
    du_lister list; void *ctx;
};
#define VIEWER_W 560
#define VIEWER_H 420
struct viewer_load;
struct viewer_annotation {
    unsigned page,rotation,kind;int x,y,x2,y2;uint32_t color;char text[128];
};
enum { VIEWER_NOTE_LINE=1,VIEWER_NOTE_RECT,VIEWER_NOTE_HIGHLIGHT,VIEWER_NOTE_TEXT };
struct viewer_app {
    struct viewer_load *loading; int asynchronous;
    struct du_ui *ui; const struct viewer_fs *fs;
    void (*quit)(void *host); void *host;
    void (*printing)(void *host, int setup);
    struct scan_source scanner;struct scan_io scan_io;
    char source_url[512];int scanning,scan_cancel;
    int (*twain_select)(void *);
    int (*twain_acquire)(void *,uint8_t **,size_t *);
    struct viewer_image image; int loaded; char error[160];
    uint8_t *document;size_t document_size;unsigned pages,page;
    unsigned page_rotation[256];
    uint8_t edited[256];char pending_open[VIEWER_PATH];int pending_exit;
    struct viewer_annotation notes[256];unsigned note_count;
    struct viewer_image thumbs[256];uint8_t thumb_state[256];
    int thumbnails,annotate,dragging,mark_x,mark_y;uint32_t ink;
    char path[VIEWER_PATH], folder[VIEWER_PATH];
    char names[VIEWER_FOLDER][96]; unsigned count; int index;
    int zoom;                 /* percent, 0 = best fit */
    int rotation;             /* quarter turns to the right of the file as stored (the view only; files are not rewritten) */
    enum viewer_export_format export_format;
    int jpeg_quality;
    /* G27 Set As Wallpaper: mode 0 centered, 1 tiled, 2 stretched; 0 or -errno. NULL disables the commands. */
    int (*wallpaper)(void *host, const char *path, int mode);
    int scroll_x, scroll_y;   /* image pixels at the top-left of the view */
    struct du_file_entry *entries;
    struct du_menu menus[4]; struct du_menu_item file_items[15], view_items[12], help_items[1],annotation_items[6];
};
enum { V_M_OPEN = 1, V_M_PREV, V_M_NEXT, V_M_EXIT, V_M_IN, V_M_OUT, V_M_ACTUAL, V_M_FIT, V_M_ABOUT, V_M_PAGESETUP, V_M_PRINT, V_M_RIGHT, V_M_LEFT, V_M_TURN, V_M_WALL_CENTER, V_M_WALL_TILE, V_M_WALL_STRETCH,
       V_M_SAVE_AS = 30, V_D_SAVE, V_D_FORMAT, V_D_QUALITY,V_M_SAVE_TIFF,
       V_M_PPAGE=50,V_M_NPAGE,V_M_THUMBS,V_M_LINE,V_M_RECT,V_M_HIGHLIGHT,V_M_TEXT,V_M_UNDO_NOTE,V_M_COLOR,V_D_TEXT,V_D_COLOR,V_D_CHANGES,
       V_M_SOURCE=80,V_M_ACQUIRE,V_D_SOURCE,
       V_STATUS = 100, V_PREV, V_NEXT, V_IN, V_OUT, V_FIT, V_ACTUAL, V_OPEN, V_BAND, V_TSEP1, V_TSEP2, V_TSEP3, V_IMAGE, V_D_OPEN = 200, V_D_INFO };
int viewer_attach(struct viewer_app *, struct du_ui *, const struct viewer_fs *);
void viewer_detach(struct viewer_app *);
void viewer_poll(struct viewer_app *);
int viewer_open(struct viewer_app *, const char *path);
void viewer_event(struct du_ui *, const struct du_event *, void *);
void viewer_paint(struct du_ui *, void *);
void viewer_layout(struct viewer_app *);
int viewer_page(struct viewer_app *,unsigned);
int viewer_add_annotation(struct viewer_app *,const struct viewer_annotation *);
int viewer_undo_annotation(struct viewer_app *);
int viewer_save_document(struct viewer_app *,const char *);
struct cp_page;
/* Owned immutable print snapshot; only one decoded TIFF page is resident. */
void *viewer_print_snapshot(const struct viewer_app *);
void viewer_print_release(void *);
int viewer_print_render(void *,FILE *,unsigned,const struct cp_page *);
int viewer_close(struct viewer_app *);
int viewer_select_source(struct viewer_app *,const char *);
int viewer_acquire(struct viewer_app *);
struct du_rect viewer_area(const struct viewer_app *);
const struct viewer_fs *viewer_native_fs(void);
#endif
