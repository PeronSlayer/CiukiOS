/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_SPAWN_H
#define CIUKI_SPAWN_H
#include <ciuki/abi.h>
ciuki_pid_t ciuki_spawn(const char *,char *const [],char *const [],const struct ciuki_spawn_fd *,uint32_t,uint32_t);
/* Same inheritance, authority and error convention as ciuki_spawn. cwd is
 * copied with argv and resolved as the unpublished child; NULL inherits.
 * The calling process's cwd is unchanged, including when creation fails. */
ciuki_pid_t ciuki_spawn_cwd(const char *,char *const [],char *const [],const struct ciuki_spawn_fd *,uint32_t,uint32_t,const char *);
#endif
