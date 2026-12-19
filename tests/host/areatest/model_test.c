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

/* fx-sshchk item 6: a request runs exactly once, one run at a time, cancel. */
static void test_run_record(void)
{
    const char *trial = "ssh=1\n";
    struct at_request q1 = {.id = "635b6e89", .time = 1000}, q2 = {.id = "bfa280ed", .time = 1100}, out;
    char r1[256], r2[256], text[AT_LINE_MAX];
    size_t n1 = at_request_format(r1, sizeof(r1), &q1), n2 = at_request_format(r2, sizeof(r2), &q2);
    struct at_run run, back;
    memset(&run, 0, sizeof(run));
    /* no record: the fresh request launches */
    CHECK(at_watch_decide(&run, 0, trial, strlen(trial), r1, n1, NULL, 1010, &out) == AT_WATCH_LAUNCH && !strcmp(out.id, q1.id));
    CHECK(at_watch_decide(&run, 0, "ssh=0\n", 6, r1, n1, NULL, 1010, &out) == AT_WATCH_IDLE);
    CHECK(at_watch_decide(&run, 0, trial, strlen(trial), r1, n1, NULL, 1000 + AT_REQUEST_MAX_AGE_S + 1, &out) == AT_WATCH_IDLE);
    /* A request admitted before a long game remains pending, cancellable
     * and subject to the same once-only record after the freshness window. */
    struct at_request pending=q1;
    CHECK(at_watch_decide_pending(&pending,&run,0,trial,strlen(trial),r1,n1,NULL,9000,&out)==AT_WATCH_LAUNCH);
    CHECK(at_watch_decide_pending(&pending,&run,0,trial,strlen(trial),r1,n1,q1.id,9000,&out)==AT_WATCH_CANCEL);
    CHECK(at_watch_decide_pending(&pending,&run,0,"ssh=0\n",6,r1,n1,NULL,9000,&out)==AT_WATCH_IDLE);
    CHECK(at_watch_decide_pending(&pending,&run,0,trial,strlen(trial),r2,n2,NULL,9000,&out)==AT_WATCH_IDLE && !pending.id[0]);
    CHECK(at_watch_decide_pending(&pending,&run,0,trial,strlen(trial),r1,n1,NULL,9000,&out)==AT_WATCH_IDLE);
    pending=q1;
    run.state=AT_RUN_CANCELLED; strcpy(run.id,q1.id);
    CHECK(at_watch_decide_pending(&pending,&run,0,trial,strlen(trial),r1,n1,NULL,9000,&out)==AT_WATCH_IDLE);
    memset(&run,0,sizeof(run));
    puts("PASS fx-fglock pending area request survives a long game, cancellation and once-only rules; stale replacements stay stale");
    /* the desktop records it (durably) before the launch */
    strcpy(run.id, q1.id); run.state = AT_RUN_RUNNING; run.pid = 77; run.started = run.changed = 1010;
    size_t n = at_run_format(text, sizeof(text), &run);
    CHECK(n && !strcmp(text, "areatest-run format=1 id=635b6e89 state=running pid=77 started=1010 changed=1010 refused=- refused_time=0\n"));
    CHECK(at_run_parse(&back, text, n) == 0 && !strcmp(back.id, q1.id) && back.state == AT_RUN_RUNNING && back.pid == 77 && !back.refused[0]);
    /* restart within the freshness window (boot 53 re-ran 635b6e89 of boot 52):
     * the new desktop adopts the record as interrupted and the id stays consumed */
    CHECK(at_run_adopt(&back, 1200) == 1 && back.state == AT_RUN_INTERRUPTED && back.changed == 1200);
    CHECK(at_run_adopt(&back, 1300) == 0);
    CHECK(at_watch_decide(&back, 0, trial, strlen(trial), r1, n1, NULL, 1210, &out) == AT_WATCH_IDLE);
    for (unsigned st = AT_RUN_RUNNING; st < AT_RUN_STATES; st++) {   /* any recorded state consumes the id */
        back.state = st;
        CHECK(at_run_consumed(&back, q1.id) && at_watch_decide(&back, 0, trial, strlen(trial), r1, n1, NULL, 1210, &out) == AT_WATCH_IDLE);
    }
    /* concurrent request: refused while the run is running, then consumed as refused */
    run.state = AT_RUN_RUNNING;
    CHECK(at_watch_decide(&run, 1, trial, strlen(trial), r2, n2, NULL, 1110, &out) == AT_WATCH_REFUSE && !strcmp(out.id, q2.id));
    strcpy(run.refused, q2.id); run.refused_time = 1110;
    n = at_run_format(text, sizeof(text), &run);
    CHECK(at_run_parse(&back, text, n) == 0 && !strcmp(back.refused, q2.id) && back.refused_time == 1110);
    CHECK(at_watch_decide(&back, 1, trial, strlen(trial), r2, n2, NULL, 1112, &out) == AT_WATCH_IDLE);
    CHECK(at_watch_decide(&back, 0, trial, strlen(trial), r2, n2, NULL, 1300, &out) == AT_WATCH_IDLE);   /* not even after the run ended */
    /* a record whose driver is gone does not block a new request */
    memset(&run, 0, sizeof(run)); strcpy(run.id, q1.id); run.state = AT_RUN_ENDED;
    CHECK(at_watch_decide(&run, 0, trial, strlen(trial), r2, n2, NULL, 1110, &out) == AT_WATCH_LAUNCH);
    /* cancel: a pending request is consumed as cancelled, never launched */
    CHECK(at_cancel_format(text, sizeof(text), q2.id, 1105) && !strcmp(text, "areatest-cancel format=1 id=bfa280ed time=1105\n"));
    char cid[16];
    CHECK(at_cancel_parse(text, strlen(text), cid) == 0 && !strcmp(cid, q2.id));
    CHECK(at_watch_decide(&run, 0, trial, strlen(trial), r2, n2, cid, 1110, &out) == AT_WATCH_CANCEL);
    CHECK(at_watch_decide(&run, 1, trial, strlen(trial), r2, n2, cid, 1110, &out) == AT_WATCH_CANCEL);
    CHECK(!at_cancel_format(text, sizeof(text), "nothex!!", 1) && at_cancel_parse("areatest-cancel format=1 id=XYZ\n", 31, cid) == -1);
    /* invalid records are no record */
    static const char *const bad[] = {"areatest-run format=2 id=635b6e89 state=running pid=1 started=1 changed=1\n",
        "areatest-run format=1 id=635b6e89 state=walking pid=1 started=1 changed=1\n",
        "areatest-run format=1 id=- state=running pid=1 started=1 changed=1\n",
        "areatest-run format=1 id=635b6e89 state=running pid=x started=1 changed=1\n",
        "areatest-run format=1 id=635b6e89 state=running pid=1 started=1 changed=1 refused=zz\n", "garbage\n"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) CHECK(at_run_parse(&back, bad[i], strlen(bad[i])) == -1 && back.state == AT_RUN_NONE);
    const char *none = "areatest-run format=1 id=- state=none pid=0 started=0 changed=0 refused=- refused_time=0\n";
    CHECK(at_run_parse(&back, none, strlen(none)) == 0 && !at_run_consumed(&back, q1.id));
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

/* fx-animfluid: an animate record that names its planned duration is held to one frame a refresh. */
static void test_animation_duration(void)
{
    char error[128];
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    int f = at_manifest_check_index(&m, "shell.files");
    struct at_slice s;
    static const struct { const char *tail; int status; const char *reason, *figure, *cap; } rows[] = {
        /* 200 ms: 11 frames or more; 120 ms: 6 or more. */
        {"frames=12 ms=200 fps=60 frame_max_us=16700 held=1 over_window=0 duration_ms=200 sprite_px_max=90000 cap=1000", AT_PASS, "", "anim_frames=12", "anim_cap=1000"},
        {"frames=11 ms=200 fps=55 frame_max_us=16700 held=1 over_window=0 duration_ms=200 sprite_px_max=90000 cap=640", AT_PASS, "", "anim_frames=11", "anim_cap=640"},
        {"frames=10 ms=200 fps=50 frame_max_us=16700 held=1 over_window=0 duration_ms=200 sprite_px_max=90000 cap=1000", AT_FAIL, "anim_frames_low", "anim_frames=10", "anim_cap=1000"},
        {"frames=6 ms=120 fps=50 frame_max_us=16700 held=1 over_window=0 duration_ms=120 sprite_px_max=40000 cap=1000", AT_PASS, "", "anim_frames=6", "anim_cap=1000"},
        {"frames=5 ms=120 fps=50 frame_max_us=16700 held=1 over_window=0 duration_ms=120 sprite_px_max=40000 cap=1000", AT_FAIL, "anim_frames_low", "anim_frames=5", "anim_cap=1000"},
        {"frames=1 ms=48 fps=50 frame_max_us=16700 held=1 over_window=0 duration_ms=200 sprite_px_max=1 cap=500", AT_FAIL, "anim_frames_low", "anim_frames=1", "anim_cap=500"},
        /* The existing verdicts keep their precedence. */
        {"frames=3 ms=200 fps=20 frame_max_us=16700 held=1 over_window=0 duration_ms=200 sprite_px_max=1 cap=1000", AT_FAIL, "anim_fps_low", "anim_frames=3", "anim_cap=1000"},
        {"frames=3 ms=200 fps=60 frame_max_us=48000 held=1 over_window=0 duration_ms=200 sprite_px_max=1 cap=1000", AT_FAIL, "anim_frame_slow", "anim_frames=3", "anim_cap=1000"},
        /* fx-animfluid round 2: cap=0, a change without a moving image (its hold alone): only its frame time counts. */
        {"frames=6 ms=200 fps=27 frame_max_us=19000 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=0", AT_PASS, "", NULL, "anim_cap=1"},
        {"frames=6 ms=200 fps=27 frame_max_us=36000 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=0", AT_FAIL, "anim_frame_slow", NULL, "anim_cap=1"},
        /* An older record without the fields: no frame check, cap 1000, no anim_frames figure. */
        {"frames=1 ms=48 fps=60 frame_max_us=9000 held=1 over_window=0", AT_PASS, "", NULL, "anim_cap=1000"},
        /* fx-animfluid round 4: image=0 is a change without a moving image (the record
         * prints its cap of 0 as 1000): only its frame time counts... */
        {"frames=6 ms=200 fps=27 frame_max_us=19000 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=1000 held_frames=0 image=0 ring_px_max=0 ring_rows=0", AT_PASS, "", NULL, "anim_cap=1"},
        /* ...unless its box kept off-screen rows for the image (a ring hold): the window was not carried. */
        {"frames=6 ms=200 fps=27 frame_max_us=12000 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=1000 held_frames=0 image=0 ring_px_max=0 ring_rows=509", AT_FAIL, "anim_ring_no_image", NULL, "anim_cap=1"},
        /* A ring hold that carried the window (the T23 model's 800x600 close): passes, with its engine-copied pixels. */
        {"frames=17 ms=268 fps=63 frame_max_us=13472 held=1 over_window=0 duration_ms=200 sprite_px_max=150000 cap=559 held_frames=3 image=1 ring_px_max=262164 ring_rows=509", AT_PASS, "", "anim_ring_px=262164", "anim_cap=559"},
        {"frames=17 ms=268 fps=63 frame_max_us=27212 held=1 over_window=0 duration_ms=200 sprite_px_max=150000 cap=559 held_frames=3 image=1 ring_px_max=262164 ring_rows=509", AT_FAIL, "anim_frame_slow", "anim_ring_px=262164", "anim_cap=559"},
        /* fx-anim3d: a maximised close the 3D engine carried (the T23 model's row): judged as
         * every window animation, with the 3D figures... */
        {"frames=29 ms=474 fps=61 frame_max_us=15654 held=1 over_window=0 duration_ms=200 sprite_px_max=150984 cap=1000 held_frames=4 image=1 ring_px_max=0 ring_rows=0 path=3d tex_upload_us=124831 gpu_frames=6 gpu_us_max=14370 gpu_px_max=704900 gpu=on", AT_PASS, "", "anim_gpu_us=14370", "anim_cap=1000"},
        {"frames=29 ms=474 fps=61 frame_max_us=21000 held=1 over_window=0 duration_ms=200 sprite_px_max=150984 cap=1000 held_frames=4 image=1 ring_px_max=0 ring_rows=0 path=3d tex_upload_us=124831 gpu_frames=6 gpu_us_max=19000 gpu_px_max=704900 gpu=on", AT_FAIL, "anim_frame_slow", "anim_gpu=1", "anim_cap=1000"},
        /* ...a maximised close left without its image although the 3D path should have
         * carried it (its first frame too slow on this machine, a fault, the textures late)... */
        {"frames=9 ms=213 fps=42 frame_max_us=13482 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=1000 held_frames=0 image=0 ring_px_max=0 ring_rows=0 path=cpu tex_upload_us=0 gpu_frames=0 gpu_us_max=0 gpu_px_max=0 gpu=slow", AT_FAIL, "anim_3d_no_image", NULL, "anim_cap=1"},
        {"frames=9 ms=213 fps=42 frame_max_us=13482 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=1000 held_frames=0 image=0 ring_px_max=0 ring_rows=0 path=cpu tex_upload_us=0 gpu_frames=0 gpu_us_max=0 gpu_px_max=0 gpu=disabled", AT_FAIL, "anim_3d_no_image", NULL, "anim_cap=1"},
        {"frames=9 ms=213 fps=42 frame_max_us=13482 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=1000 held_frames=0 image=0 ring_px_max=0 ring_rows=0 path=cpu tex_upload_us=0 gpu_frames=0 gpu_us_max=0 gpu_px_max=0 gpu=uncalibrated gpu_rate_ps=0", AT_FAIL, "anim_3d_no_image", NULL, "anim_cap=1"},
        /* fx-anim3d round 2: the click-to-first-move figure of a 3D-carried close, and an
         * 800x600 close round 4 carried because the 3D motion would have started later
         * (gpu=start): its record has round 4's image, no failure. */
        {"frames=22 ms=385 fps=57 frame_max_us=16021 held=1 over_window=0 duration_ms=200 sprite_px_max=150984 cap=1000 held_frames=0 image=1 ring_px_max=0 ring_rows=0 path=3d tex_upload_us=78541 gpu_frames=6 gpu_us_max=14370 gpu_px_max=704900 gpu=on gpu_rate_ps=20237 start_us=240451 gpu_start_us=153253", AT_PASS, "", "anim_start_us=240451", "anim_cap=1000"},
        {"frames=18 ms=282 fps=62 frame_max_us=13634 held=1 over_window=0 duration_ms=200 sprite_px_max=150000 cap=350 held_frames=3 image=1 ring_px_max=262164 ring_rows=512 path=blit tex_upload_us=0 gpu_frames=0 gpu_us_max=0 gpu_px_max=0 gpu=start gpu_rate_ps=20237 start_us=4820 gpu_start_us=124183", AT_PASS, "", "anim_start_us=4820", "anim_cap=350"},
        /* ...and a maximised close the 3D path refused because this machine's strips would not be in
         * within 300 ms (no write-combined alias: gpu=load) is a window the 3D path should have carried. */
        {"frames=9 ms=213 fps=42 frame_max_us=16320 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=1000 held_frames=0 image=0 ring_px_max=0 ring_rows=512 path=blit tex_upload_us=0 gpu_frames=0 gpu_us_max=0 gpu_px_max=0 gpu=load gpu_rate_ps=20237 start_us=0 gpu_start_us=366000", AT_FAIL, "anim_ring_no_image", NULL, "anim_cap=1"},
        {"frames=9 ms=213 fps=42 frame_max_us=16320 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=1000 held_frames=0 image=0 ring_px_max=0 ring_rows=0 path=cpu tex_upload_us=0 gpu_frames=0 gpu_us_max=0 gpu_px_max=0 gpu=load gpu_rate_ps=20237 start_us=0 gpu_start_us=366000", AT_FAIL, "anim_3d_no_image", NULL, "anim_cap=1"},
        /* ...but not when the adapter's 3D was not the desktop's to use (a game has it, not qualified). */
        {"frames=9 ms=213 fps=42 frame_max_us=13482 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=1000 held_frames=0 image=0 ring_px_max=0 ring_rows=0 path=cpu tex_upload_us=0 gpu_frames=0 gpu_us_max=0 gpu_px_max=0 gpu=busy", AT_PASS, "", NULL, "anim_cap=1"},
        {"frames=9 ms=213 fps=42 frame_max_us=13482 held=1 over_window=0 duration_ms=200 sprite_px_max=0 cap=1000 held_frames=0 image=0 ring_px_max=0 ring_rows=0 path=cpu tex_upload_us=0 gpu_frames=0 gpu_us_max=0 gpu_px_max=0 gpu=refused", AT_PASS, "", NULL, "anim_cap=1"},
    };
    for (unsigned k = 0; k < sizeof(rows) / sizeof(rows[0]); k++) {
        char line[700];
        m.checks[f].status = AT_PASS; m.checks[f].figures[0] = 0; m.checks[f].reason[0] = 0;
        at_slice_begin(&s, "0badc0de");
        feed(&s, "[user 12] [areatest] begin shell.files run=0badc0de");
        feed(&s, "[user 48] [desktop] first-show pid=26 window=3 zoom=1 zoom_to_show_ms=0 partial_frames=0 placeholder=0 click_to_show_ms=300");
        feed(&s, "[user 12] [areatest] pid shell.files 26");
        snprintf(line, sizeof(line), "[console] [desktop] animate kind=open %s", rows[k].tail);
        feed(&s, line);
        feed(&s, "[user 12] [areatest] end shell.files run=0badc0de");
        (void)at_slice_apply(&s, &m);
        CHECK(m.checks[f].status == (unsigned)rows[k].status && !strcmp(m.checks[f].reason, rows[k].reason));
        CHECK(strstr(m.checks[f].figures, rows[k].cap) != NULL);
        CHECK(rows[k].figure ? strstr(m.checks[f].figures, rows[k].figure) != NULL : !strstr(m.checks[f].figures, "anim_frames="));
        if (!(m.checks[f].status == (unsigned)rows[k].status && !strcmp(m.checks[f].reason, rows[k].reason)))
            fprintf(stderr, "row %u: status=%u reason=%s figures=%s\n", k, m.checks[f].status, m.checks[f].reason, m.checks[f].figures);
    }
    /* Several records in one slice: the fewest frames and the lowest cap; one short one fails. */
    m.checks[f].status = AT_PASS; m.checks[f].figures[0] = 0; m.checks[f].reason[0] = 0;
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 12] [areatest] begin shell.files run=0badc0de");
    feed(&s, "[console] [desktop] animate kind=open frames=13 ms=216 fps=60 frame_max_us=16700 held=1 over_window=0 duration_ms=200 sprite_px_max=1 cap=1000");
    feed(&s, "[console] [desktop] animate kind=close frames=7 ms=120 fps=58 frame_max_us=16700 held=1 over_window=0 duration_ms=120 sprite_px_max=1 cap=750");
    feed(&s, "[user 12] [areatest] end shell.files run=0badc0de");
    (void)at_slice_apply(&s, &m);
    CHECK(m.checks[f].status == AT_PASS && strstr(m.checks[f].figures, "anim=2") && strstr(m.checks[f].figures, "anim_frames=7") &&
          strstr(m.checks[f].figures, "anim_cap=750"));
    CHECK(AT_ANIM_FRAMES_MIN(200u) == 11u && AT_ANIM_FRAMES_MIN(120u) == 6u && AT_ANIM_FRAMES_MIN(10u) == 0u);
}

