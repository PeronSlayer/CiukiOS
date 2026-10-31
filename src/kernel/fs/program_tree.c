/* SPDX-License-Identifier: GPL-2.0-only */
#include "program_tree.h"
#define PROGRAM_DEPTH 16u
#define PROGRAM_ENTRIES 16384u
struct frame { struct fat_entry entry; uint32_t cursor; bool counted; };
static const char *const names[]={"WOLF3D","DOOM","QUAKE","WAR2","DUKE3D"};
const char *program_tree_name(unsigned game)
{ return game && game<=sizeof(names)/sizeof(*names) ? names[game-1] : 0; }
/* fx-accuninst: an MS-DOS program file, by its 8.3 extension. */
static bool program_file(const struct fat_entry *e)
{
    const char *n=e->alias[0] ? e->alias : e->name, *dot=0;
    for (const char *p=n;*p;p++) if (*p=='.') dot=p;
    return dot && (path_equal(dot,".EXE") || path_equal(dot,".COM") || path_equal(dot,".BAT"));
}
/* The stack is allocated before any FAT access (an allocation failure
 * changes nothing, as before). */
static int walk_from(struct fat_volume *v,const char *root_name,const struct fat_entry *top,bool remove,uint32_t *size,unsigned *programs)
{
    if(!v || !size || (!top && !root_name))return -FS_EINVAL;
    *size=0; if(programs)*programs=0;
    if(remove && v->readonly)return -FS_EROFS;
    size_t bytes=sizeof(struct frame)*PROGRAM_DEPTH;
    struct frame *stack=fs_contig_alloc(bytes);if(!stack)return -FS_ENOMEM;
    memset(stack,0,bytes);
    int e=0;
    if(top)stack[0].entry=*top;
    else {
        e=fat_lookup(v,v->root,root_name,&stack[0].entry);
        if(!e && !(stack[0].entry.attr&FAT_ATTR_DIR))e=-FS_ENOTDIR;
    }
    unsigned depth=e ? 0 : 1,budget=PROGRAM_ENTRIES;
    uint64_t total=0;
    if(!e && programs && !(stack[0].entry.attr&FAT_ATTR_DIR) && program_file(&stack[0].entry))(*programs)++;
    while(depth && !e) {
        struct frame *f=&stack[depth-1];
        if(!f->counted) {
            f->counted=true;
            uint32_t c=f->entry.first,chain_budget=v->clusters;
            while(c>=2 && c<v->clusters+2) {
                if(!chain_budget--){e=-FS_ELOOP;break;}
                total+=(uint32_t)v->spc*512u;
                e=fat_get_cluster(v,c,&c);if(e)break;
            }
            if(e)break;
        }
        struct fat_entry child;
        if(f->entry.attr&FAT_ATTR_DIR) {
            e=fat_next(v,f->entry.first,&f->cursor,&child);
            if(!e) {
                if(path_equal(child.alias,".") || path_equal(child.alias,".."))continue;
                if(!budget-- || depth==PROGRAM_DEPTH){e=-FS_ELOOP;break;}
                if(programs && !(child.attr&FAT_ATTR_DIR) && program_file(&child))(*programs)++;
                stack[depth++]=(struct frame){.entry=child};continue;
            }
            if(e!=-FS_ENOENT)break;
            e=0;
        }
        if(remove)e=fat_remove(v,&f->entry,(f->entry.attr&FAT_ATTR_DIR)!=0);
        depth--;
    }
    if(!e && total>UINT32_MAX)e=-FS_EFBIG;
    if(!e)*size=(uint32_t)total;
    fs_contig_free(stack,bytes);return e;
}
int program_tree_walk(struct fat_volume *v,const struct fat_entry *top,bool remove,uint32_t *size,unsigned *programs)
{ return top ? walk_from(v,0,top,remove,size,programs) : -FS_EINVAL; }
int program_tree(struct fat_volume *v,unsigned game,bool remove,uint32_t *size)
{
    const char *name=program_tree_name(game);
    if(!v || !size || !name)return -FS_EINVAL;
    return walk_from(v,name,0,remove,size,0);
}
