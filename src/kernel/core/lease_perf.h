/* Private diagnostics, no user ABI. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LEASE_PERF_H
#define CIUKI_LEASE_PERF_H
#include <stdint.h>
#include <stdbool.h>
struct uaddr;
bool ua_profile_word(struct uaddr *,uint32_t,uint32_t *) __attribute__((weak));
uint32_t w32_profile_crt(uint32_t pid) __attribute__((weak));
void lease_perf_begin(uint32_t,uint32_t,uint32_t,uint32_t) __attribute__((weak));
void lease_perf_end(uint32_t) __attribute__((weak));
void lease_perf_syscall(uint32_t,uint64_t,uint32_t,uint32_t) __attribute__((weak));
void lease_perf_fault(uint32_t) __attribute__((weak));
void lease_perf_vm(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,int32_t) __attribute__((weak)); /* fx-hlplay round 2 */
void lease_perf_file(uint32_t,uint32_t,uint32_t,uint64_t) __attribute__((weak));
void lease_perf_path(uint32_t,uint32_t,uint32_t,const char *) __attribute__((weak));
#endif
