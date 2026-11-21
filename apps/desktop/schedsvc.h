/* SPDX-License-Identifier: MIT
 * G30 scheduler service (SY-7). A worker thread owns the schedule file
 * (SS_PATH) and the pure service step of apps/systools/service.c; the frame
 * thread owns launching, through the desktop's existing launcher
 * (desk_task_launch), so a scheduled program starts exactly as one chosen
 * from the Programs menu. Failures reach the user as the shell's error
 * notice; the recorded last run is the time the desktop started the task. */
#ifndef CIUKI_DESKTOP_SCHEDSVC_H
#define CIUKI_DESKTOP_SCHEDSVC_H
#include <stddef.h>
#include <stdint.h>
struct desktop;
struct desk_schedsvc;
#define DESK_SCHED_POLL_MS 30000u
#define DESK_SCHED_QUEUE 8u
/* Starts the worker (0 or an errno); NULL-safe and idempotent. */
int desk_schedsvc_start(struct desktop *);
/* Frame thread: launches what the worker queued; the worker polls every DESK_SCHED_POLL_MS. */
void desk_schedsvc_tick(struct desktop *);
void desk_schedsvc_stop(struct desktop *);
/* Test seams: replace the file, clock and launcher of a service created by desk_schedsvc_create. */
struct desk_schedsvc_io {
    void *ctx;
    int (*load)(void *, char *text, size_t cap, size_t *length);
    int (*save)(void *, const char *text, size_t length);
    int64_t (*now_minutes)(void *);
    int (*launch)(void *, const char *program, const char *argument);   /* frame thread; >0 pid, 0 deferred spawn, or -errno */
    void (*failed)(void *, const char *program, int error);             /* frame thread, after a launch error */
};
struct desk_schedsvc *desk_schedsvc_create(const struct desk_schedsvc_io *);
/* One synchronous worker step (the thread calls this every poll); returns tasks queued, or -errno. */
int desk_schedsvc_step(struct desk_schedsvc *);
/* One synchronous frame-thread step: launches every queued task through io->launch; returns how many. */
unsigned desk_schedsvc_drain(struct desk_schedsvc *);
int desk_schedsvc_run(struct desktop *, const char *name);
void desk_schedsvc_bind(struct desk_schedsvc *, struct desktop *); /* before starting a worker */
void desk_schedsvc_conditions(struct desk_schedsvc *, unsigned idle_minutes, int ac);
/* fx-schtasks (frame thread): the session facts the event triggers wait for. `ready` is 1 once the desktop is up (the
 * first frame is presented and, on a logon session, LOGON has the readiness); the At Start, At Logon and When idle tasks
 * are held until then. `boot_minutes` is the local time of this boot in minutes since 1970-01-01, or < 0 when unknown
 * (At Start then runs once per session). A service made by desk_schedsvc_create is ready until told otherwise; the
 * desktop's own (desk_schedsvc_start) is held until its first tick says ready. */
void desk_schedsvc_session(struct desk_schedsvc *, int ready, int64_t boot_minutes);
/* The session's idle time in whole minutes, from the idle sources the power timers (last input) and the screen saver
 * (its idle clock, which also restarts while the saver is suppressed) keep: the time since the later of the two, and not
 * before `since_ns`, when the desktop became ready (a session that has seen no input yet is not idle from the boot). */
unsigned desk_schedsvc_idle_minutes(uint64_t now_ns, uint64_t last_input_ns, uint64_t saver_idle_ns, uint64_t since_ns);
void desk_schedsvc_completed(struct desktop *, unsigned token, int result);
void desk_schedsvc_exited(struct desktop *, uint32_t pid, int status);
void desk_schedsvc_destroy(struct desk_schedsvc *);
#endif
