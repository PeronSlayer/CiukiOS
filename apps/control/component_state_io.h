/* Read-only view of SYSTEM's recoverable verification snapshot.
 * Include after libc headers. SPDX-License-Identifier: MIT */
#ifndef CP_COMPONENT_STATE_IO_H
#define CP_COMPONENT_STATE_IO_H
#include "../../src/kernel/fs/component_journal.h"
static int component_state_read(const char *root,uint8_t state[COMPONENT_STATE_BYTES],unsigned *pending)
{
    char path[1024];
    struct component_pending *p=calloc(1,sizeof(*p)); if (!p) return -ENOMEM;
    *pending=16384;
    int n=snprintf(path,sizeof(path),"%s%s",root ? root : "",COMPONENT_PENDING);
    int e=n<0 || n>=(int)sizeof(path) ? -ENAMETOOLONG : 0,loaded=0;
    FILE *f=e ? NULL : fopen(path,"rb");
    if (!f && !e && errno!=ENOENT) e=-errno;
    if (f) {
        loaded=1;
        size_t got=fread(p,1,sizeof(*p),f); int extra=fgetc(f);
        e=ferror(f) ? -EIO : got!=sizeof(*p) || extra!=EOF || !component_pending_valid(p) ? -EILSEQ : 0;
        if (fclose(f) && !e) e=-errno;
        if (!e) {
            memcpy(state,p->state,COMPONENT_STATE_BYTES); *pending=p->index;
            n=snprintf(path,sizeof(path),"%s%s",root ? root : "",p->path);
            if (n<0 || n>=(int)sizeof(path)) e=-ENAMETOOLONG;
            else {
                struct stat st;
                if (!stat(path,&st)) state[32+p->index/8]&=(uint8_t)~(1u<<(p->index%8));
                else if (errno!=ENOENT) e=-errno;
            }
        }
    } else if (!e) {
        n=snprintf(path,sizeof(path),"%s/System/SFC.CMP",root ? root : "");
        if (n<0 || n>=(int)sizeof(path)) e=-ENAMETOOLONG;
        else {
            f=fopen(path,"rb");
            if (!f) e=errno==ENOENT ? 0 : -errno;
            else {
                loaded=1;
                size_t got=fread(state,1,COMPONENT_STATE_BYTES,f); int extra=fgetc(f);
                e=ferror(f) ? -EIO : got!=COMPONENT_STATE_BYTES || extra!=EOF ? -EILSEQ : 0;
                if (fclose(f) && !e) e=-errno;
            }
        }
    }
    free(p); return e ? e : loaded;
}
#endif
