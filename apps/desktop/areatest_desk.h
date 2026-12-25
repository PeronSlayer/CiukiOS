/* fx-area-selftest: the desktop's part of the area self-test
 * (docs/design/area-selftest.md). SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKTOP_AREATEST_DESK_H
#define CIUKI_DESKTOP_AREATEST_DESK_H
#include <stddef.h>
#include <stdint.h>
struct desktop;
struct desk_packet;
/* Main loop, about every two seconds: on a machine whose trial.cfg enables
 * the SSH service only, a fresh /System/Settings/areatest.req (written by an
 * administrator's ciuki-areatest) starts /Programs/areatest exactly once per
 * request id, one run at a time (fx-sshchk item 6: the durable run record
 * AT_RUN_PATH consumes the id before the launch; a request that arrives
 * while a run is running is recorded as refused; AT_CANCEL_PATH cancels a
 * pending or running request). Elsewhere it reads trial.cfg once and does
 * nothing more. */
void desk_areatest_poll(struct desktop *);
/* launch_bind: 1 exactly once for the areatest launch the watcher started
 * (that client becomes `selftest`), else 0. */
int desk_areatest_claim(const char *program);
struct at_request;
/* Starts /Programs/areatest with the request on argv (atfix). */
int desk_areatest_start(struct desktop *, const struct at_request *);
/* A pending trial request waits for the user's interactive session to end. */
const char *desk_areatest_busy(const struct desktop *, uint32_t *pid);
int desk_areatest_interrupted(const struct desktop *);
#pragma weak desk_areatest_interrupted
/* fx-areafix item 2: 0 when the self-test's request `what` may run, else
 * -EBUSY with a log line saying why (the reason of desk_areatest_busy). `cleanup`: the request only ends or releases what
 * the self-test started itself, allowed even while a user's session holds
 * the desktop. */
int desk_areatest_admit(struct desktop *, const char *what, uint32_t target, int cleanup);
/* 1 when the area self-test launched PID (its client's origin or the
 * launcher's live record). */
int desk_areatest_selftest_pid(const struct desktop *, uint32_t pid);
/* fx-areafix item 1: 1 while a self-test run is active (this desktop's run
 * record says running, or its driver is connected). */
int desk_areatest_active(const struct desktop *);
#pragma weak desk_areatest_admit
#pragma weak desk_areatest_selftest_pid
#pragma weak desk_areatest_active
/* DESK_AREATEST from client index i (protocol.h). */
void desk_areatest_request(struct desktop *, int i, const struct desk_packet *);
/* The LAUNCH of a selftest client: "shell-open" with an absolute path opens
 * it through the shell; an argument with spaces becomes several arguments. */
int desk_areatest_launch(struct desktop *, const char *program, const char *argument);
/* 1 while a frame script it started has not answered yet. */
int desk_areatest_frames_pending(void);
/* Delivers the script's answer ("[selftest] desktop_frames ...") to the
 * client that started it (dropped when that client has gone). */
void desk_areatest_frames_answer(struct desktop *, const char *line, size_t length);
int desk_areatest_scope_allows(const struct desktop *,int);
void desk_areatest_scope_end(struct desktop *);
int desk_areatest_settings_idle(struct desktop *);
#pragma weak desk_areatest_scope_allows
#pragma weak desk_areatest_scope_end
#pragma weak desk_areatest_settings_idle
/* Weak: host builds of client.c/desktop.c without this file see NULL. */
#pragma weak desk_areatest_poll
#pragma weak desk_areatest_claim
#pragma weak desk_areatest_start
#pragma weak desk_areatest_request
#pragma weak desk_areatest_launch
#pragma weak desk_areatest_frames_pending
#pragma weak desk_areatest_frames_answer
#endif
