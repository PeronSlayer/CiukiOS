/* SPDX-License-Identifier: MIT
 * Native CiukPaint. One editor per process/window, as in the legacy app.
 * Host harnesses attach the same implementation to a libdeskui surface. */
#ifndef CIUKI_PAINT_H
#define CIUKI_PAINT_H
#include "../libdeskui/deskui.h"
#include "io.h"
#define PAINT_W 640
#define PAINT_H 480
enum paint_tool { T_SELECT, T_ERASER, T_FILL, T_PICK, T_ZOOM, T_PENCIL, T_BRUSH, T_AIR,
                  T_TEXT, T_LINE, T_CURVE, T_RECT, T_POLY, T_ELLIPSE, T_RRECT, NTOOLS };
enum paint_command {
    M_NEW = 1, M_OPEN, M_SAVE, M_SAVEAS, M_EXIT, M_UNDO, M_REDO, M_CUT, M_COPY, M_PASTE,
    M_CLEARSEL, M_SELALL, M_TOOLBOX, M_COLORBOX, M_STATUS, M_ZOOMIN, M_ZOOMOUT, M_Z1, M_Z2,
    M_Z4, M_Z6, M_Z8, M_GRID, M_FONT, M_FLIP, M_INVERT, M_ATTR, M_CLEARIMG, M_OPAQUE,
    M_HELP, M_ABOUT, M_PAGESETUP, M_PRINT,
    /* G27: Image > Stretch/Skew, Edit Colours, Set As Wallpaper. */
    M_STRETCH, M_COLOURS, M_WALL_TILE, M_WALL_CENTER,
    /* fx-area-accessories: Edit > Copy To / Paste From (the selection to and from a picture file). */
    M_COPYTO, M_PASTEFROM,
    /* fx-gap61 G3 round 2: File > Print Preview and Send, the recent file list, View > Zoom > Custom, Show Thumbnail and View Bitmap. */
    M_PREVIEW, M_SEND, M_ZOOM_CUSTOM, M_THUMB, M_VIEWBMP, M_RECENT1, M_RECENT2, M_RECENT3, M_RECENT4
};
#define PAINT_MRU 4
enum { P_CANVAS = 100, P_HSCROLL, P_VSCROLL, P_STATUS, P_TOOL = 200, P_SWATCH = 300, P_OPTIONS = 400, P_PREVIEW = 450 /* three buttons */ };
struct paint_state {
    int width, height, tool, zoom, scroll_x, scroll_y, dirty, can_undo, can_redo;
    int selection, floating, text, operation, selection_x, selection_y, selection_w, selection_h;
    int free_select;
    size_t text_cursor, text_anchor, text_bytes;
    uint32_t foreground, background;
    struct du_rect view, options, colors;
};
int paint_attach(struct du_ui *);
void paint_detach(void);
void paint_callbacks(void (*quit)(void *), void (*title)(void *, const char *), void *host);
void paint_command(int);
int paint_open_begin(const char *);
int paint_open_poll(void); /* 0 pending, 1 installed, negative error */
int paint_open(const char *);
int paint_save(const char *, enum paint_format);
/* Configure/load immediately after attach, before opening an image. Missing
 * file returns -ENOENT with defaults retained; later edits save to this path. */
int paint_settings_load(const char *);
int paint_request_close(void); /* 1: unsaved prompt pending; 0: safe to close */
/* G27 Set As Wallpaper: the picture is saved as a 24-bit bitmap named CiukPaint.bmp in `folder`, then
 * set(host, path, mode) installs it (mode PAINT_WALL_TILE or PAINT_WALL_CENTER). 0 or -errno. */
#define PAINT_WALL_TILE 1
#define PAINT_WALL_CENTER 0
void paint_wallpaper_callback(int (*set)(void *, const char *, int), void *host, const char *folder);
void paint_decline_callback(void (*declined)(void *)); /* G3: an exit the user cancelled (host = paint_callbacks host) */
void paint_print_callback(void (*printing)(void *, int setup));
/* Print Preview: the page the printing service would use, in points: width and height are the paper as it is printed
 * (already swapped when `landscape`), then the margins. 0 or -errno. */
struct paint_page { unsigned width, height, landscape, left, top, right, bottom; };
void paint_page_callback(int (*page)(void *host, struct paint_page *));
/* File > Send (Windows 98 Paint: MAPISendDocuments): `send` mails one file. The picture is sent as the saved file when it
 * is unchanged, otherwise as a copy written in `folder` named like the picture (or Untitled.bmp). 0 or -errno. */
void paint_send_callback(int (*send)(void *host, const char *file), const char *folder);
void paint_snapshot(struct paint_state *);
/* Stored 0x00RRGGBB values, independent of swatches. */
uint32_t paint_pixel(int x, int y);
uint32_t paint_rgb(uint32_t color);
const char *paint_path(void);

/* Checked codecs, shared by the app and host round-trip tests. */
int paint_read_image(const char *, struct paint_image *);
int paint_write_image(const char *, enum paint_format, const struct paint_image *);
#endif
