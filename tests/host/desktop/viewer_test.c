/* Image Viewer host tests: decoders (PNG, JPEG, BMP, GIF via stb_image; raw
 * XRGB), integer scaling, folder navigation, zoom and the window.
 * SPDX-License-Identifier: MIT */
#include "viewer.h"
#include "../../../apps/libdeskui/recent.h"
#include "acc_test.h"
#include "wallpaper.h"
#include "../../../apps/libprint/print.h"
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <strings.h>
int setenv(const char *, const char *, int);
int link(const char *, const char *);
static void write_file(const char *, const char *, const void *, size_t);
void imaging_source_test(struct viewer_app *,const uint8_t *,size_t);

/* Link wrappers inject only while an export is in progress. No production
 * test hooks, guest variants, or real host disk exhaustion are involved. */
enum { IO_OK, IO_SHORT, IO_FULL, IO_FLUSH, IO_SYNC, IO_CLOSE, IO_RENAME,
       IO_PUBLISH, IO_BACKUP_REMOVE, IO_STAGE_CREATE, IO_BACKUP_CREATE,
       IO_BACKUP_CLOSE, IO_RESERVE_REMOVE, IO_STAT, IO_RESTORE, IO_UNDO, IO_BACKUP_REMOVED };
static int io_fault, io_active;
static unsigned io_writes, io_syncs, io_closes, io_renames;
static unsigned io_creates, io_removes;
static char io_backup[1024];
/* Count every direct encoder allocation, including realloc(NULL), and sweep
 * each failure point. This also detects leaks with the runner's LSan policy. */
static int alloc_active, alloc_realloc;
static unsigned alloc_fail, alloc_calls, alloc_live;
void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);
void __real_free(void *);
void *__wrap_malloc(size_t n)
{
    if (alloc_active && !alloc_realloc && ++alloc_calls == alloc_fail) return NULL;
    void *p = __real_malloc(n);
    if (alloc_active && p) alloc_live++;
    return p;
}
void *__wrap_calloc(size_t n, size_t size)
{
    if (alloc_active && !alloc_realloc && ++alloc_calls == alloc_fail) return NULL;
    void *p = __real_calloc(n, size);
    if (alloc_active && p) alloc_live++;
    return p;
}
void *__wrap_realloc(void *p, size_t n)
{
    if (alloc_active && alloc_realloc && ++alloc_calls == alloc_fail) return NULL;
    void *next = __real_realloc(p, n);
    if (alloc_active && next && !p) alloc_live++;
    return next;
}
void __wrap_free(void *p)
{
    if (alloc_active && p) { assert(alloc_live); alloc_live--; }
    __real_free(p);
}
size_t __real_fwrite(const void *, size_t, size_t, FILE *);
size_t __wrap_fwrite(const void *p, size_t size, size_t n, FILE *f)
{
    if (io_active) {
        io_writes++;
        if (io_fault == IO_SHORT && n) { errno = 0; return __real_fwrite(p, size, n - 1, f); }
        if (io_fault == IO_FULL) { errno = ENOSPC; return 0; }
    }
    return __real_fwrite(p, size, n, f);
}
int __real_fflush(FILE *);
int __wrap_fflush(FILE *f)
{
    int result = __real_fflush(f);
    if (io_active && io_fault == IO_FLUSH) { errno = ENOSPC; return -1; }
    return result;
}
int __real_fsync(int);
int __wrap_fsync(int fd)
{
    if (io_active) {
        io_syncs++;
        if (io_fault == IO_SYNC) { errno = EIO; return -1; }
    }
    return __real_fsync(fd);
}
int __real_fclose(FILE *);
int __wrap_fclose(FILE *f)
{
    int result = __real_fclose(f);
    if (io_active) {
        io_closes++;
        if (io_fault == IO_CLOSE) { errno = EIO; return -1; }
    }
    return result;
}
int __real_rename(const char *, const char *);
int __wrap_rename(const char *from, const char *to)
{
    if (io_active) {
        io_renames++;
        assert(io_syncs == 1 && io_closes == 1);
        if (strstr(to, ".bak.")) snprintf(io_backup, sizeof(io_backup), "%s", to);
        if ((io_fault == IO_RENAME && io_renames == 1) ||
            ((io_fault == IO_PUBLISH || io_fault == IO_RESTORE) && io_renames == 2) ||
            ((io_fault == IO_RESTORE || io_fault == IO_UNDO) && io_renames == 3)) { errno = EACCES; return -1; }
    }
    return __real_rename(from, to);
}
int __real_mkstemp(char *);
int __wrap_mkstemp(char *path)
{
    if (io_active) {
        io_creates++;
        if ((io_fault == IO_STAGE_CREATE && io_creates == 1) ||
            (io_fault == IO_BACKUP_CREATE && io_creates == 2)) { errno = ENOSPC; return -1; }
    }
    return __real_mkstemp(path);
}
int __real_close(int);
int __wrap_close(int fd)
{
    int result = __real_close(fd);
    if (io_active && io_fault == IO_BACKUP_CLOSE) { errno = EIO; return -1; }
    return result;
}
int __real_remove(const char *);
int __wrap_remove(const char *path)
{
    if (io_active && strstr(path, ".bak.")) {
        io_removes++;
        if ((io_fault == IO_RESERVE_REMOVE && io_removes == 1) ||
            ((io_fault == IO_BACKUP_REMOVE || io_fault == IO_UNDO) && io_removes == 2)) { errno = EACCES; return -1; }
        if (io_fault == IO_BACKUP_REMOVED && io_removes == 2) {
            assert(!__real_remove(path)); errno = EIO; return -1;
        }
    }
    return __real_remove(path);
}
int __real_stat(const char *, struct stat *);
int __wrap_stat(const char *path, struct stat *st)
{
    if (io_active && io_fault == IO_STAT) { errno = EACCES; return -1; }
    return __real_stat(path, st);
}

static void dialog_button(struct du_ui *u, unsigned n)
{
    assert(n < u->dialog.buttons);
    struct du_rect r = u->dialog.items[n].box;
    at_click(u, r.x + r.w / 2, r.y + r.h / 2);
}
static void save_as(struct du_ui *u, struct viewer_app *a, int format)
{
    viewer_event(u, &(struct du_event){.type=DU_EV_ACTIVATE, .id=V_M_SAVE_AS}, a);
    assert(du_dialog_id(u) == V_D_FORMAT);
    dialog_button(u, (unsigned)format);   /* PNG, JPEG, BMP, Cancel */
}
static void save_name(struct du_ui *u, const char *name)
{
    assert(du_dialog_id(u) == V_D_SAVE);
    du_set_text(&u->dialog.items[5], name);
    u->dialog.focus = 5;
    at_tap(u, DU_KEY_ENTER);
}
/* fx-uismall: a file dialog's prompt is a modal child (an owned message box) over the parked Save dialog,
 * whose request (sub) stays in the parked level, as Windows' picker owns its overwrite question. */