/* fx-animfluid: the session check reads the desktop's start, stall and first-frame records of the boot. */
static void test_session(void)
{
    static const char text[] =
        "format 1\narea 1 shell \"Shell\"\n"
        "check shell.session_fluid kind=session area=1 bound=1000 rows=WM-22\n"
        "row WM-22 area=1\n";
    char error[128];
    CHECK(at_manifest_parse(&m, text, strlen(text), error, sizeof(error)) == 0);
    CHECK(m.checks[0].kind == AT_KIND_SESSION && !strcmp(at_kind_name(AT_KIND_SESSION), "session"));
    struct at_slice s;
    static const char *const good[] = {
        "[console] [desktop] wallpaper source=preload ms=61 bytes=3145728 changed=1 error=0",
        "[console] [desktop] startup entry_ms=120 shell_ms=410 services_ms=150 display_ms=40 recovery_ms=3 total_ms=723",
        "[console] [desktop] session first-frame ms=930 concealed=1",
        "[console] [desktop] registry-daily ms=1005 made=1 result=0 thread=worker",
        /* Not an idle stall: input was pending, the display was a VM's, a turn was blocked in a stage. */
        "[user 60] [desktop] stall stage=idle worker=idle/idle no_frame_ms=640 input_pending=1 work_pending=1 wait=idle wallpaper_wait=x autoplay_wait=x folder_wait=x",
        "[user 60] [desktop] stall stage=idle worker=idle/idle no_frame_ms=700 input_pending=0 work_pending=1 wait=idle wallpaper_wait=x autoplay_wait=x folder_wait=x display=refused",
        "[user 60] [desktop] stall stage=launch worker=idle/idle no_frame_ms=3891 input_pending=1 work_pending=0 wait=launch wallpaper_wait=x autoplay_wait=x folder_wait=x",
        "[console] [desktop] start-menu first-frame ms=41 items=11 scene_px=132806 composite_us=11000 present_us=10000 scan_pending=1",
        "[console] [desktop] start-menu first-frame ms=58 items=11 scene_px=100038 composite_us=9000 present_us=8000 scan_pending=0",
        "[user 48] [desktop] first-frame name=files pid=39 window=10 process_ms=1 window_ms=244 paint_ms=326 present_ms=66 total_ms=499",
        "[user 48] [desktop] first-frame name=control pid=40 window=11 process_ms=1 window_ms=200 paint_ms=300 present_ms=40 total_ms=441",
        "[user 48] [desktop] first-frame name=WAGame pid=27 window=3 process_ms=0 window_ms=6595 paint_ms=7024 present_ms=48574 total_ms=62193",
    };
    m.checks[0].status = AT_KERNEL;
    at_slice_begin(&s, "0badc0de");
    for (unsigned k = 0; k < sizeof(good) / sizeof(good[0]); k++) feed(&s, good[k]);
    (void)at_slice_apply(&s, &m);
    CHECK(m.checks[0].status == AT_PASS && !m.checks[0].reason[0]);
    const char *g = m.checks[0].figures;
    CHECK(strstr(g, "stalls=0") && strstr(g, "stalls_other=3") && strstr(g, "stall_max_ms=3891") && strstr(g, "start_ms=723") &&
          strstr(g, "first_frame_ms=930") && strstr(g, "wallpaper=preload") && strstr(g, "wallpaper_ms=61") && strstr(g, "daily_ms=1005") &&
          strstr(g, "menu_ms=58") && strstr(g, "files_ms=499") && strstr(g, "control_ms=441"));
    /* Each failure, added to a good start. The first is the trial machine's own record (boot 47, session start). */
    static const struct { const char *line, *reason; } bad[] = {
        {"[user 60] [desktop] stall stage=idle worker=idle/idle no_frame_ms=549 input_pending=0 work_pending=1 wait=unknown "
         "wallpaper_wait=mailbox-wait autoplay_wait=mailbox-wait folder_wait=mailbox-wait", "idle_stall"},
        {"[user 60] [desktop] stall stage=startup worker=idle/idle no_frame_ms=549 input_pending=0 work_pending=1 wait=recovery-start "
         "wallpaper_wait=mailbox-wait autoplay_wait=mailbox-wait folder_wait=mailbox-wait", "startup_blocked"},
        {"[console] [desktop] registry-daily ms=0 made=0 result=-11 thread=none", "daily_on_desktop"},
        {"[console] [desktop] start-menu first-frame ms=100 items=11 scene_px=100038 composite_us=9000 present_us=8000 scan_pending=0", "start_menu_slow"},
        {"[console] [desktop] start-menu first-frame ms=130 items=11 scene_px=786432 composite_us=67000 present_us=63000 scan_pending=0", "start_menu_slow"},
        /* fx-animfluid round 3: 500 ms. The trial machine's boot 47 record of Files (937 ms) fails; so does the limit itself. */
        {"[user 48] [desktop] first-frame name=files pid=39 window=10 process_ms=1 window_ms=344 paint_ms=526 present_ms=66 total_ms=937", "files_slow"},
        {"[user 48] [desktop] first-frame name=files pid=39 window=10 process_ms=1 window_ms=244 paint_ms=326 present_ms=66 total_ms=500", "files_slow"},
        {"[user 48] [desktop] first-frame name=control pid=41 window=12 process_ms=1 window_ms=200 paint_ms=300 present_ms=40 total_ms=541", "control_slow"},
    };
    for (unsigned k = 0; k < sizeof(bad) / sizeof(bad[0]); k++) {
        m.checks[0].status = AT_KERNEL; m.checks[0].figures[0] = 0; m.checks[0].reason[0] = 0;
        at_slice_begin(&s, "0badc0de");
        feed(&s, good[1]); feed(&s, bad[k].line);
        (void)at_slice_apply(&s, &m);
        CHECK(m.checks[0].status == AT_FAIL && !strcmp(m.checks[0].reason, bad[k].reason));
    }
    CHECK(strstr(m.checks[0].figures, "control_ms=541") != NULL);
    /* fx-animfluid round 4 (lead decision 5): a cold start (the kernel read the image from the disk,
     * boot 57's Files: 2,383,872 bytes, total 1,440 ms) is a figure apart; the warm one is judged. */
    m.checks[0].status = AT_KERNEL; m.checks[0].figures[0] = 0; m.checks[0].reason[0] = 0;
    at_slice_begin(&s, "0badc0de");
    feed(&s, good[1]);
    feed(&s, "[launch-stage] name=files pid=39 spawn_us=40000000 elf_us=40265000 read_bytes=2381464 disk_bytes=2383872 disk_requests=40 dma_ms=0");
    feed(&s, "[user 48] [desktop] first-frame name=files pid=39 window=10 process_ms=265 window_ms=306 paint_ms=773 present_ms=580 total_ms=1440");
    feed(&s, "[launch-stage] name=files pid=52 spawn_us=60000000 elf_us=60041000 read_bytes=2381464 disk_bytes=0 disk_requests=0 dma_ms=0");
    feed(&s, "[user 48] [desktop] first-frame name=files pid=52 window=11 process_ms=41 window_ms=200 paint_ms=300 present_ms=60 total_ms=480");
    feed(&s, "[launch-stage] name=control pid=53 spawn_us=61000000 elf_us=61200000 read_bytes=1900000 disk_bytes=1900544 disk_requests=30 dma_ms=0");
    feed(&s, "[user 48] [desktop] first-frame name=control pid=53 window=12 process_ms=200 window_ms=300 paint_ms=500 present_ms=60 total_ms=760");
    (void)at_slice_apply(&s, &m);
    CHECK(m.checks[0].status == AT_PASS && !m.checks[0].reason[0]);
    CHECK(strstr(m.checks[0].figures, "files_ms=480") && strstr(m.checks[0].figures, "files_cold_ms=1440") &&
          strstr(m.checks[0].figures, "control_cold_ms=760") && !strstr(m.checks[0].figures, " control_ms="));
    /* The same warm start at 520 ms still fails. */
    m.checks[0].status = AT_KERNEL; m.checks[0].figures[0] = 0; m.checks[0].reason[0] = 0;
    at_slice_begin(&s, "0badc0de");
    feed(&s, good[1]);
    feed(&s, "[launch-stage] name=files pid=52 spawn_us=60000000 elf_us=60041000 read_bytes=2381464 disk_bytes=0 disk_requests=0 dma_ms=0");
    feed(&s, "[user 48] [desktop] first-frame name=files pid=52 window=11 process_ms=41 window_ms=200 paint_ms=300 present_ms=80 total_ms=520");
    (void)at_slice_apply(&s, &m);
    CHECK(m.checks[0].status == AT_FAIL && !strcmp(m.checks[0].reason, "files_slow"));
    /* An image without these records (or a log that lost the start), and a start with nothing else opened. */
    m.checks[0].status = AT_KERNEL; at_slice_begin(&s, "0badc0de");
    feed(&s, good[9]);
    (void)at_slice_apply(&s, &m);
    CHECK(m.checks[0].status == AT_FAIL && !strcmp(m.checks[0].reason, "no_session_records"));
    m.checks[0].status = AT_KERNEL; at_slice_begin(&s, "0badc0de");
    feed(&s, good[1]);
    (void)at_slice_apply(&s, &m);
    CHECK(m.checks[0].status == AT_PASS && !strstr(m.checks[0].figures, "menu_ms") && !strstr(m.checks[0].figures, "files_ms") &&
          strstr(m.checks[0].figures, "stalls=0"));
    /* Filtered out (only=...): stays SKIP. */
    m.checks[0].status = AT_SKIP; at_slice_begin(&s, "0badc0de");
    feed(&s, bad[0].line);
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[0].status == AT_SKIP);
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

