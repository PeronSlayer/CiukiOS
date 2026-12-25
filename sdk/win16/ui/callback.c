/* Scoped 32 -> 16 callbacks on the owning task worker. SPDX-License-Identifier: MIT */
#include "internal.h"

struct guest_scope {
    uint32_t blocks[8];
    uint32_t count;
    uint32_t bytes;
};
static int temporary(struct w16ui *c, struct guest_scope *s, const void *in, uint32_t n, uint32_t *farptr) {
    if (!n) { *farptr=0;return 1; }
    if (s->count==8 || n>W16UI_COPY_LIMIT-s->bytes)
        return w16ui_fail(c,8,"win16-callback-copy-limit");
    uint32_t p=0;
    if (!c->ops.temporary(c->opaque,n,&p) || !p)
        return w16ui_fail(c,8,"win16-callback-temporary");
    s->blocks[s->count++]=p;s->bytes+=n;
    if (n>65536u-(p&0xffffu) || !c->ops.write(c->opaque,p,in,n))
        return w16ui_fail(c,487,"win16-callback-temporary-write");
    *farptr=p;return 1;
}
static int text(struct w16ui *c,struct guest_scope *s,const char *p,int atom,uint32_t *farptr) {
    if (!p || (atom && (uintptr_t)p<=65535)) { *farptr=(uint32_t)(uintptr_t)p;return 1; }
    uint32_t n=0;
    while(n<W16UI_COPY_LIMIT && p[n]) n++;
    if(n==W16UI_COPY_LIMIT) return w16ui_fail(c,487,"win16-callback-string-limit");
    return temporary(c,s,p,n+1,farptr);
}
static int read_back(struct w16ui *c,uint32_t p,void *out,uint32_t n) {
    if (!p || n>65536u-(p&0xffffu) || !c->ops.read(c->opaque,p,out,n))
        return w16ui_fail(c,487,"win16-callback-copyback");
    return 1;
}
int w16ui_call16(struct w16ui *c,uint32_t procedure,uint16_t instance,
                 const struct w16ui_call *native,intptr_t *result) {
    return w16ui_call16_as(c,procedure,instance,W16UI_PROC_WINDOW,native,result);
}
int w16ui_call16_as(struct w16ui *c,uint32_t procedure,uint16_t instance,unsigned procedure_kind,
                    const struct w16ui_call *native,intptr_t *result) {
    if(c->dying || (!c->ops.enter16 && !c->ops.enter16_typed) || !c->ops.temporary || !c->ops.free_temporary || !c->ops.read || !c->ops.write)
        return w16ui_fail(c,50,"win16-callback-runtime-unbound-or-dying");
    /* win16fix: nested callback levels are bounded here (W16UI_DEPTH, internal.h). Past the
     * bound the procedure is not entered and the native sender gets 0, as Wine 10.0
     * dlls/win32u/message.c dispatch_win_proc_params returns 0 past MAX_WINPROC_RECURSION:
     * the 16-bit caller of the outer SendMessage/DefWindowProc goes on, nothing ends. */
    if(c->callback_depth>=W16UI_DEPTH)return w16ui_fail(c,8,"win16-callback-depth");
    struct w16ui_scope level;
    const struct w16ui_message empty={0};
    if(!w16ui_begin(c,&level,&empty,0,0)) return 0;
    c->callback_depth++;
    struct guest_scope scratch={0};
    struct w16ui_message guest={0};
    uint8_t bytes[64]={0};
    unsigned record=0,copyback=0;
    uint32_t returned=0;
    int ok=1;
    unsigned m=native->message;
    unsigned control_copy=0,control_bytes=0;
    uint32_t dde_bound=0;
    struct w16ui_dialog_state *dialog=c->dialog;
    if(!dialog || (void *)native->lparam!=dialog->native)
        for(dialog=c->retained_dialogs;dialog && (void *)native->lparam!=dialog->native;dialog=dialog->next_retained){}
    int dialog_parameter=dialog && (void *)native->lparam==dialog->native;
    if(dialog_parameter) {
        ok=dialog->sync(c,dialog,0) && w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)native->hwnd,&guest.hwnd);
        guest.message=(uint16_t)m;guest.wparam=(uint16_t)native->wparam;guest.lparam=dialog->guest;
        goto enter;
    }
    if(w16ui_control16((uint16_t)m)!=m) {
        if(m==0xb2 || m==0xb3 || m==0xb4 || m==0x198 || m==0x152) {
            record=W16UI_RECT+1;copyback=m==0xb2 || m==0x198 || m==0x152;
        } else if(m==0xc2 || m==0xc4 || m==0xcb || m==0x192 || m==0x191 ||
                  m==0x180 || m==0x181 || m==0x189 || m==0x18c || m==0x18d || m==0x18f || m==0x196 || m==0x1a2 ||
                  m==0x143 || m==0x145 || m==0x148 || m==0x14a || m==0x14c || m==0x14d || m==0x158) {
            ok=w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)native->hwnd,&guest.hwnd);
            guest.message=w16ui_control16((uint16_t)m);guest.wparam=(uint16_t)native->wparam;
            if(m==0xcb || m==0x192 || m==0x191) {
                if(native->wparam>32767 || (!native->lparam && native->wparam))ok=w16ui_fail(c,87,"win16-reverse-control-array");
                else {
                    control_bytes=(unsigned)native->wparam*2;
                    uint16_t *words=w16ui_scope_block(c,&level,control_bytes);
                    if(!words)ok=0;
                    for(unsigned i=0;ok && i<native->wparam;i++)words[i]=m==0x191?0:(uint16_t)((int *)native->lparam)[i];
                    if(ok)ok=temporary(c,&scratch,words,control_bytes,&guest.lparam);
                    control_copy=m==0x191?2:0;
                }
            } else if(m==0xc4) {
                uint16_t n=0;
                if(native->lparam)n=*(const uint16_t *)native->lparam;
                if(n<2)ok=w16ui_fail(c,87,"win16-reverse-edit-line-size");
                else {
                    void *p=w16ui_scope_block(c,&level,n);
                    if(p){*(uint16_t *)p=n;ok=ok && temporary(c,&scratch,p,n,&guest.lparam);}else ok=0;
                    control_copy=1;control_bytes=n;
                }
            } else {
                uint32_t style=c->ops.window_style?c->ops.window_style(c->opaque,(uintptr_t)native->hwnd):0;
                int list=m>=0x180,strings=m==0xc2 || !(style&0x30) || (style&(list?0x40:0x200));
                if(m==0x189 || m==0x148) {
                    int n=3;
                    if(strings) {
                        if(!c->ops.control_text_length)ok=w16ui_fail(c,50,"win16-reverse-control-length-unbound");
                        else n=c->ops.control_text_length(c->opaque,(uintptr_t)native->hwnd,m+1,(unsigned)native->wparam);
                    }
                    if(n<0 || n>=65535 || !native->lparam)ok=w16ui_fail(c,87,"win16-reverse-control-text-size");
                    if(ok) {
                        control_bytes=(unsigned)n+1;
                        void *p=w16ui_scope_block(c,&level,control_bytes);
                        ok=p && temporary(c,&scratch,p,control_bytes,&guest.lparam);
                        control_copy=strings?3:4;
                    }
                } else if(strings)ok=ok && text(c,&scratch,(const char *)native->lparam,0,&guest.lparam);
                else guest.lparam=(uint32_t)native->lparam;
            }
            goto enter;
        }
    }
    switch(m) {
    case 1: case 0x81: record=W16UI_CREATE+1;break;
    case 0x24: record=W16UI_MINMAX+1;copyback=1;break;
    case 0x46: case 0x47: record=W16UI_WINDOWPOS+1;copyback=1;break;
    case 0x2b: record=W16UI_DRAWITEM+1;break;
    case 0x2c: record=W16UI_MEASUREITEM+1;copyback=1;break;
    case 0x2d: record=W16UI_DELETEITEM+1;break;
    case 0x39: record=W16UI_COMPAREITEM+1;break;
    case 0x87: if(native->lparam) record=W16UI_MSG+1;break;
    case 0x220: record=W16UI_MDICREATE+1;break;
    case 0x83: if(!native->wparam) {record=W16UI_RECT+1;copyback=1;}break;
    default: break;
    }
    if(record || m==0xc || m==0xd || m==0x1a || m==0x1b || m==0x30c || m==0x4a || m==0x83 || m==0x87 || m==0x53) {
        uint16_t hwnd=0;
        ok=w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)native->hwnd,&hwnd);
        guest=(struct w16ui_message){hwnd,w16ui_control16((uint16_t)m),(uint16_t)native->wparam,0};
        if(record) {
            ok=ok && native->lparam && w16ui_record16(c,record-1,(const void *)native->lparam,bytes);
            if(ok && record==W16UI_CREATE+1) {
                const CREATESTRUCTA *cs=(const CREATESTRUCTA *)native->lparam;
                struct w16_create *g=(struct w16_create *)bytes;
                uint32_t name=0,cls=0;
                ok=text(c,&scratch,cs->lpszName,1,&name) && text(c,&scratch,cs->lpszClass,1,&cls);
                g->name=name;g->class_name=cls;
                uintptr_t parameter=(uintptr_t)cs->lpCreateParams;
                for(struct w16ui_resource_scope *r=c->resource_scope;r && parameter;r=r->previous) {
                    uintptr_t start=(uintptr_t)r->bytes;
                    if(parameter<start || parameter-start>=r->size)continue;
                    uint32_t left=r->size-(uint32_t)(parameter-start);
                    if(left<2){ok=w16ui_fail(c,487,"win16-dialog-creation-size");break;}
                    const uint8_t *p=(const uint8_t *)parameter;unsigned n=p[0]|(unsigned)p[1]<<8;
                    uint32_t data=0;
                    if(n>left-2){ok=w16ui_fail(c,487,"win16-dialog-creation-range");break;}
                    ok=ok && temporary(c,&scratch,p+2,n,&data);g->parameter=data;break;
                }
            } else if(ok && record==W16UI_MDICREATE+1) {
                const MDICREATESTRUCTA *cs=(const MDICREATESTRUCTA *)native->lparam;
                struct w16_mdicreate *g=(struct w16_mdicreate *)bytes;
                uint32_t title=0,cls=0;
                ok=text(c,&scratch,cs->szTitle,1,&title) && text(c,&scratch,cs->szClass,1,&cls);
                g->title=title;g->class_name=cls;
            }
            if(ok) ok=temporary(c,&scratch,bytes,w16ui_record_size16(record-1),&guest.lparam);
        } else if(m==0xc || m==0x1a || m==0x1b) {
            ok=ok && text(c,&scratch,(const char *)native->lparam,0,&guest.lparam);
        } else if(m==0xd || m==0x30c) {
            if(native->wparam>65535 || (!native->lparam && native->wparam)) ok=w16ui_fail(c,487,"win16-callback-text-buffer");
            else if(native->wparam) {
                void *p=w16ui_scope_block(c,&level,(uint32_t)native->wparam);
                ok=ok && p && temporary(c,&scratch,p,(uint32_t)native->wparam,&guest.lparam);
            }
        } else if(m==0x53) {
            /* fx-pointprint c35: WM_HELP reaches a Win16 window or dialog procedure with a far pointer to the 18-byte
             * Win16 HELPINFO (records.c w16ui_helpinfo16) in a guest temporary for the call, as Windows 95/98 give it
             * to 16-bit code (USER32's F1, What's This? and message-box help events to a Win16 owner). */
            uint8_t help[W16UI_HELPINFO16];
            if(native->lparam)
                ok=ok && w16ui_helpinfo16(c,(const HELPINFO *)native->lparam,help) &&
                    temporary(c,&scratch,help,sizeof(help),&guest.lparam);
        } else if(m==0x4a) {
            const COPYDATASTRUCT *in=(const COPYDATASTRUCT *)native->lparam;
            if(!in || in->cbData>65528 || (in->cbData && !in->lpData)) ok=w16ui_fail(c,487,"win16-callback-copydata");
            else {
                struct w16_copydata g={.tag=(uint32_t)in->dwData,.bytes=in->cbData};
                uint32_t data=0;
                ok=ok && w16ui_handle16(c,W16UI_WINDOW,native->wparam,&guest.wparam) &&
                    temporary(c,&scratch,in->lpData,in->cbData,&data);
                g.data=data;
                if(ok) ok=temporary(c,&scratch,&g,sizeof(g),&guest.lparam);
            }
        } else if(m==0x83) {
            const NCCALCSIZE_PARAMS *in=(const NCCALCSIZE_PARAMS *)native->lparam;
            if(!in || !in->lppos) ok=w16ui_fail(c,487,"win16-callback-nccalc");
            else {
                struct w16_nccalc g;
                uint32_t p=0;
                for(unsigned i=0;i<3 && ok;i++) ok=w16ui_record16(c,W16UI_RECT,&in->rgrc[i],&g.rects[i]);
                ok=ok && w16ui_record16(c,W16UI_WINDOWPOS,in->lppos,bytes) && temporary(c,&scratch,bytes,14,&p);
                g.position=p;
                if(ok) ok=temporary(c,&scratch,&g,sizeof(g),&guest.lparam);
            }
        }
    } else ok=w16ui_pack16(c,native,&guest);
