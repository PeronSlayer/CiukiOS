/* fx-areashots: host tests of apps/areatest/shots.c (request/ack protocol, name
 * sanitising, crop, BMP writer, SHOT report lines). Run by
 * tests/host/test_area_selftest.py with ASan/UBSan. SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/model.h"
#include "../../../apps/areatest/shots.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static void test_request(void)
{
    struct at_shot_request r, p;
    char text[AT_SHOT_LINE_MAX];
    memset(&r, 0, sizeof(r));
    r.serial = 41; r.time = 1700000123ull; snprintf(r.run, sizeof(r.run), "0badc0de"); snprintf(r.name, sizeof(r.name), "cp.display-control");
    r.x = 10; r.y = 20; r.w = 480; r.h = 320;
    size_t n = at_shot_request_format(text, sizeof(text), &r);
    CHECK(n && !strcmp(text, "areatest-shot format=1 run=0badc0de serial=41 time=1700000123 name=cp.display-control rect=10,20,480,320\n"));
    CHECK(at_shot_request_parse(&p, text, n) == 0 && p.serial == 41 && p.time == 1700000123ull && !strcmp(p.run, "0badc0de") &&
          !strcmp(p.name, "cp.display-control") && !p.full && p.x == 10 && p.y == 20 && p.w == 480 && p.h == 320);
    /* the whole screen (menus) */
    r.full = 1; snprintf(r.name, sizeof(r.name), "shell.menu-start");
    n = at_shot_request_format(text, sizeof(text), &r);
    CHECK(n && strstr(text, "rect=full\n") && at_shot_request_parse(&p, text, n) == 0 && p.full && !strcmp(p.name, "shell.menu-start"));
    /* a request without a run id */
    r.run[0] = 0; n = at_shot_request_format(text, sizeof(text), &r);
    CHECK(n && strstr(text, "run=-") && at_shot_request_parse(&p, text, n) == 0 && !p.run[0]);
    /* refusals when formatting */
    struct at_shot_request bad = r;
    bad.serial = 0; CHECK(!at_shot_request_format(text, sizeof(text), &bad));
    bad = r; snprintf(bad.name, sizeof(bad.name), "Upper"); CHECK(!at_shot_request_format(text, sizeof(text), &bad));
    bad = r; snprintf(bad.name, sizeof(bad.name), "a/b"); CHECK(!at_shot_request_format(text, sizeof(text), &bad));
    bad = r; snprintf(bad.name, sizeof(bad.name), ".hidden"); CHECK(!at_shot_request_format(text, sizeof(text), &bad));
    bad = r; bad.name[0] = 0; CHECK(!at_shot_request_format(text, sizeof(text), &bad));
    bad = r; bad.full = 0; bad.w = 0; CHECK(!at_shot_request_format(text, sizeof(text), &bad));
    bad = r; bad.full = 0; bad.x = -1; bad.w = 5; bad.h = 5; CHECK(!at_shot_request_format(text, sizeof(text), &bad));
    bad = r; snprintf(bad.run, sizeof(bad.run), "XYZ"); CHECK(!at_shot_request_format(text, sizeof(text), &bad));
    CHECK(!at_shot_request_format(text, 20, &r));              /* does not fit */
    /* refusals when parsing */
    static const char *const refused[] = {
        "areatest-shot format=2 run=- serial=1 time=1 name=a rect=full\n",
        "areatest-shot format=1 run=- serial=0 time=1 name=a rect=full\n",
        "areatest-shot format=1 run=- serial=99999999999 time=1 name=a rect=full\n",
        "areatest-shot format=1 run=- serial=1 time=x name=a rect=full\n",
        "areatest-shot format=1 run=ZZ serial=1 time=1 name=a rect=full\n",
        "areatest-shot format=1 run=- serial=1 time=1 name=../a rect=full\n",
        "areatest-shot format=1 run=- serial=1 time=1 name=a rect=1,2,3\n",
        "areatest-shot format=1 run=- serial=1 time=1 name=a rect=1,2,0,3\n",
        "areatest-shot format=1 run=- serial=1 time=1 name=a rect=-1,2,3,3\n",
        "areatest-shot format=1 run=- serial=1 time=1 name=a rect=1,2,3,4,5\n",
        "areatest-shot format=1 run=- serial=1 time=1 name=a\n",
        "areatest-request format=1 id=0badc0de time=1 only=- standby=0\n",
        "",
    };
    for (unsigned i = 0; i < sizeof(refused) / sizeof(*refused); i++) CHECK(at_shot_request_parse(&p, refused[i], strlen(refused[i])) < 0);
    /* a request without a trailing newline (an unterminated file) still parses */
    const char *bare = "areatest-shot format=1 run=- serial=7 time=5 name=ok rect=full";
    CHECK(at_shot_request_parse(&p, bare, strlen(bare)) == 0 && p.serial == 7);
    /* a line longer than the buffer is refused, not truncated into a valid one */
    char longline[AT_SHOT_LINE_MAX + 40]; memset(longline, 'a', sizeof(longline)); memcpy(longline, "areatest-shot ", 14);
    CHECK(at_shot_request_parse(&p, longline, sizeof(longline)) < 0);
}