/* fx-animfluid: the logon check reads every "[logon] transition" record of the boot. */
static void test_logon(void)
{
    static const char text[] =
        "format 1\narea 0 core \"Core\"\n"
        "check core.logon_motion kind=logon area=0 bound=1000 rows=SS-1\n"
        "row SS-1 area=0\n";
    char error[128];
    CHECK(at_manifest_parse(&m, text, strlen(text), error, sizeof(error)) == 0);
    CHECK(m.checks[0].kind == AT_KIND_LOGON && !strcmp(at_kind_name(AT_KIND_LOGON), "logon"));
    struct at_slice s;
    /* Before and outside every slice: the boot's first screen, a tile, an interrupted dissolve. */
    m.checks[0].status = AT_KERNEL;
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 41] [logon] transition kind=show from=console to=welcome/list frames=13 ms=216 frame_max_us=16900 "
             "cost_max_us=8000 damage_px_max=26666 first_us=41000 interrupted=0 screen=1024x768");
    feed(&s, "[user 41] [logon] transition kind=screen from=welcome/list to=welcome/password frames=4 ms=60 frame_max_us=17100 "
             "cost_max_us=8000 damage_px_max=60000 first_us=0 interrupted=1 screen=1024x768");
    feed(&s, "[user 41] [logon] transition kind=screen from=welcome/list to=welcome/password frames=13 ms=200 frame_max_us=16700 "
             "cost_max_us=9000 damage_px_max=60000 first_us=12500 interrupted=0 screen=1024x768");
    CHECK(at_slice_apply(&s, &m) >= 0 && m.checks[0].status == AT_PASS);
    CHECK(strstr(m.checks[0].figures, "transitions=3") && strstr(m.checks[0].figures, "frames_min=13") &&
          strstr(m.checks[0].figures, "frame_max_us=17100") && strstr(m.checks[0].figures, "show_ms=41") &&
          strstr(m.checks[0].figures, "response_ms=12"));
    /* No record, a short complete dissolve (the owner's frames=1), a stalled frame. */
    static const struct { const char *line, *reason; } bad[] = {
        {NULL, "no_transitions"},
        {"[logon] transition kind=screen from=a/b to=c/d frames=1 ms=48 frame_max_us=48000 first_us=0 interrupted=0", "logon_frames_low"},
        {"[logon] transition kind=show from=console to=locked/password frames=13 ms=230 frame_max_us=21000 first_us=9000 interrupted=0",
         "logon_frame_slow"},
        {"[logon] transition kind=screen from=welcome/list to=welcome/password frames=13 ms=216 frame_max_us=16800 first_us=61000 "
         "interrupted=0", "logon_response_slow"},
    };
    for (unsigned k = 0; k < sizeof(bad) / sizeof(bad[0]); k++) {
        m.checks[0].status = AT_KERNEL; m.checks[0].figures[0] = 0; m.checks[0].reason[0] = 0;
        at_slice_begin(&s, "0badc0de");
        if (bad[k].line) feed(&s, bad[k].line);
        (void)at_slice_apply(&s, &m);
        CHECK(m.checks[0].status == AT_FAIL && !strcmp(m.checks[0].reason, bad[k].reason));
    }
    /* The desktop's reveal after LOGON's screen: figures, and its two failures; no record, no verdict. */
    static const char ok_logon[] = "[user 41] [logon] transition kind=show from=console to=welcome/list frames=13 ms=216 frame_max_us=16900 "
                                   "cost_max_us=8000 damage_px_max=26666 first_us=41000 interrupted=0 screen=1024x768";
    static const struct { const char *line; int status; const char *reason, *figure; } reveal[] = {
        {"[console] [desktop] reveal frames=13 ms=216 frame_max_us=9000 interval_max_us=16900 refused=0 screen=1024x768", AT_PASS, "", "reveal_frames=13"},
        {"[console] [desktop] reveal frames=10 ms=216 frame_max_us=9000 interval_max_us=19999 refused=1 screen=1024x768", AT_PASS, "", "reveal_ms=216"},
        {"[console] [desktop] reveal frames=9 ms=216 frame_max_us=9000 interval_max_us=16900 refused=0 screen=1024x768", AT_FAIL, "reveal_frames_low", "reveal_frames=9"},
        {"[console] [desktop] reveal frames=13 ms=230 frame_max_us=21000 interval_max_us=16900 refused=0 screen=1024x768", AT_FAIL, "reveal_frame_slow", "reveal_ms=230"},
        {"[console] [desktop] reveal frames=13 ms=240 frame_max_us=9000 interval_max_us=20000 refused=0 screen=1024x768", AT_FAIL, "reveal_frame_slow", "reveal_ms=240"},
        /* fx-animfluid round 5: trial boot 57 (round-2 code), and the record of this round (the T23 model's figures). */
        {"[console] [desktop] reveal frames=3 ms=249 frame_max_us=137000 interval_max_us=144000 refused=0 screen=1024x768", AT_FAIL, "reveal_frames_low", "reveal_precomposed_px=0"},
        {"[console] [desktop] reveal frames=13 ms=202 frame_max_us=11509 interval_max_us=17413 refused=10 screen=1024x768 precomposed_px=786432 precompose_ms=74", AT_PASS, "", "reveal_precomposed_px=786432"},
        {NULL, AT_PASS, "", NULL},
    };
    for (unsigned k = 0; k < sizeof(reveal) / sizeof(reveal[0]); k++) {
        m.checks[0].status = AT_KERNEL; m.checks[0].figures[0] = 0; m.checks[0].reason[0] = 0;
        at_slice_begin(&s, "0badc0de");
        feed(&s, ok_logon);
        if (reveal[k].line) feed(&s, reveal[k].line);
        (void)at_slice_apply(&s, &m);
        CHECK(m.checks[0].status == (unsigned)reveal[k].status && !strcmp(m.checks[0].reason, reveal[k].reason));
        CHECK(reveal[k].figure ? strstr(m.checks[0].figures, reveal[k].figure) != NULL : !strstr(m.checks[0].figures, "reveal_"));
    }
    /* Two reveals (log off and on again): the fewest frames and the longest. */
    m.checks[0].status = AT_KERNEL; at_slice_begin(&s, "0badc0de");
    feed(&s, ok_logon); feed(&s, reveal[0].line); feed(&s, reveal[2].line);
    (void)at_slice_apply(&s, &m);
    CHECK(m.checks[0].status == AT_FAIL && strstr(m.checks[0].figures, "reveal_frames=9") && strstr(m.checks[0].figures, "reveal_ms=216"));
    /* Filtered out (only=...): stays SKIP. */
    m.checks[0].status = AT_SKIP; at_slice_begin(&s, "0badc0de");
    (void)at_slice_apply(&s, &m);
    CHECK(m.checks[0].status == AT_SKIP);
}

/* fx-areafix1: the Start menu census rule shared by the driver and the host menu census. */
static int row(struct at_menu_census *k, int kind, const char *text, int *submenu, int *other)
{
    char buffer[256]; snprintf(buffer, sizeof(buffer), "%s", text);
    return at_menu_census_row(k, kind, buffer, submenu, other);
}
static void test_menu_census(void)
{
    static struct at_menu_census k;
    int sub = 0, other = -1;
    at_menu_census_init(&k);
    CHECK(row(&k, 0, "Programs\tapplications-other\t1\t2\t0\t11\t12\town", &sub, &other) == AT_MENU_ROW_SUBMENU && sub == 2);
    CHECK(row(&k, 0, "\t-\t0\t0\t1\t0\t0\town", &sub, &other) == AT_MENU_ROW_IGNORED);          /* separator */
    CHECK(row(&k, 2, "Files\tsystem-file-manager\t3\t1\t0\taa\tab\town", &sub, &other) == AT_MENU_ROW_DISTINCT);
    CHECK(row(&k, 2, "Files\tsystem-file-manager\t3\t1\t0\taa\tab\town", &sub, &other) == AT_MENU_ROW_REPEAT && other == 0);
    CHECK(row(&k, 26, "People...\tsystem-search\t69\t0\t0\tbb\tbc\town", &sub, &other) == AT_MENU_ROW_DISTINCT);
    CHECK(row(&k, 26, "Files or Folders...\tsystem-search\t68\t0\t0\tbb\tbc\town", &sub, &other) == AT_MENU_ROW_DUPLICATE && other == 1);
    CHECK(k.duplicates == 1 && !strcmp(k.same, "People...=Files or Folders..."));
    /* A size without a picture is never "equal": only the 32 px hashes are compared here. */
    CHECK(row(&k, 2, "A\tx\t3\t5\t0\t0\tcc\town", &sub, &other) == AT_MENU_ROW_DISTINCT);
    CHECK(row(&k, 2, "B\ty\t3\t6\t0\t0\tcd\town", &sub, &other) == AT_MENU_ROW_DISTINCT);
    /* The bundled DOS games share the MS-DOS game icon; the default program icon and documents repeat. */
    CHECK(row(&k, 113, "DOOM\ttango-dos-game\t40\t1\t0\tdd\tde\town", &sub, &other) == AT_MENU_ROW_DISTINCT);
    CHECK(row(&k, 113, "Quake\ttango-dos-game\t40\t2\t0\tdd\tde\town", &sub, &other) == AT_MENU_ROW_DISTINCT);
    CHECK(row(&k, 120, "Tool\t/C/X/TOOL.EXE\t41\t7\t0\tee\tef\tgeneric", &sub, &other) == AT_MENU_ROW_GENERIC);
    CHECK(row(&k, 120, "Other\t/C/X/OTHER.EXE\t41\t8\t0\tee\tef\tgeneric", &sub, &other) == AT_MENU_ROW_GENERIC && k.generic == 2);
    CHECK(row(&k, 121, "Site\tinternet-web-browser\t41\t9\t0\tf0\tf1\tdocument", &sub, &other) == AT_MENU_ROW_IGNORED);
    CHECK(row(&k, 4, "notes.txt\ttext-x-generic\t30\t0\t0\tf2\tf3\town", &sub, &other) == AT_MENU_ROW_IGNORED);
    /* No picture: missing (listed outside the Documents menu); a 7-field row of an older desktop still parses. */
    CHECK(row(&k, 0, "Log Off CiukiUser...\taccount-picture:dog\t20\t0\t0\t0\t0", &sub, &other) == AT_MENU_ROW_MISSING);
    CHECK(k.missing == 1 && !strcmp(k.noicon, "Log Off CiukiUser..."));
    CHECK(row(&k, 0, "Disabled\tx\t3\t1\t2\t1\t1\town", &sub, &other) == AT_MENU_ROW_IGNORED);
    CHECK(row(&k, 0, "short\trow", &sub, &other) == AT_MENU_ROW_BAD);
}

/* fx-areafix (trial boot 197): the first failure stays a check's reason, an aborted run says after which check,
 * and two shortcuts drawing one icon location are not a duplicate. */
static void test_areafix(void)
{
    char error[128];
    /* item 4: input.backspace failed step1_open, then its cleanup four times; the report named the last */
    struct at_check c; memset(&c, 0, sizeof(c));
    at_fail_reason(&c, "step1_open");
    at_fail_reason(&c, "input_release"); at_fail_reason(&c, "cleanup_close"); at_fail_reason(&c, "cleanup_close");
    at_fail_reason(&c, "step1_open"); at_fail_reason(&c, "scratch_cleanup_failed");
    CHECK(!strcmp(c.reason, "step1_open"));
    CHECK(!strcmp(c.figures, "then=input_release then=cleanup_close then=scratch_cleanup_failed"));
    /* a skip reason is no failure: the first failure replaces it */
    memset(&c, 0, sizeof(c)); at_set_reason(&c, "fixture_absent"); at_fail_reason(&c, "launch_refused");
    CHECK(!strcmp(c.reason, "launch_refused") && !c.figures[0]);
    /* a check returning FAIL with a reason set directly (desk.inc unknown_recipe): finished, it is the first failure */
    memset(&c, 0, sizeof(c)); c.bound_ms = 1000; at_set_reason(&c, "unknown_recipe"); at_check_finish(&c, AT_FAIL, 5);
    at_fail_reason(&c, "log_expect_missing");
    CHECK(!strcmp(c.reason, "unknown_recipe") && !strcmp(c.figures, "then=log_expect_missing"));
    /* run 1: the driver's process_lingers was overwritten by the log verdict anim_frame_slow */
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    int f = at_manifest_check_index(&m, "shell.files");
    static char text[4096]; size_t n = at_report_header(text, sizeof(text), "0badc0de", "00c0ffee", "b", 1);
    m.checks[f].status = AT_FAIL; at_fail_reason(&m.checks[f], "process_lingers");
    at_figure_u(m.checks[f].figures, sizeof(m.checks[f].figures), "exit_ms", 11023);
    n += at_report_check(text + n, sizeof(text) - n, &m.checks[f]);
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    char run[16]; int complete = 0;
    CHECK(at_report_load(&m, text, n, run, sizeof(run), &complete) == 1 && !complete && !m.aborted);
    struct at_slice s;
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 12] [areatest] begin shell.files run=0badc0de");
    feed(&s, "[user 12] [areatest] pid shell.files 26");
    feed(&s, "[console] [desktop] animate kind=open frames=13 ms=217 fps=60 frame_max_us=46000 held=1 commit_us=1 over_window=0");
    feed(&s, "[user 12] [areatest] end shell.files run=0badc0de");
    (void)at_slice_apply(&s, &m);
    CHECK(m.checks[f].status == AT_FAIL && !strcmp(m.checks[f].reason, "process_lingers") && strstr(m.checks[f].figures, "then=anim_frame_slow"));
    /* the abort: SUMMARY aborted=1 aborted_by=<check> abort_reason=<why>, loaded back by the SSH report */
    at_manifest_abort(&m, "input.backspace", "cleanup_failed");
    at_manifest_abort(&m, "later.check", "cancelled");   /* the first stays */
    char summary[512];
    CHECK(at_report_summary(summary, sizeof(summary), &m, 7) && strstr(summary, " ms=7 aborted=1 aborted_by=input.backspace abort_reason=cleanup_failed\n"));
    memcpy(text + n, summary, strlen(summary) + 1); n += strlen(summary);
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0 && !m.aborted);
    CHECK(at_report_load(&m, text, n, run, sizeof(run), &complete) == 1 && complete);
    CHECK(m.aborted && !strcmp(m.aborted_by, "input.backspace") && !strcmp(m.abort_reason, "cleanup_failed"));
    CHECK(m.checks[f].reason_failed && !strcmp(m.checks[f].reason, "process_lingers"));
    /* a run that was not stopped writes the SUMMARY as before */
    CHECK(at_manifest_parse(&m, manifest, strlen(manifest), error, sizeof(error)) == 0);
    CHECK(at_report_summary(summary, sizeof(summary), &m, 7) && !strstr(summary, "aborted"));
    /* item 6: the two "Connect to Mplayer.com" shortcuts (one target, no IconLocation) show one picture */
    static struct at_menu_census k; int sub = 0, other = -1;
    at_menu_census_init(&k);
    CHECK(row(&k, 130, "Connect to Mplayer.com\tapplication-x-executable\t41\t3\t0\t9a\t9b\town\t5eed0001", &sub, &other) == AT_MENU_ROW_DISTINCT);
    CHECK(row(&k, 130, "Connect to Mplayer.com (LAN)\tapplication-x-executable\t41\t4\t0\t9a\t9b\town\t5eed0001", &sub, &other) == AT_MENU_ROW_SHARED && other == 0);
    CHECK(k.shared == 1 && !k.duplicates && !k.same[0]);
    /* the same picture from two icon locations, or without one known: still a duplicate */
    CHECK(row(&k, 130, "Other Game\tapplication-x-executable\t41\t5\t0\t9a\t9b\town\t5eed0002", &sub, &other) == AT_MENU_ROW_DUPLICATE);
    CHECK(row(&k, 130, "Built-in\tutilities-x\t3\t9\t0\t9a\t9b\town\t00000000", &sub, &other) == AT_MENU_ROW_DUPLICATE);
    CHECK(row(&k, 130, "Old desktop\tutilities-y\t3\t10\t0\t9a\t9b\town", &sub, &other) == AT_MENU_ROW_DUPLICATE && k.duplicates == 3);
}