enter:
    /* fx-hostfix round 2: the transfers this message can carry exist now; one
     * the procedure records later belongs to another message (dde.c). */
    dde_bound=c->dde_serial;
    if(ok) {
        int entered=c->ops.enter16_typed?c->ops.enter16_typed(c->opaque,procedure,instance,procedure_kind,&guest,&returned):
            procedure_kind==W16UI_PROC_WINDOW && c->ops.enter16(c->opaque,procedure,instance,&guest,&returned);
        if(!entered)ok=w16ui_fail(c,c->error?c->error:50,"win16-callback-entry-failed");
    }
    if(c->ops.escaping && c->ops.escaping(c->opaque)) {
        /* Return normally through native modal loops; abandon guest copies. */
        uintptr_t root=(uintptr_t)native->hwnd;
        uintptr_t ancestor=c->ops.resolve(c->opaque,"user32.dll","GetAncestor");
        if(ancestor)root=((uintptr_t(W32API *)(uintptr_t,unsigned))ancestor)(root,2);
        uintptr_t end=c->ops.resolve(c->opaque,"user32.dll","EndDialog");
        if(end)((int(W32API *)(uintptr_t,intptr_t))end)(root,0);
        end=c->ops.resolve(c->opaque,"user32.dll","EndMenu");
        if(end)((int(W32API *)(void))end)();
        ok=w16ui_fail(c,50,"win16-callback-escaped");
    }
    if(ok && c->dying) ok=w16ui_fail(c,6,"win16-group-dying");
    if(ok && dialog_parameter)ok=dialog->sync(c,dialog,1);
    if(ok && control_copy) {
        unsigned n=returned;
        if((int32_t)returned<0)n=0;
        if(control_copy==2) {
            if(n>native->wparam)n=(unsigned)native->wparam;
            for(unsigned i=0;ok && i<n;i++) {
                uint16_t word;
                ok=read_back(c,guest.lparam+2*i,&word,2);
                if(ok)((int *)native->lparam)[i]=word;
            }
        } else {
            if(control_copy==4)n=4;
            else if(n>control_bytes-(control_copy==3))n=control_bytes-(control_copy==3);
            ok=read_back(c,guest.lparam,(void *)native->lparam,n);
            if(ok && control_copy==3)((char *)native->lparam)[n]=0;
        }
    }
    if(ok && record && copyback) {
        ok=read_back(c,guest.lparam,bytes,w16ui_record_size16(record-1)) &&
            w16ui_record32(c,record-1,bytes,(void *)native->lparam);
    } else if(ok && (m==0xd || m==0x30c) && native->wparam) {
        uint32_t n=returned;
        if(n>=native->wparam)n=(uint32_t)native->wparam-1;
        ok=read_back(c,guest.lparam,(void *)native->lparam,n);
        if(ok)((char *)native->lparam)[n]=0;
        returned=n;
    } else if(ok && m==0x83 && native->wparam) {
        struct w16_nccalc g;
        NCCALCSIZE_PARAMS *out=(NCCALCSIZE_PARAMS *)native->lparam;
        ok=read_back(c,guest.lparam,&g,sizeof(g));
        for(unsigned i=0;i<3 && ok;i++)ok=w16ui_record32(c,W16UI_RECT,&g.rects[i],&out->rgrc[i]);
        /* The trusted temporary index, not the guest-modifiable far pointer. */
        ok=ok && read_back(c,scratch.blocks[0],bytes,14) && w16ui_record32(c,W16UI_WINDOWPOS,bytes,out->lppos);
    }
    intptr_t value=(int32_t)returned;
    if(ok && (m==0xb0 || m==0x140)) {
        if(native->wparam)*(uint32_t *)native->wparam=(uint16_t)returned;
        if(native->lparam)*(uint32_t *)native->lparam=returned>>16;
    }
    if(ok && m==0xe3) {
        if(native->wparam)*(int *)native->wparam=(int16_t)returned;
        if(native->lparam)*(int *)native->lparam=(int16_t)(returned>>16);
        value=0;
    }
    if(ok && m==0x229) {
        uintptr_t hwnd=0;
        ok=w16ui_handle32(c,W16UI_WINDOW,(uint16_t)returned,&hwnd);
        if(native->lparam)*(BOOL *)native->lparam=(returned>>16)!=0;
        value=(intptr_t)hwnd;
    }
    if(ok && ((m>=0x132 && m<=0x138) || m==0x31 || m==0x37 || m==0x170 || m==0x171 || m==0x220 || m==0x230 || m==0x234)) {
        uintptr_t h=0;
        ok=w16ui_handle32(c,m==0x37 || m==0x170 || m==0x171?W16UI_ICON:m==0x220?W16UI_WINDOW:
            m==0x230 || m==0x234?W16UI_MENU:W16UI_GDI,(uint16_t)returned,&h);
        value=(intptr_t)h;
    }
    if(ok && result)*result=value;
    while(scratch.count)c->ops.free_temporary(c->opaque,scratch.blocks[--scratch.count]);
    if(ok)w16ui_dde_finish(c,native,dde_bound);
    c->callback_depth--;
    w16ui_cancel(c,&level);
    return ok;
}
