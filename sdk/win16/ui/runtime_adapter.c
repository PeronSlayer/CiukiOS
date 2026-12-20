/* Bridge to the frozen f5-19b ABI without duplicating its records.
 * SPDX-License-Identifier: MIT */
#include "runtime_adapter.h"

_Static_assert(W16_MESSAGE_COPY_MAX==W16UI_COPY_LIMIT,"P6 copy bound");
_Static_assert(W16_CALLBACK_DEPTH==W16UI_DEPTH,"P6 callback bound");
_Static_assert(W16_PROC_THUNKS_MAX==W16UI_CALLBACKS,"P6 thunk bound");

uint32_t w16ui_runtime_invoke(struct w16ui *c,const struct w16_export *runtime,
                             uint32_t arguments,uint32_t *result) {
    if(!runtime || runtime->kind!=W16_EXPORT_STUB || (runtime->convention!=W16_CC_PASCAL && runtime->convention!=W16_CC_CDECL))
        return w16ui_fail(c,50,"win16-runtime-export-kind"),50;
    const struct w16ui_export *entry=w16ui_find_export(runtime->module,runtime->ordinal,0);
    if(!entry || entry->stack_bytes!=runtime->arg_bytes ||
       runtime->convention!=(entry->module[0]=='U' && entry->ordinal==420?W16_CC_CDECL:W16_CC_PASCAL))
        return w16ui_fail(c,50,"win16-runtime-export-signature"),50;
    if(c->multimedia && !w16ui_multimedia_poll(c))return c->error?c->error:50;
    if(w16ui_comm_poll_hook && !w16ui_comm_poll_hook(c))return c->error?c->error:50;   /* fx-win16beta: comm16.c event words */
    if(c->retained_dialogs && !w16ui_modeless_collect(c))return c->error?c->error:50;
    return w16ui_export_call(c,entry,arguments,result)?0:c->error?c->error:50;
}
int w16ui_runtime_export(const char *module,unsigned ordinal,const char *name,struct w16_export *out) {
    const struct w16ui_export *entry=w16ui_find_export(module,ordinal,name);
    if(!entry || entry->stack_bytes>255 || !out)return 0;
    *out=(struct w16_export){.module=entry->module,.name=entry->name,.ordinal=entry->ordinal,
        .kind=W16_EXPORT_STUB,.convention=entry->module[0]=='U' && entry->ordinal==420?W16_CC_CDECL:W16_CC_PASCAL,.arg_bytes=(uint8_t)entry->stack_bytes,
        .returns=entry->result=='v'?W16_RET_VOID:entry->result=='l'?W16_RET_LONG:W16_RET_WORD,
        .implementation=(void *)w16ui_runtime_invoke};
    return 1;
}
int w16ui_runtime_callback(const struct w16ui_message *m,uint32_t procedure,unsigned kind,
                           struct w16_callback_frame *out) {
    if(!m || !out || !procedure || (kind!=W16_CB_WNDPROC && kind!=W16_CB_DLGPROC && kind!=W16_CB_TIMERPROC))return 0;
    *out=(struct w16_callback_frame){.words={m->hwnd,m->message,m->wparam,
        (uint16_t)(m->lparam>>16),(uint16_t)m->lparam},.count=5,
        .returns=kind==W16_CB_DLGPROC?W16_RET_WORD:kind==W16_CB_TIMERPROC?W16_RET_VOID:W16_RET_LONG,
        .kind=(uint8_t)kind,.target=procedure};
    return 1;
}