static void test_ack_and_handshake(void)
{
    struct at_shot_ack a, q;
    char text[AT_SHOT_LINE_MAX];
    memset(&a, 0, sizeof(a));
    a.serial = 41; a.result = 0; snprintf(a.file, sizeof(a.file), "cp.display-control.bmp"); a.width = 480; a.height = 320;
    size_t n = at_shot_ack_format(text, sizeof(text), &a);
    CHECK(n && !strcmp(text, "areatest-shot-ack format=1 serial=41 result=0 file=cp.display-control.bmp size=480x320\n"));
    CHECK(at_shot_ack_parse(&q, text, n) == 0 && q.serial == 41 && q.result == 0 && !strcmp(q.file, "cp.display-control.bmp") && q.width == 480 && q.height == 320);
    /* a failed capture: result -errno, no file */
    memset(&a, 0, sizeof(a)); a.serial = 42; a.result = -5;
    n = at_shot_ack_format(text, sizeof(text), &a);
    CHECK(n && strstr(text, "result=-5 file=- ") && at_shot_ack_parse(&q, text, n) == 0 && q.serial == 42 && q.result == -5 && !q.file[0]);
    /* fx-testsgreen: the claim the waiter writes before it captures: result -4095, no file */
    memset(&a, 0, sizeof(a)); a.serial = 43; a.result = AT_SHOT_CLAIMED;
    n = at_shot_ack_format(text, sizeof(text), &a);
    CHECK(n && strstr(text, "result=-4095 file=- ") && at_shot_ack_parse(&q, text, n) == 0 && q.serial == 43 && q.result == AT_SHOT_CLAIMED && !q.file[0]);
    CHECK(AT_SHOT_SERVE_MS > AT_SHOT_WAIT_MS);
    /* refusals */
    memset(&a, 0, sizeof(a)); a.serial = 1; CHECK(!at_shot_ack_format(text, sizeof(text), &a));              /* success without a file */
    a.result = 3; CHECK(!at_shot_ack_format(text, sizeof(text), &a));                                       /* positive result */
    a.result = 0; a.serial = 0; snprintf(a.file, sizeof(a.file), "x.bmp"); CHECK(!at_shot_ack_format(text, sizeof(text), &a));
    static const char *const refused[] = {
        "areatest-shot-ack format=1 serial=1 result=0 file=- size=1x1\n",     /* success must name its file */
        "areatest-shot-ack format=1 serial=1 result=1 file=- size=1x1\n",
        "areatest-shot-ack format=1 serial=0 result=0 file=a.bmp size=1x1\n",
        "areatest-shot-ack format=1 serial=1 result=0 file=A.bmp size=1x1\n",
        "areatest-shot-ack format=1 serial=1 result=0 file=a.bmp size=1y1\n",
        "areatest-shot-ack format=0 serial=1 result=0 file=a.bmp size=1x1\n",
        "areatest-shot format=1 serial=1\n",
    };
    for (unsigned i = 0; i < sizeof(refused) / sizeof(*refused); i++) CHECK(at_shot_ack_parse(&q, refused[i], strlen(refused[i])) < 0);

    /* The whole handshake: the driver writes a request, the waiter parses it and answers, the driver accepts only
     * the ack of its serial (a stale ack of an earlier request is not an answer). */
    struct at_shot_request r, seen;
    memset(&r, 0, sizeof(r)); r.serial = 100; r.time = 5000; snprintf(r.name, sizeof(r.name), "shell.menu-start"); r.full = 1;
    char req[AT_SHOT_LINE_MAX];
    size_t rn = at_shot_request_format(req, sizeof(req), &r);
    CHECK(at_shot_request_parse(&seen, req, rn) == 0 && seen.serial == 100);
    struct at_shot_ack stale = {.serial = 99, .result = 0, .width = 1, .height = 1};
    snprintf(stale.file, sizeof(stale.file), "old.bmp");
    n = at_shot_ack_format(text, sizeof(text), &stale);
    CHECK(at_shot_ack_parse(&q, text, n) == 0 && q.serial != r.serial);
    struct at_shot_ack fresh = {.serial = seen.serial, .result = 0, .width = 1024, .height = 768};
    snprintf(fresh.file, sizeof(fresh.file), "%s.bmp", seen.name);
    n = at_shot_ack_format(text, sizeof(text), &fresh);
    CHECK(at_shot_ack_parse(&q, text, n) == 0 && q.serial == r.serial && !strcmp(q.file, "shell.menu-start.bmp"));
}

