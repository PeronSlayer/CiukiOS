/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_FILES_FOLDER_WINDOW_H
#define CIUKI_FILES_FOLDER_WINDOW_H
#include "model.h"
#include "../desktop/protocol.h"
#include <errno.h>
#include <string.h>

/* UI-thread publication. On queue pressure the next idle turn retries from
 * zero; the receiver cannot use an incomplete identity. No filesystem I/O. */
static inline int files_folder_send(const char *path, unsigned opcode, uint32_t flags,
                                      int (*queue)(void *, const struct ciuki_message *), void *ctx)
{
    size_t total=flags ? strlen(path) : 0;
    if (total>=FM_PATH) return -ENAMETOOLONG;
    if (flags && !desk_utf8_valid((const uint8_t *)path,(unsigned)total)) return -EINVAL;
    for (size_t offset=0;;) {
        size_t bytes=total-offset; if (bytes>DESK_ARG_MAX) bytes=DESK_ARG_MAX;
        struct ciuki_message m;
        desk_message(&m,opcode,16+(unsigned)bytes); m.data[0]=DESK_SHELL_VERSION;
        desk_put32(m.data+4,(uint32_t)offset); desk_put32(m.data+8,(uint32_t)total); desk_put32(m.data+12,flags);
        memcpy(m.data+16,path+offset,bytes);
        int r=queue(ctx,&m); if (r) return r;
        offset+=bytes; if (offset==total) return 0;
    }
}
static inline int files_folder_publish(const char *path, int folder,
                                      int (*queue)(void *, const struct ciuki_message *), void *ctx)
{
    if (folder && !desk_utf8_valid((const uint8_t *)path,(unsigned)strlen(path))) folder=0;
    return files_folder_send(path,DESK_FOLDER_PATH,folder ? 1u : 0u,queue,ctx);
}
#endif