/* fx-areafix1: the trial run's frame-test line (181 bytes) lost "complete=1" in a 160-byte payload. */
static void test_frames_compact(void)
{
    static const char line[] = "[selftest] desktop_frames full=4 full_composite_us=34000 full_present_us=35000 move=14 "
        "move_composite_us=4000 move_present_us=4500 move_copies=43 move_bytes=0 window=646x507 step=24 complete=1";
    char out[161];
    size_t n = at_frames_compact(line, strlen(line), out, sizeof(out));
    CHECK(n == strlen(out) && n < 160);
    CHECK(!strcmp(out, "complete=1 full=4 full_composite_us=34000 full_present_us=35000 move=14 move_composite_us=4000 "
                       "move_present_us=4500 move_copies=43 move_bytes=0"));
    /* A cut keeps "complete=" (first) and whole figures only. */
    n = at_frames_compact(line, strlen(line), out, 40);
    CHECK(!strncmp(out, "complete=1 full=4", 17) && n < 40 && out[n - 1] != ' ');
    /* Large figures (frames just under a second, 16 moves, a 1600x1200 screen) still fit one payload. */
    static const char big[] = "desktop_frames full=4 full_composite_us=999999 full_present_us=999999 move=16 "
        "move_composite_us=999999 move_present_us=999999 move_copies=9999 move_bytes=99999999 window=1600x1200 step=-24 complete=0";
    n = at_frames_compact(big, strlen(big), out, sizeof(out));
    CHECK(n < 160 && !strncmp(out, "complete=0 ", 11) && strstr(out, "move_bytes=99999999"));
    CHECK(at_frames_compact("", 0, out, sizeof(out)) == 0 && !out[0]);
}

/* fx-areafix1 GFX: the predicates of gfx.gl_fullscreen, gfx.gl_window,
 * gfx.ddraw_fullscreen and inst.fixture against lines in the formats their
 * emitters print (display_present.c, gfxdemo main.c, lease_input.c,
 * win32/diagnostics.c; synthetic values). */
static void test_gfx_predicates(void)
{
    static const struct { const char *pattern, *line; uint32_t pid; int hit; } cases[] = {
        {"[display] present_lease=first-frame pid=%PID% ",
         "[display] present_lease=first-frame pid=41 token=900 ms=12 path=render3d", 41, 1},
        {"[display] present_lease=first-frame pid=%PID% ",
         "[display] present_lease=first-frame pid=410 token=900 ms=12 path=copy", 41, 0},
        {"[gfxdemo] benchmark seconds=5 *status=ok ",
         "[console] [gfxdemo] benchmark seconds=5 scene=cube source=1024x768 frames=70 average_fps=14.00 frame_us=71428 "
         "p95_us=80000 status=ok backend=hardware policy=Automatic", 41, 1},
        {"[gfxdemo] benchmark seconds=3 *status=ok ",
         "[console] [gfxdemo] benchmark seconds=3 status=fullscreen_refused result=-16", 41, 0},
        /* fx-glwindow: gfx.gl_window needs the windowed hardware path. */
        {"[gfxdemo] benchmark seconds=3 *status=ok backend=hardware *present=gpu-window ",
         "[console] [gfxdemo] benchmark seconds=3 scene=cube source=640x480 frames=180 average_fps=60.00 frame_us=16666 "
         "p95_us=17000 status=ok backend=hardware policy=Automatic gpu_frames=180 cpu_frames=0 refusals=0 fallbacks=0 "
         "present=gpu-window pacing=uncapped", 41, 1},
        {"[gfxdemo] benchmark seconds=3 *status=ok backend=hardware *present=gpu-window ",
         "[console] [gfxdemo] benchmark seconds=3 scene=cube source=640x480 frames=14 average_fps=4.66 frame_us=214000 "
         "p95_us=230000 status=ok backend=software policy=Automatic gpu_frames=0 cpu_frames=14 refusals=0 fallbacks=0 "
         "present=desktop-copy pacing=60hz-slots", 41, 0},
        {"[gfxdemo] benchmark seconds=3 *status=ok backend=hardware *present=gpu-window ",
         "[console] [gfxdemo] benchmark seconds=3 scene=cube source=640x480 frames=40 average_fps=13.33 frame_us=75000 "
         "p95_us=80000 status=ok backend=hardware policy=Automatic gpu_frames=40 cpu_frames=0 refusals=0 fallbacks=0 "
         "present=desktop-copy pacing=60hz-slots", 41, 0},
        {"[display] drawable=first-frame pid=%PID% ",
         "[display] drawable=first-frame pid=41 handle=3 boxes=1 width=640 height=480", 41, 1},
        {"[display] drawable=first-frame pid=%PID% ",
         "[display] drawable=first-frame pid=411 handle=3 boxes=1 width=640 height=480", 41, 0},
        {"[input] lease route=armed holder=%PID% ",
         "[input] lease route=armed holder=41 relative=0 clip=0 speed=8 arms=3", 41, 1},
        {"[win32] exit pid=%PID% code=00000000 reason=normal ",
         "[win32] exit pid=41 code=00000000 reason=normal peak_commit=4096 peak_handles=1 threads=1", 41, 1},
        {"[win32] exit pid=%PID% code=00000000 reason=normal ",
         "[win32] exit pid=41 code=00000001 reason=normal peak_commit=4096 peak_handles=1 threads=1", 41, 0},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++)
        CHECK(at_match(cases[i].pattern, cases[i].line, strlen(cases[i].line), cases[i].pid) == cases[i].hit);
}


/* fx-gamecheck: the game kind, its recipes, the shortcut path rule, Quake III's console log and the game
 * figures and verdicts of a game check's slice. */
static const char games_manifest[] =
    "format 1\n"
    "area 5 graphics \"3D games and graphics\"\n"
    "check games.q3.timedemo kind=game area=5 bound=420000 program=/Programs/Q3DEMO/quake3.exe arg=q3demo "
    "expect=\"[display] present_lease=grant pid=%PID% *result=0 \" reject=\"[win32] crash pid=%PID% \" rows=W32-11\n"
    "check games.worms kind=game area=5 bound=240000 program=/Team17/Worms_Armageddon/wa.exe arg=worms rows=W32-11,MM-10\n"
    "check games.hl kind=game area=5 bound=300000 program=/SIERRA/Half-Life/hl.exe arg=hl "
    "reject=\"[desktop] client_drop \" reject=\"desktop-connection-lost\" rows=W32-11\n"
    "row W32-11 area=5\n"
    "row MM-10 area=5\n";
