/* SPDX-License-Identifier: MIT
 * The real framebuffer scheduler on a deterministic monotonic clock. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include "utils/errors.h"
#include "framebuffer/schedule.h"

static uint64_t tick = 1000000000ull;
static unsigned calls, repeats;
static char order[16];
int __wrap_clock_gettime(clockid_t id, struct timespec *out)
{
	assert(id == CLOCK_MONOTONIC);
	out->tv_sec = tick / 1000000000ull;
	out->tv_nsec = tick % 1000000000ull;
	return 0;
}
void nslog_log(const char *file, const char *func, int line, const char *format, ...)
{ (void)file; (void)func; (void)line; (void)format; }
static void mark(void *value)
{ assert(calls < sizeof(order)); order[calls++] = *(const char *)value; }
static void continuation(void *value)
{
	mark(value);
	if (++repeats < 3) assert(framebuffer_schedule(0, continuation, value) == NSERROR_OK);
}
static void cancel_other(void *value)
{ assert(framebuffer_schedule(-1, mark, value) == NSERROR_OK); }
int main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	static char a = 'A', b = 'B';
	assert(schedule_run() == -1);
	assert(framebuffer_schedule(0, mark, &a) == NSERROR_OK);
	assert(schedule_run() == 0 && calls == 1); /* deadline equality is due */
	assert(schedule_run() == -1);
	calls = 0;
	assert(framebuffer_schedule(0, mark, &a) == NSERROR_OK);
	assert(framebuffer_schedule(0, continuation, &b) == NSERROR_OK);
	for (unsigned i = 0; i < 4; i++) { tick += 1000000; assert(schedule_run() == 0); }
	assert(calls == 4 && order[0] == 'A' && order[1] == 'B');
	assert(schedule_run() == -1);
	/* A newer continuation must not jump ahead of an older expired timer. */
	calls = repeats = 0;
	assert(framebuffer_schedule(1, mark, &a) == NSERROR_OK);
	tick += 2000000;
	assert(framebuffer_schedule(0, continuation, &b) == NSERROR_OK);
	for (unsigned i = 0; i < 4; i++) { tick += 1000000; assert(schedule_run() == 0); }
	assert(calls == 4 && order[0] == 'A');
	/* Sub-millisecond residuals must sleep until the timer, not spin. */
	assert(framebuffer_schedule(1, mark, &a) == NSERROR_OK);
	tick += 500000;
	assert(schedule_run() == 1);
	tick += 500000;
	assert(schedule_run() == 0 && schedule_run() == -1);
	/* Cancellation from a callback, and replacing the same callback/context. */
	assert(framebuffer_schedule(0, cancel_other, &a) == NSERROR_OK);
	assert(framebuffer_schedule(0, mark, &a) == NSERROR_OK);
	assert(schedule_run() == 0 && schedule_run() == -1);
	assert(framebuffer_schedule(100, mark, &a) == NSERROR_OK);
	assert(framebuffer_schedule(1, mark, &a) == NSERROR_OK);
	assert(schedule_run() == 1);
	tick += 1000000;
	assert(schedule_run() == 0 && schedule_run() == -1);
	puts("PASS framebuffer scheduler: deadline equality, FIFO ties, overdue timers, bounded continuations, rounded waits, cancellation and replacement");
	return 0;
}
