/* SPDX-License-Identifier: MIT
 * fx-acctpics: the session account's picture for the shell (Start menu Log
 * Off item, Log Off confirmation). Native desktop only (account_picture_
 * query.c, linked by build_desktop.py); the symbols are weak so the host
 * harnesses that compile shell.c or logon_session.c without it keep the
 * generic log-off icon. */
#ifndef CIUKI_DESKTOP_ACCOUNT_PICTURE_QUERY_H
#define CIUKI_DESKTOP_ACCOUNT_PICTURE_QUERY_H
#include <stddef.h>

/* Start one background ACCOUNTS LIST (the Control Panel's CPA_READ) unless
 * one runs or the last one started under two seconds ago; wake(ctx) when it
 * ends. 0 started or not needed, -errno. */
int desk_account_picture_refresh(void (*wake)(void *), void *ctx) __attribute__((weak));
/* The latest answer as a libdeskui icon name, "account-picture:<name>" (the
 * account's picture or its uid's default); 1 when *out changed, 0 when it
 * did not or no answer has arrived (out keeps its value). */
int desk_account_picture_icon(char *out, size_t size) __attribute__((weak));
#endif