static void test_fresh(void)
{
    struct at_shot_request r; memset(&r, 0, sizeof(r));
    r.time = 1000;
    CHECK(at_shot_request_fresh(&r, 1000) && at_shot_request_fresh(&r, 1000 + AT_SHOT_MAX_AGE_S));
    CHECK(!at_shot_request_fresh(&r, 1000 + AT_SHOT_MAX_AGE_S + 1));        /* the driver gave up after AT_SHOT_WAIT_MS */
    CHECK(AT_SHOT_MAX_AGE_S * 1000u >= AT_SHOT_WAIT_MS);                      /* a request is served for as long as the driver waits */
    CHECK(at_shot_request_fresh(&r, 950) && !at_shot_request_fresh(&r, 900)); /* the waiter's clock a little behind, but not far */
}

/* fx-areafix2: trial upd12j filed the screen after Add/Remove Programs had
 * closed (and Game Controllers was opening) as cp.programs-control.bmp: the
 * waiter served a request the driver had abandoned. A picture is kept only
 * while shot.req still holds the request the waiter served. */
static void test_current(void)
{
    struct at_shot_request r; memset(&r, 0, sizeof(r));
    r.serial = 7; r.time = 1000; r.full = 1;
    snprintf(r.run, sizeof(r.run), "cdc5a040"); snprintf(r.name, sizeof(r.name), "cp.programs-control");
    char text[AT_SHOT_LINE_MAX];
    size_t n = at_shot_request_format(text, sizeof(text), &r);
    CHECK(n && at_shot_request_current(&r, text, n));                         /* the driver still waits */
    CHECK(!at_shot_request_current(&r, NULL, 0));                             /* withdrawn: shot.req removed */
    struct at_shot_request next = r; next.serial = 8; snprintf(next.name, sizeof(next.name), "cp.joystick-control");
    n = at_shot_request_format(text, sizeof(text), &next);
    CHECK(n && !at_shot_request_current(&r, text, n));                        /* the next check's request */
    struct at_shot_request other = r; snprintf(other.run, sizeof(other.run), "0badf00d");
    n = at_shot_request_format(text, sizeof(text), &other);
    CHECK(n && !at_shot_request_current(&r, text, n));                        /* another run's */
    CHECK(!at_shot_request_current(&r, "garbage", 7));
}

