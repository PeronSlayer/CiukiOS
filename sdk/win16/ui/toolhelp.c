/* TOOLHELP enumerates the real objects of this containment group.
 * Never the host's native process addresses or another group's selectors.
 * SPDX-License-Identifier: MIT */
#include "runtime_binding.h"
static void string(char *out,unsigned cap,const char *in) {
    unsigned i=0;for(;i+1<cap && in[i];i++)out[i]=in[i];out[i]=0;
}
static int sized(struct w16ui_binding *b,uint32_t p,uint32_t size) {
    uint32_t guest;
    return w16ui_read(b->ui,p,&guest,4) && guest==size;
}
int w16ui_runtime_toolhelp(void *opaque,unsigned ordinal,const uint32_t *a,uint32_t *out) {
    struct w16ui_binding *b=opaque;struct w16ui *c=b->ui;*out=0;
    if(ordinal>=56 && ordinal<=58) {
        struct w16_local_heap *heap=b->local;
        if(!heap)return w16ui_fail(c,50,"win16-toolhelp-local-unbound");
        uint16_t selector=(uint16_t)a[1];
        struct w16_localentry entry={.size=sizeof(entry)};unsigned start=0;
        if(ordinal==58) {
            if(!w16ui_read(c,a[0],&entry,sizeof(entry)) || entry.size!=sizeof(entry))return w16ui_fail(c,87,"win16-toolhelp-local-size");
            selector=entry.heap;if(!entry.next)return 1;
            start=heap->blocks_used;
            for(unsigned i=0;i<heap->blocks_used;i++)if(heap->blocks[i].offset==entry.next){start=i;break;}
        }
        if(selector!=heap->selector && selector!=(uint16_t)(heap->selector-1))return 1;
        if(ordinal==56) {
            struct w16_localinfo info={.size=sizeof(info),.items=heap->blocks_used};
            if(!sized(b,a[0],sizeof(info)))return w16ui_fail(c,87,"win16-toolhelp-localinfo-size");
            *out=1;return w16ui_write(c,a[0],&info,sizeof(info));
        }
        if(!sized(b,a[0],sizeof(entry)))return w16ui_fail(c,87,"win16-toolhelp-local-size");
        if(start>=heap->blocks_used)return 1;
        const struct w16_local_block *block=&heap->blocks[start];
        uint16_t handle=block->used?(block->handle?block->handle:block->offset):0;
        entry=(struct w16_localentry){.size=sizeof(entry),.handle=handle,.address=block->offset,.bytes=block->bytes,
            .flags=!block->used?2:block->handle?4:1,.locks=block->handle?(w16_local_flags(heap,block->handle)&255):0,
            .type=block->used?0:255,.heap=heap->selector,.next=start+1<heap->blocks_used?heap->blocks[start+1].offset:0};
        *out=1;return w16ui_write(c,a[0],&entry,sizeof(entry));
    }
    if(ordinal>=59 && ordinal<=62) {
        struct w16_moduleentry entry={.size=sizeof(entry)};
        if(!b->loader || !sized(b,a[0],sizeof(entry)))return w16ui_fail(c,87,"win16-toolhelp-module-size");
        unsigned start=0;char name[W16_MODULE_NAME];
        if(ordinal==60) {
            if(!w16ui_read(c,a[0],&entry,sizeof(entry)))return 0;
            if(!entry.next)return 1;
            start=W16_MODULES_MAX;
            for(unsigned i=0;i<W16_MODULES_MAX;i++)if(b->loader->modules[i].state && b->loader->modules[i].handle==entry.next){start=i;break;}
        }
        if(ordinal==61) {
            unsigned i=0;
            unsigned limit=65536u-(a[1]&65535);if(limit>sizeof(name))limit=sizeof(name);
            for(;i<limit;i++){if(!w16ui_read(c,a[1]+i,name+i,1))return 0;if(!name[i])break;}
            if(i==limit)return 1;
            uint32_t slot;if(w16_ldr_find(b->loader,name,&slot))return 1;start=slot;
        }
        for(unsigned i=start;i<W16_MODULES_MAX;i++) {
            const struct w16_module *m=&b->loader->modules[i];
            if(!m->state || (ordinal==62 && m->handle!=a[1]))continue;
            uint16_t next=0;
            for(unsigned j=i+1;j<W16_MODULES_MAX;j++)if(b->loader->modules[j].state){next=b->loader->modules[j].handle;break;}
            entry=(struct w16_moduleentry){.size=sizeof(entry),.module=m->handle,.usage=m->usage,.next=next};
            string(entry.name,sizeof(entry.name),m->name);string(entry.path,sizeof(entry.path),m->path);
            *out=1;return w16ui_write(c,a[0],&entry,sizeof(entry));
        }
        return 1;
    }
    if(ordinal>=63 && ordinal<=65) {
        struct w16_taskentry entry={.size=sizeof(entry)};
        if(!sized(b,a[0],sizeof(entry)))return w16ui_fail(c,87,"win16-toolhelp-task-size");
        unsigned start=0;
        if(ordinal==64) {
            if(!w16ui_read(c,a[0],&entry,sizeof(entry)))return 0;
            if(!entry.next)return 1;
            start=b->task_count;
            for(unsigned i=0;i<b->task_count;i++)if((b->tasks[i].flags&W16_TASK_LIVE) && b->tasks[i].handle==entry.next){start=i;break;}
        }
        for(unsigned i=start;i<b->task_count;i++) {
            const struct w16_task *t=&b->tasks[i];
            if(!(t->flags&W16_TASK_LIVE) || (ordinal==65 && t->handle!=a[1]))continue;
            uint16_t next=0;
            for(unsigned j=i+1;j<b->task_count;j++)if(b->tasks[j].flags&W16_TASK_LIVE){next=b->tasks[j].handle;break;}
            /* This runtime keeps PSP in its own selector, not embedded in a
             * Windows TDB. Zero means there is no in-TDB PSP offset. */
            entry=(struct w16_taskentry){.size=sizeof(entry),.task=t->handle,.instance=t->instance,.module=t->module,
                .ss=t->stack_ss,.sp=t->stack_sp,.next=next};
            uint8_t data[W16_INSTANCEDATA_BYTES];
            if(t->dgroup) {
                if(!w16ui_read(c,w16_far(t->dgroup,0),data,sizeof(data)))return 0;
                entry.stack_top=w16_get16(data+W16_INSTANCEDATA_STACK_TOP);
                entry.stack_minimum=w16_get16(data+W16_INSTANCEDATA_STACK_MIN);
                entry.stack_bottom=w16_get16(data+W16_INSTANCEDATA_STACK_BOTTOM);
            }
            if(b->loader)for(unsigned j=0;j<W16_MODULES_MAX;j++)if(b->loader->modules[j].state && b->loader->modules[j].handle==t->module)
                string(entry.name,sizeof(entry.name),b->loader->modules[j].name);
            *out=1;return w16ui_write(c,a[0],&entry,sizeof(entry));
        }
        return 1;
    }
    if(ordinal==50) {
        struct w16_global_block *g=w16_global_block_of(b->globals,(uint16_t)a[0]);
        *out=g?g->selector:0;return 1;
    }
    if(ordinal==53) {
        struct w16_globalinfo info={.size=sizeof(info),.items=(uint16_t)b->globals->live,
            .free_items=(uint16_t)(W16_GLOBAL_BLOCKS_MAX-b->globals->live)};
        if(!sized(b,a[0],sizeof(info)))return w16ui_fail(c,87,"win16-toolhelp-globalinfo-size");
        for(unsigned i=0;i<W16_GLOBAL_BLOCKS_MAX;i++)if((b->globals->blocks[i].kind&W16_GBLOCK_LIVE) &&
            (b->globals->blocks[i].flags&W16_GMEM_DISCARDABLE))info.lru_items++;
        *out=1;return w16ui_write(c,a[0],&info,sizeof(info));
    }
    if(ordinal==51 || ordinal==52 || ordinal==54 || ordinal==55) {
        struct w16_globalentry entry={.size=sizeof(entry)};unsigned start=0;
        if(!sized(b,a[0],sizeof(entry)))return w16ui_fail(c,87,"win16-toolhelp-global-size");
        if(ordinal==52){if(!w16ui_read(c,a[0],&entry,sizeof(entry)))return 0;start=entry.next;}
        uint16_t wanted=0;
        if(ordinal==55) {
            if(!b->loader || !a[2] || a[2]>NE_MAX_SEGMENTS)return 1;
            for(unsigned i=0;i<W16_MODULES_MAX;i++)if(b->loader->modules[i].state && b->loader->modules[i].handle==a[1])
                wanted=b->loader->modules[i].seg_handle[a[2]-1];
            if(!wanted)return 1;
        }
        for(unsigned i=start;i<W16_GLOBAL_BLOCKS_MAX;i++) {
            const struct w16_global_block *g=&b->globals->blocks[i];
            if(!(g->kind&W16_GBLOCK_LIVE) || (ordinal==54 && g->handle!=a[1]) || (ordinal==55 && g->handle!=wanted))continue;
            if((ordinal==51 || ordinal==52) && (a[1]>2 || a[1]==2 || (a[1]==1 && !(g->flags&W16_GMEM_DISCARDABLE))))continue;
            entry=(struct w16_globalentry){.size=sizeof(entry),.address=g->base,.bytes=g->bytes,.block=g->handle,
                .locks=g->lock_count,.page_locks=g->page_lock,.flags=g->flags,.heap=1,.owner=g->owner,
                .type=g->kind&W16_GBLOCK_CODE?3:g->kind&W16_GBLOCK_DGROUP?1:2,.next=i+1,.next_alt=i+1};
            *out=1;return w16ui_write(c,a[0],&entry,sizeof(entry));
        }
        return 1;
    }
    if(ordinal==78 || ordinal==79) {
        if(a[3]>0x00ff0000u)return w16ui_fail(c,87,"win16-toolhelp-memory-size");
        if(!a[3])return 1;
        uint32_t tile=a[1]>>16;
        const struct w16_selector *source=w16_sel_entry(b->selectors,(uint16_t)a[0]);
        if(!source || a[1]>source->bytes || a[3]>source->bytes-a[1])return w16ui_fail(c,487,"win16-toolhelp-memory-range");
        if(tile>(65535u-(uint16_t)a[0])/8)return w16ui_fail(c,487,"win16-toolhelp-memory-offset");
        uint32_t p=w16_far((uint16_t)(a[0]+tile*8),(uint16_t)a[1]);
        void *copy=c->ops.allocate(c->opaque,a[3]);if(!copy)return w16ui_fail(c,8,"win16-toolhelp-memory-allocation");
        int ok=ordinal==78?(w16ui_read_huge(c,p,copy,a[3]) && w16ui_write_huge(c,a[2],copy,a[3])):
            (w16ui_read_huge(c,a[2],copy,a[3]) && w16ui_write_huge(c,p,copy,a[3]));
        c->ops.release(c->opaque,copy);if(ok)*out=a[3];return ok;
    }
    return w16ui_fail(c,50,"win16-toolhelp-operation");
}
