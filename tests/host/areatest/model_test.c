/* fx-area-selftest: host tests of apps/areatest/model.c (manifest, rows,
 * report round trip, request gate, log slices, T-boot merge).
 * Run by tests/host/test_area_selftest.py with ASan/UBSan.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/model.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static struct at_manifest m;
static const char manifest[] =
    "# comment\n"
    "format 1\n"
    "area 0 core \"Core\"\n"
    "area 1 shell \"Desktop and shell\"\n"
    "area 5 graphics \"3D\"\n"
    "check shell.menu kind=menu area=1 bound=20000 rows=SM-1,SM-2\n"
    "check shell.files kind=program area=1 program=files arg=\"find:/Documents now\" rows=FM-1\n"
    "check gfx.ddraw kind=win32 area=5 bound=60000 program=/System/Win32/Fixtures/ddraw-exercise.exe "
    "expect=\"[display] present_lease=grant pid=%PID% *result=0 \" reject=\"[win32] exit pid=%PID% *reason=crash\" rows=W32-4,SM-1\n"
    "check kernel.display_info kind=kernel area=5 bound=1000 kernel=display.info rows=DS-11\n"
    "row SM-1 area=1\n"
    "row SM-2 area=1\n"
    "row FM-1 area=1\n"
    "row W32-4 area=5\n"
    "row DS-11 area=5\n"
    "row BT-15 area=0 gap=missing_feature\n";

static void test_parse(void)
{
    char error[128];
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    CHECK(m.check_count == 4 && m.row_count == 6 && m.area_count == 6);
    CHECK(!strcmp(m.area_name[1], "Desktop and shell"));
    int f = at_manifest_check_index(&m, "shell.files");
    CHECK(f == 1 && !strcmp(m.checks[f].arg, "find:/Documents now") && m.checks[f].bound_ms == 10000);
    int d = at_manifest_check_index(&m, "gfx.ddraw");
    CHECK(d == 2 && m.checks[d].kind == AT_KIND_WIN32 && m.checks[d].row_count == 2);
    CHECK(!strcmp(m.checks[d].expect[0], "[display] present_lease=grant pid=%PID% *result=0 "));
    CHECK(!strcmp(m.rows[5].gap, "missing_feature"));
    /* refusals with a line number */
    static const char *const bad[] = {
        "check x kind=menu area=1\n",                               /* no format first */
        "format 2\n",
        "format 1\narea 1 shell \"S\"\ncheck x kind=nope area=1\n",
        "format 1\narea 1 shell \"S\"\ncheck x kind=program area=1\n",   /* program= missing */
        "format 1\narea 1 shell \"S\"\ncheck x kind=menu area=1 rows=ZZ-9\n", /* unknown row */
        "format 1\narea 1 shell \"S\"\nrow A-1 area=1\nrow A-1 area=1\n",
        "format 1\narea 1 shell \"S\"\ncheck x kind=win32 area=1 program=rel.exe\n",
        "format 1\narea 1 shell \"S\"\ncheck x kind=menu area=1 bound=5\n",
        "format 1\narea 1 shell \"S\"\nrow A-1 area=3\n",               /* undeclared area */
        "format 1\narea 1 shell \"S\"\ncheck X! kind=menu area=1\n",
        "format 1\narea 1 shell \"S\"\ncheck x kind=input area=1 arg=347+18\n",        /* input needs program= */
        "format 1\narea 1 shell \"S\"\ncheck x kind=input area=1 program=files\n",     /* and arg= */
        "format 1\narea 1 shell \"S\"\ncheck x kind=files area=1 program=files\n",           /* files needs arg= */
        "format 1\narea 1 shell \"S\"\ncheck x kind=files area=1 program=files arg=/WINDOWS/\n",   /* and a child */
        "format 1\narea 1 shell \"S\"\ncheck x kind=files area=1 program=files arg=/SYSTEM\n",     /* and a parent */
        "format 1\narea 1 shell \"S\"\ncheck x kind=files area=1 program=files arg=/WINDOWS/SYS-TEM\n", /* letters and digits */
        "format 1\narea 1 shell \"S\"\ncheck x kind=files area=1 program=control arg=/WINDOWS/SYSTEM\n", /* Files only */
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        static struct at_manifest scratch;
        error[0] = 0;
        CHECK(at_manifest_parse(&scratch, bad[i], strlen(bad[i]), error, sizeof(error)) == -1);
        CHECK(!strncmp(error, "line ", 5));
    }
}

