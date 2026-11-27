/* fx-areashots: the screenshot side channel of the area self-test (model, no I/O).
 *
 * The driver (/Programs/areatest, desktop lineage) is not allowed the panel
 * capture (DISPLAY_GET_CAPTURE: SSH service lineage only), so it asks the
 * waiter (`ciuki-areatest wait|shots`, SSH lineage) through two small files:
 *
 *   /Documents/SelfTest/shot.req   written by the driver (one line)
 *   /Documents/SelfTest/shot.ack   written by the waiter (one line)
 *   /Documents/SelfTest/shots/<name>.bmp   the 24-bit BMP
 *
 *   areatest-shot format=1 run=<run> serial=<u32> time=<unix> name=<name> rect=<x,y,w,h|full>
 *   areatest-shot-ack format=1 serial=<u32> result=<0|-errno> file=<name>.bmp size=<w>x<h>
 *
 * The waiter ignores a request older than AT_SHOT_MAX_AGE_S (the driver gave
 * up after AT_SHOT_WAIT_MS: a late waiter must never photograph a screen the
 * driver has left) and a serial it already answered. fx-areafix2: a driver
 * that stops waiting removes shot.req, and the waiter keeps a picture only
 * when, after the capture, shot.req still holds the request it served
 * (at_shot_request_current); whole-second ages alone let trial upd12j file
 * the screen after Add/Remove Programs closed as cp.programs-control.bmp.
 * fx-testsgreen: the waiter answers a fresh request at once with a claim
 * (ack result=AT_SHOT_CLAIMED) before it captures and writes the BMP, and the
 * driver then waits for the final ack for up to AT_SHOT_SERVE_MS instead of
 * AT_SHOT_WAIT_MS: the capture and the BMP write (about 833 KB of writes by the
 * waiter's shell, 39-54 % of the CPU in the animhw records) end before the
 * driver opens the next window, so no measured window animation shares the
 * CPU with a picture. A waiter that never claims is given up on after
 * AT_SHOT_WAIT_MS as before. This file also holds the
 * BMP writer both the waiter and ciuki-screenshot use, so the capture format
 * exists once. Design: docs/design/area-selftest.md section "Screenshots".
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_SHOTS_H
#define CIUKI_AREATEST_SHOTS_H
#include <stddef.h>
#include <stdint.h>

#define AT_SHOT_DIR "/Documents/SelfTest/shots"
#define AT_SHOT_REQUEST_PATH "/Documents/SelfTest/shot.req"
#define AT_SHOT_ACK_PATH "/Documents/SelfTest/shot.ack"
#define AT_SHOT_NAME_MAX 72u        /* name without ".bmp", NUL included */
#define AT_SHOT_FILE_MAX 80u        /* name plus ".bmp" */
#define AT_SHOT_WAIT_MS 3000u       /* the driver waits this long for the waiter to claim or answer */
#define AT_SHOT_SERVE_MS 20000u     /* ... and, once the waiter has claimed the request, this long for the answer */
#define AT_SHOT_CLAIMED (-4095)     /* ack result of a claim: the capture and the BMP write are running */
#define AT_SHOT_POLL_MS 150u        /* the waiter polls the request this often */
#define AT_SHOT_MAX_AGE_S 4u        /* the waiter drops an older request */
#define AT_SHOT_MISS_LIMIT 4u       /* consecutive unanswered requests after which the driver stops asking */
#define AT_SHOT_SCREEN_MAX 2048u    /* the widest/tallest panel the waiter captures */
#define AT_SHOT_LINE_MAX 320u
#define AT_SHOT_REPORT_MAX 49152u   /* room for the SHOT lines of one report (about 450) */

struct at_shot_request {
    uint32_t serial;
    uint64_t time;
    char run[16];
    char name[AT_SHOT_NAME_MAX];
    int full;                       /* 1: the whole screen (rect ignored) */
    int32_t x, y, w, h;
};
struct at_shot_ack {
    uint32_t serial;
    int32_t result;                 /* 0, or -errno of the capture/write */
    char file[AT_SHOT_FILE_MAX];
    uint32_t width, height;
};
struct at_shot_rect { uint32_t x, y, w, h; };

/* Request/ack text. Format functions return the length (0 when it did not fit
 * or a field is invalid); parse functions 0 or -1. */
size_t at_shot_request_format(char *out, size_t cap, const struct at_shot_request *);
int at_shot_request_parse(struct at_shot_request *, const char *text, size_t length);
size_t at_shot_ack_format(char *out, size_t cap, const struct at_shot_ack *);
int at_shot_ack_parse(struct at_shot_ack *, const char *text, size_t length);
/* 1 when the request may still be served at `now` (not older than
 * AT_SHOT_MAX_AGE_S, not more than 60 s in the future). */