static void test_names(void)
{
    char n[AT_SHOT_NAME_MAX];
    CHECK(at_shot_name(n, sizeof(n), "cp.display", "control") && !strcmp(n, "cp.display-control"));
    CHECK(at_shot_name(n, sizeof(n), "shell.menu", "menu-start-Programs") && !strcmp(n, "shell.menu-menu-start-programs"));
    CHECK(at_shot_name(n, sizeof(n), "acc.paint", "Paint Shop/Pro") && !strcmp(n, "acc.paint-paint-shop-pro"));
    CHECK(at_shot_name(n, sizeof(n), "a", "..\\..\\evil") && !strcmp(n, "a-..-..-evil") && strchr(n, '/') == NULL && strchr(n, '\\') == NULL);
    CHECK(at_shot_name(n, sizeof(n), "x", "  Date & Time  ") && !strcmp(n, "x-date-time"));
    CHECK(at_shot_name(n, sizeof(n), "x", "Café Ünï") && !strcmp(n, "x-caf-n"));
    CHECK(at_shot_name(n, sizeof(n), "x", NULL) && !strcmp(n, "x"));
    CHECK(at_shot_name(n, sizeof(n), "", "only") && !strcmp(n, "only"));
    CHECK(at_shot_name(n, sizeof(n), "---", "...") == 0 && !n[0]);
    CHECK(at_shot_name(n, sizeof(n), ".x", "y") && n[0] != '.');
    char big[300]; memset(big, 'a', sizeof(big) - 1); big[sizeof(big) - 1] = 0;
    size_t len = at_shot_name(n, sizeof(n), big, big);
    CHECK(len == AT_SHOT_NAME_MAX - 1 && strlen(n) == len);
    char small[6];
    CHECK(at_shot_name(small, sizeof(small), "abcdefgh", "x") == 5 && !strcmp(small, "abcde"));
    /* every produced name is a valid request name */
    struct at_shot_request r; memset(&r, 0, sizeof(r)); r.serial = 1; r.full = 1;
    snprintf(r.name, sizeof(r.name), "%s", n);
    char text[AT_SHOT_LINE_MAX];
    CHECK(at_shot_name(r.name, sizeof(r.name), "cp.mouse", "Fürst & Co/Ltd") && at_shot_request_format(text, sizeof(text), &r));
    char label[40];
    CHECK(at_shot_program_label(label, sizeof(label), "/System/AreaTest/AREADOS.COM") && !strcmp(label, "AREADOS"));
    CHECK(at_shot_program_label(label, sizeof(label), "/System/Win32/Fixtures/ddraw-exercise.exe") && !strcmp(label, "ddraw-exercise"));
    CHECK(at_shot_program_label(label, sizeof(label), "files") && !strcmp(label, "files"));
    CHECK(at_shot_program_label(label, sizeof(label), "C:\\WINDOWS\\NOTEPAD.EXE") && !strcmp(label, "NOTEPAD"));
    CHECK(at_shot_program_label(label, sizeof(label), NULL) == 0 && !label[0]);
}

static void test_crop(void)
{
    struct at_shot_request r; struct at_shot_rect c;
    memset(&r, 0, sizeof(r)); r.full = 1;
    CHECK(at_shot_crop(&r, 1024, 768, &c) == 0 && c.x == 0 && c.y == 0 && c.w == 1024 && c.h == 768);
    r.full = 0; r.x = 100; r.y = 50; r.w = 300; r.h = 200;
    CHECK(at_shot_crop(&r, 1024, 768, &c) == 0 && c.x == 100 && c.y == 50 && c.w == 300 && c.h == 200);
    r.x = -20; r.y = -10; r.w = 100; r.h = 100;                              /* a shadow past the left/top edge */
    CHECK(at_shot_crop(&r, 1024, 768, &c) == 0 && c.x == 0 && c.y == 0 && c.w == 80 && c.h == 90);
    r.x = 1000; r.y = 700; r.w = 100; r.h = 100;                             /* past the right/bottom edge */
    CHECK(at_shot_crop(&r, 1024, 768, &c) == 0 && c.x == 1000 && c.y == 700 && c.w == 24 && c.h == 68);
    r.x = 1024; r.y = 0; r.w = 10; r.h = 10; CHECK(at_shot_crop(&r, 1024, 768, &c) < 0);   /* entirely off screen */
    r.x = -50; r.y = 0; r.w = 50; r.h = 10; CHECK(at_shot_crop(&r, 1024, 768, &c) < 0);
    r.x = 0; r.y = 0; r.w = 0; r.h = 10; CHECK(at_shot_crop(&r, 1024, 768, &c) == 0 && c.w == 1024);   /* an empty rect is the screen */
    r.x = 2000000000; r.y = 0; r.w = 2000000000; r.h = 5; CHECK(at_shot_crop(&r, 1024, 768, &c) < 0);   /* no overflow */
    CHECK(at_shot_crop(&r, 0, 768, &c) < 0);
}

