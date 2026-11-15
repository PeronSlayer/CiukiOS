/* First inspection materializes a synthetic entry as an ordinary link.
 * Subsequent inspections preserve edits under the original launch identity.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_FILES_BUILTIN_SOURCE_H
#define CIUKI_FILES_BUILTIN_SOURCE_H
#include "operations.h"
#include <stdlib.h>
#include "../desktop/builtin_link.h"
static inline int fm_builtin_source(const struct fm_vfs *fs,char out[260],const char *root,const char *program,const char *argument,const char *label)
{
    int e=desk_builtin_path(out,root,program,argument); if (e) return e;
    struct fm_meta meta; e=fs->stat_path(fs->ctx,out,&meta);
    if (!e) return meta.type==FM_FILE ? 0 : -EISDIR;
    if (e!=-ENOENT) return e;
    struct desk_launch_record *r=malloc(sizeof(*r)); uint8_t *bytes=malloc(DESK_LINK_BYTES);
    if (!r || !bytes) { free(r); free(bytes); return -ENOMEM; }
    e=desk_builtin_default(r,program,argument,label);
    char folder[FM_PATH]; if (!e) e=fm_parent(folder,out);
    for (char *p=folder+1;!e;p++) {
        if (*p && *p!='/') continue;
        char c=*p; *p=0;
        e=fs->mkdir(fs->ctx,folder); if (e==-EEXIST) e=0;
        *p=c; if (!c) break;
    }
    unsigned n=e ? 0 : desk_link_encode(r,bytes,DESK_LINK_BYTES);
    if (!e && !n) e=-EINVAL;
    if (!e) e=fm_write_new(fs,out,bytes,n);
    /* Another inspection may have won the exclusive creation. */
    if (e==-EEXIST) e=0;
    free(r); free(bytes); return e;
}
#endif
