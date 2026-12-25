/* SPDX-License-Identifier: GPL-2.0-only
 * upd13c: the stockapps WordPad case builds WordPad with replay_base.h, which selects
 * the CiukiOS paths of apps/libprint/print.c (fx-pointprint). Opening the Read Me never
 * prints, so a driver-renderer spawn is an unexpected side effect here. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <ciuki/spawn.h>
ciuki_pid_t ciuki_spawn_cwd(const char *path,char *const argv[],char *const env[],const struct ciuki_spawn_fd *mapping,uint32_t count,uint32_t flags,const char *cwd)
{
    (void)path;(void)argv;(void)env;(void)mapping;(void)count;(void)flags;(void)cwd;
    assert(!"unexpected renderer spawn while opening the Read Me");errno=ENOSYS;return -1;
}