struct sink { uint8_t data[512]; size_t used; int fail_after; unsigned calls; };
static int sink_write(void *context, const void *data, size_t n)
{
    struct sink *s = context;
    if (s->fail_after >= 0 && (int)s->calls++ >= s->fail_after) return -1;
    if (s->used + n > sizeof(s->data)) return -1;
    memcpy(s->data + s->used, data, n); s->used += n;
    return 0;
}
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static void test_bmp(void)
{
    /* a 4x3 XRGB8888 panel: pixel (x,y) = blue 10x+y, green 20+x, red 40+y, unused 0xee; pitch 20 (padding after each row) */
    uint8_t panel[20 * 3];
    memset(panel, 0x77, sizeof(panel));
    for (unsigned y = 0; y < 3; y++) for (unsigned x = 0; x < 4; x++) {
        uint8_t *p = panel + y * 20 + x * 4;
        p[0] = (uint8_t)(10 * x + y); p[1] = (uint8_t)(20 + x); p[2] = (uint8_t)(40 + y); p[3] = 0xee;
    }
    uint8_t scratch[16];
    struct sink s = {.fail_after = -1};
    struct at_shot_rect all = {0, 0, 4, 3};
    CHECK(at_bmp_row_bytes(4) == 12 && at_bmp_row_bytes(1) == 4 && at_bmp_row_bytes(2) == 8 && at_bmp_row_bytes(3) == 12 && at_bmp_size(&all) == 54 + 12 * 3);
    CHECK(at_bmp_write(panel, 20, &all, scratch, sizeof(scratch), sink_write, &s) == 0 && s.used == 54 + 36);
    CHECK(s.data[0] == 'B' && s.data[1] == 'M' && le32(s.data + 2) == 90 && le32(s.data + 10) == 54 && le32(s.data + 14) == 40);
    CHECK(le32(s.data + 18) == 4 && le32(s.data + 22) == 3 && s.data[26] == 1 && s.data[28] == 24 && le32(s.data + 30) == 0 && le32(s.data + 34) == 36);
    /* bottom-up: the first stored row is panel row 2; each pixel is blue, green, red */
    CHECK(s.data[54] == 10 * 0 + 2 && s.data[55] == 20 && s.data[56] == 42);
    CHECK(s.data[54 + 3] == 10 + 2 && s.data[54 + 4] == 21 && s.data[54 + 5] == 42);
    CHECK(s.data[54 + 12] == 0 + 1 && s.data[54 + 24] == 0 + 0 && s.data[54 + 26] == 40);
    /* a crop 2x2 at (1,1): rows of 6 bytes padded to 8 with zeros */
    memset(&s, 0, sizeof(s)); s.fail_after = -1;
    struct at_shot_rect part = {1, 1, 2, 2};
    memset(scratch, 0xff, sizeof(scratch));
    CHECK(at_bmp_write(panel, 20, &part, scratch, sizeof(scratch), sink_write, &s) == 0 && s.used == 54 + 16 && le32(s.data + 2) == 70 && le32(s.data + 18) == 2 && le32(s.data + 22) == 2);
    CHECK(s.data[54] == 10 + 2 && s.data[55] == 21 && s.data[56] == 42 && s.data[54 + 3] == 20 + 2 && s.data[54 + 6] == 0 && s.data[54 + 7] == 0);   /* row y=2, x=1..2 */
    CHECK(s.data[54 + 8] == 10 + 1 && s.data[54 + 8 + 2] == 41 && s.data[54 + 14] == 0 && s.data[54 + 15] == 0);                                      /* row y=1 */
    /* the unused byte of a pixel never reaches the file */
    for (size_t i = 54; i < s.used; i++) CHECK(s.data[i] != 0xee);
    /* failures: a short scratch, a pitch too small for the rectangle, an empty rect, a failing sink at every call */
    memset(&s, 0, sizeof(s)); s.fail_after = -1;
    CHECK(at_bmp_write(panel, 20, &all, scratch, 8, sink_write, &s) < 0);
    CHECK(at_bmp_write(panel, 12, &all, scratch, sizeof(scratch), sink_write, &s) < 0);
    struct at_shot_rect none = {0, 0, 0, 3};
    CHECK(at_bmp_write(panel, 20, &none, scratch, sizeof(scratch), sink_write, &s) < 0);
    CHECK(at_bmp_write(NULL, 20, &all, scratch, sizeof(scratch), sink_write, &s) < 0);
    for (int stop = 0; stop < 4; stop++) {
        memset(&s, 0, sizeof(s)); s.fail_after = stop;
        CHECK(at_bmp_write(panel, 20, &all, scratch, sizeof(scratch), sink_write, &s) < 0);
    }
}