int at_shot_request_fresh(const struct at_shot_request *, uint64_t now);
/* 1 when `text` (shot.req as read again after the capture; NULL when it is
 * gone) still holds the request `served`: same serial and run. 0 when the
 * driver withdrew or replaced it: the picture is not the driver's. */
int at_shot_request_current(const struct at_shot_request *served, const char *text, size_t length);

/* "<check>-<label>" sanitised to [a-z0-9._-]: other bytes (a path separator,
 * space, upper case) become one '-', runs and the ends are trimmed, the length
 * is capped at AT_SHOT_NAME_MAX - 1. `label` may be NULL. Returns the length,
 * 0 when nothing is left (the caller then uses "shot"). */
size_t at_shot_name(char *out, size_t cap, const char *check, const char *label);
/* The last path component of a program, without a ".exe/.com" extension, for
 * a name label ("/System/AreaTest/AREADOS.COM" -> "AREADOS"). */
size_t at_shot_program_label(char *out, size_t cap, const char *program);

/* Clamps the request to a width x height panel: whole screen for `full` or an
 * empty request; otherwise the rectangle intersected with the screen. 0, or -1
 * when nothing of the rectangle is on the screen. */
int at_shot_crop(const struct at_shot_request *, uint32_t width, uint32_t height, struct at_shot_rect *out);

/* 24-bit bottom-up BMP of a rectangle of an XRGB8888 panel (blue, green, red,
 * unused per pixel; `pitch` bytes per row), the format Paint and every host
 * viewer open (BITMAPFILEHEADER, BITMAPINFOHEADER, rows padded to 4 bytes:
 * Microsoft Learn, "Bitmap Storage"). The bytes go to `write`, which returns
 * 0 or -1 and is called with the 54-byte header, then one padded row at a
 * time. `scratch` holds one padded row: at_bmp_row_bytes(r->w) bytes. */
typedef int (*at_bmp_sink)(void *context, const void *data, size_t length);
size_t at_bmp_row_bytes(uint32_t width);
size_t at_bmp_size(const struct at_shot_rect *);
int at_bmp_write(const uint8_t *pixels, uint32_t pitch, const struct at_shot_rect *, uint8_t *scratch, size_t scratch_size,
                 at_bmp_sink write, void *context);

/* fx-t23verify: the desktop after a game, compared with the desktop before it
 * (games.q3.timedemo: "a desktop screenshot without garbage"). Both are
 * whole-screen pictures of this writer's format; a row is the same when at
 * least AT_SCREEN_ROW_PERMILLE of its pixels are equal (the clock, the
 * driver's own status line and a caret change a few); the desktop is back when
 * at least AT_SCREEN_SAME_PERMILLE of all rows are the same and so are
 * AT_SCREEN_BAND_PERMILLE of the AT_SCREEN_BAND_ROWS top rows and of the
 * bottom ones (CiukiOS's top bar and bottom window list, f2-81: a stale game
 * frame, a wrong pitch or an unrestored mode leaves none of them). Pictures
 * of different sizes never match (the mode did not come back). */
#define AT_SCREEN_ROW_PERMILLE 900u
#define AT_SCREEN_SAME_PERMILLE 850u
#define AT_SCREEN_BAND_ROWS 24u
#define AT_SCREEN_BAND_PERMILLE 900u
/* 0 and the size of a 54-byte header this writer writes (24 bpp, BI_RGB,
 * bottom-up, offset 54), -1 for anything else. */
int at_bmp_read_header(const uint8_t *header, size_t n, uint32_t *width, uint32_t *height);
struct at_screen_cmp { uint32_t width, height, rows, rows_same, top_same, bottom_same, band; };
void at_screen_cmp_begin(struct at_screen_cmp *, uint32_t width, uint32_t height);
/* One row of each picture, `file_row` counted in file order (0 is the
 * bottom row of the screen), 3 bytes a pixel. */
void at_screen_cmp_row(struct at_screen_cmp *, uint32_t file_row, const uint8_t *a, const uint8_t *b);
/* 0 the desktop is back, -1 it is not (or not every row was compared). */
int at_screen_cmp_verdict(const struct at_screen_cmp *);

/* "SHOT <check> <file>\n" (empty or invalid fields: 0). */
size_t at_report_shot(char *out, size_t cap, const char *check, const char *file);
/* Copies the SHOT lines of a report text (each "SHOT <check> <file>") into
 * `out`, in order. Returns the bytes written; `*count` the lines. */
size_t at_report_shot_lines(char *out, size_t cap, const char *text, size_t length, unsigned *count);
#endif
