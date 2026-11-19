/* Shared across Duktape heaps, admitted before allocation. SPDX-License-Identifier: MIT */
#ifndef CIUKI_JS_MEMORY_H
#define CIUKI_JS_MEMORY_H
#include <stdbool.h>
#include <stddef.h>
void *ciuki_js_alloc(size_t);
void *ciuki_js_realloc(void *,size_t);
void ciuki_js_free(void *);
size_t ciuki_js_charged(void);
size_t ciuki_js_peak(void);
/* Charge `bytes` to the ledger for a heap that is not allocated through ciuki_js_alloc (a worker's own runtime, which has a memory
 * limit of exactly this size); false when the budget does not admit it. UI thread only. */
bool ciuki_js_reserve(size_t bytes);
void ciuki_js_unreserve(size_t bytes);   /* fx-browser2-js */
/* Budget left (the budget is re-read from free memory while nothing is
 * charged) and the number of refused allocations, for heap setup checks. */
size_t ciuki_js_available(void);
unsigned long ciuki_js_refusals(void);
/* Set by the exit report just before netsurf_exit(): on the target the
 * Duktape heaps are then left to the process teardown (patch 0012). */
extern bool ciuki_js_exiting;
#endif