static const struct du_dialog *file_owner(const struct du_ui *u)
{
    if (!u->dialog_depth) return NULL;
    const struct du_dialog *o = &u->dialog_stack[u->dialog_depth - 1]->dialog;
    return o->kind == DU_DLG_OPEN || o->kind == DU_DLG_SAVE ? o : NULL;
}
static int file_sub(const struct du_ui *u) { const struct du_dialog *o = file_owner(u); return o ? o->sub : u->dialog.sub; }
/* The overwrite question of the Save dialog: a Yes/No message box with No the default. */
static int overwrite_asked(const struct du_ui *u)
{
    const struct du_dialog *o = file_owner(u);
    return o && o->id == V_D_SAVE && o->sub == 1 && u->dialog.kind == DU_DLG_MESSAGE && u->dialog.buttons == 2 &&
           u->dialog.items[u->dialog.focus].id == -1001;
}
static void overwrite_yes(struct du_ui *u)
{
    assert(overwrite_asked(u));
    for (unsigned i = 0; i < u->dialog.count; i++) if (u->dialog.items[i].id == -1000) {
        struct du_rect r = u->dialog.items[i].box;
        at_click(u, r.x + r.w / 2, r.y + r.h / 2);
        return;
    }
    assert(!"missing overwrite Yes button");
}
static void expect_file(const char *path, const void *want, size_t length)
{
    uint8_t *data = NULL; size_t n = 0;
    assert(!viewer_native_fs()->read(NULL, path, &data, &n, VIEWER_MAX_FILE));
    assert(n == length && !memcmp(data, want, n)); free(data);
}
static void retained(const struct viewer_app *a, const struct viewer_app *before, const uint32_t *pixels)
{
    assert(a->loaded && a->image.pixels == before->image.pixels && a->image.width == before->image.width && a->image.height == before->image.height);
    assert(!memcmp(a->image.pixels, pixels, (size_t)a->image.width * a->image.height * 4));
    assert(!strcmp(a->path, before->path) && !strcmp(a->folder, before->folder) && !strcmp(a->image.format, before->image.format));
    assert(a->rotation == before->rotation && a->zoom == before->zoom && a->scroll_x == before->scroll_x && a->scroll_y == before->scroll_y);
    assert(a->index == before->index && a->count == before->count && a->names == before->names && a->name_text == before->name_text);
}
static void export_tests(const char *scratch, const char *fixture, struct du_ui *u, struct viewer_app *a)
{
    assert(!viewer_open(a, fixture));
    viewer_event(u, &(struct du_event){.type=DU_EV_ACTIVATE, .id=V_M_RIGHT}, a);
    assert(a->rotation == 1 && a->image.width == 31 && a->image.height == 47);
    a->zoom = 800; a->scroll_x = 1; a->scroll_y = 2;
    struct viewer_app before = *a;
    size_t bytes = (size_t)a->image.width * a->image.height * 4;
    uint32_t *pixels = malloc(bytes); assert(pixels); memcpy(pixels, a->image.pixels, bytes);
    uint8_t *source = NULL; size_t source_size = 0;
    assert(!viewer_native_fs()->read(NULL, fixture, &source, &source_size, VIEWER_MAX_FILE));
    char path[1024];
    const char *const outputs[] = {"rotated.bmp", "rotated.png", "low.jpg", "high.jpeg"};
    const enum viewer_export_format formats[] = {VIEWER_BMP, VIEWER_PNG, VIEWER_JPEG, VIEWER_JPEG};
    for (unsigned i = 0; i < 4; i++) {
        snprintf(path, sizeof(path), "%s/%s", scratch, outputs[i]);
        assert(!viewer_export(&a->image, path, formats[i], i == 2 ? 20 : 95));
        retained(a, &before, pixels);
    }
    assert(!viewer_export_matches("/folder.png/no-extension", VIEWER_PNG));
    assert(viewer_export_matches("test.JpEg", VIEWER_JPEG) && viewer_export_matches("test.jpe", VIEWER_JPEG));
    assert(!viewer_export_matches("test.jpg", VIEWER_PNG) && !viewer_export_matches("test.gif", VIEWER_JPEG));
    assert(!viewer_export_matches("test.png", (enum viewer_export_format)99));
    snprintf(path, sizeof(path), "%s/mismatch.jpg", scratch);
    assert(viewer_export(&a->image, path, VIEWER_PNG, 90) == -EINVAL);
    assert(viewer_export(&a->image, path, VIEWER_JPEG, 0) == -EINVAL);
    assert(viewer_export(&a->image, path, VIEWER_JPEG, 101) == -EINVAL);
    /* All three exporters must preserve both old destination and live picture
     * for short write, ENOSPC, flush/sync/close failure and failed rename. */
    static const char old[] = "old destination must survive";
    for (int kind = 1; kind >= 0; kind--) {
        unsigned point;
        for (point = 1; point < 10000; point++) {
            snprintf(path, sizeof(path), "%s/oom.png", scratch);
            write_file(scratch, "oom.png", old, sizeof(old));
            alloc_realloc = kind; alloc_fail = point; alloc_calls = alloc_live = 0; alloc_active = 1;
            int error = viewer_export(&a->image, path, VIEWER_PNG, 90);
            alloc_active = 0;
            assert(!alloc_live);
            retained(a, &before, pixels); expect_file(fixture, source, source_size);
            if (alloc_calls < point) { assert(!error); break; }
            assert(error == -ENOMEM);
            expect_file(path, old, sizeof(old));
        }
        assert(point > 1 && point < 10000);
        printf("PASS encoder %s: %u allocation failures, no leaks, view/source/destination retained\n",
               kind ? "realloc" : "malloc", point - 1);
    }
    const char *const failures[] = {"fault.bmp", "fault.png", "fault.jpg"};
    for (unsigned i = 0; i < 3; i++) for (int fault = IO_OK; fault <= IO_STAT; fault++) {
        write_file(scratch, failures[i], old, sizeof(old));
        snprintf(path, sizeof(path), "%s/%s", scratch, failures[i]);
        io_fault = fault; io_creates = io_removes = 0;
        io_writes = io_syncs = io_closes = io_renames = 0; io_active = 1;
        int error = viewer_export(&a->image, path, (enum viewer_export_format)i, 90);
        io_active = 0;
        assert(fault == IO_STAGE_CREATE ? !io_writes && !io_closes : io_writes && io_closes == 1);
        if (fault) {
            assert(error < 0);
            assert(io_renames == (fault == IO_RENAME ? 1u : fault == IO_PUBLISH ? 3u : fault == IO_BACKUP_REMOVE ? 4u : 0u));
            if (fault == IO_FULL) assert(error == -ENOSPC);
            expect_file(path, old, sizeof(old));
        } else assert(!error && io_syncs == 1 && io_renames == 2);
        retained(a, &before, pixels); expect_file(fixture, source, source_size);
    }
    /* Recovery itself can fail. Never destroy the only old backup, and keep
     * the completed new destination if it cannot be moved out of the way. */
    for (int fault = IO_RESTORE; fault <= IO_BACKUP_REMOVED; fault++) {
        write_file(scratch, "recovery.png", old, sizeof(old));
        snprintf(path, sizeof(path), "%s/recovery.png", scratch);
        io_fault = fault; io_creates = io_removes = 0;
        io_writes = io_syncs = io_closes = io_renames = 0; io_active = 1;
        assert(viewer_export(&a->image, path, VIEWER_PNG, 90) < 0);
        io_active = 0;
        assert(io_renames == (fault == IO_RESTORE ? 4u : fault == IO_UNDO ? 3u : 2u));
        if (fault != IO_BACKUP_REMOVED) expect_file(io_backup, old, sizeof(old));
        struct stat st;
        uint8_t *data = NULL; size_t length = 0; struct viewer_image decoded;
        assert(!viewer_native_fs()->read(NULL, path, &data, &length, VIEWER_MAX_FILE));
        assert(!viewer_decode(data, length, path, &decoded));
        assert(decoded.width == a->image.width && decoded.height == a->image.height);
        assert(!memcmp(decoded.pixels, pixels, bytes));
        free(data); viewer_free(&decoded);
        if (fault != IO_BACKUP_REMOVED) assert(!__real_remove(io_backup));
        else assert(stat(io_backup, &st) && errno == ENOENT);
        retained(a, &before, pixels); expect_file(fixture, source, source_size);
    }
    /* Real Save As controls: default extensions, exact selected format, and
     * Yes/No/Cancel overwrite interaction for every sharing format. */
    const char *const ui_names[] = {"ui", "ui.jpg", "ui.bmp"};
    const char *const ui_full[] = {"ui.png", "ui.jpg", "ui.bmp"};
    for (unsigned i = 0; i < 3; i++) {
        save_as(u, a, (int)i);
        if (i == 1) {
            assert(du_dialog_id(u) == V_D_QUALITY && !strcmp(u->dialog.items[2].text, "90"));
            const char *const invalid[] = {"", "0", "101", "1x", "-1", "999999999999999999999"};
            for (unsigned j = 0; j < sizeof(invalid)/sizeof(*invalid); j++) {
                du_set_text(&u->dialog.items[2], invalid[j]); dialog_button(u, 0);
                assert(du_dialog_id(u) == V_D_QUALITY);
            }
            du_set_text(&u->dialog.items[2], "95"); dialog_button(u, 0);
            assert(a->jpeg_quality == 95);
        }
        assert(du_dialog_id(u) == V_D_SAVE);
        snprintf(path, sizeof(path), "%s/%s", scratch, ui_full[i]);
        write_file(scratch, ui_full[i], old, sizeof(old));
        /* The PNG name has no suffix: overwrite must check ui.png, not ui. */
        char name[1024]; snprintf(name, sizeof(name), "%s/%s", scratch, ui_names[i]);
        save_name(u, name); assert(overwrite_asked(u));
        expect_file(path, old, sizeof(old));
        at_tap(u, DU_KEY_ENTER); assert(!file_sub(u) && du_dialog_id(u) == V_D_SAVE); /* default No */
        expect_file(path, old, sizeof(old));
        save_name(u, name); at_tap(u, DU_KEY_ESC); assert(!file_sub(u) && du_dialog_id(u) == V_D_SAVE); /* Cancel confirmation */
        expect_file(path, old, sizeof(old));
        save_name(u, name); overwrite_yes(u); assert(!u->dialog.kind);
        retained(a, &before, pixels);
    }
    save_as(u, a, 3); assert(!u->dialog.kind); /* Cancel format */
    save_as(u, a, 1); dialog_button(u, 1); assert(!u->dialog.kind); /* Cancel quality */
    char cancelled[1024]; snprintf(cancelled, sizeof(cancelled), "%s/cancel.png", scratch);
    save_as(u, a, 0); du_set_text(&u->dialog.items[5], cancelled); dialog_button(u, 1);
    assert(!u->dialog.kind);
    save_as(u, a, 0); save_name(u, path); /* BMP suffix with PNG selected */
    assert(overwrite_asked(u)); overwrite_yes(u);
    assert(du_dialog_id(u) == V_D_INFO && strstr(u->dialog.text, "extension")); dialog_button(u, 0);
    save_as(u, a, 2); save_name(u, fixture); overwrite_yes(u);
    assert(du_dialog_id(u) == V_D_INFO && strstr(u->dialog.text, "original")); dialog_button(u, 0);
    snprintf(path, sizeof(path), "%s/source-alias.bmp", scratch); assert(!link(fixture, path));
    save_as(u, a, 2); save_name(u, path); overwrite_yes(u);
    assert(du_dialog_id(u) == V_D_INFO && strstr(u->dialog.text, "original")); dialog_button(u, 0); remove(path);
    save_as(u, a, 1); assert(!strcmp(u->dialog.items[2].text, "95")); dialog_button(u, 0);
    snprintf(path, sizeof(path), "%s/ui-alias.JpEg", scratch); save_name(u, path); assert(!u->dialog.kind);
    /* A failed application export leaves its view and destination untouched. */
    write_file(scratch, "ui.png", old, sizeof(old));
    snprintf(path, sizeof(path), "%s/ui.png", scratch);
    save_as(u, a, 0); save_name(u, path);
    io_fault = IO_RENAME; io_writes = io_syncs = io_closes = io_renames = 0; io_active = 1;
    overwrite_yes(u); io_active = 0;
    assert(du_dialog_id(u) == V_D_INFO); dialog_button(u, 0);
    expect_file(path, old, sizeof(old)); retained(a, &before, pixels); expect_file(fixture, source, source_size);
    /* Restore the successful independent-decoder fixture after fault coverage. */
    assert(!viewer_export(&a->image, path, VIEWER_PNG, 95));
    free(source); free(pixels);
    puts("PASS fx-os-viewexport: rotated BMP/PNG/JPEG, 3x14 I/O cases, rollback failures, quality, suffixes, real overwrite/cancel, source and view preserved");
}
static const unsigned char jpeg16x8[] = {
0xff,0xd8,0xff,0xe0,0x00,0x10,0x4a,0x46,0x49,0x46,0x00,0x01,0x01,0x00,0x00,0x01,0x00,0x01,0x00,0x00,0xff,0xdb,0x00,0x43,0x00,0x02,0x01,0x01,0x01,0x01,0x01,0x02,0x01,0x01,0x01,0x02,0x02,0x02,0x02,0x02,0x04,0x03,0x02,0x02,0x02,0x02,0x05,0x04,0x04,0x03,0x04,0x06,0x05,0x06,0x06,0x06,0x05,0x06,0x06,0x06,0x07,0x09,0x08,0x06,0x07,0x09,0x07,0x06,0x06,0x08,0x0b,0x08,0x09,0x0a,0x0a,0x0a,0x0a,0x0a,0x06,0x08,0x0b,0x0c,0x0b,0x0a,0x0c,0x09,0x0a,0x0a,0x0a,0xff,0xdb,0x00,0x43,0x01,0x02,0x02,0x02,0x02,0x02,0x02,0x05,0x03,0x03,0x05,0x0a,0x07,0x06,0x07,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0x0a,0xff,0xc0,0x00,0x11,0x08,0x00,0x08,0x00,0x10,0x03,0x01,0x22,0x00,0x02,0x11,0x01,0x03,0x11,0x01,0xff,0xc4,0x00,0x1f,0x00,0x00,0x01,0x05,0x01,0x01,0x01,0x01,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0xff,0xc4,0x00,0xb5,0x10,0x00,0x02,0x01,0x03,0x03,0x02,0x04,0x03,0x05,0x05,0x04,0x04,0x00,0x00,0x01,0x7d,0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,0xf9,0xfa,0xff,0xc4,0x00,0x1f,0x01,0x00,0x03,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0xff,0xc4,0x00,0xb5,0x11,0x00,0x02,0x01,0x02,0x04,0x04,0x03,0x04,0x07,0x05,0x04,0x04,0x00,0x01,0x02,0x77,0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,0xf9,0xfa,0xff,0xda,0x00,0x0c,0x03,0x01,0x00,0x02,0x11,0x03,0x11,0x00,0x3f,0x00,0xf8,0xbe,0xbe,0x43,0xa2,0x8a,0xfe,0xa8,0xfd,0x99,0x7f,0xf3,0x55,0xff,0x00,0xdc,0x8f,0xfe,0xee,0x1f,0xda,0x9f,0xb4,0x33,0xfe,0x69,0x9f,0xfb,0x9d,0xff,0x00,0xdd,0x43,0xff,0xd9
};
/* 4x2 24-bit BMP: red, green, blue, white / black x4 (bottom-up rows, padded to 4 bytes). */
static size_t make_bmp(uint8_t *b)
{
    memset(b, 0, 94);
    b[0] = 'B'; b[1] = 'M'; b[2] = 94; b[10] = 54; b[14] = 40; b[18] = 4; b[22] = 2; b[26] = 1; b[28] = 24; b[34] = 40;
    uint8_t *p = b + 54;                 /* bottom row first: black */
    p += 12;
    static const uint8_t top[12] = { 0,0,255, 0,255,0, 255,0,0, 255,255,255 };
    memcpy(p, top, 12);
    return 54 + 24;
}
static unsigned print_requests,setup_requests;
static void host_print(void *arg,int setup) { (void)arg;if(setup)setup_requests++;else print_requests++; }
static void write_file(const char *folder, const char *name, const void *data, size_t n)
{
    char path[1024]; snprintf(path, sizeof(path), "%s/%s", folder, name);
    FILE *f = fopen(path, "wb"); assert(f && fwrite(data, 1, n, f) == n); fclose(f);
}
static int calls, last_mode; static char last_path[1100];
static int record(void *host, const char *file, int mode) { (void)host; calls++; last_mode = mode; snprintf(last_path, sizeof(last_path), "%s", file); return 0; }
/* Screen point of an image pixel, as the Viewer maps the canvas. */
static void screen_point(struct viewer_app *app,int x,int y,int *sx,int *sy)
{
    struct du_rect r=viewer_area(app);int z=app->zoom ? app->zoom : viewer_fit_percent(&app->image,r.w,r.h);
    int64_t dw=(int64_t)app->image.width*z/100,dh=(int64_t)app->image.height*z/100;
    int ox=dw<r.w ? r.x+(int)(r.w-dw)/2 : r.x-(int)((int64_t)app->scroll_x*z/100),oy=dh<r.h ? r.y+(int)(r.h-dh)/2 : r.y-(int)((int64_t)app->scroll_y*z/100);
    *sx=ox+(int)(((int64_t)x*dw+dw/2)/app->image.width);*sy=oy+(int)(((int64_t)y*dh+dh/2)/app->image.height);
}
static void pointer(struct du_ui *ui,struct viewer_app *app,int phase,int x,int y)
{
    int sx,sy;screen_point(app,x,y,&sx,&sy);
    viewer_event(ui,&(struct du_event){.type=DU_EV_POINTER,.id=V_IMAGE,.index=phase,.key=1,.x=sx,.y=sy},app);
}
/* fx-bc-ax9: Wang annotations written by the independent Python fixture
 * (tests/host/desktop/wang_fixtures.py): every kind loads, renders, moves,
 * deletes and saves; kept blocks and the 16-bit page survive. */
