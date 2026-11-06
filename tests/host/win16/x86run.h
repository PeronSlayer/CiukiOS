/* f5-19b wave 2: executing RUN backend for host tests (x86run.c).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_TEST_WIN16_X86RUN_H
#define CIUKI_TEST_WIN16_X86RUN_H
#include "../../../sdk/win16/rt/rt16.h"
struct x86run { struct w16_mock *mock; unsigned long long executed, limit; unsigned events; };
extern const struct w16_run_ops x86run_ops;   /* cookie: struct x86run */
void x86run_init(struct x86run *, struct w16_mock *);
void x86run_done(void);
#endif