static void test_rows_and_report(void)
{
    char error[128];
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    at_rows_aggregate(&m);
    for (unsigned i = 0; i < m.row_count; i++) CHECK(m.rows[i].status == AT_UNCHECKED);
    m.checks[0].status = AT_PASS;
    m.checks[1].status = AT_SKIP; at_set_reason(&m.checks[1], "no window");
    at_figure_u(m.checks[0].figures, sizeof(m.checks[0].figures), "entries", 42);
    at_figure(m.checks[0].figures, sizeof(m.checks[0].figures), "duplicates", "a b");
    m.checks[2].status = AT_FAIL; at_set_reason(&m.checks[2], "log_expect_missing"); m.checks[2].pid = 37;
    m.checks[3].status = AT_KERNEL;
    at_rows_aggregate(&m);
    CHECK(m.rows[at_manifest_row_index(&m, "SM-1")].status == AT_FAIL);      /* one FAIL wins */
    CHECK(m.rows[at_manifest_row_index(&m, "SM-2")].status == AT_PASS);
    CHECK(m.rows[at_manifest_row_index(&m, "FM-1")].status == AT_SKIP);
    CHECK(m.rows[at_manifest_row_index(&m, "DS-11")].status == AT_KERNEL);
    CHECK(m.rows[at_manifest_row_index(&m, "BT-15")].status == AT_UNCHECKED);
    char text[4096]; size_t n = 0;
    n += at_report_header(text + n, sizeof(text) - n, "0badc0de", "1234abcd", "93d4ce76", 1700000000ull);
    for (unsigned i = 0; i < m.check_count; i++) n += at_report_check(text + n, sizeof(text) - n, &m.checks[i]);
    for (unsigned i = 0; i < m.row_count; i++) n += at_report_row(text + n, sizeof(text) - n, &m, i);
    n += at_report_summary(text + n, sizeof(text) - n, &m, 4321);
    CHECK(strstr(text, "CHECK PASS shell.menu kind=menu area=1 ms=0 pid=0 rows=SM-1,SM-2 entries=42 duplicates=a_b\n"));
    CHECK(strstr(text, "CHECK SKIP shell.files kind=program area=1 ms=0 pid=0 rows=FM-1 reason=no_window\n"));
    CHECK(strstr(text, "ROW UNCHECKED BT-15 area=0 checks=- gap=missing_feature\n"));
    CHECK(strstr(text, "ROW FAIL SM-1 area=1 checks=shell.menu,gfx.ddraw\n"));
    CHECK(strstr(text, "SUMMARY checks=4 passed=1 failed=1 skipped=1 unchecked=0 kernel=1 rows=6 rows_pass=1 rows_fail=2 rows_skip=1 rows_unchecked=1 rows_kernel=1 ms=4321\n"));
    /* round trip into a fresh manifest */
    static struct at_manifest back;
    CHECK(at_manifest_parse(&back, manifest, strlen(manifest), error, sizeof(error)) == 0);
    char run[16]; int complete = 0;
    CHECK(at_report_load(&back, text, n, run, sizeof(run), &complete) == 4);
    CHECK(complete && !strcmp(run, "0badc0de"));
    CHECK(back.checks[2].status == AT_FAIL && back.checks[2].pid == 37 && !strcmp(back.checks[2].reason, "log_expect_missing"));
    CHECK(!strcmp(back.checks[0].figures, "entries=42 duplicates=a_b"));
    CHECK(at_report_load(&back, "garbage\n", 8, run, sizeof(run), &complete) == -1);
}

