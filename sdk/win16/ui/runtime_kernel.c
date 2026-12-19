/* Bind KERNEL memory/resources to the real frozen Win16 runtime.
 * SPDX-License-Identifier: MIT */
#include "runtime_binding.h"
static int slot(struct w16ui_binding *b,uint16_t h,uint32_t *out) {
    if(!b->loader)return 0;
    if(!h && b->current)h=b->current->module;
    for(unsigned i=0;i<W16_MODULES_MAX;i++) {
        const struct w16_module *m=&b->loader->modules[i];if(!m->state)continue;
        if(m->handle==h){*out=i;return 1;}
        for(unsigned j=0;j<W16_TASKS_MAX;j++)if(h && m->instance[j]==h){*out=i;return 1;}
    }
    return 0;
}
static int text(struct w16ui *c,uint32_t p,char *out,unsigned cap) {
    if(!p || !cap)return 0;
    if(cap>65536u-(p&65535))cap=65536u-(p&65535);
    for(unsigned i=0;i<cap;i++){if(!w16ui_read(c,p+i,out+i,1))return 0;if(!out[i])return 1;}
    return w16ui_fail(c,487,"win16-kernel-string-bound");
}
static int name(struct w16ui *c,uint32_t p,char *out,unsigned cap,uint32_t *number,const char **named) {
    *named=0;*number=p;
    if(!(p>>16))return 1;
    if(!text(c,p,out,cap))return 0;
    *named=out;*number=0;return 1;
}
int w16ui_runtime_kernel(void *opaque,unsigned ordinal,const uint32_t *a,uint32_t *out) {
    struct w16ui_binding *b=opaque;struct w16ui *c=b->ui;uint16_t h=0;uint32_t n=0,error=0;
    *out=0;if(c->dying)return w16ui_fail(c,6,"win16-group-dying");
    uint16_t owner=b->current?b->current->handle:0;
    switch(ordinal) {
    /* Windows 98: 3.98 and DOS 7.10; a module marked in WIN.INI [Compatibility] with
     * 0x00200000 (read when its task was made) sees 3.10 (Resource Kit ch. 25). */
    case 3:*out=b->get_version?b->get_version:(b->current && (b->current->compat&W16_COMPAT_WINVER31))?
        ((W16_VERSION_GETVERSION&0xffff0000u)|W16_VERSION_WIN31):W16_VERSION_GETVERSION;return 1;
    case 36:*out=b->current?b->current->handle:0;return 1;
    case 37:*out=b->current?b->current->psp:0;return 1;
    case 132:*out=W16_WINFLAGS;return 1;
    case 5:case 6:case 7:case 8:case 9:case 10:case 11:case 12:case 13:case 161:case 162:
        if(!b->local)return w16ui_fail(c,50,"win16-local-heap-unbound");
        if(!b->current || b->local->selector!=b->current->regs.ds)
            return w16ui_fail(c,6,"win16-local-heap-ds");
        switch(ordinal) {
        case 5:*out=w16_local_alloc(b->local,a[0],a[1]);break;
        case 6:*out=w16_local_realloc(b->local,a[0],a[1],a[2]);break;
        case 7:*out=w16_local_free(b->local,a[0]);break;
        case 8:h=w16_local_lock(b->local,a[0]);*out=h?w16_far(b->local->selector,h):0;break;
        case 9:*out=w16_local_unlock(b->local,a[0]);break;
        case 10:*out=w16_local_size(b->local,a[0]);break;
        case 11:*out=w16_local_handle(b->local,a[0]);break;
        case 12:*out=w16_local_flags(b->local,a[0]);break;
        case 13:*out=w16_local_compact(b->local,a[0]);break;
        case 161:*out=w16_local_count_free(b->local);break;
        case 162:*out=b->local->end-b->local->start;break;
        }return 1;
    case 15:error=w16_global_alloc(b->globals,a[0],a[1],owner,&h);*out=h;break;
    case 16:error=w16_global_realloc(b->globals,a[0],a[1],a[2],&h);*out=h;break;
    case 17:error=w16_global_free(b->globals,a[0]);if(!error)w16ui_dde_guest_freed(c,(uint16_t)a[0]);*out=error?a[0]:0;break;
    /* Private bridge use of KERNEL.FarSetOwner (Wine global.c): clipboard
     * storage belongs to the system, including the root selector. */
    case 403: {
        struct w16_global_block *block=w16_global_block_of(b->globals,(uint16_t)a[0]);
        if(!block){error=6;break;}
        block->owner=(uint16_t)a[1];
        unsigned index=block->selector>>3,run=b->selectors->entries[index].run;
        for(unsigned n=0;n<(run?run:1);n++)b->selectors->entries[index+n].owner=(uint16_t)a[1];
        *out=block->handle;break;
    }
    case 18:case 111:error=w16_global_lock(b->globals,a[0],out);break;
    case 19:case 112:{bool locked=false;error=w16_global_unlock(b->globals,a[0],&locked);*out=ordinal==112?!locked:locked;break;}
    case 20:*out=w16_global_size(b->globals,a[0]);break;
    case 21:case 159:*out=w16_global_handle(b->globals,a[0]);break;
    case 22:*out=w16_global_flags(b->globals,a[0]);break;
    case 25:*out=w16_global_compact(b->globals,a[0]);break;
    case 26:error=w16_global_free_owner(b->globals,a[0]);break;
    case 175:error=a[0]?w16_sel_copy(b->selectors,a[0],&h):w16_sel_alloc_array(b->selectors,1,owner,&h);*out=h;break;
    case 176:error=w16_sel_free(b->selectors,a[0]);*out=error?a[0]:0;break;
    case 177:error=w16_sel_presto(b->selectors,a[0],a[1]);*out=error?0:a[1];break;
    case 170:case 171:error=w16_sel_alias(b->selectors,a[0],ordinal==171,&h);*out=h;break;
    case 184:error=w16_global_dos_alloc(b->globals,a[0],owner,out);break;
    case 185:error=w16_global_dos_free(b->globals,a[0]);*out=error?a[0]:0;break;
    case 186:error=w16_sel_get_base(b->selectors,a[0],out);break;
    case 187:error=w16_sel_set_base(b->selectors,a[0],a[1]);*out=error?0:a[0];break;
    case 188:error=w16_sel_get_limit(b->selectors,a[0],out);break;
    case 189:error=w16_sel_set_limit(b->selectors,a[0],a[1]);*out=error?0:a[0];break;
    case 191:case 192:error=w16_global_page_lock(b->globals,a[0],ordinal==191,&h);*out=h;break;
    /* fx-pointprint c31: KERNEL.230/231 GlobalSmartPageLock/Unlock (Wine 10.0 krnl386.exe16.spec: GlobalPageLock16 and
     * GlobalPageUnlock16), imported by Windows 98's DIBENG.DLL. */
    case 230:case 231:error=w16_global_page_lock(b->globals,a[0],ordinal==230,&h);*out=h;break;
    case 196:error=w16_sel_access_rights(b->selectors,a[0],a[1],a[2],&h);*out=h;break;
    case 197:case 198:error=w16_global_fix(b->globals,a[0],ordinal==197);break;
    case 206:error=w16_sel_alloc_array(b->selectors,a[0],owner,&h);*out=h;break;
    case 68:case 69:case 70:case 71:case 72: {
        if(!b->local || !b->current || b->local->selector!=b->current->regs.ds)
            return w16ui_fail(c,6,"win16-local-atom-ds");
        char value[256]={0};
        if(ordinal==68){error=w16_atom_init(b->local,a[0]);*out=!error;break;}
        if(ordinal==71){*out=w16_atom_delete(b->local,a[0]);break;}
        if(ordinal==72){n=w16_atom_name(b->local,a[0],value,a[2]<sizeof(value)?a[2]:sizeof(value));
            if(a[2] && !w16ui_write(c,a[1],value,n+1))return 0;*out=n;break;}
        if(!(a[0]>>16)){*out=(uint16_t)a[0];break;}
        if(!text(c,a[0],value,sizeof(value)))return 0;
        *out=ordinal==69?w16_atom_find(b->local,value):w16_atom_add(b->local,value);break;
    }
    case 47:case 48:case 49:case 50:case 60:case 61:case 62:case 63:case 65: {
        uint32_t index;
        if(ordinal==47 && a[0]>>16) {
            char value[W16_MODULE_NAME];if(!text(c,a[0],value,sizeof(value)))return 0;
            if(b->loader && !w16_ldr_find(b->loader,value,&index))*out=b->loader->modules[index].handle;
            return 1;
        }
        if(ordinal==62 || ordinal==63) {
            if(!b->loader)return w16ui_fail(c,50,"win16-resource-loader-unbound");
            for(index=0;index<W16_MODULES_MAX;index++)if(b->loader->modules[index].state) {
                uint32_t code=ordinal==62?w16_res_lock(b->loader,index,a[0],out):w16_res_free(b->loader,index,a[0]);
                if(!code){if(ordinal==63)*out=0;return 1;}
            }
            *out=ordinal==63?a[0]:0;return 1;
        }
        if(!slot(b,(uint16_t)a[0],&index))return 1;
        struct w16_module *m=&b->loader->modules[index];
        if(ordinal==47){*out=m->handle;return 1;}
        if(ordinal==48){*out=m->usage;return 1;}
        if(ordinal==49) {
            if((int16_t)a[2]<=0)return 1;
            while(m->path[n] && n+1<a[2])n++;
            if(!w16ui_write(c,a[1],m->path,n))return 0;
            const char zero=0;*out=n;return w16ui_write(c,a[1]+n,&zero,1);
        }
        if(ordinal==50) {
            if(!(a[1]>>16))error=w16_ldr_entry(b->loader,index,(uint16_t)a[1],out);
            else {char value[256];if(!text(c,a[1],value,sizeof(value)))return 0;error=w16_ldr_proc(b->loader,index,value,out);}
            break;
        }
        if(ordinal==60) {
            char nt[256],nn[256];const char *tn,*named;uint32_t type,id;
            if(!name(c,a[1],nn,sizeof(nn),&id,&named) || !name(c,a[2],nt,sizeof(nt),&type,&tn))return 0;
            error=w16_res_find(b->loader,index,type,tn,id,named,&h);*out=h;break;
        }
        if(ordinal==61){error=w16_res_load(b->loader,index,a[1],&h);*out=h;break;}
        *out=w16_res_size(b->loader,index,a[1]);break;
    }
    /* fx-win16beta: module and task identities Windows 98's own 16-bit programs import (Wine 10.0
     * dlls/krnl386.exe16, each function named below). */
    case 27: { /* GetModuleName16 (ne_module.c): the module's resident name, at most count-1 bytes and a NUL; FALSE
                * for no module. */
        uint32_t index;if(!(uint16_t)a[0] || !slot(b,(uint16_t)a[0],&index))return 1;   /* NE_GetPtr(0) is NULL */
        const struct w16_module *m=&b->loader->modules[index];
        int count=(int16_t)a[2];unsigned length=0;while(m->name[length] && length<sizeof(m->name))length++;
        if(count>(int)length)count=(int)length+1;
        if(count>0) {
            const char zero=0;
            if((count>1 && !w16ui_write(c,a[1],m->name,(uint32_t)count-1u)) || !w16ui_write(c,a[1]+(uint32_t)count-1u,&zero,1))return 0;
        }
        *out=1;return 1;
    }
    case 54: { /* GetInstanceData16 (task.c): `count` bytes at `offset` of the other instance's DGROUP to the same
                * offset of the caller's DS, cut at the end of the segment; 0 when the instance is not a block. */
        struct w16_global_block *block=w16_global_block_of(b->globals,(uint16_t)a[0]);
        uint16_t offset=(uint16_t)a[1];uint32_t count=(uint16_t)a[2];
        if(!block || !count || !b->current){*out=0;return 1;}
        if((uint32_t)offset+count>=0x10000u)count=0x10000u-offset;
        uint8_t chunk[256];
        for(uint32_t done=0;done<count;) {
            uint32_t n=count-done>sizeof(chunk)?(uint32_t)sizeof(chunk):count-done;
            if(!w16ui_read(c,((uint32_t)block->selector<<16)+offset+done,chunk,n) ||
               !w16ui_write(c,((uint32_t)b->current->regs.ds<<16)+offset+done,chunk,n))return 0;
            done+=n;
        }
        *out=count;return 1;
    }
    case 133: { /* GetExePtr (ne_module.c GetExePtrHelper): the module of a module or instance handle, of a task
                 * given by its handle, instance or PDB, then the same for the block's owner (FarGetOwner16). */
        uint16_t handle=(uint16_t)a[0];uint32_t index;
        for(unsigned round=0;round<2 && handle;round++) {
            if(slot(b,handle,&index)){*out=b->loader->modules[index].handle;return 1;}
            for(unsigned j=0;j<b->task_count;j++) {
                const struct w16_task *t=&b->tasks[j];
                if((t->flags&W16_TASK_LIVE) && (t->handle==handle || t->instance==handle || (t->psp && t->psp==handle))){*out=t->module;return 1;}
            }
            struct w16_global_block *block=w16_global_block_of(b->globals,handle);
            handle=block?block->owner:0;
        }
        *out=0;return 1;
    }
    /* fx-win16beta: the Windows 3.1 memory exports Windows 3.1's own programs import (Wine 10.0
     * dlls/krnl386.exe16, each function named below). */
    case 106: /* SetSwapAreaSize16 (global.c): there is no real-mode code swap area; the size asked was obtained and
               * FFFFh paragraphs is the most (Windows 3.1 SDK: LOWORD obtained, HIWORD maximum). */
        *out=(uint16_t)a[0]|0xffff0000u;return 1;
    case 121: { /* LocalShrink16 (local.c): the heap of the segment (0: DS) keeps its segment; the answer is the heap's
                 * size, which Windows 98 returns too when the blocks in use leave nothing to give back. */
        if(!b->local)return w16ui_fail(c,50,"win16-local-heap-unbound");
        uint16_t segment=(uint16_t)a[0]?(uint16_t)a[0]:b->current?b->current->regs.ds:0;
        if((segment|3u)!=(b->local->selector|3u)){*out=0;return 1;}   /* no heap known there: 0, as Wine answers */
        *out=(uint16_t)(b->local->end-b->local->start);return 1;
    }
    case 154: /* GlobalNotify16 (task.c): the task's discard notification procedure, kept as Wine keeps it in the TDB
               * (Wine never calls it either; the runtime's discard of GMEM_NOTIFY blocks does not reach guest code) */
        if(b->current && (unsigned)(b->current-b->tasks)<W16_TASKS_MAX)b->discard_notify[b->current-b->tasks]=a[0];
        return 1;
    case 163: case 164: { /* GlobalLRUOldest16 / GlobalLRUNewest16 (global.c): -1 is DS; the block moves to the end of
                           * the discard order (oldest discarded first), as the Windows 3.1 SDK describes. */
        uint16_t handle=(uint16_t)a[0]==0xffffu && b->current?b->current->regs.ds:(uint16_t)a[0];
        struct w16_global_block *block=w16_global_block_of(b->globals,handle);
        if(block){uint32_t index=(uint32_t)(block-b->globals->blocks);b->globals->lru[index]=ordinal==163?0:++b->globals->stamp;}
        *out=handle;return 1;
    }
    case 168: { /* DirectResAlloc16 (resource.c): a moveable block of wSize owned by the instance's module */
        uint32_t module=0,instance[1]={a[0]};
        if(!w16ui_runtime_kernel(opaque,133,instance,&module) || !module)return 1;
        error=w16_global_alloc(b->globals,0x0002,a[2],(uint16_t)module,&h);*out=error?0:h;return 1;
    }
    case 180: { /* LongPtrAdd16 (selector.c): the selector's base moves by `add`. */
        uint32_t base;error=w16_sel_get_base(b->selectors,(uint16_t)(a[0]>>16),&base);
        if(!error)error=w16_sel_set_base(b->selectors,(uint16_t)(a[0]>>16),base+a[1]);
        break;
    }
    case 105: { /* GetExeVersion16 (task.c): the expected Windows version of the calling task's module. */
        uint32_t index;
        if(b->current && slot(b,b->current->module,&index) && b->loader->modules[index].image)*out=b->loader->modules[index].image->expected_version;
        return 1;
    }
    case 155:*out=b->current?b->current->instance:0;return 1;   /* GetTaskDS16 (task.c): the task's hInstance, its DGROUP */
    /* IsWinOldApTask16 (task.c): TDBF_WINOLDAP, which only a DOS box's WinOldAp task has; a DOS program runs in its own
     * virtual machine on CiukiOS, never as a task of this group (Windows 98 SE KRNL386 reads the TDB flag word: bit 0). */
    case 158:*out=0;return 1;
    default:return w16ui_fail(c,50,"win16-kernel-runtime-operation");
    }
    if(error && c->ops.diagnostic)c->ops.diagnostic(c->opaque,"win16-kernel-api-error",error);
    return 1;
}