static void wang_tests(const char *scratch,const char *frames,struct viewer_app *app,struct du_ui *ui)
{
    char path[1024];snprintf(path,sizeof(path),"%s/tiffs/wang.tif",scratch);
    assert(!viewer_open(app,path) && app->pages==3 && app->note_count==12);
    static const unsigned kinds[12]={VIEWER_NOTE_LINE,VIEWER_NOTE_FREEHAND,VIEWER_NOTE_RECT,VIEWER_NOTE_FILLED,VIEWER_NOTE_HIGHLIGHT,
        VIEWER_NOTE_TEXT,VIEWER_NOTE_STAMP,VIEWER_NOTE_NOTE,VIEWER_NOTE_FOREIGN,VIEWER_NOTE_RECT,VIEWER_NOTE_POLYGON,VIEWER_NOTE_FOREIGN};
    for(unsigned i=0;i<12;i++)assert(app->notes[i].kind==kinds[i] && app->notes[i].page==(i==11 ? 2u : 0u));
    struct viewer_annotation *n=app->notes;
    assert(n[0].x==10 && n[0].y==10 && n[0].x2==40 && n[0].y2==20 && n[0].width==3 && n[0].color==0x0000ff);
    assert(n[1].points==3 && n[1].point[2]==60 && n[1].point[3]==25 && n[1].width==2);
    assert(n[2].x==5 && n[2].y==40 && n[2].x2==35 && n[2].y2==60 && n[2].color==0xff0000);
    assert(n[3].color==0x000080 && n[4].color==0xffff00 && n[4].x==70 && n[4].x2==100);
    assert(!strcmp(n[5].text,"Typed") && !strcmp(n[6].text,"APPROVED"));
    assert(n[7].long_text && strlen(n[7].long_text)==300 && n[7].color==0xffff80 && !n[7].color2);
    assert(n[8].wang_type==2 && n[9].hidden && n[10].points==3 && n[11].raw_page);
    du_render(ui);at_save(frames,"viewer-wang-marks",ui);
    /* Select Annotations: click the filled rectangle and drag it. */
    assert(viewer_hit_annotation(app,50,45)==3 && viewer_hit_annotation(app,103,33)==-1);
    viewer_event(ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=V_M_SELECT},app);
    pointer(ui,app,DU_POINTER_DOWN,50,45);assert(app->selected==3);
    pointer(ui,app,DU_POINTER_MOVE,53,47);pointer(ui,app,DU_POINTER_UP,55,48);
    struct viewer_annotation *moved=&app->notes[11];
    assert(app->selected==11 && moved->kind==VIEWER_NOTE_FILLED && moved->x==45 && moved->y==43 && moved->x2==65 && moved->y2==53);
    assert(app->edited[0]);du_render(ui);at_save(frames,"viewer-wang-selected",ui);
    /* The Annotation menu, Select Annotations checked, Delete enabled. */
    assert(app->annotation_items[0].flags&DU_ITEM_CHECKED && !(app->annotation_items[9].flags&DU_ITEM_DISABLED));
    du_menu_open(ui,2,0);du_render(ui);at_save(frames,"viewer-annotation-menu",ui);du_menu_close(ui);
    /* Delete the stamp (Del), then draw a freehand line. */
    int stamp=-1;for(unsigned i=0;i<app->note_count;i++)if(app->notes[i].kind==VIEWER_NOTE_STAMP)stamp=(int)i;
    app->selected=stamp;viewer_event(ui,&(struct du_event){.type=DU_EV_KEY,.key=DU_KEY_DELETE},app);
    assert(app->note_count==11 && app->selected==-1);
    viewer_event(ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=V_M_FREEHAND},app);
    pointer(ui,app,DU_POINTER_DOWN,20,30);pointer(ui,app,DU_POINTER_MOVE,30,34);pointer(ui,app,DU_POINTER_MOVE,40,30);pointer(ui,app,DU_POINTER_UP,50,36);
    assert(app->note_count==12 && app->notes[11].kind==VIEWER_NOTE_FREEHAND && app->notes[11].points>=3 && !app->stroke);
    /* The 16-bit page keeps its block; it is not edited. */
    assert(!viewer_page(app,2));
    struct viewer_annotation mark={.kind=VIEWER_NOTE_LINE,.x=0,.y=0,.x2=5,.y2=5,.color=0xff};
    assert(viewer_add_annotation(app,&mark)==-ENOTSUP && viewer_undo_annotation(app)==-ENOENT);
    assert(!viewer_page(app,0));
    snprintf(path,sizeof(path),"%s/tiffs/wang-out.tif",scratch);assert(!viewer_save_document(app,path));
    assert(!viewer_open(app,path) && app->pages==3 && app->note_count==12);
    unsigned freehand=0,foreign=0,hidden=0,raw=0;
    for(unsigned i=0;i<app->note_count;i++) {
        freehand+=app->notes[i].kind==VIEWER_NOTE_FREEHAND;hidden+=app->notes[i].hidden && !app->notes[i].raw_page;raw+=app->notes[i].raw_page;
        if(app->notes[i].kind==VIEWER_NOTE_FOREIGN && !app->notes[i].raw_page)
            for(size_t at=164;at+8<=app->notes[i].wang_size;at++)foreign+=!memcmp(app->notes[i].wang+at,"OiFilNam",8);
        if(app->notes[i].kind==VIEWER_NOTE_NOTE)assert(app->notes[i].long_text && strlen(app->notes[i].long_text)==300);
    }
    assert(freehand==2 && foreign==1 && hidden==1 && raw==1);
    /* Malformed blocks are refused without leaks; truncation never overreads. */
    {
        const uint8_t *blob;size_t size;assert(!viewer_tiff_tag(app->document,app->document_size,0,VIEWER_WANG_TAG,&blob,&size) && size>200);
        struct viewer_annotation *tmp=calloc(256,sizeof(*tmp));unsigned count=0;assert(tmp);
        for(size_t cut=0;cut<size;cut+=7) {
            int e=viewer_wang_read(blob,cut,0,tmp,256,&count);
            if(!e)for(unsigned i=0;i<count;i++)viewer_note_release(&tmp[i]);
        }
        assert(viewer_wang_read(blob,size,0,tmp,3,&count)==-EFBIG && !count);
        uint8_t *bad=malloc(size);memcpy(bad,blob,size);bad[4]=7;assert(viewer_wang_read(bad,size,0,tmp,256,&count)==-EINVAL);
        bad[4]=0;assert(viewer_wang_read(bad,size,0,tmp,256,&count)==-ENOTSUP);free(bad);free(tmp);
    }
    memset(app->edited,0,sizeof(app->edited));
    puts("Wang annotations: PASS load, kinds, select/move/delete, freehand, kept blocks, 16-bit page, round trip");
}
static void imaging_tests(const char *scratch,const char *frames,struct viewer_app *app,struct du_ui *ui)
{
    const char *names[]={"raw","packbits","tiff_lzw","orientation-1","orientation-2","orientation-3","orientation-4","orientation-5","orientation-6","orientation-7","orientation-8","large-lzw","bilevel","palette","fax-group3-pattern","fax-group3-white","fax-group3-black","fax-group4-pattern","fax-group4-white","fax-group4-black","fax-tiff_ccitt-pattern","fax-tiff_ccitt-white","fax-tiff_ccitt-black","fax-mixed","fax-mixed-padded","fax-reverse","fax-strips","fax-makeup"};
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++) {
        char path[1024];snprintf(path,sizeof(path),"%s/tiffs/%s.tif",scratch,names[i]);
        FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long len=ftell(f);assert(len>8 && !fseek(f,0,SEEK_SET));
        uint8_t *data=malloc((size_t)len);assert(data && fread(data,1,(size_t)len,f)==(size_t)len);assert(!fclose(f));
        int pages=viewer_tiff_pages(data,(size_t)len);assert(pages==(i<3 ? 2 : 1));
        for(int page=0;page<pages;page++) {
            struct viewer_image im;int e=viewer_tiff_page(data,(size_t)len,(unsigned)page,&im);
            if(e)fprintf(stderr,"TIFF %s page %d error %d\n",names[i],page,e);
            assert(!e);snprintf(path,sizeof(path),"%s/tiffs/%s-%d.png",scratch,names[i],page);
            assert(!viewer_export(&im,path,VIEWER_PNG,90));viewer_free(&im);
        }
        /* Every truncated directory/header is refused without allocations
         * escaping; no parser follows an IFD cycle indefinitely. */
        for(size_t cut=0;cut<8;cut++)assert(viewer_tiff_pages(data,cut)<0);
        assert(viewer_tiff_page(data,(size_t)len,(unsigned)pages,&(struct viewer_image){0})==-EINVAL);
        free(data);
    }
    /* fx-bc-ax9: tiled, predictor and JPEG variants listed by the fixture. */
    char path[1024];snprintf(path,sizeof(path),"%s/tiffs/variants.lst",scratch);
    FILE *list=fopen(path,"r");assert(list);char variant[128];unsigned variants=0;
    while(fgets(variant,sizeof(variant),list)) {
        variant[strcspn(variant,"\n")]=0;if(!variant[0])continue;
        snprintf(path,sizeof(path),"%s/tiffs/%s.tif",scratch,variant);
        FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long len=ftell(f);assert(len>8 && !fseek(f,0,SEEK_SET));
        uint8_t *data=malloc((size_t)len);assert(data && fread(data,1,(size_t)len,f)==(size_t)len);assert(!fclose(f));
        struct viewer_image im;int e=viewer_tiff_page(data,(size_t)len,0,&im);
        if(e)fprintf(stderr,"TIFF %s error %d\n",variant,e);
        assert(!e);snprintf(path,sizeof(path),"%s/tiffs/%s-0.png",scratch,variant);
        assert(!viewer_export(&im,path,VIEWER_PNG,90));viewer_free(&im);
        /* Truncation anywhere is refused or decodes without overreads. */
        for(long cut=len/2;cut<len;cut+=len/7+1)if(!viewer_tiff_page(data,(size_t)cut,0,&im))viewer_free(&im);
        free(data);variants++;
    }
    assert(!fclose(list) && variants>=3);
    printf("TIFF variants decoded: %u\n",variants);
    snprintf(path,sizeof(path),"%s/tiffs/raw.tif",scratch);
    assert(!viewer_open(app,path) && app->pages==2 && !app->page);
    uint32_t old=app->image.pixels[0];
    struct viewer_annotation mark={.kind=VIEWER_NOTE_LINE,.x=0,.y=0,.x2=10,.y2=0,.color=0xff0000};
    assert(!viewer_add_annotation(app,&mark) && app->image.pixels[0]==0xff0000);
    assert(!viewer_page(app,1) && app->image.width==11 && app->image.pixels[0]==0x1450a0);
    assert(!viewer_page(app,0) && app->image.pixels[0]==0xff0000);
    assert(!viewer_undo_annotation(app) && app->image.pixels[0]==old);
    assert(!viewer_add_annotation(app,&mark));
    viewer_event(ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=V_M_RIGHT},app);
    assert(app->rotation==1 && !viewer_page(app,1) && !viewer_page(app,0) && app->rotation==1);
    assert(!viewer_undo_annotation(app));
    viewer_event(ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=V_M_THUMBS},app);
    du_render(ui);at_save(frames,"viewer-tiff-thumbnails",ui);
    viewer_event(ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=V_M_LINE},app);
    struct du_rect area=viewer_area(app);
    viewer_event(ui,&(struct du_event){.type=DU_EV_POINTER,.id=V_IMAGE,.index=DU_POINTER_DOWN,.key=1,.x=area.x+area.w/2,.y=area.y+area.h/2},app);
    viewer_event(ui,&(struct du_event){.type=DU_EV_POINTER,.id=V_IMAGE,.index=DU_POINTER_UP,.key=1,.x=area.x+area.w/2+4,.y=area.y+area.h/2+4},app);
    assert(app->note_count==1);
    struct viewer_annotation box={.kind=VIEWER_NOTE_RECT,.x=4,.y=4,.x2=90,.y2=35,.color=0xff0000};assert(!viewer_add_annotation(app,&box));
    app->mark_x=10;app->mark_y=12;
    viewer_event(ui,&(struct du_event){.type=DU_EV_DIALOG,.id=V_D_TEXT,.index=0,.text="Reviewed"},app);
    assert(app->note_count==3);du_render(ui);at_save(frames,"viewer-tiff-annotation",ui);
    snprintf(path,sizeof(path),"%s/tiffs/protected.tif",scratch);
    const int faults[]={IO_SYNC,IO_CLOSE,IO_RENAME,IO_PUBLISH};
    for(unsigned i=0;i<sizeof(faults)/sizeof(*faults);i++) {
        write_file(scratch,"tiffs/protected.tif","old document",12);
        io_writes=io_syncs=io_closes=io_renames=io_creates=io_removes=0;io_fault=faults[i];io_active=1;
        int result=viewer_save_document(app,path);io_active=0;io_fault=IO_OK;
        assert(result<0);expect_file(path,(const uint8_t *)"old document",12);
        assert(app->note_count==3 && app->page==0 && app->rotation==1);
    }
    snprintf(path,sizeof(path),"%s/tiffs/annotated.tif",scratch);assert(!viewer_save_document(app,path));
    /* Print an immutable snapshot through the real streaming callback. The
     * foreground document can change or close while the Print box is open. */
    void *snapshot=viewer_print_snapshot(app);assert(snapshot);
    struct cp_page paper={.width=612,.height=792,.left=36,.top=36,.right=36,.bottom=36,.copies=1};
    uint8_t signature=app->document[0];app->document[0]^=1;
    char print_path[1024];snprintf(print_path,sizeof(print_path),"%s/tiffs/printed-all.ps",scratch);
    FILE *printed=fopen(print_path,"w+b");assert(printed && !viewer_print_render(snapshot,printed,CP_POSTSCRIPT,&paper));
    assert(!fseek(printed,0,SEEK_END));long printed_size=ftell(printed);assert(printed_size>0 && !fseek(printed,0,SEEK_SET));
    char *output=calloc((size_t)printed_size+1,1);assert(output && fread(output,1,(size_t)printed_size,printed)==(size_t)printed_size);
    assert(strstr(output,"%%Page: 1 1") && strstr(output,"%%Page: 2 2"));free(output);assert(!fclose(printed));
    paper.first=paper.last=2;snprintf(print_path,sizeof(print_path),"%s/tiffs/printed-range.ps",scratch);
    printed=fopen(print_path,"w+b");assert(printed && !viewer_print_render(snapshot,printed,CP_POSTSCRIPT,&paper));
    assert(!fseek(printed,0,SEEK_END));printed_size=ftell(printed);assert(printed_size>0 && !fseek(printed,0,SEEK_SET));
    output=calloc((size_t)printed_size+1,1);assert(output && fread(output,1,(size_t)printed_size,printed)==(size_t)printed_size);
    assert(!strstr(output,"%%Page: 1 1") && strstr(output,"%%Page: 2 2"));free(output);assert(!fclose(printed));
    printed=tmpfile();assert(printed && !viewer_print_render(snapshot,printed,CP_PCL,&paper));
    assert(ftell(printed)>100 && !fclose(printed));
    printed=tmpfile();assert(printed && viewer_print_render(snapshot,printed,CP_TEXT,&paper)==-1 && errno==EINVAL);
    paper.first=3;paper.last=0;assert(viewer_print_render(snapshot,printed,CP_POSTSCRIPT,&paper)==-1 && errno==EINVAL);
    assert(!fclose(printed));viewer_print_release(snapshot);
    app->document[0]=signature;
    assert(app->page==0 && app->note_count==3 && app->rotation==1);
    assert(!viewer_close(app) && ui->dialog.id==V_D_CHANGES);du_dialog_close(ui);
    memset(app->edited,0,sizeof(app->edited));assert(viewer_close(app));
    unsigned notes=app->note_count;assert(notes==3);
    struct viewer_image original;assert(!viewer_tiff_page(app->document,app->document_size,1,&original));
    /* fx-bc-ax9: TIFF keeps the marks editable (tag 32932) over a clean,
     * turned raster, as Imaging does. */
    struct viewer_annotation before[3];memcpy(before,app->notes,sizeof(before));
    assert(!viewer_open(app,path) && app->pages==2 && app->note_count==3);
    assert(app->notes[0].kind==VIEWER_NOTE_LINE && app->notes[1].kind==VIEWER_NOTE_RECT && app->notes[2].kind==VIEWER_NOTE_TEXT);
    for(unsigned i=0;i<3;i++)assert(!app->notes[i].page && !app->notes[i].rotation && app->notes[i].color==before[i].color && !app->notes[i].hidden);
    assert(app->notes[0].x==before[0].x && app->notes[0].y==before[0].y && app->notes[0].x2==before[0].x2 && app->notes[0].y2==before[0].y2);
    assert(app->notes[1].x==4 && app->notes[1].y==4 && app->notes[1].x2==90 && app->notes[1].y2==35);
    assert(!strcmp(app->notes[2].text,"Reviewed") && app->notes[2].x==10 && app->notes[2].y==12);
    {
        snprintf(path,sizeof(path),"%s/tiffs/raw.tif",scratch);
        FILE *f=fopen(path,"rb");assert(f);uint8_t *raw=malloc(1<<20);size_t n=fread(raw,1,1<<20,f);fclose(f);
        struct viewer_image clean,turned;assert(!viewer_tiff_page(raw,n,0,&turned) && !viewer_rotate(&turned,1));
        assert(!viewer_tiff_page(app->document,app->document_size,0,&clean));
        assert(clean.width==turned.width && clean.height==turned.height && !memcmp(clean.pixels,turned.pixels,(size_t)clean.width*clean.height*4));
        assert(memcmp(app->image.pixels,clean.pixels,(size_t)clean.width*clean.height*4));   /* the view draws the marks */
        viewer_free(&clean);viewer_free(&turned);free(raw);
    }
    assert(!viewer_page(app,1) && original.width==app->image.width && original.height==app->image.height && !memcmp(original.pixels,app->image.pixels,(size_t)original.width*original.height*4));viewer_free(&original);
    wang_tests(scratch,frames,app,ui);
    puts("TIFF imaging: PASS multipage, compression, orientation, annotations, undo, page isolation, toolkit");
}
/* fx-bigfolders round 2: Next and Previous over a folder of 50,000 entries (a camera card: pictures, text notes and
 * folders mixed, listed in shuffled order) given as a stream: every picture is reached, past the 256 names and the
 * 512 listed entries the viewer stopped at, in the viewer's order, with the names in one small block; the folder is
 * listed once for the whole walk, in the synchronous and in the worker's path. */
