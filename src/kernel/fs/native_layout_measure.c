/* Bounded read-only measured tree input, using the production FAT decoder.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <ciuki/sha256.h>
#include "native_layout_measure.h"
#define MEASURE_DEPTH 32u
struct measure_directory { uint32_t cluster,cursor; unsigned prefix; };
static int chain(struct fat_volume *v,uint32_t first,uint8_t *seen,struct nl_tree_measurement *m,struct sha256_ctx *sha)
{
    uint32_t at=first;
    while(at) {
        if(at<2 || at-2>=v->clusters) return -FS_EUCLEAN;
        uint32_t bit=at-2;
        if(seen[bit/8]&(1u<<(bit%8))) return -FS_EUCLEAN;
        seen[bit/8]|=(uint8_t)(1u<<(bit%8)); m->clusters++;
        uint8_t wire[5]={1}; fs_wr32(wire+1,at); sha256_update(sha,wire,5);
        uint32_t next; int e=fat_get_cluster(v,at,&next); if(e) return e;
        if(next>=0x0ffffff8) break;
        at=next; if(!at) return -FS_EUCLEAN;
    }
    uint8_t end=0; sha256_update(sha,&end,1);
    return 0;
}
static int fingerprint(struct fat_volume *v,const struct fat_entry *entry,unsigned prefix,
                         uint8_t *seen,struct nl_tree_measurement *m,struct sha256_ctx *sha,unsigned *units)
{
    uint16_t name[256]; unsigned count;
    if(path_validate_name(entry->name,name,&count)) return -FS_EUCLEAN;
    if(prefix>FS_PATH_CHARS || count>FS_PATH_CHARS-prefix) return -FS_ENAMETOOLONG;
    *units=prefix+count;
    uint8_t wire[32]={0}; size_t bytes=strlen(entry->name);
    fs_wr32(wire,(uint32_t)bytes); fs_wr32(wire+4,entry->first); fs_wr32(wire+8,entry->size);
    wire[12]=entry->attr; wire[13]=entry->times.create_tenths;
    fs_wr16(wire+14,entry->times.create_date); fs_wr16(wire+16,entry->times.create_time);
    fs_wr16(wire+18,entry->times.access_date); fs_wr16(wire+20,entry->times.write_date);
    fs_wr16(wire+22,entry->times.write_time); fs_wr32(wire+24,(uint32_t)strlen(entry->alias));
    sha256_update(sha,wire,sizeof(wire)); sha256_update(sha,entry->name,bytes);
    sha256_update(sha,entry->alias,strlen(entry->alias));
    int e=chain(v,entry->first,seen,m,sha); if(e) return e;
    if(entry->attr&FAT_ATTR_DIR) {
        if(!entry->first || m->directories==UINT64_MAX) return -FS_EUCLEAN;
        m->directories++; return 0;
    }
    if((entry->size && !entry->first) || m->files==UINT64_MAX || UINT64_MAX-m->bytes<entry->size) return -EOVERFLOW;
    m->files++; m->bytes+=entry->size;
    uint8_t data[512]; struct fat_cursor cursor={0};
    for(uint64_t off=0;off<entry->size;) {
        size_t want=entry->size-off>sizeof(data)?sizeof(data):(size_t)(entry->size-off),done=0;
        e=fat_read_cursor(v,entry,&cursor,off,data,want,&done); if(e) return e;
        if(done!=want) return -FS_EIO;
        sha256_update(sha,data,done); off+=done;
    }
    return 0;
}
int fat_layout_measure_tree(struct fat_volume *v,const struct fat_entry *root,unsigned prefix,
                             uint8_t *seen,size_t seen_bytes,struct nl_tree_measurement *out)
{
    if(!v || !root || !seen || !out || !v->mounted || v->type!=32 ||
       seen_bytes<((size_t)v->clusters+7)/8) return -FS_EINVAL;
    struct measure_directory *stack=fs_alloc(sizeof(*stack)*MEASURE_DEPTH); if(!stack) return -FS_ENOMEM;
    memset(seen,0,((size_t)v->clusters+7)/8);
    uint64_t sequence=v->mutation_sequence; uint32_t media=v->dev->media_generation;
    bool strict=v->strict_names; v->strict_names=true;
    struct nl_tree_measurement measured={0}; struct sha256_ctx sha; sha256_init(&sha);
    unsigned depth=0,units=0;
    int e=fingerprint(v,root,prefix,seen,&measured,&sha,&units);
    if(!e && root->attr&FAT_ATTR_DIR) stack[depth++]=(struct measure_directory){root->first,0,units+1};
    struct fat_entry entry;
    while(!e && depth) {
        struct measure_directory *d=&stack[depth-1];
        e=fat_next(v,d->cluster,&d->cursor,&entry);
        if(e==-FS_ENOENT) { uint8_t end=0; sha256_update(&sha,&end,1); depth--; e=0; continue; }
        if(e) break;
        if(path_equal(entry.alias,".") || path_equal(entry.alias,"..")) continue;
        e=fingerprint(v,&entry,d->prefix,seen,&measured,&sha,&units); if(e) break;
        if(entry.attr&FAT_ATTR_DIR) {
            if(depth==MEASURE_DEPTH) { e=-FS_ELOOP; break; }
            stack[depth++]=(struct measure_directory){entry.first,0,units+1};
        }
    }
    if(!e && (sequence!=v->mutation_sequence || media!=v->dev->media_generation || v->dev->quarantined)) e=-FS_EAGAIN;
    v->strict_names=strict; fs_free(stack);
    if(!e) { sha256_final(&sha,measured.sha256); *out=measured; }
    return e;
}