static void test_deadline(void)
{
    struct at_check c; memset(&c, 0, sizeof(c)); c.bound_ms = 1000;
    at_check_finish(&c, AT_PASS, 999); CHECK(c.status == AT_PASS);
    at_check_finish(&c, AT_PASS, 1001);
    CHECK(c.status == AT_FAIL && strstr(c.figures, "deadline_exceeded=1 limit_ms=1000") && !strcmp(c.reason, "deadline_exceeded"));
    memset(&c, 0, sizeof(c));
    at_check_finish(&c, AT_SKIP, 0); CHECK(!strcmp(c.reason, "unspecified"));
}

static void test_request(void)
{
    struct at_request r = {.time = 1000}, p;
    strcpy(r.id, "00c0ffee"); strcpy(r.only, "cp.,gfx."); r.standby = 1;
    char text[256]; size_t n = at_request_format(text, sizeof(text), &r);
    CHECK(n && !strcmp(text, "areatest-request format=1 id=00c0ffee time=1000 only=cp.,gfx. standby=1\n"));
    CHECK(at_request_parse(&p, text, n) == 0 && !strcmp(p.id, "00c0ffee") && p.time == 1000 && p.standby && !strcmp(p.only, "cp.,gfx."));
    CHECK(at_request_fresh(&p, 1000) && at_request_fresh(&p, 1000 + AT_REQUEST_MAX_AGE_S) && !at_request_fresh(&p, 1001 + AT_REQUEST_MAX_AGE_S));
    CHECK(at_request_fresh(&p, 941) && !at_request_fresh(&p, 939));   /* at most 60 s in the future */
    static const char *const bad[] = {
        "areatest-request format=2 id=00c0ffee time=1\n", "areatest-request format=1 id=XYZ time=1\n",
        "areatest-request format=1 id=00c0ffee time=x\n", "areatest-request format=1 id=00c0ffee time=1 only=a/b\n",
        "areatest-request format=1 id=00c0ffee time=1 standby=2\n", "something else\n"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) CHECK(at_request_parse(&p, bad[i], strlen(bad[i])) == -1);
    const char *trial_on = "trial=1\r\n ssh=1 \n", *trial_off = "trial=1\nssh=0\n";
    CHECK(at_trial_ssh_enabled(trial_on, strlen(trial_on)) && !at_trial_ssh_enabled(trial_off, strlen(trial_off)));
    {   /* atfix: the argv handover round trip and its refusals */
        struct at_request p = {.id = "00c0ffee", .time = 1000, .only = "cp.,gfx.", .standby = 1};
        char words[AT_REQUEST_ARGC][AT_TEXT_MAX + 16]; char *argv[8] = {"areatest"}; struct at_request back; char *rest[8]; int rc = 0;
        CHECK(at_request_args(&p, &words[0][0], sizeof(words[0]), AT_REQUEST_ARGC) == AT_REQUEST_ARGC);
        for (unsigned i = 0; i < AT_REQUEST_ARGC; i++) argv[1 + i] = words[i];
        argv[5] = "--channel-fd=3";
        CHECK(at_request_from_args(&back, 6, argv, rest, &rc) == 0 && !strcmp(back.id, p.id) && back.time == p.time && back.standby == p.standby && !strcmp(back.only, p.only));
        CHECK(rc == 2 && !strcmp(rest[0], "areatest") && !strcmp(rest[1], "--channel-fd=3"));
        char *no_time[] = {"areatest", "--request=00c0ffee"};
        CHECK(at_request_from_args(&back, 2, no_time, rest, &rc) == -1);
        char *bad_id[] = {"areatest", "--request=ZZ", "--time=5"};
        CHECK(at_request_from_args(&back, 3, bad_id, rest, &rc) == -1);
        char *bad_only[] = {"areatest", "--request=00c0ffee", "--time=5", "--only=A B"};
        CHECK(at_request_from_args(&back, 4, bad_only, rest, &rc) == -1);
        char *twice[] = {"areatest", "--request=00c0ffee", "--request=00c0ffef", "--time=5"};
        CHECK(at_request_from_args(&back, 4, twice, rest, &rc) == -1);
        CHECK(at_request_args(&p, &words[0][0], 8, AT_REQUEST_ARGC) == -1);
    }
    struct at_request got;
    CHECK(at_request_should_launch(trial_on, strlen(trial_on), text, n, 1010, "", &got) && !strcmp(got.id, "00c0ffee"));
    CHECK(!at_request_should_launch(trial_on, strlen(trial_on), text, n, 1010, "00c0ffee", &got));   /* already honoured */
    CHECK(!at_request_should_launch(trial_off, strlen(trial_off), text, n, 1010, "", &got));        /* SSH not enabled */
    CHECK(!at_request_should_launch(trial_on, strlen(trial_on), text, n, 5000, "", &got));          /* stale */
    CHECK(!at_request_should_launch(NULL, 0, text, n, 1010, "", &got));                              /* no trial.cfg */
}

