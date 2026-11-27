/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_SDK_PROC_H
#define CIUKI_SDK_PROC_H
#include <ciuki/abi.h>
/* f2-33: process enumeration (call 70) and termination requests (call 71).
 * Records and errors: docs/design/execution-abi.md, f2-33 amendment. */
#define __CIUKI_PROC_VERSION__ 1
/* Environment variable naming the delegated authority descriptor that PID 1
 * installs in the desktop; the desktop passes it to the Task Manager only. */
#define CIUKI_TASKS_ENV "CIUKI_TASKS_FD"
/* Fills one ciuki_proc_system record and then process records in PID order;
 * returns the number of process records written, or -1 with errno. */
int ciuki_proc_list(void *buffer, uint32_t bytes);
/* fx-sshfix: the same list with the logon session of each process
 * (struct ciuki_proc_session_record, 96 bytes: session_id and session_kind
 * 0 none, CIUKI_SECURITY_SESSION_KIND_CONSOLE or _REMOTE). A kernel before
 * fx-sshfix answers 80-byte ciuki_proc_record entries instead: read the
 * first record's version and size. Returns the records written, or -1 with
 * errno. */
int ciuki_proc_list_sessions(void *buffer, uint32_t bytes);
/* fx-b2acc: the same list with the processes that created each process
 * (struct ciuki_proc_creator_record, 112 bytes: the session fields, then
 * creators[0] that started it, creators[1] that started creators[0], ...,
 * fixed when the process was created; ppid names the supervisor once the
 * creator has ended). A kernel before fx-b2acc answers -1 with EINVAL.
 * Returns the records written, or -1 with errno. */
int ciuki_proc_list_creators(void *buffer, uint32_t bytes);
/* SIGTERM or SIGKILL; authority_fd < 0 requests without the delegated
 * authority (descendants only). Returns 0 or -1 with errno. */
int ciuki_proc_terminate(ciuki_pid_t pid, int signo, int authority_fd);
/* STATUS returns 1 in verbose mode, 0 in quiet mode. BEGIN's click timestamp
 * is CLOCK_MONOTONIC in microseconds; other markers use pid and click_us=0.
 * Markers are restricted to the supervisor's desktop and its direct children.
 * Returns 0 (or STATUS's result), or -1 with errno. */
int ciuki_launch_mark(uint32_t event, ciuki_pid_t pid, uint64_t click_us);
#endif
