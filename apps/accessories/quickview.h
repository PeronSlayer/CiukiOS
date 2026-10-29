/* SPDX-License-Identifier: MIT
 * Quick View (FM-32): a read-only viewer that previews a file without opening
 * its program, as the Windows 98 shell's Quick View. Text files are shown in
 * a fixed font, images through the Image Viewer's decoder (viewer_decode) and
 * executables as a summary of their MZ/PE header and version resource.
 * Larger files are previewed only in part, with a notice. The code is split
 * as the other accessories: model (quickview_model.c: bounds, text layout,
 * header parsing), view (quickview_view.c) and main. Design:
 * docs/design/quick-view.md. */
#ifndef CIUKI_ACC_QUICKVIEW_H
#define CIUKI_ACC_QUICKVIEW_H
#include "acc.h"
#include "viewer.h"
#include "../desktop/quickview.h"
#include "../libdeskui/internal.h"

#define QV_W 600
#define QV_H 440
#define QV_PATH 512
/* Bytes of a text file that are read and shown; the rest is announced, not shown. */
#define QV_TEXT_MAX (256u << 10)
#define QV_PAGE_COLUMNS 80          /* Page view wraps at this many columns */
#define QV_EXE_HEAD 4096u           /* bytes of an executable read for the summary */
#define QV_SUMMARY 1536
#define QV_FONT_STEPS 5             /* 100, 125, 150, 200, 300 percent of the 6 x 13 monospace cell */

/* ---- model ---- */
struct qv_text {
    char *text; size_t len;          /* normalised preview: NUL -> space, CR LF and CR -> LF; NUL terminated */
    uint64_t file_size; int truncated;   /* bytes of the file / the preview ends before its end */
    uint32_t *lines; unsigned count;     /* start of every visual line; lines[count] == len + 1 sentinel */
    unsigned wrap, maxcol;               /* wrap column (0: none) the layout was built for; widest line in columns */
};
/* Reads at most limit bytes of a regular file (malloc'd, NUL terminated); *total is its size. 0 or -errno. */
int qv_read_file(const char *path, size_t limit, uint8_t **data, size_t *len, uint64_t *total);
/* Takes the bytes of a file (or its first limit bytes) as the preview. Cuts a partial last line when truncated. */
int qv_text_set(struct qv_text *, const uint8_t *data, size_t len, uint64_t file_size);
/* (Re)builds the visual lines: wrap == 0 keeps every logical line whole, otherwise lines break at the wrap column
 * (at a space when one lies in the second half of the line). Tabs advance to multiples of 8 columns. */
int qv_text_layout(struct qv_text *, unsigned wrap);
void qv_text_free(struct qv_text *);
/* The visual line i as [*start, *end) in text (without its line break). */
void qv_text_line(const struct qv_text *, unsigned i, size_t *start, size_t *end);

struct qv_exe {
    int valid, pe, pe64, dll, ne, dos;
    unsigned machine, subsystem, major_os, minor_os, major_image, minor_image, major_sub, minor_sub, sections;
    uint32_t timestamp, entry, image_size;
};
/* Parses the 64-byte DOS header and the bytes at e_lfanew (nt, nt_len of them); 0 when the MZ header is missing. */
int qv_exe_parse(const uint8_t dos[64], const uint8_t *nt, size_t nt_len, struct qv_exe *);
const char *qv_machine_name(unsigned machine);
const char *qv_subsystem_name(unsigned subsystem);
/* Human summary of a parsed executable (one "Label:\tvalue" per line), followed by the version resource text. */
void qv_exe_format(const struct qv_exe *, const char *name, uint64_t file_size, const char *version, char *out, size_t cap);
/* Reads the headers of a file and writes its summary text; version (may be NULL) returns the version resource text. */
int qv_exe_summary(const char *path, int (*version)(const char *, char *, size_t), char *out, size_t cap);
/* The PE32 version resource as "Name:\tvalue" lines (apps/files/peversion.inc, shared with Files): 0 or -errno. */
int fm_native_version(const char *path, char *out, size_t cap);

/* ---- view ---- */
enum qv_content { QV_EMPTY, QV_TEXT, QV_IMAGE, QV_SUMMARY_TEXT };
struct qv_app {
    struct du_ui *ui;
    char path[QV_PATH]; enum qv_content content;
    struct qv_text text; struct viewer_image image;
    char note[160], error[200];          /* the partial-preview notice; why the file cannot be shown */
    int font, page;                      /* font step 0..QV_FONT_STEPS-1; Page view on/off */
    unsigned top, left;                  /* first visible visual line and column */
    void (*quit)(void *host); void *host;
    int (*edit)(void *host, const char *program, const char *path);   /* Open File for Editing: starts the program; 0 or -errno */
    int (*version)(const char *path, char *out, size_t cap);
    int drag, grab;                      /* scroll-bar thumb drag */
    struct du_menu menus[3]; struct du_menu_item file_items[3], view_items[4], help_items[1];
};
enum { QV_M_EDIT = 1, QV_M_EXIT, QV_M_IN, QV_M_OUT, QV_M_PAGE, QV_M_ABOUT, QV_CANVAS = 100, QV_STATUS, QV_D_INFO = 200 };
int qv_attach(struct qv_app *, struct du_ui *);
void qv_detach(struct qv_app *);
/* Shows a file: 0, or the error also written to a->error (the window then shows it). */
int qv_open(struct qv_app *, const char *path);
void qv_event(struct du_ui *, const struct du_event *, void *);
void qv_layout(struct qv_app *);
/* The preview pane below the menu bar and above the status bar. */
struct du_rect qv_area(const struct qv_app *);
/* Font step 0..QV_FONT_STEPS-1 as a percentage of the 6 x 13 cell. */
unsigned qv_font_percent(int font);
/* The program Open File for Editing starts for path (a catalog name), or NULL when there is none. */
const char *qv_edit_program(const char *path);
void qv_paint(struct du_ui *, void *);
void qv_layout(struct qv_app *);
struct du_rect qv_area(const struct qv_app *);
unsigned qv_font_percent(int font);
/* The program the registered default action would start for a file ("ciuknote" for text without an owner); NULL when none. */
const char *qv_edit_program(const char *path);
#endif
