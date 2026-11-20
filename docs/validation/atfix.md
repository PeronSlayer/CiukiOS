# atfix: the area self-test never received its request

Trial machine, update upd12f (build 9d1552db1), 2026-11-19 22:06: `ciuki-areatest start` wrote
`/System/Settings/areatest.req`, the desktop logged `[desktop] areatest request id=... launch=0`,
the program opened and showed "No self-test request for this run." and exited after 5 s.

## Cause

`desk_areatest_poll` (apps/desktop/areatest_desk.c) started the program with
`desk_task_launch(d, "areatest", "--request=<id>")`. That launcher stores the word in `d->launch_arg`,
and `launch_prepare` (apps/desktop/desktop.c, around line 738) copies `launch_arg` into the child's argv
only for graphical programs that take a file or a page (`kind`, `takes_file`, dosbox, netshare, welcome
argument). `areatest` is none of those (it is not in the catalog's file-taking set), so the child's argv
was `{areatest}`: `request_id` stayed NULL and `main()` (apps/areatest/areatest_main.c) printed the
refusal. The vector launcher `desk_task_launch_args` always appends its words
(`d->launch_argv`, desktop.c line 742). The settings file was never the problem: the desktop read it
itself, and the program's read happened after the id check had already failed in practice.

Same class: any caller handing a single `argument` to a program outside that set loses it silently. The
only such caller in this area was the watcher; `desk_areatest_launch` (a selftest client's LAUNCH) keeps
the single-argument path for catalogue programs, whose semantics it relies on.

## Fix

- apps/areatest/model.c, model.h: `at_request_args` / `at_request_from_args` hand the whole request over
  as four words (`--request=<id> --time=<unix> --only=<csv|->  --standby=<0|1>`) and parse them with the
  same validation as the request file (`at_request_parse`). Id and time are required, duplicates refused.
- apps/desktop/areatest_desk.c: `desk_areatest_start` launches through `desk_task_launch_args`; the poll
  calls it. The claim (`selftest` client) is unchanged.
- apps/areatest/areatest_main.c: no read of `/System/Settings/areatest.req`; the request comes from argv.
  A launch without it (stale `--request=<id>` only, or none) still exits with the refusal, and the desktop
  still refuses the AREATEST queries of any client it did not start for a request.
- apps/desktop/desktop.c: `areatest_desk.h` is included on host builds too (it was inside `__ifdef __i386__`,
  which broke the host launcher harness; the header's weak pragmas make it safe).

## Tests

- tests/host/areatest/model_test.c: argv round trip and refusals.
- tests/host/desktop/areatest_launch_test.h (`--areatest-launch` of shell_launch_test.c, run by
  tests/host/desktop/test_desktop.py::test_shell_launcher): production `desk_areatest_start` ->
  `desk_task_launch_args` -> `launch_prepare` -> spawn seam -> the child's argv -> `at_request_from_args`.
  It also asserts the cause: `desk_task_launch(d, "areatest", "--request=...")` yields no such word.
- tests/host/test_area_selftest.py `RequestHandover`: the source stays on the vector launcher, and the
  program does not read the settings file.

Sources: none external (kernel-independent launch plumbing).
