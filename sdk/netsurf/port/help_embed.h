/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETSURF_HELP_EMBED_H
#define CIUKI_NETSURF_HELP_EMBED_H
#include <stdbool.h>
#include <ciuki/abi.h>
extern unsigned ciuki_help_width __attribute__((weak));
extern unsigned ciuki_help_height __attribute__((weak));
extern int ciuki_help_store __attribute__((weak));
static inline bool ciuki_browser_embedded(void)
{ return &ciuki_help_width && ciuki_help_width; }
int ciuki_help_arguments(const char *);
int ciuki_help_next(int,struct ciuki_message *,unsigned) __attribute__((weak));
void ciuki_help_turn(void) __attribute__((weak));
struct nsurl;
void ciuki_help_location(struct nsurl *);
int ciuki_help_fetch_register(void);
#endif