static void feed(struct at_slice *s, const char *line) { at_slice_line(s, &m, line, strlen(line)); }
static void test_slice(void)
{
    char error[128];
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    CHECK(at_match("a*c", "xxabbbcxx", 9, 0) && !at_match("a*d", "abc", 3, 0));
    CHECK(at_match("pid=%PID% ", "x pid=37 y", 10, 37) && !at_match("pid=%PID% ", "x pid=371 y", 11, 37));
    CHECK(!at_match("pid=%PID%", "pid=37", 6, 0));
    /* filesperf4: number bounds ({<=N} {>=N} {<N} {>N}) on a decimal run. */
    CHECK(at_match("us={<=100000}", "x us=99999 y", 12, 0) && at_match("us={<=100000}", "us=100000", 9, 0) && !at_match("us={<=100000}", "us=100001", 9, 0));
    CHECK(at_match("us={>100000}", "us=100001", 9, 0) && !at_match("us={>100000}", "us=100000", 9, 0) && !at_match("us={>100000}", "us=7", 4, 0));
    CHECK(at_match("rows={>=1}", "rows=1 z", 8, 0) && !at_match("rows={>=1}", "rows=0", 6, 0) && at_match("n={<5}", "n=4", 3, 0) && !at_match("n={<5}", "n=5", 3, 0));
    CHECK(!at_match("us={<=9}", "us=", 3, 0) && !at_match("us={<=9}", "us=x", 4, 0));                       /* a number is required */
    CHECK(!at_match("us={>1}", "us=99999999999999999999", 23, 0));                                        /* too long to compare */
    CHECK(at_match("a={>5} b={<=3}", "a=10 b=3", 8, 0) && !at_match("a={>5} b={<=3}", "a=10 b=4", 8, 0));
    CHECK(at_match("{x}", "q{x}", 4, 0) && at_match("{<=}", "{<=}", 4, 0));                               /* not a bound: literal braces */
    CHECK(at_match("[files] folder pid=%PID% rows=* cached=1 loading_shown=* click_to_rows_us={>16700}",
                   "[user 9] [files] folder pid=9 rows=1103 cached=1 loading_shown=0 click_to_rows_us=20000", 87, 9)
          && !at_match("[files] folder pid=%PID% rows=* cached=1 loading_shown=* click_to_rows_us={>16700}",
                       "[user 9] [files] folder pid=9 rows=1103 cached=1 loading_shown=0 click_to_rows_us=3100", 86, 9));
    int d = at_manifest_check_index(&m, "gfx.ddraw");
    m.checks[d].status = AT_PASS;
    struct at_slice s;
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[display] present_lease=grant pid=37 token=1 generation=1 scale=1 result=0 stage=done");   /* outside: ignored */
    feed(&s, "[user 12] [areatest] begin gfx.ddraw run=0badc0de");
    feed(&s, "[user 12] [areatest] pid gfx.ddraw 37");
    feed(&s, "[display] present_lease=grant pid=37 token=4 generation=2 scale=1 result=0 stage=done mode=273");
    feed(&s, "[user 12] [areatest] end gfx.ddraw run=0badc0de");
    feed(&s, "[win32] exit pid=37 code=00000001 reason=crash peak_commit=0");   /* after the end mark: ignored */
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[d].status == AT_PASS && strstr(m.checks[d].figures, "log=ok"));
    /* a crash inside the slice, and a missing grant */
    m.checks[d].status = AT_PASS; m.checks[d].figures[0] = 0; m.checks[d].reason[0] = 0;
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 12] [areatest] begin gfx.ddraw run=0badc0de");
    feed(&s, "[user 12] [areatest] pid gfx.ddraw 37");
    feed(&s, "[win32] exit pid=37 code=c0000005 reason=crash peak_commit=1");
    feed(&s, "[user 12] [areatest] end gfx.ddraw run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 2 && m.checks[d].status == AT_FAIL && !strcmp(m.checks[d].reason, "log_reject_seen"));
    /* marks of another run do not count */
    m.checks[d].status = AT_PASS; m.checks[d].figures[0] = 0; m.checks[d].reason[0] = 0;
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 12] [areatest] begin gfx.ddraw run=11111111");
    feed(&s, "[user 12] [areatest] end gfx.ddraw run=11111111");
    CHECK(at_slice_apply(&s, &m) == 1 && m.checks[d].status == AT_FAIL && !strcmp(m.checks[d].reason, "log_marks_missing"));
}

