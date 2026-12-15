/* SPDX-License-Identifier: MIT */
/* Test-only bridge to the installed desktop consumer, never a public ABI. */
#ifndef ISO_DESKTOP_CONSUMER_H
#define ISO_DESKTOP_CONSUMER_H
#include <ciuki/abi.h>
void iso_desktop_begin(int);
void iso_desktop_drain(int (*)(int,struct ciuki_input_event *,uint32_t),
                       const struct ciuki_input_event *,unsigned);
void iso_desktop_end(void);
#endif
