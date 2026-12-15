/* SPDX-License-Identifier: MIT -- desktop-private, no renderer or SDK ABI. */
#ifndef CIUKI_FIRSTBOOT_GAMES_H
#define CIUKI_FIRSTBOOT_GAMES_H
#include <stddef.h>
#include <stdint.h>
int fb_register_games(const char *, int (*)(void *,unsigned,int,uint32_t *), void *, char *, size_t);
/* The desktop also publishes visibility from the same complete snapshot. */
int desk_register_games(const char *, int (*)(void *,unsigned,int,uint32_t *), void *, unsigned *, char *, size_t);
#endif