static void test_report_lines(void)
{
    char out[256];
    CHECK(at_report_shot(out, sizeof(out), "cp.display", "cp.display-control.bmp") && !strcmp(out, "SHOT cp.display cp.display-control.bmp\n"));
    CHECK(!at_report_shot(out, sizeof(out), "", "a.bmp") && !at_report_shot(out, sizeof(out), "a", "") && !at_report_shot(out, sizeof(out), "a b", "x.bmp"));
    CHECK(!at_report_shot(out, sizeof(out), "a", "../x.bmp") && !at_report_shot(out, 10, "cp.display", "cp.display-control.bmp"));
    const char *log =
        "CiukiOS area self-test format=1 run=0badc0de request=1234abcd build=- started=1\n"
        "CHECK PASS cp.display kind=program area=2 ms=5 pid=3 rows=CP-5 shots=1\n"
        "SHOT cp.display cp.display-control.bmp\n"
        "SHOT shell.menu shell.menu-menu-start.bmp\n"
        "SHOT bad name x.bmp\n"
        "SHOTS not a line\n"
        "SHOT ../up evil.bmp\n"
        "SHOT shell.menu shell.menu-menu-start-programs.bmp trailing\n"
        "SHOT shell.menu shell.menu-menu-start-settings.bmp\n"
        "RUNNING acc.paint\n";
    unsigned count = 0;
    size_t n = at_report_shot_lines(out, sizeof(out), log, strlen(log), &count);
    CHECK(count == 3 && n == strlen(out));
    CHECK(!strcmp(out, "SHOT cp.display cp.display-control.bmp\nSHOT shell.menu shell.menu-menu-start.bmp\nSHOT shell.menu shell.menu-menu-start-settings.bmp\n"));
    char tiny[50];
    n = at_report_shot_lines(tiny, sizeof(tiny), log, strlen(log), &count);
    CHECK(count == 1 && n < sizeof(tiny));                                     /* stops when a line does not fit */
    CHECK(at_report_shot_lines(out, sizeof(out), "", 0, &count) == 0 && count == 0);
}

static const char manifest_text[] =
    "format 1\narea 1 shell \"S\"\n"
    "check shell.menu kind=menu area=1 rows=A-1\n"
    "check cp.mouse kind=program area=1 program=control arg=--panel=mouse rows=A-1\n"
    "row A-1 area=1\n";
/* The driver's report keeps its SHOT lines and the shot figures: the model's loader reads the CHECK lines it
 * knows and ignores SHOT lines, the figures survive a load and a rewrite, and the SHOT lines carry over. */
