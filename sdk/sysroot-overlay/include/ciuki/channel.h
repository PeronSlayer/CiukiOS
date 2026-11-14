/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_CHANNEL_H
#define CIUKI_CHANNEL_H
#include <ciuki/abi.h>
int ciuki_channel_pair(int [2]);
int ciuki_channel_send(int,const struct ciuki_message *,uint32_t);
int ciuki_channel_recv(int,struct ciuki_message *,uint32_t);
/* Wait for the authenticated desktop in this session and return a private
 * channel (timeout_ms=UINT32_MAX waits indefinitely). On shell EOF, close
 * the old channel, call this function, then du3_connect. SHELL_READY asks
 * the client to recreate windows and re-add tray icons. No PID discovery. */
int ciuki_desktop_connect(uint32_t timeout_ms);
int ciuki_wait_word(uint32_t *,uint32_t,const struct ciuki_timespec *,int);
int ciuki_wake_word(uint32_t *,uint32_t);
#endif