/* fx-deskopen: the window figures and verdicts of every window-opening check, from the desktop's
 * first-show and animate records inside its slice (the first-show line precedes the driver's pid mark). */
static void test_windows(void)
{
    char error[128];
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    int f = at_manifest_check_index(&m, "shell.files");
    struct at_slice s;
    /* A good open: shown at the end of its zoom, no partial frame, 59 fps, frames under 20 ms. */
    m.checks[f].status = AT_PASS;
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 12] [areatest] begin shell.files run=0badc0de");
    feed(&s, "[user 48] [desktop] first-show pid=26 window=3 zoom=1 zoom_to_show_ms=8 partial_frames=0 placeholder=0 click_to_show_ms=731");
    feed(&s, "[user 48] [desktop] first-show pid=99 window=4 zoom=0 zoom_to_show_ms=0 partial_frames=3 placeholder=0 click_to_show_ms=10");   /* another program */
    feed(&s, "[user 12] [areatest] pid shell.files 26");
    feed(&s, "[console] [desktop] animate kind=open frames=13 ms=217 fps=59 frame_max_us=12192 composite_us=1 present_us=1 scene_px=1 "
             "engine_ops=1 replay_kib=1 held=1 commit_us=12192 over_window=0");
    feed(&s, "[user 12] [areatest] end shell.files run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[f].status == AT_PASS);
    CHECK(strstr(m.checks[f].figures, "show_ms=731") && strstr(m.checks[f].figures, "partial=0") && strstr(m.checks[f].figures, "zoom=1") &&
          strstr(m.checks[f].figures, "zoom_to_show_ms=8") && strstr(m.checks[f].figures, "anim=1") && strstr(m.checks[f].figures, "anim_fps=59") &&
          strstr(m.checks[f].figures, "anim_frame_max_us=12192"));
    /* Each failure: a partial frame, a zoom over the window, a slow animation, a long frame. */
    static const struct { const char *show, *anim, *reason; } bad[] = {
        {"partial_frames=2 placeholder=0", "fps=60 frame_max_us=9000 held=1 commit_us=1 over_window=0", "partial_frame"},
        {"partial_frames=0 placeholder=0", "fps=60 frame_max_us=9000 held=0 commit_us=0 over_window=1", "zoom_over_window"},
        {"partial_frames=0 placeholder=0", "fps=34 frame_max_us=9000 held=1 commit_us=1 over_window=0", "anim_fps_low"},
        {"partial_frames=0 placeholder=0", "fps=60 frame_max_us=46000 held=1 commit_us=1 over_window=0", "anim_frame_slow"},
    };
    for (unsigned k = 0; k < sizeof(bad) / sizeof(bad[0]); k++) {
        char line[300];
        m.checks[f].status = AT_PASS; m.checks[f].figures[0] = 0; m.checks[f].reason[0] = 0;
        at_slice_begin(&s, "0badc0de");
        feed(&s, "[user 12] [areatest] begin shell.files run=0badc0de");
        snprintf(line, sizeof(line), "[user 48] [desktop] first-show pid=26 window=3 zoom=1 zoom_to_show_ms=0 %s click_to_show_ms=300", bad[k].show);
        feed(&s, line);
        feed(&s, "[user 12] [areatest] pid shell.files 26");
        snprintf(line, sizeof(line), "[console] [desktop] animate kind=open frames=13 ms=217 %s", bad[k].anim);
        feed(&s, line);
        feed(&s, "[user 12] [areatest] end shell.files run=0badc0de");
        CHECK(at_slice_apply(&s, &m) == 1 && m.checks[f].status == AT_FAIL && !strcmp(m.checks[f].reason, bad[k].reason));
    }
    /* A placeholder (the program drew nothing for 3 s) is a complete frame, not a partial one; a close's
     * slow frame still counts (every window animation of the slice). */
    m.checks[f].status = AT_PASS; m.checks[f].figures[0] = 0; m.checks[f].reason[0] = 0;
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 12] [areatest] begin shell.files run=0badc0de");
    feed(&s, "[user 48] [desktop] first-show pid=26 window=3 zoom=0 zoom_to_show_ms=0 partial_frames=40 placeholder=1 click_to_show_ms=3500");
    feed(&s, "[user 12] [areatest] pid shell.files 26");
    feed(&s, "[user 12] [areatest] end shell.files run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[f].status == AT_PASS && strstr(m.checks[f].figures, "placeholder=1"));
    /* A check that opens no window (menu) gets no window figures. */
    int menu = at_manifest_check_index(&m, "shell.menu");
    m.checks[menu].status = AT_PASS; m.checks[menu].figures[0] = 0;
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 12] [areatest] begin shell.menu run=0badc0de");
    feed(&s, "[console] [desktop] animate kind=open frames=3 ms=217 fps=10 frame_max_us=90000 held=1 commit_us=1 over_window=0");
    feed(&s, "[user 12] [areatest] end shell.menu run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[menu].status == AT_PASS && !strstr(m.checks[menu].figures, "anim"));
}