static void test_report_round_trip(void)
{
    static struct at_manifest written, again;
    char error[96], run[16]; int complete = 1;
    CHECK(at_manifest_parse(&written, manifest_text, strlen(manifest_text), error, sizeof(error)) == 0);
    struct at_check *menu = &written.checks[0], *mouse = &written.checks[1];
    menu->status = AT_PASS; menu->ms = 900; at_figure_u(menu->figures, sizeof(menu->figures), "menus", 9);
    at_figure_u(menu->figures, sizeof(menu->figures), "shots", 9); at_figure_u(menu->figures, sizeof(menu->figures), "shot_ms", 4500);
    mouse->status = AT_PASS; mouse->ms = 700; at_figure(mouse->figures, sizeof(mouse->figures), "shot", "none");
    char report[4096]; size_t n = at_report_header(report, sizeof(report), "0badc0de", "1234abcd", "b1", 1);
    n += at_report_check(report + n, sizeof(report) - n, menu);
    n += at_report_check(report + n, sizeof(report) - n, mouse);
    n += at_report_shot(report + n, sizeof(report) - n, "shell.menu", "shell.menu-menu-start.bmp");
    n += at_report_shot(report + n, sizeof(report) - n, "shell.menu", "shell.menu-menu-start-programs.bmp");
    n += (size_t)snprintf(report + n, sizeof(report) - n, "RUNNING cp.display\n");
    CHECK(at_manifest_parse(&again, manifest_text, strlen(manifest_text), error, sizeof(error)) == 0);
    CHECK(at_report_load(&again, report, n, run, sizeof(run), &complete) == 2 && !complete);   /* two CHECK lines; SHOT lines are not checks */
    CHECK(strstr(again.checks[0].figures, "shots=9") && strstr(again.checks[0].figures, "shot_ms=4500"));
    CHECK(strstr(again.checks[1].figures, "shot=none") && again.checks[1].ms == 700);
    char lines[512]; unsigned count = 0;
    size_t k = at_report_shot_lines(lines, sizeof(lines), report, n, &count);
    CHECK(count == 2 && k && strstr(lines, "shell.menu-menu-start-programs.bmp"));
    /* the rewritten report (ciuki-areatest report) carries the lines over and still loads */
    char final[4096]; size_t f = at_report_header(final, sizeof(final), run, "1234abcd", "b1", 1);
    f += at_report_check(final + f, sizeof(final) - f, &again.checks[0]);
    memcpy(final + f, lines, k); f += k;
    f += at_report_summary(final + f, sizeof(final) - f, &again, 1);
    unsigned kept = 0; char again_lines[512];
    CHECK(at_report_shot_lines(again_lines, sizeof(again_lines), final, f, &kept) == k && kept == 2 && !strcmp(lines, again_lines));
    CHECK(at_report_load(&again, final, f, run, sizeof(run), &complete) == 1 && complete);
}

