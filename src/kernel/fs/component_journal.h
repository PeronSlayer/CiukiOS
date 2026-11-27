/* Private on-disk Windows Setup intent, shared with its read-only consumers.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_COMPONENT_JOURNAL_H
#define CIUKI_COMPONENT_JOURNAL_H
#include <ciuki/sha256.h>
#define COMPONENT_STATE_BYTES 2080u
#define COMPONENT_PENDING "/System/SFC.PND"
#define COMPONENT_PREPARE "/System/SFC.PNT"
#define COMPONENT_STAGE "/System/SFC.CPN"
struct component_pending {
    uint8_t state[COMPONENT_STATE_BYTES];
    char magic[8];
    uint32_t index;
    char component[32];
    char path[260];
    uint8_t checksum[32];
};
static inline void component_pending_seal(struct component_pending *p)
{ sha256(p, offsetof(struct component_pending, checksum), p->checksum); }
static inline int component_pending_valid(const struct component_pending *p)
{
    const char magic[]="CICMPND1";
    uint8_t hash[32]; unsigned id=0,path=0;
    for (unsigned i=0;i<8;i++) if (p->magic[i]!=magic[i]) return 0;
    for (unsigned i=0;i<sizeof(p->component);i++) id|=!p->component[i];
    for (unsigned i=0;i<sizeof(p->path);i++) path|=!p->path[i];
    if (!id || !path || !p->component[0] || p->path[0]!='/' || p->index>=16384 ||
        !(p->state[32+p->index/8]&(1u<<(p->index%8)))) return 0;
    sha256(p, offsetof(struct component_pending, checksum), hash);
    for (unsigned i=0;i<32;i++) if (hash[i]!=p->checksum[i]) return 0;
    return 1;
}
#endif