static void test_kernel(void)
{
    char error[128];
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    const char *log = "CiukiOS self-test format=1 run=4c1d9a07 build=93d4ce76 os=1.0.1_alpha\n"
                      "SKIP display.info ms=0 reason=no_framebuffer\n"
                      "Self-test complete: 0 passed, 0 failed, 1 skipped\n"
                      "Details:\nPASS display.info ignored\n";
    CHECK(at_kernel_apply(&m, log, strlen(log)) == 1);
    int k = at_manifest_check_index(&m, "kernel.display_info");
    CHECK(m.checks[k].status == AT_SKIP && !strcmp(m.checks[k].reason, "no_framebuffer"));
}

static void test_filter(void)
{
    char error[128];
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    at_manifest_filter(&m, "gfx.,shell.menu");
    CHECK(m.checks[0].status == AT_PENDING && m.checks[2].status == AT_PENDING);
    CHECK(m.checks[1].status == AT_SKIP && !strcmp(m.checks[1].reason, "filtered"));
    CHECK(m.checks[3].status == AT_PENDING);   /* kernel checks are never filtered */
    CHECK(at_fnv1a("a", 1, AT_FNV_SEED) == 0xe40c292cu);
}

int main(void)
{
    test_parse();
    test_rows_and_report();
    test_deadline();
    test_request();
    test_slice();
    test_windows();
    test_kernel();
    test_filter();
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("PASS areatest model\n");
    return 0;
}