/* fx-t23verify: the desktop after a game against the desktop before it (games.q3.timedemo's desktop_garbage). */
#define SW 64u
#define SH 96u
static uint8_t desk_a[SW * SH * 4], desk_b[SW * SH * 4];
static void desk_paint(uint8_t *panel, unsigned seed)
{
    for (unsigned y = 0; y < SH; y++) for (unsigned x = 0; x < SW; x++) {
        uint8_t *p = panel + (y * SW + x) * 4;
        int bar = y < 24 || y >= SH - 24;   /* the top bar and the bottom window list */
        p[0] = bar ? 0xc0 : (uint8_t)(0x30 + seed); p[1] = bar ? 0xc0 : 0x60; p[2] = bar ? 0xc0 : (uint8_t)(x ^ y); p[3] = 0;
    }
}
struct big_sink { uint8_t data[54 + SH * (SW * 3 + 4)]; size_t used; };
static int big_write(void *context, const void *data, size_t n)
{
    struct big_sink *s = context;
    if (s->used + n > sizeof(s->data)) return -1;
    memcpy(s->data + s->used, data, n); s->used += n;
    return 0;
}
static int desk_compare(const uint8_t *a, const uint8_t *b, uint32_t w, uint32_t h, struct at_screen_cmp *c)
{
    static struct big_sink sa, sb;
    static uint8_t scratch[SW * 3 + 4];
    struct at_shot_rect r = {0, 0, w, h};
    sa.used = sb.used = 0;
    if (at_bmp_write(a, SW * 4, &r, scratch, sizeof(scratch), big_write, &sa) || at_bmp_write(b, SW * 4, &r, scratch, sizeof(scratch), big_write, &sb)) return -9;
    uint32_t wa, ha, wb, hb;
    if (at_bmp_read_header(sa.data, sa.used, &wa, &ha) || at_bmp_read_header(sb.data, sb.used, &wb, &hb)) return -8;
    if (wa != wb || ha != hb) return -7;
    at_screen_cmp_begin(c, wa, ha);
    size_t row = at_bmp_row_bytes(wa);
    for (uint32_t y = 0; y < ha; y++) at_screen_cmp_row(c, y, sa.data + 54 + y * row, sb.data + 54 + y * row);
    return at_screen_cmp_verdict(c);
}
static void test_screen_compare(void)
{
    struct at_screen_cmp c;
    desk_paint(desk_a, 0); desk_paint(desk_b, 0);
    CHECK(desk_compare(desk_a, desk_b, SW, SH, &c) == 0 && c.rows_same == SH && c.top_same == 24 && c.bottom_same == 24 && c.band == 24);
    /* the clock and the driver's status line: a few pixels of some rows */
    for (unsigned y = 30; y < 40; y++) for (unsigned x = 0; x < 5; x++) desk_b[(y * SW + x) * 4] ^= 0xff;
    for (unsigned x = 58; x < 62; x++) desk_b[((SH - 5) * SW + x) * 4] ^= 0xff;
    CHECK(desk_compare(desk_a, desk_b, SW, SH, &c) == 0 && c.rows_same == SH);
    /* a window the size of a quarter of the rows changed: still back */
    desk_paint(desk_b, 0);
    for (unsigned y = 40; y < 52; y++) for (unsigned x = 0; x < SW; x++) desk_b[(y * SW + x) * 4 + 1] = 0x11;
    CHECK(desk_compare(desk_a, desk_b, SW, SH, &c) == 0 && c.rows_same == SH - 12);
    /* garbage: the stale game frame over everything */
    desk_paint(desk_b, 0);
    for (unsigned k = 0; k < SW * SH; k++) desk_b[k * 4 + 2] = (uint8_t)(k * 7);
    CHECK(desk_compare(desk_a, desk_b, SW, SH, &c) == -1 && c.rows_same < SH / 2);
    /* the background back but the bottom window list missing */
    desk_paint(desk_b, 0);
    for (unsigned y = SH - 24; y < SH; y++) for (unsigned x = 0; x < SW; x++) desk_b[(y * SW + x) * 4] = 0;
    CHECK(desk_compare(desk_a, desk_b, SW, SH, &c) == -1 && c.bottom_same == 0 && c.top_same == 24 && c.rows_same == SH - 24);
    /* the top bar missing */
    desk_paint(desk_b, 0);
    for (unsigned y = 0; y < 3; y++) for (unsigned x = 0; x < SW; x++) desk_b[(y * SW + x) * 4] = 0;
    CHECK(desk_compare(desk_a, desk_b, SW, SH, &c) == -1 && c.top_same == 21);
    /* another mode: the sizes differ */
    desk_paint(desk_b, 0);
    static struct big_sink sa;
    static uint8_t scratch[SW * 3 + 4];
    struct at_shot_rect r = {0, 0, SW, SH / 2};
    sa.used = 0;
    CHECK(at_bmp_write(desk_b, SW * 4, &r, scratch, sizeof(scratch), big_write, &sa) == 0);
    uint32_t w = 0, h = 0;
    CHECK(at_bmp_read_header(sa.data, sa.used, &w, &h) == 0 && w == SW && h == SH / 2);
    /* only this writer's format is read; an incomplete comparison is no verdict */
    uint8_t header[54]; memcpy(header, sa.data, 54);
    header[28] = 32; CHECK(at_bmp_read_header(header, 54, &w, &h) == -1);
    memcpy(header, sa.data, 54); header[30] = 1; CHECK(at_bmp_read_header(header, 54, &w, &h) == -1);
    memcpy(header, sa.data, 54); header[0] = 'X'; CHECK(at_bmp_read_header(header, 54, &w, &h) == -1);
    CHECK(at_bmp_read_header(sa.data, 53, &w, &h) == -1);
    at_screen_cmp_begin(&c, SW, SH); CHECK(at_screen_cmp_verdict(&c) == -1);
    at_screen_cmp_row(&c, SH, desk_a, desk_a); CHECK(c.rows == 0);   /* a row outside the picture is ignored */
}

int main(void)
{
    test_report_round_trip();
    test_request();
    test_ack_and_handshake();
    test_fresh();
    test_current();
    test_names();
    test_crop();
    test_bmp();
    test_report_lines();
    test_screen_compare();
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("PASS areatest shots\n");
    return 0;
}
