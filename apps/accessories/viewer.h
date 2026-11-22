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
struct viewer_image { uint32_t *pixels; int width, height; char format[8]; };
/* Decodes a file's bytes; 0 or a negative errno-like code (-EINVAL unsupported, -EFBIG too large, -ENOMEM). */
int viewer_decode(const uint8_t *data, size_t size, const char *name, struct viewer_image *);
int viewer_tiff_pages(const uint8_t *,size_t); /* count, or -errno */
int viewer_tiff_page(const uint8_t *,size_t,unsigned page,struct viewer_image *);
/* The bytes of one BYTE/UNDEFINED tag of a page (fx-bc-ax9: Wang annotation
 * tag 32932); 0 with *size 0 when absent, or -errno. */
int viewer_tiff_tag(const uint8_t *,size_t,unsigned page,unsigned tag,const uint8_t **data,size_t *size);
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
/* As above; the second callback may hand over a malloc-owned Wang
 * annotation block for the page (TIFF tag 32932), or leave it NULL. */
int viewer_export_pages_wang(const char *,unsigned,int (*)(void *,unsigned,struct viewer_image *),
                             int (*)(void *,unsigned,uint8_t **,size_t *),void *);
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
    /* fx-bigfolders round 2: the folder as a stream (deskui.h du_lister_each), preferred to list when set: Next and
     * Previous cover every image of a folder of any size, and the Open and Save As dialogs list it the same way. */
    du_lister_each list_each;
};
#define VIEWER_W 560
#define VIEWER_H 420
struct viewer_load;
/* An annotation mark in the image coordinates of its page at `rotation`
 * (quarter turns). fx-bc-ax9: the Wang/Kodak Imaging marks of TIFF tag 32932
 * (eiStream annotation format, 32-bit Intel form). Rectangles and text use
 * x,y-x2,y2 as inclusive corners, lines their end points; freehand lines
 * and polygons own `point` (x,y pairs). Imported marks keep their attribute
 * record and the named blocks this Viewer does not edit in `wang`. */
struct viewer_annotation {
    unsigned page,rotation,kind;int x,y,x2,y2;uint32_t color;char text[128];
    uint32_t color2;          /* Attach-a-Note text colour */
    unsigned width;           /* line width in image pixels; 0 draws 1 */
    unsigned highlight;       /* drawn as a transparent highlighter */
    unsigned hidden;          /* stored invisible (bVisible false) */
    unsigned wang_type;       /* the Wang mark type when it has no own kind */
    int orientation;          /* OiAnText nCurrentOrientation, tenths of a degree */
    unsigned scale;           /* OiAnText uCreationScale; 0 writes 1000 */
    unsigned points;int32_t *point;   /* owned */
    char *long_text;          /* owned; text of 128 bytes or more */
    uint8_t *wang;size_t wang_size;   /* owned: kept attributes and blocks */
    unsigned raw_page;        /* wang is a whole page block this Viewer cannot edit */
};
enum { VIEWER_NOTE_LINE=1,VIEWER_NOTE_RECT,VIEWER_NOTE_HIGHLIGHT,VIEWER_NOTE_TEXT,
       VIEWER_NOTE_FREEHAND,VIEWER_NOTE_FILLED,VIEWER_NOTE_NOTE,VIEWER_NOTE_STAMP,
       VIEWER_NOTE_POLYGON,VIEWER_NOTE_FILLED_POLYGON,VIEWER_NOTE_FOREIGN };
#define VIEWER_WANG_TAG 32932u
#define VIEWER_NOTE_POINTS 4096u
#define VIEWER_NOTE_TEXT_MAX 65535u
void viewer_note_release(struct viewer_annotation *);
int viewer_note_copy(struct viewer_annotation *,const struct viewer_annotation *);
const char *viewer_note_text(const struct viewer_annotation *);
/* Inclusive bounds in the note's own frame. */
void viewer_note_bounds(const struct viewer_annotation *,int *left,int *top,int *right,int *bottom);
/* Rotates a note clockwise by quarter turns inside a width x height image
 * (the size in the note's current frame), updating its rotation. */
void viewer_note_turn(struct viewer_annotation *,int turns,int width,int height);
void viewer_note_move(struct viewer_annotation *,int dx,int dy);
/* Parses one page's tag 32932 block into notes (rotation 0). -ENOTSUP for
 * the 16-bit form, -EINVAL when malformed, -EFBIG beyond room. */
int viewer_wang_read(const uint8_t *,size_t,unsigned page,struct viewer_annotation *,unsigned room,unsigned *count);
/* Serializes the notes of `page` (already in the saved raster's frame). */
int viewer_wang_write(const struct viewer_annotation *,unsigned count,unsigned page,uint8_t **,size_t *);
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
    struct viewer_annotation notes[256];unsigned note_count;int selected,moved_x,moved_y;
    int32_t *stroke;unsigned stroke_points;    /* freehand line being drawn */
    struct viewer_image thumbs[256];uint8_t thumb_state[256];
    int thumbnails,annotate,dragging,mark_x,mark_y;uint32_t ink;
    char path[VIEWER_PATH], folder[VIEWER_PATH];
    /* fx-bigfolders round 2: the images of the folder, for Next and Previous: any number of them (256 names of 95
     * characters before), sorted by name; the names are in one block (name_text), names[i] points into it. */
    char **names, *name_text; unsigned count; int index;
    int zoom;                 /* percent, 0 = best fit */
    int rotation;             /* quarter turns to the right of the file as stored (the view only; files are not rewritten) */
    enum viewer_export_format export_format;
    int jpeg_quality;
    /* G27 Set As Wallpaper: mode 0 centered, 1 tiled, 2 stretched; 0 or -errno. NULL disables the commands. */
    int (*wallpaper)(void *host, const char *path, int mode);
    int scroll_x, scroll_y;   /* image pixels at the top-left of the view */
    size_t name_bytes;                     /* the bytes of name_text in use */
    struct du_menu menus[4]; struct du_menu_item file_items[15], view_items[12], help_items[1],annotation_items[12];
};
enum { V_M_OPEN = 1, V_M_PREV, V_M_NEXT, V_M_EXIT, V_M_IN, V_M_OUT, V_M_ACTUAL, V_M_FIT, V_M_ABOUT, V_M_PAGESETUP, V_M_PRINT, V_M_RIGHT, V_M_LEFT, V_M_TURN, V_M_WALL_CENTER, V_M_WALL_TILE, V_M_WALL_STRETCH,
       V_M_SAVE_AS = 30, V_D_SAVE, V_D_FORMAT, V_D_QUALITY,V_M_SAVE_TIFF,
       V_M_PPAGE=50,V_M_NPAGE,V_M_THUMBS,V_M_LINE,V_M_RECT,V_M_HIGHLIGHT,V_M_TEXT,V_M_UNDO_NOTE,V_M_COLOR,V_D_TEXT,V_D_COLOR,V_D_CHANGES,
       V_M_SELECT,V_M_FREEHAND,V_M_FILLED,V_M_NOTE,V_M_STAMP,V_M_DELETE_NOTE,V_D_NOTE,V_D_STAMP,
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
/* Select Annotations (fx-bc-ax9): the topmost visible note of the current
 * page at an image point, or -1; move and delete re-render the page. */
int viewer_hit_annotation(const struct viewer_app *,int x,int y);
int viewer_move_annotation(struct viewer_app *,unsigned index,int dx,int dy);
int viewer_delete_annotation(struct viewer_app *,unsigned index);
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