static void reset_check(struct at_check *c) { c->status = AT_PASS; c->figures[0] = 0; c->reason[0] = 0; }
static void test_games(void)
{
    char error[128];
    CHECK(at_manifest_parse(&m, games_manifest, strlen(games_manifest), error, sizeof(error)) == 0);
    CHECK(m.check_count == 3 && m.checks[0].kind == AT_KIND_GAME && !strcmp(at_kind_name(AT_KIND_GAME), "game"));
    CHECK(at_game_recipe("q3menu") == AT_GAME_Q3MENU && at_game_recipe("q3demo extra") == AT_GAME_Q3DEMO &&
          at_game_recipe("hl") == AT_GAME_HL && at_game_recipe("worms") == AT_GAME_WORMS);
    CHECK(at_game_recipe("q3") == AT_GAME_NONE && at_game_recipe("") == AT_GAME_NONE && at_game_recipe(NULL) == AT_GAME_NONE &&
          at_game_recipe("hlx") == AT_GAME_NONE && !strcmp(at_game_recipe_name(AT_GAME_HL), "hl"));
    static const char *const bad[] = {
        "format 1\narea 5 g \"G\"\ncheck x kind=game area=5 program=quake3.exe arg=q3menu rows=W32-11\nrow W32-11 area=5\n",   /* not absolute */
        "format 1\narea 5 g \"G\"\ncheck x kind=game area=5 program=/q/quake3.exe arg=quake rows=W32-11\nrow W32-11 area=5\n",   /* no recipe */
        "format 1\narea 5 g \"G\"\ncheck x kind=game area=5 program=/q/quake3.exe rows=W32-11\nrow W32-11 area=5\n",              /* no arg */
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        static struct at_manifest scratch;
        CHECK(at_manifest_parse(&scratch, bad[i], strlen(bad[i]), error, sizeof(error)) == -1 && strstr(error, "game check"));
    }
    /* a shortcut's target in any spelling names the installed file (desk_w32_native_path's mapping, FAT case) */
    char out[64];
    CHECK(at_game_posix_path("C:\\Programs\\Q3DEMO\\quake3.exe", out, sizeof(out)) == 0 && !strcmp(out, "/Programs/Q3DEMO/quake3.exe"));
    CHECK(at_game_posix_path("d:\\SETUP.EXE", out, sizeof(out)) == 0 && !strcmp(out, "/mnt/d/SETUP.EXE"));
    CHECK(at_game_posix_path("C:/SIERRA//Half-Life/", out, sizeof(out)) == 0 && !strcmp(out, "/SIERRA/Half-Life"));
    CHECK(at_game_posix_path("quake3.exe", out, sizeof(out)) == -1 && at_game_posix_path("C:\\x", out, 2) == -1);
    CHECK(at_game_path_equal("C:\\PROGRAMS\\Q3DEMO\\QUAKE3.EXE", "/Programs/Q3DEMO/quake3.exe"));
    CHECK(at_game_path_equal("c:/Team17/Worms_Armageddon/WA.exe", "/Team17/Worms_Armageddon/wa.exe"));
    CHECK(!at_game_path_equal("C:\\Programs\\Q3DEMO\\quake3.exe", "/Programs/Q3DEMO/quake3.ex"));
    CHECK(!at_game_path_equal("D:\\Q3DEMO\\quake3.exe", "/Q3DEMO/quake3.exe") && !at_game_path_equal("https://x/y.exe", "/y.exe"));
    /* fx-endtask: the Start menu shortcut found by the executable's name when the install path is absent */
    CHECK(at_game_same_executable("C:\\Team17\\Worms Armageddon\\WA.EXE", "/Team17/Worms_Armageddon/wa.exe"));
    CHECK(at_game_same_executable("D:\\GAMES\\HL\\hl.exe", "/SIERRA/Half-Life/HL.EXE"));
    CHECK(!at_game_same_executable("C:\\Team17\\Worms Armageddon\\wa.exe", "/Team17/Worms Armageddon/wa2.exe"));
    /* fx-q3stab: a running instance of the game's executable in the process list */
    CHECK(at_game_process_is("C:\\Quake III Arena\\quake3.exe", "quake3.exe"));
    CHECK(at_game_process_is("/Quake_III_Arena/QUAKE3.EXE", "Quake3.exe"));
    CHECK(at_game_process_is("C:\\Games\\quake3.exe", "C:\\Other\\quake3.exe"));
    CHECK(!at_game_process_is("C:\\Quake III Arena\\quake3.exe", "quake3.ex"));
    CHECK(!at_game_process_is("C:\\Quake III Arena\\quake3.exe", "quake3.exe.bak"));
    CHECK(!at_game_process_is("C:\\Quake III Arena\\quake3.exe", ""));
    CHECK(!at_game_process_is("C:\\Quake III Arena\\quake3.exe", 0));
    CHECK(at_game_process_is("C:\\G\\a_very_long_game_executable_name_x.exe", "a_very_long_game_executable_nam"));
    CHECK(!at_game_process_is("C:\\G\\a_very_long_game_executable_name_x.exe", "a_very_long_game_executable_na"));
    CHECK(!at_game_same_executable("C:\\Team17\\wa.exe.lnk", "/Team17/wa.exe") && !at_game_same_executable("C:\\", "/wa.exe"));
    CHECK(!at_game_same_executable("wa.exe", "/wa.exe") && !at_game_same_executable(NULL, "/wa.exe"));
    /* fx-q3stab round 2: the driver answers only the End Task dialog of a process it started, focused first */
    { const uint32_t family[3] = {17, 0, 23};
      uint32_t d[AT_DIALOG_WORDS] = {1, 0, 17, 5, 41, AT_DIALOG_FOCUSED, 0x12, 300, 200, 75, 23};   /* Quake III pid 17, E */
      CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_PRESS);
      d[2] = 23; CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_PRESS);   /* a child of the launch */
      d[0] = 2; CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_PRESS);    /* the MS-DOS warning: Yes */
      d[0] = 3; CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_IGNORE);   /* unknown kind */
      d[0] = 1; d[5] = 0; CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_FOCUS);
      d[6] = 0; CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_NO_KEY);
      d[6] = 0x12; d[5] = AT_DIALOG_FOCUSED;
      d[2] = 40; CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_IGNORE);  /* another program's dialog */
      d[2] = 0; CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_IGNORE);   /* no process: never matches a 0 slot */
      d[2] = 17; d[1] = 1; CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_IGNORE);   /* the session's question */
      d[1] = 0; d[4] = 0; CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_IGNORE);    /* on the session-end card */
      d[4] = 41;
      CHECK(at_dialog_action(d, AT_DIALOG_WORDS - 1, family, 3) == AT_DIALOG_IGNORE);
      CHECK(at_dialog_action(NULL, AT_DIALOG_WORDS, family, 3) == AT_DIALOG_IGNORE);
      CHECK(at_dialog_action(d, AT_DIALOG_WORDS, NULL, 0) == AT_DIALOG_IGNORE);
      CHECK(at_dialog_action(d, AT_DIALOG_WORDS, family, 1) == AT_DIALOG_PRESS); }
    /* fx-endtask: a difference of counter reads never underflows (d44cde08 desk_frames=18446744073709551598) */
    { int back = 0;
      CHECK(at_counter_delta(100, 118, &back) == 18 && !back);
      CHECK(at_counter_delta(118, 118, &back) == 0 && !back);
      CHECK(at_counter_delta(118, 100, &back) == 0 && back);
      back = 0; CHECK(at_counter_delta(UINT64_MAX - 1, UINT64_MAX, &back) == 1 && !back);
      CHECK(at_counter_delta(5, 3, NULL) == 0); }
    /* Quake III's timedemo line (cl_main.c CL_DemoCompleted: "%i frames, %3.1f seconds: %3.1f fps") */
    unsigned frames = 0, tenths = 0, fps10 = 0;
    const char *line = "1346 frames, 57.8 seconds: 23.3 fps";
    CHECK(at_timedemo_line(line, strlen(line), &frames, &tenths, &fps10) == 0 && frames == 1346 && tenths == 578 && fps10 == 233);
    line = "1346 frames, 732.6 seconds:  1.8 fps\r";
    CHECK(at_timedemo_line(line, strlen(line), &frames, &tenths, &fps10) == 0 && tenths == 7326 && fps10 == 18);
    static const char *const not_lines[] = {"frames, 1 seconds: 2 fps", "12 frames, x seconds: 2 fps", "12 frames, 1.0 seconds: 2 fps trailing",
                                            "12.5 frames, 1.0 seconds: 2.0 fps", "12 frames 1.0 seconds: 2.0 fps"};
    for (unsigned i = 0; i < sizeof(not_lines) / sizeof(not_lines[0]); i++)
        CHECK(at_timedemo_line(not_lines[i], strlen(not_lines[i]), &frames, &tenths, &fps10) == -1);
    static const char qlog[] =
        "logfile opened on Sat Nov 21 00:10:00 2026\n"
        "Loading vm file vm/ui.qvm.\r\n"
        "CL_InitCGame: 13.48 seconds\n"
        "1346 frames, 57.8 seconds: 23.3 fps\n"
        "CL_InitCGame: 9.10 seconds\n"
        "1020 frames, 51.0 seconds: 20.0 fps\n"
        "ERROR: CL_ParseServerMessage: Illegible server message\r\n";
    struct at_timedemo td;
    at_timedemo_scan(&td, qlog, sizeof(qlog) - 1);
    CHECK(td.runs == 2 && td.frames == 1020 && td.tenths == 510 && td.fps10_last == 200 && td.fps10_min == 200 && td.fps10_sum == 433);
    CHECK(td.ui_loaded && td.cgame_loaded && td.lines == 7 && !strcmp(td.error, "ERROR: CL_ParseServerMessage: Illegible server message"));
    at_timedemo_scan(&td, "", 0);
    CHECK(!td.runs && !td.ui_loaded && !td.error[0]);
    /* the slice: [3d] second records of the game (fps per second; loading seconds under 2 fps not counted), the probe
     * verdict before any slice, the 2D present count, MessageBox text and shims */
    int q = at_manifest_check_index(&m, "games.q3.timedemo"), w = at_manifest_check_index(&m, "games.worms"), h = at_manifest_check_index(&m, "games.hl");
    struct at_slice s;
    reset_check(&m.checks[q]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[3d] probe driver=savage phase=queued elapsed_us=0 budget_us=1 gate_us=1 after=desktop_frame priority=idle");
    feed(&s, "[3d] probe result=pass reason=ok error=0 hardware=1");
    feed(&s, "[user 9] [areatest] begin games.q3.timedemo run=0badc0de");
    feed(&s, "[win32] start pid=67 exe=C:\\Programs\\Q3DEMO\\quake3.exe pe=1:2 shims=q3gamma tick_ms=1");
    feed(&s, "[user 9] [areatest] pid games.q3.timedemo 67");
    feed(&s, "[display] present_lease=grant pid=67 token=1 generation=1 scale=1 result=0 stage=published");
    feed(&s, "[3d] second pid=67 start_us=0 end_us=1000000 frames=1 intervals=0 avg_us=0 max_us=0 gap_us=0");          /* loading: 1 fps */
    for (unsigned k = 0; k < 9; k++) {
        char text[200];
        snprintf(text, sizeof(text), "[3d] second pid=67 start_us=%u000000 end_us=%u000000 frames=%u intervals=1 avg_us=1 max_us=1 gap_us=1",
                 k + 1, k + 2, 14 + k * 2);   /* 14,16,...,30 fps: median 22, 10th percentile 14 */
        feed(&s, text);
    }
    feed(&s, "[3d] second pid=99 start_us=0 end_us=1000000 frames=60 intervals=0 avg_us=0 max_us=0 gap_us=0");         /* another client */
    feed(&s, "[user 9] [areatest] heartbeat games.q3.timedemo phase=timedemo,t=35,pid=67,alive=1");
    feed(&s, "[user 9] [areatest] end games.q3.timedemo run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[q].status == AT_PASS);
    CHECK(strstr(m.checks[q].figures, "gl_s=10 gl_fps=22 gl_p10=14") && strstr(m.checks[q].figures, "shims=q3gamma") &&
          strstr(m.checks[q].figures, "log=ok") && !strstr(m.checks[q].figures, "probe="));
    /* under the floor; then no 3D frames at all; then a blocked probe (the last probe verdict of the boot) */
    reset_check(&m.checks[q]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.q3.timedemo run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.q3.timedemo 67");
    feed(&s, "[display] present_lease=grant pid=67 token=1 generation=1 scale=1 result=0 stage=published");
    feed(&s, "[3d] second pid=67 start_us=0 end_us=1000000 frames=9 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[3d] second pid=67 start_us=1000000 end_us=2000000 frames=11 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[user 9] [areatest] end games.q3.timedemo run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && m.checks[q].status == AT_FAIL && !strcmp(m.checks[q].reason, "fps_low") && strstr(m.checks[q].figures, "gl_fps=9"));
    reset_check(&m.checks[q]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.q3.timedemo run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.q3.timedemo 67");
    feed(&s, "[display] present_lease=grant pid=67 token=1 generation=1 scale=1 result=0 stage=published");
    feed(&s, "[user 9] [areatest] end games.q3.timedemo run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[q].reason, "no_3d_frames") && strstr(m.checks[q].figures, "gl_s=0"));
    reset_check(&m.checks[q]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[3d] probe driver=savage result=blocked reason=mode_changed error=-16 marker=unarmed");
    feed(&s, "[user 9] [areatest] begin games.q3.timedemo run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.q3.timedemo 67");
    feed(&s, "[3d] second pid=67 start_us=0 end_us=1000000 frames=30 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[user 9] [areatest] end games.q3.timedemo run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[q].reason, "probe_blocked") && strstr(m.checks[q].figures, "probe=mode_changed"));
    /* Worms: presents counted from the 2D lease's running count; a black lease (one present) fails; a MessageBox fails */
    reset_check(&m.checks[w]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.worms run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.worms 154");
    feed(&s, "[display] present at=first path=convert us=900 bytes=1 bands=1 reads=0 frames=1 avg_us=900 max_us=900 scale=1 dst=640x480x8");
    feed(&s, "[display] present at=periodic path=convert us=700 bytes=1 bands=1 reads=0 frames=212 avg_us=800 max_us=900 scale=1 dst=640x480x8");
    feed(&s, "[user 9] [areatest] end games.worms run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[w].status == AT_PASS && strstr(m.checks[w].figures, "gl_s=0 presents=212") &&
          !strstr(m.checks[w].figures, "gl_fps"));
    reset_check(&m.checks[w]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.worms run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.worms 154");
    feed(&s, "[display] present at=first path=convert us=900 bytes=1 bands=1 reads=0 frames=1 avg_us=900 max_us=900 scale=1 dst=640x480x8");
    feed(&s, "[user 9] [areatest] end games.worms run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[w].reason, "no_presents"));
    reset_check(&m.checks[w]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.worms run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.worms 86");
    feed(&s, "[win32] ui pid=86 hwnd=0000448a api=MessageBox title=\"Error\" text=\"Please insert the Worms Armageddon CD into your CD-ROM drive before starting the game.\" buttons=00000002 result=pending");
    feed(&s, "[user 9] [areatest] end games.worms run=0badc0de");
    /* fx-testsgreen: the CD prompt is a missing fixture (SKIP cd_absent), not a failure, and it stays the dialog figure */
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[w].status == AT_SKIP && !strcmp(m.checks[w].reason, "cd_absent") &&
          strstr(m.checks[w].figures, "dialog=Please_insert_the_Worms_Armageddon_CD"));
    /* the driver ended the check at the box (FAIL error_dialog from the window titled "Error"): the same SKIP */
    reset_check(&m.checks[w]);
    m.checks[w].status = AT_FAIL; strcpy(m.checks[w].reason, "error_dialog");
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.worms run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.worms 86");
    feed(&s, "[win32] ui pid=86 hwnd=0000448a api=MessageBox title=\"Error\" text=\"Please insert the Worms Armageddon CD into your CD-ROM drive before starting the game.\" buttons=00000002 result=pending");
    feed(&s, "[user 9] [areatest] end games.worms run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[w].status == AT_SKIP && !strcmp(m.checks[w].reason, "cd_absent"));
    /* any other Worms box is still a failure */
    reset_check(&m.checks[w]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.worms run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.worms 86");
    feed(&s, "[win32] ui pid=86 hwnd=0000448a api=MessageBox title=\"Error\" text=\"DirectDraw initialisation failed.\" buttons=00000002 result=pending");
    feed(&s, "[user 9] [areatest] end games.worms run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && m.checks[w].status == AT_FAIL && !strcmp(m.checks[w].reason, "error_dialog"));
    /* Half-Life: a dropped desktop connection inside the slice fails it (fx-ghl) */
    reset_check(&m.checks[h]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.hl run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.hl 18");
    feed(&s, "[user 48] [desktop] client_drop window=31 pending=128 silent_ms=12937");
    feed(&s, "[user 9] [areatest] end games.hl run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[h].reason, "log_reject_seen"));
    /* the slots are bounded: a game check beyond AT_GAME_SLOTS gets no figures but never overflows */
    at_slice_begin(&s, "0badc0de");
    for (unsigned k = 0; k < AT_GAME_SLOTS + 2; k++) { s.current = k % 3 == 0 ? q : k % 3 == 1 ? w : h; feed(&s, "[3d] second pid=0 start_us=0 end_us=1 frames=1"); }
    CHECK(s.games <= AT_GAME_SLOTS);
}

/* fx-t23verify: the recipes and records of the checks that prove the owner's upd12o fixes
 * (docs/design/area-selftest.md section 11). */
static const char verify_manifest[] =
    "format 1\n"
    "area 1 shell \"Desktop\"\n"
    "area 5 graphics \"3D games and graphics\"\n"
    "area 7 inst \"Installers\"\n"
    "check games.q3.keys kind=game area=5 bound=360000 program=/Programs/Q3DEMO/quake3.exe arg=q3keys "
    "expect=\"display lease=revoke pid=%PID% *result=0\" expect=\"[desktop] lease keys pid=%PID% \" "
    "reject=\"[display] revoke_failed step=\" reject=\"quarantined reason=stop_failed\" reject=\"[win32] crash pid=%PID% \" "
    "reject=\"[gl] provider=software reason=\" reject=\"[display] present_lease=holder-fault pid=%PID%\" "
    "reject=\"[desktop] end task dialog kind=not-responding pid=%PID% \" rows=W32-11\n"
    "check games.hl.newgame kind=game area=5 bound=480000 program=/SIERRA/Half-Life/hl.exe arg=hlnew "
    "expect=\"[gl] path=render3d phase=select\" reject=\"[win32] fpu-unmasked pid=%PID% \" rows=W32-11\n"
    "check games.worms.match kind=game area=5 bound=300000 program=/Team17/W/wa.exe arg=\"wormsmatch keys=28_56+15_1\" "
    "reject=\"wineddraw\" rows=W32-11\n"
    "check inst.starcraft kind=game area=7 bound=480000 program=/mnt/d/SETUP.EXE arg=scinstall reject=\"[win32] crash pid=\" rows=W32-11\n"
    "check desk.newfile kind=desk area=1 bound=60000 arg=newfile expect=\"[desktop] label-edit begin \" rows=DT-6\n"
    "row W32-11 area=5\n"
    "row DT-6 area=1\n";
/* fx-wormsmatch round 2: games.worms.match as config/area-selftest.lst has it
 * (seven rejects, the seventh the covered game window's unvalidated WM_PAINT)
 * plus an eighth, the most AT_PREDICATES holds. */
static const char wormsmatch_manifest[] =
    "format 1\n"
    "area 5 graphics \"3D games and graphics\"\n"
    "check games.worms.match kind=game area=5 bound=300000 program=/Team17/W/wa.exe arg=\"wormsmatch keys=28_28_28\" "
    "expect=\"[display] present_lease=grant pid=%PID% *result=0 \" expect=\"[display] present_lease=first-frame pid=%PID% \" "
    "expect=\"display lease=revoke pid=%PID% \" reject=\"[win32] crash pid=%PID% \" "
    "reject=\"[display] present_lease=holder-fault pid=%PID%\" reject=\"[win32] exit pid=%PID% *reason=crash\" "
    "reject=\"[desktop] end task dialog kind=not-responding pid=%PID% \" reject=\"direct3d-client\" reject=\"wineddraw\" "
    "reject=\"[user32] paint-unvalidated hwnd=* class=Worms2 \" reject=\"eighth\" rows=W32-11\n"
    "row W32-11 area=5\n";
static void test_wormsmatch_predicates(void)
{
    char error[128];
    CHECK(at_manifest_parse(&m, wormsmatch_manifest, strlen(wormsmatch_manifest), error, sizeof(error)) == 0);
    CHECK(m.check_count == 1 && !strcmp(m.checks[0].reject[6], "[user32] paint-unvalidated hwnd=* class=Worms2 ") &&
          !strcmp(m.checks[0].reject[7], "eighth"));
    struct at_slice s;
    static const char *const match[] = {
        "[user 9] [areatest] begin games.worms.match run=0badc0de",
        "[user 9] [areatest] pid games.worms.match 18",
        "[display] present_lease=grant pid=18 token=39307 generation=39323 scale=1 result=0 stage=published mode=257",
        "[display] present_lease=first-frame pid=18 token=39307",
        "[display] present at=periodic path=direct us=7 bytes=1 bands=1 reads=0 frames=400 avg_us=8 max_us=9 scale=1 dst=640x480x8",
        "[user 9] [areatest] phase games.worms.match play",
        "[display] present at=periodic path=direct us=7 bytes=1 bands=1 reads=0 frames=1900 avg_us=8 max_us=9 scale=1 dst=640x480x8",
        "[user 48] [win32] display lease=revoke pid=18 serial=3 token=39307 generation=39323 mode=257 result=0",
    };
    /* A match that presents: PASS. */
    reset_check(&m.checks[0]);
    at_slice_begin(&s, "0badc0de");
    for (unsigned k = 0; k < sizeof(match) / sizeof(match[0]); k++) feed(&s, match[k]);
    feed(&s, "[user 9] [areatest] end games.worms.match run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[0].status == AT_PASS);
    /* Trial upd12r's black screen: Worms2's WM_PAINT repeated unvalidated. */
    reset_check(&m.checks[0]);
    at_slice_begin(&s, "0badc0de");
    for (unsigned k = 0; k < 5; k++) feed(&s, match[k]);
    feed(&s, "[user 147] [user32] paint-unvalidated hwnd=34885 class=Worms2 count=256 ms=12 update=1 nc=0 internal=0 "
             "visible=1 obscured=1 style=80000000 exstyle=00040000");
    for (unsigned k = 5; k < sizeof(match) / sizeof(match[0]); k++) feed(&s, match[k]);
    feed(&s, "[user 9] [areatest] end games.worms.match run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[0].reason, "log_reject_seen") &&
          strstr(m.checks[0].figures, "log_reject=64"));
    /* Another class's record is not this check's. */
    reset_check(&m.checks[0]);
    at_slice_begin(&s, "0badc0de");
    for (unsigned k = 0; k < 5; k++) feed(&s, match[k]);
    feed(&s, "[user 147] [user32] paint-unvalidated hwnd=34885 class=Worms2Dlg count=256 ms=12 update=1 nc=0 internal=0 "
             "visible=1 obscured=0 style=80000000 exstyle=00000000");
    for (unsigned k = 5; k < sizeof(match) / sizeof(match[0]); k++) feed(&s, match[k]);
    feed(&s, "[user 9] [areatest] end games.worms.match run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[0].status == AT_PASS);
    /* The eighth predicate is honoured too (bit 7 of the 8-bit mask). */
    reset_check(&m.checks[0]);
    at_slice_begin(&s, "0badc0de");
    for (unsigned k = 0; k < sizeof(match) / sizeof(match[0]); k++) feed(&s, match[k]);
    feed(&s, "eighth");
    feed(&s, "[user 9] [areatest] end games.worms.match run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && strstr(m.checks[0].figures, "log_reject=128"));
}
static void test_t23verify(void)
{
    char error[128], out[512];
    CHECK(at_manifest_parse(&m, verify_manifest, strlen(verify_manifest), error, sizeof(error)) == 0);
    CHECK(m.check_count == 5 && AT_PREDICATES == 8 && m.checks[0].reject[5][0]);   /* six of eight predicates (fx-wormsmatch round 2) */
    CHECK(at_game_recipe("q3keys") == AT_GAME_Q3KEYS && at_game_recipe("hlnew") == AT_GAME_HLNEW &&
          at_game_recipe("wormsmatch keys=28") == AT_GAME_WORMSMATCH && at_game_recipe("scinstall") == AT_GAME_SCINSTALL);
    CHECK(m.checks[4].kind == AT_KIND_DESK && !strcmp(at_kind_name(AT_KIND_DESK), "desk") && at_kind_parse("desk") == AT_KIND_DESK);
    CHECK(at_desk_recipe("newfile") == AT_DESK_NEWFILE && at_desk_recipe("newfile x") == AT_DESK_NONE && at_desk_recipe(NULL) == AT_DESK_NONE);
    static const char *const bad[] = {
        "format 1\narea 5 g \"G\"\ncheck x kind=game area=5 program=/w/wa.exe arg=wormsmatch rows=W32-11\nrow W32-11 area=5\n",        /* no route */
        "format 1\narea 5 g \"G\"\ncheck x kind=game area=5 program=/w/wa.exe arg=\"wormsmatch keys=0\" rows=W32-11\nrow W32-11 area=5\n",
        "format 1\narea 5 g \"G\"\ncheck x kind=game area=5 program=/w/wa.exe arg=\"wormsmatch keys=28__1\" rows=W32-11\nrow W32-11 area=5\n",
        "format 1\narea 5 g \"G\"\ncheck x kind=game area=5 program=/w/wa.exe arg=\"wormsmatch keys=999\" rows=W32-11\nrow W32-11 area=5\n",
        "format 1\narea 1 s \"S\"\ncheck x kind=desk area=1 rows=DT-6\nrow DT-6 area=1\n",                                         /* no recipe */
        "format 1\narea 1 s \"S\"\ncheck x kind=desk area=1 arg=oldfile rows=DT-6\nrow DT-6 area=1\n",
        "format 1\narea 1 s \"S\"\ncheck x kind=menu area=1 expect=a expect=b expect=c expect=d expect=e expect=f expect=g expect=h expect=i rows=DT-6\nrow DT-6 area=1\n",
        "format 1\narea 1 s \"S\"\ncheck x kind=menu area=1 reject=a reject=b reject=c reject=d reject=e reject=f reject=g reject=h reject=i rows=DT-6\nrow DT-6 area=1\n",
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        static struct at_manifest scratch;
        CHECK(at_manifest_parse(&scratch, bad[i], strlen(bad[i]), error, sizeof(error)) == -1);
    }
    /* the route: '_' separates chords, '+' joins keys */
    CHECK(at_game_route(m.checks[2].arg, out, sizeof(out)) == 0 && !strcmp(out, "28 56+15 1"));
    CHECK(at_game_route("wormsmatch", out, sizeof(out)) == -1 && at_game_route("wormsmatch keys=1+2+3+4+5+6+7", out, sizeof(out)) == -1);
    /* the probe's exec file: the five keys and J, K, L on one button; the probe text counted per occurrence */
    size_t n = at_q3_keys_cfg(out, sizeof(out));
    CHECK(n && strstr(out, "bind SPACE \"+moveup\"\r\n") && strstr(out, "bind TAB \"+moveup\"\r\n") && strstr(out, "bind l \"+moveup\"\r\n"));
    CHECK(at_q3_keys_cfg(out, 20) == 0);
    static const char qlog[] = "Three keys down for a button!\nexecing areatest-keys.cfg\nThree keys down for a button!\r\nThree keys";
    CHECK(at_q3_probe_count(qlog, strlen(qlog)) == 2 && at_q3_probe_count(NULL, 0) == 0);
    /* the corrected name of desk.newfile and the kernel's TEXT table */
    char typed[32];
    CHECK(at_desk_typed(AT_DESK_NEWFILE_TYPING, typed, sizeof(typed)) == (int)strlen(AT_DESK_NEWFILE_NAME) && !strcmp(typed, AT_DESK_NEWFILE_NAME));
    CHECK(at_desk_typed("a backspace backspace b", typed, sizeof(typed)) == 1 && !strcmp(typed, "b"));
    CHECK(at_desk_typed("a shift", typed, sizeof(typed)) == -1 && at_desk_typed("abcdef", typed, 4) == -1);
    CHECK(at_kernel_text(0x0e) == '\b' && at_kernel_text(0x0f) == '\t' && at_kernel_text(0x1c) == '\r' && at_kernel_text(0x1e) == 'a' &&
          at_kernel_text(0x39) == ' ' && at_kernel_text(0x01) == 0 && at_kernel_text(0x4f) == 0 && at_kernel_text(0x147) == 0 && at_kernel_text(0x58) == 0);
    /* the keypad and NumLock keys of input.backspace */
    char decimal[64];
    CHECK(at_key_chords("numlock kp1 kp2 kp3 kp0 kp7 kp9", decimal, sizeof(decimal)) > 0 && !strcmp(decimal, "69 79 80 81 82 71 73"));
    struct at_slice s;
    /* q3keys: the lease's keys balanced, nothing released for the game at the end, the lease released (result=0) */
    unsigned q = 0, h = 1, w = 2, i = 3, d = 4;
    reset_check(&m.checks[q]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.q3.keys run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.q3.keys 67");
    feed(&s, "[3d] second pid=67 start_us=0 end_us=1000000 frames=20 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[input] lease keys holder=67 presses=0 releases=0 repeats=0 coalesced=0 held=0 overruns=0 resyncs=0 overflow=0 forgotten=0");
    feed(&s, "[user 48] [desktop] lease keys pid=67 folded=0 evicted=0 resynced=0 released=0 owed=0");
    feed(&s, "[user 48] [win32] display lease=revoke pid=67 serial=2 token=4 generation=2 mode=3 result=0");
    feed(&s, "[user 9] [areatest] end games.q3.keys run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[q].status == AT_PASS);
    CHECK(strstr(m.checks[q].figures, "revokes=1 revoke=0 keys_p=0 keys_r=0 keys_held=0 keys_owed=0 keys_released=0") && strstr(m.checks[q].figures, "log=ok"));
    reset_check(&m.checks[q]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.q3.keys run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.q3.keys 67");
    feed(&s, "[3d] second pid=67 start_us=0 end_us=1000000 frames=20 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[input] lease keys holder=67 presses=46 releases=45 repeats=25 coalesced=0 held=1 overruns=0 resyncs=0 overflow=0 forgotten=0");
    feed(&s, "[user 48] [desktop] lease keys pid=67 folded=0 evicted=0 resynced=0 released=0 owed=0");
    feed(&s, "[user 48] [win32] display lease=revoke pid=67 serial=2 token=4 generation=2 mode=3 result=0");
    feed(&s, "[user 9] [areatest] end games.q3.keys run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[q].reason, "keys_unbalanced"));
    reset_check(&m.checks[q]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.q3.keys run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.q3.keys 67");
    feed(&s, "[3d] second pid=67 start_us=0 end_us=1000000 frames=20 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[user 48] [desktop] lease keys pid=67 folded=0 evicted=0 resynced=0 released=2 owed=1");
    feed(&s, "[user 48] [desktop] lease keys pid=68 folded=0 evicted=0 resynced=0 released=9 owed=9");   /* another program's lease */
    feed(&s, "[user 48] [win32] display lease=revoke pid=67 serial=2 token=4 generation=2 mode=3 result=0");
    feed(&s, "[user 9] [areatest] end games.q3.keys run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[q].reason, "keys_released") && strstr(m.checks[q].figures, "keys_owed=1 keys_released=2"));
    /* a refused revoke (-EPERM, then never 0) misses the result=0 predicate; a stop failure is a reject */
    reset_check(&m.checks[q]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.q3.keys run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.q3.keys 67");
    feed(&s, "[3d] second pid=67 start_us=0 end_us=1000000 frames=20 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[user 48] [desktop] lease keys pid=67 folded=0 evicted=0 resynced=0 released=0 owed=0");
    feed(&s, "[user 48] [win32] display lease=revoke pid=67 serial=2 token=4 generation=2 mode=3 result=-1");
    feed(&s, "[display] revoke_failed step=accel-stop driver=savage error=-5 continuation=abandon");
    feed(&s, "[user 9] [areatest] end games.q3.keys run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 2 && m.checks[q].status == AT_FAIL && strstr(m.checks[q].figures, "revoke=failed") &&
          strstr(m.checks[q].figures, "log_expect=2") && strstr(m.checks[q].figures, "log_reject=1"));
    /* hlnew: only the rendered seconds after the "play" mark count; the CD track is a figure */
    reset_check(&m.checks[h]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.hl.newgame run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.hl.newgame 18");
    feed(&s, "[user 18] [gl] path=render3d phase=select reason=savage c=1 caps=1 width=640 height=480 depth=16 stencil=0");
    for (unsigned k = 0; k < 20; k++) feed(&s, "[3d] second pid=18 start_us=0 end_us=1000000 frames=30 intervals=0 avg_us=0 max_us=0 gap_us=0");   /* the menu, before */
    feed(&s, "[user 9] [areatest] phase games.hl.newgame play");
    feed(&s, "[3d] second pid=18 start_us=0 end_us=1000000 frames=1 intervals=0 avg_us=0 max_us=0 gap_us=0");    /* loading */
    for (unsigned k = 0; k < 29; k++) feed(&s, "[3d] second pid=18 start_us=0 end_us=1000000 frames=12 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[user 18] [winmm] cdaudio slot=0 path=analog reason=no-cdda-capability track=2");
    feed(&s, "[user 9] [areatest] end games.hl.newgame run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[h].reason, "play_frames_low") && strstr(m.checks[h].figures, "play_s=29") &&
          strstr(m.checks[h].figures, "cd_track=2 cd_path=analog"));
    reset_check(&m.checks[h]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.hl.newgame run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.hl.newgame 18");
    feed(&s, "[user 18] [gl] path=render3d phase=select reason=savage c=1 caps=1 width=640 height=480 depth=16 stencil=0");
    feed(&s, "[user 9] [areatest] phase games.hl.newgame play");
    for (unsigned k = 0; k < 30; k++) feed(&s, "[3d] second pid=18 start_us=0 end_us=1000000 frames=12 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[user 9] [areatest] end games.hl.newgame run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[h].status == AT_PASS && strstr(m.checks[h].figures, "play_s=30"));
    reset_check(&m.checks[h]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.hl.newgame run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.hl.newgame 18");
    feed(&s, "[user 18] [gl] path=render3d phase=select reason=savage c=1");
    feed(&s, "[win32] fpu-unmasked pid=18 tid=20 task=31 first_ms=900 fcw=0372 mxcsr=1f80");
    feed(&s, "[user 9] [areatest] phase games.hl.newgame play");
    for (unsigned k = 0; k < 30; k++) feed(&s, "[3d] second pid=18 start_us=0 end_us=1000000 frames=12 intervals=0 avg_us=0 max_us=0 gap_us=0");
    feed(&s, "[user 9] [areatest] end games.hl.newgame run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[h].reason, "log_reject_seen"));
    /* wormsmatch: presented frames after the "play" mark, never WineD3D */
    reset_check(&m.checks[w]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.worms.match run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.worms.match 46");
    feed(&s, "[display] present at=periodic path=convert us=7 bytes=1 bands=1 reads=0 frames=400 avg_us=8 max_us=9 scale=1 dst=640x480x8");
    feed(&s, "[user 9] [areatest] phase games.worms.match play");
    feed(&s, "[display] present at=periodic path=convert us=7 bytes=1 bands=1 reads=0 frames=420 avg_us=8 max_us=9 scale=1 dst=640x480x8");
    feed(&s, "[user 9] [areatest] end games.worms.match run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[w].reason, "play_presents_low") && strstr(m.checks[w].figures, "play_s=20"));
    reset_check(&m.checks[w]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.worms.match run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.worms.match 46");
    feed(&s, "[display] present at=periodic path=convert us=7 bytes=1 bands=1 reads=0 frames=400 avg_us=8 max_us=9 scale=1 dst=640x480x8");
    feed(&s, "[user 9] [areatest] phase games.worms.match play");
    feed(&s, "[display] present at=periodic path=convert us=7 bytes=1 bands=1 reads=0 frames=1900 avg_us=8 max_us=9 scale=1 dst=640x480x8");
    feed(&s, "[user 9] [areatest] end games.worms.match run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[w].status == AT_PASS && strstr(m.checks[w].figures, "play_s=1500"));
    reset_check(&m.checks[w]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin games.worms.match run=0badc0de");
    feed(&s, "[user 9] [areatest] pid games.worms.match 46");
    feed(&s, "[win32] load check=ddraw.dll:wineddraw.dll-delayed module=DirectX2D.dll pid=46 tid=85");
    feed(&s, "[user 9] [areatest] phase games.worms.match play");
    feed(&s, "[display] present at=periodic path=convert us=7 bytes=1 bands=1 reads=0 frames=1900 avg_us=8 max_us=9 scale=1 dst=640x480x8");
    feed(&s, "[user 9] [areatest] end games.worms.match run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[w].reason, "log_reject_seen"));
    /* scinstall: the installer (SETUP.EXE's child, another pid) showing fx-scinst's box, its file failures counted */
    reset_check(&m.checks[i]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin inst.starcraft run=0badc0de");
    feed(&s, "[user 9] [areatest] pid inst.starcraft 52");
    feed(&s, "[win32] file-fail pid=53 tid=60 api=GetFileAttributes action=attributes error=3 path=\"C:\\users\\CiukiUser\\Desktop\"");
    feed(&s, "[win32] ui pid=53 hwnd=00007c40 api=MessageBox title=\"ERROR\" text=\"exp1:Error 2:  The system cannot find the file specified.\" buttons=00000000 result=pending");
    feed(&s, "[user 9] [areatest] end inst.starcraft run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[i].reason, "exp1_error") && strstr(m.checks[i].figures, "file_fails=1") &&
          strstr(m.checks[i].figures, "box=exp1:Error_2:"));
    reset_check(&m.checks[i]);
    m.checks[i].status = AT_FAIL; strcpy(m.checks[i].reason, "error_dialog");   /* the driver saw the window titled ERROR */
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin inst.starcraft run=0badc0de");
    feed(&s, "[user 9] [areatest] pid inst.starcraft 52");
    feed(&s, "[win32] ui pid=53 hwnd=00007c40 api=MessageBox title=\"ERROR\" text=\"exp1:Error 2:  The system cannot find the file specified.\" buttons=00000000 result=pending");
    feed(&s, "[user 9] [areatest] end inst.starcraft run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[i].status == AT_FAIL && !strcmp(m.checks[i].reason, "exp1_error"));
    reset_check(&m.checks[i]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin inst.starcraft run=0badc0de");
    feed(&s, "[user 9] [areatest] pid inst.starcraft 52");
    feed(&s, "[win32] file-fail pid=53 tid=60 api=CreateFile action=open error=2 path=\"D:\\x\"");
    feed(&s, "[user 9] [areatest] end inst.starcraft run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[i].status == AT_PASS && strstr(m.checks[i].figures, "file_fails=1"));
    /* desk.newfile: the editor's record within the slice */
    reset_check(&m.checks[d]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin desk.newfile run=0badc0de");
    feed(&s, "[user 48] [desktop] label-edit begin index=7 name=\"New Text Document.txt\"");
    feed(&s, "[user 9] [areatest] end desk.newfile run=0badc0de");
    m.checks[i].status = AT_SKIP;   /* the other checks are not in this slice */
    CHECK(at_slice_apply(&s, &m) == 0 && m.checks[d].status == AT_PASS && strstr(m.checks[d].figures, "log=ok"));
    reset_check(&m.checks[d]);
    at_slice_begin(&s, "0badc0de");
    feed(&s, "[user 9] [areatest] begin desk.newfile run=0badc0de");
    feed(&s, "[user 9] [areatest] end desk.newfile run=0badc0de");
    CHECK(at_slice_apply(&s, &m) == 1 && !strcmp(m.checks[d].reason, "log_expect_missing"));
    /* every game check of the manifest has a slot */
    CHECK(AT_GAME_SLOTS >= 8);
}

/* fx-rtfm: the ui kind's step grammar, key and access-key translation, the
 * Recycle Bin preferences and the saved-text comparison. */
static void test_ui(void)
{
    static struct at_ui_step st[AT_UI_STEPS];
    char error[96], d[160];
    CHECK(at_key_chords("alt+minus",d,sizeof(d))>0 && !strcmp(d,"56+74"));
    /* the shipped grammar: setup, session, input, windows, results */
    int n = at_ui_parse("mkfile:alpha.abc;mkfile:big.bin=33554432;mktext:n.txt=base;mkdir:sub; binpolicy ;open:files %S;"
                        "type:alpha;keys:f2;type:Bravo.xyz;keys:enter;dialog:@files||Rename;keys:enter;gone;"
                        "alt:files|menu:files-bar|&Edit;letter:files|menu:files-edit|Paste &Shortcut;dialog;shot;keys:esc;gone;"
                        "title:sub;title:@files||Recycle Bin;dialog:~C:;gone;exists:bravo.xyz;absent:alpha.abc;size:sub/x=10;"
                        "text:n.txt=baseq;readonly:a;writable:a;count:.=2;dirs:.=1;link:sub;alias:Long name.txt;wait:800;settle;close",
                        st, AT_UI_STEPS, error, sizeof(error));
    CHECK(n == 36);
    CHECK(st[0].verb == AT_UI_MKFILE && !strcmp(st[0].operand, "alpha.abc") && st[0].number == 64);
    CHECK(st[1].number == 33554432 && st[2].verb == AT_UI_MKTEXT && !strcmp(st[2].value, "base"));
    CHECK(st[4].verb == AT_UI_BINPOLICY && st[5].verb == AT_UI_OPEN && !strcmp(st[5].operand, "files %S"));
    CHECK(st[10].verb == AT_UI_DIALOG && !strcmp(st[10].operand, "@files||Rename"));
    CHECK(st[25].verb == AT_UI_SIZE && !strcmp(st[25].operand, "sub/x") && st[25].number == 10 && st[26].verb == AT_UI_TEXT);
    CHECK(st[29].verb == AT_UI_COUNT && !strcmp(st[29].operand, ".") && st[29].number == 2);
    CHECK(st[33].verb == AT_UI_WAIT && st[33].number == 800 && st[35].verb == AT_UI_CLOSE);
    CHECK(!strcmp(at_ui_verb_name(AT_UI_ALIAS), "alias") && !strcmp(at_ui_verb_name(999), "none"));
    /* refusals: what would only fail on the trial machine fails here */
    static const char *const bad[] = {
        "", "keys:enter", "open:files;open:files", "open:files;gone", "open:files;dialog;close",
        "open:files;dialog;dialog", "open:Files", "open:files;frob:x", "open:files;keys:ctrl+", "open:files;keys:hyper+c",
        "open:files;keys:a+b+c+d+e+f+g", "open:files;type:a-b", "open:files;alt:files|menu|Edit", "open:files;alt:files|Edit",
        "open:files;alt:FILES|m|&Edit", "open:files;dialog:@files|Rename", "open:files;dialog:~", "open:files;title:a/b",
        "open:files;title:", "mkfile:/etc/x;open:files", "mkfile:../x;open:files", "mkfile:a//b;open:files", "exists:.;open:files",
        "mkfile:x=abc;open:files", "mkfile:x=67108865;open:files", "size:x;open:files", "text:x=;open:files", "count:.=x;open:files",
        "open:files;wait:0", "open:files;wait:60001", "open:files;close;settle", "open:files;settle:now", "open:files;;close",
        "mkdir:a*b;open:files", "open:files;close trailing",
        /* round 3: run (no window: no window steps after it), contains, same */
        "run:Regedit", "run:regedit;settle", "open:files;run:regedit", "run:regedit;same:a.reg;", "run:regedit;same:a=../b", "run:regedit;same:a=.", "run:regedit;contains:a", "run:regedit;contains:a=", "keys:enter;run:regedit",
        "media:usb;open:files", "open:files;media:ntfs", "mkfile:x;media:floppy;open:files",
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        int r = at_ui_parse(bad[i], st, AT_UI_STEPS, error, sizeof(error));
        CHECK(r < 0 && error[0]);
        if (r >= 0) fprintf(stderr, "accepted: %s\n", bad[i]);
    }
    /* round 3: run (a windowless program), contains, same, mktext's escapes */
    n = at_ui_parse("run:regedit /S /D Desktop\\AreaTestXF5;mktext:s.reg=[Desktop\\X\\Y]\\nprobe = 1\\n\\\\n;run:regedit /S %S/s.reg;"
                    "contains:o.reg=dword:00000001;same:b.reg=o.reg;absent:g.reg", st, AT_UI_STEPS, error, sizeof(error));
    CHECK(n == 6 && st[0].verb == AT_UI_RUN && !strcmp(st[0].operand, "regedit /S /D Desktop\\AreaTestXF5"));
    CHECK(st[1].verb == AT_UI_MKTEXT && !strcmp(st[1].value, "[Desktop\\X\\Y]\r\nprobe = 1\r\n\\n"));
    CHECK(st[3].verb == AT_UI_CONTAINS && !strcmp(st[3].operand, "o.reg") && !strcmp(st[3].value, "dword:00000001"));
    CHECK(st[4].verb == AT_UI_SAME && !strcmp(st[4].operand, "b.reg") && !strcmp(st[4].value, "o.reg"));
    CHECK(!strcmp(at_ui_verb_name(AT_UI_SAME), "same") && !strcmp(at_ui_verb_name(AT_UI_RUN), "run"));
    CHECK(at_ui_parse("run:regedit", st, AT_UI_STEPS, error, sizeof(error)) == 1);   /* run alone is a script */
    CHECK(at_ui_parse("media:floppy;open:files %S;close",st,AT_UI_STEPS,error,sizeof(error))==3 &&
          st[0].verb==AT_UI_MEDIA && !strcmp(st[0].operand,"floppy"));
    CHECK(at_ui_parse("media:ntfs;open:files %S;close",st,AT_UI_STEPS,error,sizeof(error))==3);
    CHECK(at_ui_parse("fixture:cdrom;open:dosbox;ended",st,AT_UI_STEPS,error,sizeof(error))==3);
    CHECK(at_ui_parse("open:files;link:sub=alpha.txt",st,AT_UI_STEPS,error,sizeof(error))==2 && !strcmp(st[1].value,"alpha.txt"));
    CHECK(at_ui_parse("mktext:a.vbs=Write \\qOK\\q\\n;run:shell-open %S/a.vbs",st,AT_UI_STEPS,error,sizeof(error))==2 &&
          !strcmp(st[0].value,"Write \"OK\"\r\n"));
    const char *runtime_bad[]={
        "open:files;fixture:cdrom",
        "fixture:cdrom;fixture:cdrom;open:files",
        "open:files;link:sub=",
        "open:files;link:sub=../owner",
        "open:files;link:sub=/owner",
        "open:files;link:sub=.",
        "pointer:click,caption;open:files",
        "open:files;pointer:hover,network,99",
        "settings:access;open:files",
        "settings:restore;open:files",
        "settings:save;settings:save;open:files",
        "settings:save;open:files;settings:restore",
        "scope:begin;scope:begin;open:files",
        "scope:end;open:files",
        "open:files;dropto:left,sub",
        "open:files;anchor:a;close;open:files;dropto:left,sub",
        "hold:rshift=8500;open:files",
        "open:files;hold:rshift=0",
        "open:files;hold:rshift=10001",
        "open:files;path:a",
        "clipempty;open:files;path:../a",
        "uistate:tip=1;open:files",
        "open:files;uistate:tip=2",
        "printqueue:drivers;open:files",
        "printqueue:prepare;printqueue:prepare;open:files",
    };
    for(unsigned k=0;k<sizeof(runtime_bad)/sizeof(*runtime_bad);k++)CHECK(at_ui_parse(runtime_bad[k],st,AT_UI_STEPS,error,sizeof(error))<0);
    char many[AT_UI_STEPS * 8 + 32] = "open:files";
    for (unsigned i = 0; i < AT_UI_STEPS; i++) strcat(many, ";settle");
    CHECK(at_ui_parse(many, st, AT_UI_STEPS, error, sizeof(error)) < 0);
    CHECK(at_ui_parse("open:files;close;", st, AT_UI_STEPS, error, sizeof(error)) == 2);   /* a final ';' ends the list */
    /* chords: PC/AT set 1 as the desktop's input entry takes them (0x100 marks E0 keys) */
    CHECK(at_key_chords("ctrl+c shift+del alt+up f2 F2", d, sizeof(d)) < 0);   /* key names are lower case */
    CHECK(at_key_chords("ctrl+c shift+del alt+up f2", d, sizeof(d)) > 0 && !strcmp(d, "29+46 42+339 56+328 60"));
    CHECK(at_key_chords("alt+enter esc tab ctrl+z ctrl+a ctrl+end f10 apps", d, sizeof(d)) > 0 &&
          !strcmp(d, "56+28 1 15 29+44 29+30 29+335 68 349"));
    CHECK(at_key_chords("  right  ", d, sizeof(d)) > 0 && !strcmp(d, "333"));
    CHECK(at_key_chords("", d, sizeof(d)) < 0 && at_key_chords("ctrl+c", d, 4) < 0);
    CHECK(at_type_chords("Ab.9 0", d, sizeof(d)) > 0 && !strcmp(d, "42+30 48 52 10 57 11"));
    CHECK(at_type_chords("a_b", d, sizeof(d)) < 0 && at_type_chords("", d, sizeof(d)) < 0);
    CHECK(at_char_code('q') == 16 && at_char_code('Z') == 44 && at_char_code('1') == 2 && at_char_code('-') < 0 && at_char_code(0xe8) < 0);
    /* access keys, as libdeskui menu.c mnemonic() reads them */
    CHECK(at_label_mnemonic("Paste &Shortcut") == 's' && at_label_mnemonic("Incolla co&llegamento") == 'l');
    CHECK(at_label_mnemonic("Tom && &Jerry") == 'j' && at_label_mnemonic("No key") == 0 && at_label_mnemonic("&") == 0);
    char plain[64];
    at_label_plain("Tom && &Jerry...", plain, sizeof(plain)); CHECK(!strcmp(plain, "Tom & Jerry..."));
    at_label_plain("&Recycle Bin", plain, 5); CHECK(!strcmp(plain, "Recy"));
    /* recycle.cfg (rb_policy_save): defaults, global and per-drive "do not move files" */
    int confirm = -1, nuke = -1;
    at_bin_policy("", 0, 'C', &confirm, &nuke); CHECK(confirm == 1 && nuke == 0);
    const char *cfg = "# CiukiOS Recycle Bin\nconfirm=0\nindependent=0\nnuke=1\npercent=10\ndrive.c.nuke=0\n";
    at_bin_policy(cfg, strlen(cfg), 'C', &confirm, &nuke); CHECK(confirm == 0 && nuke == 1);
    cfg = "confirm=1\r\nindependent=1\r\nnuke=1\r\ndrive.c.nuke=0\r\ndrive.d.nuke=1\r\n";
    at_bin_policy(cfg, strlen(cfg), 'C', &confirm, &nuke); CHECK(confirm == 1 && nuke == 0);
    at_bin_policy(cfg, strlen(cfg), 'd', &confirm, &nuke); CHECK(nuke == 1);
    /* a saved text file */
    CHECK(at_text_equal("baseq", 5, "baseq") && at_text_equal("\xef\xbb\xbf" "baseq\r\n", 10, "baseq"));
    CHECK(!at_text_equal("baseqx", 6, "baseq") && !at_text_equal("base", 4, "baseq") && !at_text_equal("", 0, "x"));
    /* Files gets private Undo; CiukNote suppresses scratch-file MRU entries. */
    CHECK(at_ui_private_argument("files", "") && !strcmp(at_ui_private_argument("files", ""), "--areatest-undo"));
    CHECK(!at_ui_private_argument("files", "--extract-zip /archive /stage"));
    CHECK(!at_ui_private_argument("files", "--extract-zip"));
    CHECK(!strcmp(at_ui_private_argument("files", "--extract-zipx /archive /stage"), "--areatest-undo"));
    CHECK(!strcmp(at_ui_private_argument("ciuknote", ""), "--areatest"));
    CHECK(!at_ui_private_argument("filesx", "") && !at_ui_private_argument(NULL, ""));
    /* the manifest: steps= belongs to ui and ui needs a valid one */
    static struct at_manifest u;
    const char *ok = "format 1\narea 1 s \"S\"\ncheck fm.x kind=ui area=1 bound=60000 steps=\"mkfile:a.txt;open:files %S;type:a;keys:del;"
                     "dialog:@files||Confirm File Delete;keys:enter;gone;absent:a.txt;close\" rows=FM-13\nrow FM-13 area=1\n";
    CHECK(at_manifest_parse(&u, ok, strlen(ok), error, sizeof(error)) == 0 && u.checks[0].kind == AT_KIND_UI &&
          !strncmp(u.checks[0].steps, "mkfile:a.txt;open:files %S;", 27));
    static const char *const refused[] = {
        "format 1\narea 1 s \"S\"\ncheck fm.x kind=ui area=1 rows=FM-13\nrow FM-13 area=1\n",
        "format 1\narea 1 s \"S\"\ncheck fm.x kind=program area=1 program=files steps=\"open:files\" rows=FM-13\nrow FM-13 area=1\n",
        "format 1\narea 1 s \"S\"\ncheck fm.x kind=ui area=1 steps=\"keys:enter\" rows=FM-13\nrow FM-13 area=1\n",
    };
    for (unsigned i = 0; i < sizeof(refused) / sizeof(refused[0]); i++)
        CHECK(at_manifest_parse(&u, refused[i], strlen(refused[i]), error, sizeof(error)) < 0);
    CHECK(at_kind_parse("ui") == AT_KIND_UI && !strcmp(at_kind_name(AT_KIND_UI), "ui"));
}

static void test_ui_observations(void)
{
    struct at_ui_step st[AT_UI_STEPS]; char error[96];
    const char *good = "clipempty;open:ciuknote;remember;state:focused;state:maximized;state:restored;"
                       "state:moved;state:resized;state:blocked;state:unblocked;state:topmost;state:notopmost;"
                       "cliptext:hello;ended;open:ciuknote;close";
    CHECK(at_ui_parse(good, st, AT_UI_STEPS, error, sizeof(error)) == 16);
    static const char *const bad[] = {
        "remember;open:ciuknote", "state:focused;open:ciuknote", "open:ciuknote;state:bogus",
        "open:ciuknote;state:restored", "open:ciuknote;remember;close;open:ciuknote;state:moved",
        "open:ciuknote;remember:now", "open:ciuknote;ended:now", "open:ciuknote;dialog;ended",
        "open:ciuknote;ended;keys:enter", "clipempty:now;open:ciuknote", "open:ciuknote;clipempty",
        "clipempty;clipempty;open:ciuknote", "open:ciuknote;cliptext:hello", "clipempty;open:ciuknote;cliptext:"
    };
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); i++) CHECK(at_ui_parse(bad[i], st, AT_UI_STEPS, error, sizeof(error)) < 0);
    const int32_t saved[4] = {20,30,640,480}, moved[4] = {30,40,640,480}, resized[4] = {20,30,650,490}, invalid[4] = {20,30,0,0};
    CHECK(!at_ui_state_valid(NULL) && !at_ui_state_valid("not-a-state"));
    CHECK(at_ui_state_matches("focused", AT_UI_FOCUSED, NULL, NULL));
    CHECK(!at_ui_state_matches("unfocused", AT_UI_FOCUSED, NULL, NULL));
    CHECK(at_ui_state_matches("unfocused", 0, NULL, NULL));
    CHECK(at_ui_state_matches("minimized", AT_UI_MINIMIZED, NULL, NULL));
    CHECK(!at_ui_state_matches("normal", AT_UI_MINIMIZED, saved, saved));
    CHECK(!at_ui_state_matches("maximized", AT_UI_MAXIMIZED|AT_UI_MINIMIZED, saved, saved));
    CHECK(at_ui_state_matches("maximized", AT_UI_MAXIMIZED, NULL, NULL));
    CHECK(at_ui_state_matches("normal", 0, NULL, NULL));
    CHECK(at_ui_state_matches("restored", 0, saved, saved));
    CHECK(!at_ui_state_matches("restored", AT_UI_MAXIMIZED, saved, saved));
    CHECK(!at_ui_state_matches("restored", 0, moved, saved));
    CHECK(!at_ui_state_matches("restored", 0, NULL, saved));
    CHECK(!at_ui_state_matches("restored", 0, invalid, invalid));
    CHECK(at_ui_state_matches("moved", 0, moved, saved));
    CHECK(!at_ui_state_matches("moved", 0, resized, saved));
    CHECK(at_ui_state_matches("resized", 0, resized, saved));
    CHECK(!at_ui_state_matches("resized", 0, moved, saved));
    CHECK(at_ui_state_matches("topmost", AT_UI_TOPMOST, NULL, NULL));
    CHECK(!at_ui_state_matches("notopmost", AT_UI_TOPMOST, NULL, NULL));
    CHECK(at_ui_state_matches("blocked", AT_UI_BLOCKED, NULL, NULL));
    CHECK(at_ui_state_matches("unblocked", 0, NULL, NULL));
    /* Each sizing edge moves only its edge, leaving the opposite edge fixed. */
    const char *edges[]={"n","ne","e","se","s","sw","w","nw"};
    for(unsigned k=0;k<8;k++) {
        char state[16];snprintf(state,sizeof(state),"sized-%s",edges[k]);
        int32_t r[4];memcpy(r,saved,sizeof(r));
        if(strchr(edges[k],'n')) {r[1]+=10;r[3]-=10;}
        if(strchr(edges[k],'s')) r[3]+=10;
        if(strchr(edges[k],'w')) {r[0]+=10;r[2]-=10;}
        if(strchr(edges[k],'e')) r[2]+=10;
        CHECK(at_ui_state_matches(state,0,r,saved));
        CHECK(!at_ui_state_matches(state,0,saved,saved));
        CHECK(!at_ui_state_matches(state,0,moved,saved));
        CHECK(!at_ui_state_matches(state,AT_UI_MAXIMIZED,r,saved));
        CHECK(!at_ui_state_matches(state,0,r,NULL));
        r[0]+=1;r[1]+=1;CHECK(!at_ui_state_matches(state,0,r,saved));
    }
    const char *bad_round3[]={"open:files;watch:other","open:files;watch:files;watch:help","open:files;adopt:files",
        "open:files;watch:files;adopt:help","open:files;use:0","open:files;peer:files;use:1","open:files;selected:-1",
        "open:files;marquee:one","open:files;modifiers:alt","open:files;dragto:sub","open:files;dragend",
        "open:files;filesview:scrolled","open:files;allended","open:files;state:sized-n"};
    struct at_ui_step steps[AT_UI_STEPS];char why[128];
    for(unsigned k=0;k<sizeof(bad_round3)/sizeof(*bad_round3);k++)CHECK(at_ui_parse(bad_round3[k],steps,AT_UI_STEPS,why,sizeof(why))<0);
    CHECK(!strcmp(at_ui_private_argument("ciuknote", ""), "--areatest"));
}

/* fx-q3tab (trial upd12r, games.q3.keys): Quake III's windows in the order
 * the desktop listed them: 6 the console (hidden: created without
 * WS_VISIBLE), 7 the ChangeDisplaySettings carrier (a shown 32x32 NOTASK
 * popup off the screen, focused while the mode is set), 8 the game popup.
 * The driver kept 6, the window found at launch, and its Switch To showed it
 * over the game and gave it the keys and Alt+F4. */
static void test_q3tab_window_pick(void)
{
    /* at launch only the hidden console exists: kept (nothing shown to prefer) */
    struct at_game_row launch[] = {{1, 0, 1, 0}, {6, 1, 0, 1}};
    CHECK(at_game_window_pick(launch, 2, 6) == 1);
    /* the carrier holds the focus while the mode is set: the focused shown window, not the hidden console */
    struct at_game_row mode[] = {{1, 0, 0, 0}, {6, 1, 0, 1}, {7, 1, 1, 0}};
    CHECK(at_game_window_pick(mode, 3, 6) == 2);
    /* the game window takes the focus: it replaces the carrier the previous poll picked */
    struct at_game_row play[] = {{1, 0, 0, 0}, {6, 1, 0, 1}, {7, 1, 0, 0}, {8, 1, 1, 0}};
    CHECK(at_game_window_pick(play, 4, 7) == 3 && at_game_window_pick(play, 4, 6) == 3);
    /* the focus left the game (the desktop after Alt+Tab): the current shown window stays, never the hidden console */
    struct at_game_row away[] = {{1, 0, 1, 0}, {6, 1, 0, 1}, {7, 1, 0, 0}, {8, 1, 0, 0}};
    CHECK(at_game_window_pick(away, 4, 8) == 3);
    /* from the hidden console with nothing focused: the first shown window of the launch */
    CHECK(at_game_window_pick(away, 4, 6) == 2);
    /* the hidden console alone, or a window of another process the driver was given: kept */
    CHECK(at_game_window_pick(launch, 2, 1) == 0);
    /* the current window gone and nothing of the launch shown: any window of the launch; none at all: -1 */
    struct at_game_row hidden_only[] = {{1, 0, 1, 0}, {6, 1, 0, 1}};
    CHECK(at_game_window_pick(hidden_only, 2, 99) == 1);
    struct at_game_row others[] = {{1, 0, 1, 0}};
    CHECK(at_game_window_pick(others, 1, 99) == -1 && at_game_window_pick(NULL, 0, 6) == -1);
}
/* A fallback fails in report-time evaluation even when the launch ended cleanly.
 * The check delimiter prevents games.hl from matching games.hl.newgame. */
static void test_hl_quit_reject(void)
{
    char error[128], text[768], line[160];
    const char *ids[] = {"games.hl", "games.hl.newgame"};
    for (unsigned k = 0; k < 2; k++) {
        snprintf(text, sizeof(text), "format 1\narea 5 games \"Games\"\n"
                 "check %s kind=game area=5 program=/hl.exe arg=%s reject=\"[areatest] quit-fallback %s \" rows=W32-11\n"
                 "row W32-11 area=5\n", ids[k], k ? "hlnew" : "hl", ids[k]);
        for (unsigned fallback = 0; fallback < 2; fallback++) {
            CHECK(!at_manifest_parse(&m, text, strlen(text), error, sizeof(error)));
            reset_check(&m.checks[0]);
            struct at_slice slice;
            at_slice_begin(&slice, "0badc0de");
            snprintf(line, sizeof(line), "[areatest] begin %s run=0badc0de", ids[k]); feed(&slice, line);
            snprintf(line, sizeof(line), "[areatest] pid %s 41", ids[k]); feed(&slice, line);
            snprintf(line, sizeof(line), "[areatest] phase %s play", ids[k]); feed(&slice, line);
            for (unsigned n = 0; n < AT_GAME_PLAY_S; n++)
                feed(&slice, "[3d] second pid=41 start_us=0 end_us=1000000 frames=12 intervals=0 avg_us=0 max_us=0 gap_us=0");
            if (fallback) {
                snprintf(line, sizeof(line), "[areatest] quit-fallback %s player_quit_failed", ids[k]); feed(&slice, line);
            } else {
                snprintf(line, sizeof(line), "[areatest] quit-fallback %s player_quit_failed", ids[1-k]); feed(&slice, line);
            }
            feed(&slice, "[win32] exit pid=41 code=00000000 reason=normal");
            snprintf(line, sizeof(line), "[areatest] end %s run=0badc0de", ids[k]); feed(&slice, line);
            (void)at_slice_apply(&slice, &m);
            CHECK(m.checks[0].status == (fallback ? AT_FAIL : AT_PASS));
            if (fallback) CHECK(!strcmp(m.checks[0].reason, "log_reject_seen"));
        }
    }
}
static void test_hl_disc_and_engine_evidence(void)
{
    char error[128],text[1600];
    for (unsigned engine=0;engine<2;engine++) for (unsigned scenario=0;scenario<5;scenario++) {
        snprintf(text,sizeof(text),"format 1\narea 5 games \"Games\"\n"
            "check games.hl kind=game area=5 program=/hl.exe arg=%s "
            "%srows=W32-11\n"
            "row W32-11 area=5\n",engine ? "hlnew" : "hl",engine ?
            "expect=\"[win32] module pid=%PID% name=hw.dll \" "
            "expect=\"[gl] mesa phase=open result=opened error=0 \" "
            "expect=\"[3d] present method=blit reason=drm-swap pid=%PID% \" " : "");
        CHECK(!at_manifest_parse(&m,text,strlen(text),error,sizeof(error)));
        reset_check(&m.checks[0]);
        at_figure(m.checks[0].figures,sizeof(m.checks[0].figures),"disc_drive","E");
        struct at_slice slice;
        at_slice_begin(&slice,"0badc0de");
        feed(&slice,"[areatest] begin games.hl run=0badc0de");
        feed(&slice,"[areatest] pid games.hl 41");
        feed(&slice,"[areatest] phase games.hl play");
        for (unsigned n=0;n<AT_GAME_PLAY_S;n++)
            feed(&slice,"[3d] second pid=41 start_us=0 end_us=1000000 frames=60");
        if (scenario!=2) feed(&slice,"[win32] module pid=41 name=hw.dll preferred=10000000 base=10000000 size=000a0000");
        if (scenario!=3) feed(&slice,"[user 41] [gl] mesa phase=open result=opened error=0 attempts=1 waited_ms=0");
        if (scenario!=4) feed(&slice,"[3d] present method=blit reason=drm-swap pid=41 token=4 generation=3 error=0");
        if (scenario==1) feed(&slice,"[win32] file-fail pid=41 tid=9 api=GetVolumeInformation action=19 error=21 path=\"E:\\\" id=1");
        /* An unrelated process's empty CD drive and an ordinary missing
         * file must not turn a clean game into a CD failure. */
        feed(&slice,"[win32] file-fail pid=42 tid=8 api=GetVolumeInformation action=19 error=21 path=\"E:\\\" id=1");
        feed(&slice,"[win32] file-fail pid=41 tid=9 api=GetVolumeInformation action=19 error=21 path=\"D:\\\" id=1");
        feed(&slice,"[win32] file-fail pid=41 tid=9 api=GetVolumeInformation action=19 error=2 path=\"C:\\\" id=2");
        feed(&slice,"[areatest] end games.hl run=0badc0de");
        (void)at_slice_apply(&slice,&m);
        int fails=scenario==1 || (engine && scenario>=2);
        CHECK(m.checks[0].status==(fails ? AT_FAIL : AT_PASS));
        if (fails) CHECK(!strcmp(m.checks[0].reason,scenario==1 ? "hl_disc_not_ready" : "log_expect_missing"));
    }
    puts("PASS fx-hlaccel CD-not-ready cannot pass; real engine requires hw.dll, opened ICD and GPU presentation");
}
int main(void)
{
    test_hl_disc_and_engine_evidence();
    test_hl_quit_reject();
    test_parse();
    test_rows_and_report();
    test_deadline();
    test_request();
    test_run_record();
    test_slice();
    test_windows();
    test_kernel();
    test_filter();
    test_menu_census();
    test_areafix();
    test_frames_compact();
    test_gfx_predicates();
    test_games();
    test_logon();
    test_animation_duration();
    test_session();
    test_ui();
    test_ui_observations();
    test_t23verify();
    test_wormsmatch_predicates();
    test_q3tab_window_pick();
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("PASS areatest model\n");
    return 0;
}