#define CARD 50000u
static unsigned card_listings, card_reads; static char card_last_read[128];
static unsigned card_shuffled(unsigned k) { return (unsigned)(((uint64_t)k * 7919u + 13u) % CARD); }   /* 7919 is prime to 50,000 */
static void card_name(unsigned i, struct du_file_entry *e)
{
    memset(e, 0, sizeof(*e));
    if (i % 50 == 0) { snprintf(e->name, sizeof(e->name), "Roll %05u", i); e->directory = 1; }
    else if (i % 10 == 3) snprintf(e->name, sizeof(e->name), "note_%05u.txt", i);
    else { snprintf(e->name, sizeof(e->name), i % 4 ? "IMG_%05u.bmp" : "img_%05u.BMP", i); e->size = 94; }
}
static int card_each(void *ctx, const char *path, du_file_emit emit, void *sink)
{
    (void)ctx; if (strcmp(path, "/card")) return -ENOENT;
    card_listings++;
    struct du_file_entry *e = malloc(sizeof(*e)); assert(e);
    int r = 0;
    for (unsigned k = 0; k < CARD && !r; k++) { card_name(card_shuffled(k), e); r = emit(sink, e); }
    free(e); return r;
}
static int card_read(void *ctx, const char *path, uint8_t **data, size_t *size, size_t limit)
{
    (void)ctx; (void)limit;
    if (strncmp(path, "/card/", 6)) return -ENOENT;
    snprintf(card_last_read, sizeof(card_last_read), "%s", path + 6); card_reads++;
    uint8_t bmp[128]; size_t n = make_bmp(bmp);
    *data = malloc(n); assert(*data); memcpy(*data, bmp, n); *size = n; return 0;
}
static void bigfolder_test(void)
{
    static const struct viewer_fs card = { card_read, NULL, NULL, card_each };
    static uint32_t pixels[VIEWER_W * VIEWER_H];
    static struct du_ui ui; static struct viewer_app app;
    du_init(&ui, pixels, VIEWER_W, VIEWER_H);
    viewer_attach(&app, &ui, &card);
    unsigned images = 0; char first[32] = "", last[32] = "";
    for (unsigned i = 0; i < CARD; i++) {
        struct du_file_entry e; card_name(i, &e);
        if (e.directory || !viewer_is_image_name(e.name)) continue;
        if (!images) snprintf(first, sizeof(first), "%s", e.name);
        snprintf(last, sizeof(last), "%s", e.name); images++;   /* the numbers order the names whatever their case */
    }
    assert(images == 44000 && !strcmp(first, "IMG_00001.bmp") && !strcmp(last, "IMG_49999.bmp"));
    assert(!viewer_open(&app, "/card/IMG_00001.bmp") && app.loaded);
    if (app.count != images) { fprintf(stderr, "viewer: %u images of %u\n", app.count, images); exit(1); }
    assert(card_listings == 1 && app.index == 0 && !strcmp(app.names[0], first) && !strcmp(app.names[images - 1], last));
    for (unsigned i = 1; i < app.count; i++) assert(strcasecmp(app.names[i - 1], app.names[i]) < 0);
    assert(app.name_bytes + (size_t)app.count * sizeof(*app.names) < (1u << 20));   /* 14 bytes of name and a pointer per image */
    /* Previous from the first picture is the last one of the folder; Next from there the first again */
    struct du_event previous = {.type = DU_EV_ACTIVATE, .id = V_PREV}, next = {.type = DU_EV_ACTIVATE, .id = V_NEXT};
    viewer_event(&ui, &previous, &app);
    assert(app.loaded && app.index == (int)images - 1 && !strcmp(card_last_read, last) && !strcmp(app.path, "/card/IMG_49999.bmp"));
    du_render(&ui);
    assert(strstr(du_get(&ui, V_STATUS)->text, "44000"));   /* "picture 44000 of 44000" in the status bar's form */
    viewer_event(&ui, &next, &app);
    assert(app.loaded && app.index == 0 && !strcmp(card_last_read, first));
    /* forward past the old limits: picture 300 and picture 600 of the folder */
    for (unsigned i = 0; i < 600; i++) {
        viewer_event(&ui, &next, &app);
        assert(app.loaded && app.index == (int)i + 1 && !strcmp(card_last_read, app.names[i + 1]));
        if (i + 1 == 300) assert(!strcmp(app.names[300], "IMG_00341.bmp"));   /* the 301st picture: 341 entries less 6 folders and 34 notes */
    }
    assert(card_listings == 1 && card_reads == 603);
    /* the worker's path: the same folder is not listed again, and the walk goes on */
    app.asynchronous = 1;
    viewer_event(&ui, &next, &app);
    for (unsigned i = 0; i < 5000 && app.loading; i++) { viewer_poll(&app); if (app.loading) nanosleep(&(struct timespec){.tv_nsec = 1000000}, NULL); }
    assert(!app.loading && app.loaded && app.index == 601 && app.count == images && card_listings == 1 && !strcmp(card_last_read, app.names[601]));
    viewer_event(&ui, &previous, &app);
    for (unsigned i = 0; i < 5000 && app.loading; i++) { viewer_poll(&app); if (app.loading) nanosleep(&(struct timespec){.tv_nsec = 1000000}, NULL); }
    assert(!app.loading && app.index == 600 && card_listings == 1);
    /* the Open dialog lists the folder through the same stream: its first rows at once, the rest in the next turns */
    unsigned before = card_listings;
    viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_OPEN}, &app);
    assert(ui.dialog.kind == DU_DLG_OPEN && card_listings == before + 1 && !strcmp(ui.dialog.folder, "/card"));
    assert(ui.dialog.entry_count >= 2048);
    for (unsigned i = 0; i < 1000 && du_next_deadline(&ui) <= ui.now; i++) du_tick(&ui, ui.now + 1000000);
    assert(ui.dialog.entry_count == CARD && card_listings == before + 1);
    du_dialog_close_all(&ui);
    size_t kept = app.name_bytes + (size_t)images * sizeof(char *);
    viewer_detach(&app);
    assert(!app.names && !app.name_text && !app.count);
    printf("PASS fx-bigfolders viewer: %u pictures of a %u-entry folder, Previous wraps to the last and Next walks past 600, one listing, names %zu KiB\n",
           images, CARD, kept / 1024);
}
int main(int argc, char **argv)
{
    assert(argc >= 5);   /* scratch, PNG wallpaper, render folder, independent export fixture */
    const char *scratch = argv[1], *png = argv[2], *folder = argc > 3 ? argv[3] : NULL;
    struct viewer_image im;
    assert(viewer_is_image_name("a.PNG") && viewer_is_image_name("b.jpeg") && viewer_is_image_name("c.xrgb") && !viewer_is_image_name("d.txt") && !viewer_is_image_name(".png"));
    assert(!viewer_decode(jpeg16x8, sizeof(jpeg16x8), "t.jpg", &im));
    assert(im.width == 16 && im.height == 8 && !strcmp(im.format, "JPEG"));
    uint32_t left = im.pixels[3 * 16 + 2], right = im.pixels[3 * 16 + 13];
    assert(((left >> 16) & 0xff) > 200 && (left & 0xff) < 60);       /* red half */
    assert((right & 0xff) > 200 && ((right >> 16) & 0xff) < 60);     /* blue half */
    viewer_free(&im);
    uint8_t bmp[128]; size_t bn = make_bmp(bmp);
    assert(!viewer_decode(bmp, bn, "t.bmp", &im) && im.width == 4 && im.height == 2 && !strcmp(im.format, "BMP"));
    assert(im.pixels[0] == 0xff0000u && im.pixels[1] == 0x00ff00u && im.pixels[2] == 0x0000ffu && im.pixels[3] == 0xffffffu && im.pixels[4] == 0);
    viewer_free(&im);
    static const uint8_t gif[] = { 'G','I','F','8','9','a',2,0,1,0,0x80,0,0, 0,0,0, 255,255,255,
                                   0x2c,0,0,0,0,2,0,1,0,0, 2,2,0x44,0x01,0, 0x3b };
    assert(!viewer_decode(gif, sizeof(gif), "t.gif", &im) && im.width == 2 && im.height == 1 && !strcmp(im.format, "GIF"));
    viewer_free(&im);
    uint32_t raw[16]; for (int i = 0; i < 16; i++) raw[i] = 0xff000000u | (uint32_t)i;
    assert(!viewer_decode((const uint8_t *)raw, sizeof(raw), "p.xrgb", &im) && im.width == 4 && im.pixels[5] == 5u);
    viewer_free(&im);
    assert(viewer_decode((const uint8_t *)raw, 12, "p.xrgb", &im) == -EINVAL);
    assert(viewer_decode((const uint8_t *)"hello world", 11, "x.png", &im) == -EINVAL);
    assert(viewer_zoom_step(100, 1) == 150 && viewer_zoom_step(100, -1) == 67 && viewer_zoom_step(800, 1) == 800 && viewer_zoom_step(10, -1) == 10);
    struct viewer_image big = { .width = 1000, .height = 500 };
    assert(viewer_fit_percent(&big, 500, 500) == 50 && viewer_fit_percent(&big, 2000, 2000) == 100);

    /* A folder with three images and a text file; HOME for the recent list. */
    write_file(scratch, "a-tiny.bmp", bmp, bn);
    write_file(scratch, "b-photo.jpg", jpeg16x8, sizeof(jpeg16x8));
    write_file(scratch, "notes.txt", "not an image", 12);
    FILE *src = fopen(png, "rb"); assert(src);
    static uint8_t pngdata[4 << 20]; size_t pn = fread(pngdata, 1, sizeof(pngdata), src); fclose(src); assert(pn > 0);
    write_file(scratch, "c-wallpaper.png", pngdata, pn);
    write_file(scratch, "d-broken.png", "broken", 6);
    setenv("HOME", scratch, 1);

    static uint32_t pixels[VIEWER_W * VIEWER_H];
    static struct du_ui ui; static struct viewer_app app;
    du_init(&ui, pixels, VIEWER_W, VIEWER_H);
    viewer_attach(&app, &ui, viewer_native_fs());
    app.printing=host_print;
    struct du_event printing={.type=DU_EV_ACTIVATE,.id=V_M_PRINT};viewer_event(&ui,&printing,&app);assert(!print_requests);
    printing.id=V_M_PAGESETUP;viewer_event(&ui,&printing,&app);assert(setup_requests==1);
    {   /* The tool bar is icon buttons with tooltips, grouped by separators: Open | Prev Next | Out In | Fit Actual. */
        static const int tools[] = { V_OPEN, V_PREV, V_NEXT, V_OUT, V_IN, V_FIT, V_ACTUAL };
        for (unsigned i = 0; i < sizeof(tools) / sizeof(*tools); i++) {
            struct du_widget *w = du_get(&ui, tools[i]);
            assert(w->kind == DU_TOOLBUTTON && w->icon && w->icon_size == 22 && !w->text[0] && w->tip[0]);
            if (i) assert(w->box.x > du_get(&ui, tools[i - 1])->box.x + 27);
        }
        assert(du_get(&ui, V_TSEP1)->box.x < du_get(&ui, V_PREV)->box.x && du_get(&ui, V_TSEP3)->box.x > du_get(&ui, V_OUT)->box.x && du_get(&ui, V_BAND)->kind == DU_TOOLBAR);
    }
    du_render(&ui);
    at_save(folder, "viewer-empty", &ui);
    char path[1024]; snprintf(path, sizeof(path), "%s/c-wallpaper.png", scratch);
    assert(!viewer_open(&app, path));
    assert(app.loaded && app.count == 4 && app.index == 2 && !strcmp(app.image.format, "PNG"));
    at_chord(&ui,DU_KEY_LCTRL,0x19);assert(print_requests==1 && app.loaded);
    struct du_recent recent; assert(!du_recent_load(&recent) && recent.count == 1 && !strcmp(recent.paths[0], path));
    du_render(&ui);
    at_save(folder, "viewer-wallpaper-fit", &ui);
    at_tap(&ui, DU_KEY_PGDN); assert(app.index == 3 && !app.loaded && strstr(app.error, "not a supported image"));
    at_tap(&ui, DU_KEY_PGDN); assert(app.index == 0 && app.loaded && app.image.width == 4);   /* wraps */
    at_click_widget(&ui, V_PREV); assert(app.index == 3);
    at_click_widget(&ui, V_PREV); assert(app.index == 2 && app.loaded);
    at_click_widget(&ui, V_ACTUAL); assert(app.zoom == 100);
    int big_image = app.image.width > viewer_area(&app).w || app.image.height > viewer_area(&app).h;
    if (big_image) { at_tap(&ui, DU_KEY_DOWN); at_tap(&ui, DU_KEY_RIGHT); assert(app.index == 2 && (app.scroll_x > 0 || app.scroll_y > 0)); }
    at_tap(&ui, 0x0d);   /* '=' zooms in */
    assert(app.zoom == 150);
    at_tap(&ui, 0x21);   /* 'f' fits */
    assert(app.zoom == 0);
    snprintf(path, sizeof(path), "%s/b-photo.jpg", scratch);
    assert(!viewer_open(&app, path) && app.index == 1);
    at_click_widget(&ui, V_ACTUAL); at_click_widget(&ui, V_IN); at_click_widget(&ui, V_IN); at_click_widget(&ui, V_IN);
    assert(app.zoom == 300);
    du_render(&ui);
    at_save(folder, "viewer-jpeg-300", &ui);
    assert(!du_recent_load(&recent) && recent.count == 3);
    uint32_t *large = calloc(760 * 520 + 1, 4); assert(large);
    large[760 * 520] = 0xdeadbeef;
    uint32_t *image_pixels = app.image.pixels;
    du_resize(&ui, large, 760, 520);
    assert(app.image.pixels == image_pixels && app.zoom == 300 && app.index == 1);
    assert(du_get(&ui, V_STATUS)->box.y == 500 && du_get(&ui, V_STATUS)->box.h == 20);
    du_render(&ui); assert(large[760 * 520] == 0xdeadbeef);
    du_resize(&ui, pixels, VIEWER_W, VIEWER_H); free(large);
    snprintf(path, sizeof(path), "%s/missing.png", scratch);
    assert(viewer_open(&app, path) == -ENOENT && strstr(app.error, "not found"));
    /* fx-19 WM_DROPFILES: the first dropped picture is shown. */
    {
        char drop[1100]; snprintf(drop,sizeof(drop),"%s/viewer-drop.data",scratch);
        FILE *f=fopen(drop,"wb"); assert(f && fprintf(f,"X\nF%s/c-wallpaper.png\nF%s/b-photo.jpg\n",scratch,scratch)>0 && !fclose(f));
        assert(!du_drop_source(drop));
        struct du_event dropped={.type=DU_EV_DROPFILES,.x=10,.y=10}; viewer_event(&ui,&dropped,&app);
        assert(app.loaded && app.index==2 && !strcmp(app.image.format,"PNG"));
        remove(drop); puts("PASS fx-19 viewer drop: first dropped picture shown");
    }
    app.asynchronous=1; snprintf(path,sizeof(path),"%s/b-photo.jpg",scratch);
    assert(!viewer_open(&app,path)); assert(viewer_open(&app,path)==-EBUSY);
    for(unsigned i=0;i<2000 && app.loading;i++) { viewer_poll(&app); if(app.loading) nanosleep(&(struct timespec){.tv_nsec=1000000},NULL); }
    assert(!app.loading && app.loaded && app.index==1 && !strcmp(app.image.format,"JPEG"));
    du_render(&ui);
    assert(!viewer_open(&app,path)); /* close safely joins an outstanding decode */
    viewer_detach(&app);
    /* G27: rotation of the picture (the view), keys, status, and the menu. */
    {
        snprintf(path, sizeof(path), "%s/a-tiny.bmp", scratch); app.asynchronous = 0;
        assert(!viewer_open(&app, path) && app.loaded && app.rotation == 0 && app.image.width == 4 && app.image.height == 2);
        uint32_t original[8]; memcpy(original, app.image.pixels, sizeof(original));
        /* Clockwise: the top-left pixel goes to the top-right corner; 4 x 2 becomes 2 x 4. */
        assert(!viewer_rotate(&app.image, 1) && app.image.width == 2 && app.image.height == 4);
        assert(app.image.pixels[0 * 2 + 1] == original[0] && app.image.pixels[0 * 2 + 0] == original[4] && app.image.pixels[3 * 2 + 1] == original[3] && app.image.pixels[3 * 2 + 0] == original[7]);
        assert(!viewer_rotate(&app.image, -1) && app.image.width == 4 && memcmp(app.image.pixels, original, sizeof(original)) == 0);
        assert(!viewer_rotate(&app.image, 2) && app.image.pixels[0] == original[7] && app.image.pixels[7] == original[0]);
        assert(!viewer_rotate(&app.image, 2) && !memcmp(app.image.pixels, original, sizeof(original)));
        for (int i = 0; i < 4; i++) assert(!viewer_rotate(&app.image, 1));
        assert(!memcmp(app.image.pixels, original, sizeof(original)) && !viewer_rotate(&app.image, 0) && !viewer_rotate(&app.image, 4) && !viewer_rotate(&app.image, 8));
        assert(!memcmp(app.image.pixels, original, sizeof(original)) && app.image.width == 4);
        struct viewer_image empty = {0}; assert(!viewer_rotate(&empty, 1));
        viewer_open(&app, path);                                                   /* a fresh load of the file as stored */
        at_tap(&ui, 0x13); assert(app.rotation == 1 && app.image.width == 2 && strstr(du_get(&ui, V_STATUS)->text, "rotated right"));
        at_tap(&ui, 0x13); assert(app.rotation == 2 && app.image.width == 4 && strstr(du_get(&ui, V_STATUS)->text, "rotated 180"));
        at_tap(&ui, 0x26); assert(app.rotation == 1);
        at_tap(&ui, 0x26); assert(app.rotation == 0 && app.image.width == 4 && !strstr(du_get(&ui, V_STATUS)->text, "rotated"));
        viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_M_RIGHT}, &app); assert(app.rotation == 1);
        viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_M_TURN}, &app); assert(app.rotation == 3);
        viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_M_LEFT}, &app); assert(app.rotation == 2);
        assert(!(app.view_items[6].flags & DU_ITEM_DISABLED));
        du_render(&ui);
        at_save(folder, "viewer-rotated", &ui);
        char saved[1024];snprintf(saved,sizeof(saved),"%s/rotation.bmp",scratch);
        assert(!viewer_save_bmp(&app.image,saved));
        uint8_t *encoded=NULL;size_t length=0;
        assert(!viewer_native_fs()->read(NULL,saved,&encoded,&length,VIEWER_MAX_FILE));
        struct viewer_image back;assert(!viewer_decode(encoded,length,saved,&back));free(encoded);
        assert(back.width==app.image.width && back.height==app.image.height && !memcmp(back.pixels,app.image.pixels,(size_t)back.width*back.height*4));
        viewer_free(&back);
        assert(viewer_save_bmp(&app.image,"/no-such-g27b-folder/picture.bmp")<0);
        assert(viewer_save_bmp(NULL,saved)==-EINVAL);
        struct viewer_image over_limit={.pixels=raw,.width=8192,.height=2048};
        assert(viewer_save_bmp(&over_limit,saved)==-EFBIG);
        viewer_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=V_M_SAVE_AS},&app);
        assert(du_dialog_id(&ui)==V_D_FORMAT);du_dialog_close(&ui);
        snprintf(path, sizeof(path), "%s/b-photo.jpg", scratch); viewer_open(&app, path); assert(app.rotation == 0);   /* a new picture starts upright */
    }
    /* Set As Wallpaper: the file as stored, for the formats the desktop decodes. */
    {
        app.wallpaper = NULL; du_render(&ui); viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_M_WALL_TILE}, &app); assert(!calls);   /* no hook: nothing happens */
        app.wallpaper = record;
        snprintf(path, sizeof(path), "%s/b-photo.jpg", scratch); viewer_open(&app, path);
        du_render(&ui); assert(!(app.file_items[6].flags & DU_ITEM_DISABLED));
        viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_M_WALL_TILE}, &app);
        assert(calls == 1 && last_mode == 1 && !strcmp(last_path, path) && ui.dialog.kind && strstr(ui.dialog.text, "tiled")); ui.dialog.kind = 0;
        viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_M_WALL_STRETCH}, &app); assert(calls == 2 && last_mode == 2); ui.dialog.kind = 0;
        viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_M_WALL_CENTER}, &app); assert(calls == 3 && last_mode == 0); ui.dialog.kind = 0;
        at_tap(&ui, 0x13);
        viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_M_WALL_CENTER}, &app);
        assert(calls == 4 && strstr(ui.dialog.text, "rotation is not saved")); ui.dialog.kind = 0;   /* the view only: said so */
        assert(acc_wallpaper_supported("x.gif") && !acc_wallpaper_supported("x.xrgb") && acc_wallpaper_supported("x.JPG") && acc_wallpaper_supported("a.bmp") && acc_wallpaper_supported("a.png") && !acc_wallpaper_supported(NULL));
        write_file(scratch, "g.gif", gif, sizeof(gif)); snprintf(path, sizeof(path), "%s/g.gif", scratch); viewer_open(&app, path);
        viewer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = V_M_WALL_TILE}, &app);
        assert(calls == 5 && last_mode == 1 && !strcmp(last_path,path)); ui.dialog.kind = 0;   /* GIF uses the first desktop frame */
        app.wallpaper = NULL;
    }
    /* The settings update keeps every other key, and refuses what the desktop cannot use. */
    {
        char cfg[1100]; snprintf(cfg, sizeof(cfg), "%s/desktop-test.cfg", scratch);
        static const char original_cfg[] = "# kept\ntheme=Ciuki Blue\nwallpaper=none\nwallpaper_mode=center\nclock_24h=1\nfuture_key=stays\n";
        write_file(scratch, "desktop-test.cfg", original_cfg, strlen(original_cfg));
        assert(!acc_wallpaper_write(cfg, "/Documents/Pictures/dog.png", ACC_WALL_TILE));
        FILE *f = fopen(cfg, "rb"); assert(f); char text[16384]; size_t n = fread(text, 1, sizeof(text) - 1, f); text[n] = 0; fclose(f);
        assert(strstr(text, "wallpaper=/Documents/Pictures/dog.png") && strstr(text, "wallpaper_mode=tile") && strstr(text, "theme=Ciuki Blue") && strstr(text, "clock_24h=1") && strstr(text, "future_key=stays"));
        assert(!acc_wallpaper_write(cfg, "/x/y.JPG", ACC_WALL_STRETCH));
        f = fopen(cfg, "rb"); n = fread(text, 1, sizeof(text) - 1, f); text[n] = 0; fclose(f);
        assert(strstr(text, "wallpaper_mode=stretch") && strstr(text, "wallpaper=/x/y.JPG") && !strstr(text, "dog.png"));
        assert(acc_wallpaper_write(cfg, "relative.png", ACC_WALL_TILE) == -ENAMETOOLONG && !acc_wallpaper_write(cfg, "/x/a.gif", ACC_WALL_TILE));
        assert(acc_wallpaper_write(cfg, "/x/a.png", 99) == -EINVAL);
        char longp[300]; memset(longp, 'a', sizeof(longp)); longp[0] = '/'; strcpy(longp + 270, ".png");   /* longer than CFG_PATH_MAX (G20: 256) */
        assert(acc_wallpaper_write(cfg, longp, ACC_WALL_TILE) == -ENAMETOOLONG);
        char missing[1100]; snprintf(missing, sizeof(missing), "%s/new.cfg", scratch);
        assert(!acc_wallpaper_write(missing, "/a/b.bmp", ACC_WALL_CENTER));        /* no settings file yet: defaults, then the wallpaper */
        f = fopen(missing, "rb"); n = fread(text, 1, sizeof(text) - 1, f); text[n] = 0; fclose(f); assert(strstr(text, "wallpaper=/a/b.bmp"));
        snprintf(missing, sizeof(missing), "%s/no-such-folder/x.cfg", scratch); assert(acc_wallpaper_write(missing, "/a/b.bmp", ACC_WALL_CENTER) < 0);
    }
    export_tests(scratch, argv[4], &ui, &app);
    imaging_tests(scratch,folder,&app,&ui);
    memset(app.edited,0,sizeof(app.edited));
    imaging_source_test(&app,jpeg16x8,sizeof(jpeg16x8));
    viewer_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=V_M_SOURCE},&app);
    du_render(&ui);at_save(folder,"viewer-source",&ui);du_dialog_close(&ui);
    viewer_detach(&app); du_dialog_close(&ui);
    bigfolder_test();
    puts("viewer: PASS");
    return 0;
}
