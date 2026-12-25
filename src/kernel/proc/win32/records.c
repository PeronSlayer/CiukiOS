/* Copied-record ABI and native/NTSTATUS/LastError boundary.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include <ciuki/w32_core.h>
#include "../../drivers/video/render3d_transport.h"
uint32_t w32_status(int error)
{
    switch (error) {
    case 0: return 0;
    case -EFAULT: return W32_STATUS_ACCESS_VIOLATION;
    case -ENOMEM: case -EAGAIN: return W32_STATUS_NO_MEMORY;
    case -EACCES: case -EPERM: return W32_STATUS_ACCESS_DENIED;
    case -EINVAL: return W32_STATUS_INVALID_PARAMETER;
    case -EEXIST: return W32_STATUS_CONFLICTING_ADDRESSES;
    case -ENOEXEC: return W32_STATUS_INVALID_IMAGE_FORMAT;
    case -ENOENT: return W32_STATUS_OBJECT_NAME_NOT_FOUND;
    case -EBUSY: return W32_STATUS_DEVICE_BUSY;
    case -ENOSYS: return W32_STATUS_NOT_IMPLEMENTED;
    default: return W32_STATUS_UNSUCCESSFUL;
    }
}
uint32_t w32_last_error(uint32_t status)
{
    switch (status) {
    case 0: return 0;
    case W32_STATUS_ACCESS_VIOLATION: return 998;
    case W32_STATUS_NO_MEMORY: return 8;
    case W32_STATUS_ACCESS_DENIED: return 5;
    case W32_STATUS_INVALID_PARAMETER: return 87;
    case W32_STATUS_CONFLICTING_ADDRESSES: return 487;
    case W32_STATUS_INVALID_IMAGE_FORMAT: return 193;
    case W32_STATUS_OBJECT_NAME_NOT_FOUND: return 2;
    case W32_STATUS_DEVICE_BUSY: return 170;
    case W32_STATUS_NOT_IMPLEMENTED: return 120;
    default: return 31;
    }
}
uint32_t w32_record_size(uint32_t operation)
{
    switch (operation) {
    case W32_COMPAT: return sizeof(struct ciuki_w32_compat_args);
    case W32_REPORT: return sizeof(struct ciuki_w32_report_args);
    case W32_IDENTITY: return sizeof(struct ciuki_w32_identity);
    case W32_COUNTER: return sizeof(struct ciuki_w32_counter);
    case W32_VM_ALLOC: case W32_VM_FREE: case W32_VM_PROTECT: return sizeof(struct ciuki_w32_vm);
    case W32_VM_QUERY: return sizeof(struct ciuki_w32_query);
    case W32_DISPATCHER: return sizeof(struct ciuki_w32_dispatcher);
    case W32_CONTINUE: return sizeof(struct ciuki_w32_continue);
    case W32_RAISE: return sizeof(struct ciuki_w32_raise);
    case W32_THREAD: return sizeof(struct ciuki_w32_thread);
    case W32_DIAGNOSTIC: return sizeof(struct ciuki_w32_diagnostic);
    case W32_SNAPSHOT: return sizeof(struct ciuki_w32_snapshot_args);
    case W32_PROCESS: return sizeof(struct ciuki_w32_spawn_args);
    case W32_FILE: return sizeof(struct ciuki_w32_file_args);
    case W32_SYSTEM: return sizeof(struct ciuki_w32_system_args);
    case W32_LOADER: return sizeof(struct ciuki_w32_loader_args);
    case W32_WORD: return sizeof(struct ciuki_w32_word_args);
    case W32_OBJECT: return sizeof(struct ciuki_w32_object_args);
    case W32_WAIT: return sizeof(struct ciuki_w32_wait_args);
    case W32_APC: return sizeof(struct ciuki_w32_apc_args);
    case W32_CONTEXT: return sizeof(struct ciuki_w32_context_args);
    case W32_MESSAGE: return sizeof(struct ciuki_w32_message_args);
    case W32_WIN16_DOS: return sizeof(struct ciuki_w32_win16_dos_args);
    case W32_SECTION: return sizeof(struct ciuki_w32_section_args);
    case W32_VIEW: return sizeof(struct ciuki_w32_view_args);
    case W32_SERVICE: return sizeof(struct ciuki_w32_service_args);
    case W32_RENDER3D: return sizeof(struct ciuki_w32_render3d_args);
    case W32_DISPLAY: return sizeof(struct ciuki_w32_display_args);
    case W32_LDT: return sizeof(struct ciuki_w32_ldt_args);
    case W32_WIN16: return sizeof(struct ciuki_w32_win16_args);
    default: return 0;
    }
}
static bool zero_bytes(const void *p, uint32_t n)
{
    const uint8_t *b = p;
    while (n--) if (*b++) return false;
    return true;
}
/* handle_flags: bits 0-1 inherit, bit 4 W32_SPAWN_STD_MAP (sources in bytes
 * 1-3), bit 5 W32_SPAWN_EXPLICIT_IMAGE. fx-instacc round 9: bit 5 was
 * refused here (round 5 added it to kernel32 and process.c only), so every
 * CreateProcessA/W with lpApplicationName failed with
 * ERROR_INVALID_PARAMETER (87) before w32_process_call ran (RunOnce
 * hand-off, acc-installer-restart 76379d87). Bits 2, 3, 6 and 7 stay
 * reserved. */
static bool w32_spawn_map_invalid(uint32_t flags)
{
    if (!(flags & W32_SPAWN_STD_MAP)) return (flags & ~(3u | W32_SPAWN_EXPLICIT_IMAGE)) != 0;
    if (flags & 0xccu) return true;
    for (unsigned t = 0; t < 3; t++) {
        uint32_t source = W32_SPAWN_STD_SOURCE(flags, t);
        if (source != W32_SPAWN_STD_NONE && source >= CIUKI_OPEN_MAX) return true;
    }
    return false;
}
int w32_record_validate(const void *record, uint32_t bytes, bool win32)
{

    if (bytes < sizeof(struct ciuki_w32_header)) return -EINVAL;
    const struct ciuki_w32_header *h = record;
    if (h->version != 1 || h->size != bytes || h->reserved) return -EINVAL;
    /* f7-14: the copied render3d wire is process-keyed and personality
     * neutral; native GL programs use it like the Win32 personality. */
    if(!win32 && h->operation!=W32_SERVICE && h->operation!=W32_DISPLAY && h->operation!=W32_REPORT &&
       h->operation!=W32_SYSTEM && h->operation!=W32_RENDER3D)return -EPERM;
    uint32_t size = w32_record_size(h->operation);
    if (!size) return -ENOSYS;
    if (size != bytes) return -EINVAL;
    switch (h->operation) {
    case W32_COMPAT:{const struct ciuki_w32_compat_args *a=record;
        /* fx-peimage round 2: action 3 (W32_COMPAT_ATTRIBUTES) takes action 1's sources. */
        return !a->settings||a->timestamp||a->image_size||a->file_size||
            (a->action!=1&&a->action!=2&&a->action!=W32_COMPAT_ATTRIBUTES)||
            a->bytes!=(a->action==1?65u:a->action==2?sizeof(struct ciuki_w32_compat):sizeof(struct ciuki_w32_compat_attributes))||
            (a->action==2&&(a->source||a->source_bytes))?-EINVAL:0;}
    case W32_REPORT:{const struct ciuki_w32_report_args *a=record;
        if(a->result||a->action<1||a->action>W32_REPORT_ANSWER||a->action==W32_REPORT_NATIVE_FAULT||
           a->action==W32_REPORT_HARD_ERROR)return -EINVAL;
        /* fx-peimage round 2: the desktop's answer to an "insert the disk" prompt. */
        if(a->action==W32_REPORT_ANSWER)
            return !a->code||(a->base!=W32_HARD_ERROR_RETRY&&a->base!=W32_HARD_ERROR_CANCEL)||
                a->context||a->module||a->buffer||a->bytes?-EINVAL:0;
        if(a->action==W32_REPORT_WIN16_FAULT)return !a->buffer||a->bytes!=sizeof(struct ciuki_w32_win16_fault)||!a->context||a->module?-EINVAL:0;
        if(a->action==W32_REPORT_NEXT)return a->code||a->context||a->module||a->base||!a->buffer||a->bytes!=sizeof(struct ciuki_w32_fault)?-EINVAL:0;
        if(a->action==W32_REPORT_CLOSE||a->action==W32_REPORT_REASON)return a->context||a->module||a->base||a->buffer||a->bytes?-EINVAL:0;
        return a->buffer||a->bytes||(a->action==W32_REPORT_CRASH&&!a->context)?-EINVAL:0;}
    case W32_WIN16_DOS: {
        const struct ciuki_w32_win16_dos_args *a=record;
        return a->error||!a->psp||a->action<W32_W16_DOS_OPEN||a->action>W32_W16_DOS_CLOSE||
            (a->action==W32_W16_DOS_OPEN&&!a->backing)?-EINVAL:0;
    }
    case W32_LDT: { /* f5-19b P1: version 1, one action, outputs zero on input */
        const struct ciuki_w32_ldt_args *a = record;
        if (a->error || a->action < W32_LDT_CREATE || a->action > W32_LDT_GET) return -EINVAL;
        if (a->action == W32_LDT_CREATE) return a->selector || a->low || a->high ? -EINVAL : 0;
        if (a->action == W32_LDT_ALLOC) return a->selector || a->low || a->high ? -EINVAL : 0;
        if (a->action == W32_LDT_FREE) return a->low || a->high ? -EINVAL : 0;
        if (a->action == W32_LDT_GET) return a->count || a->low || a->high ? -EINVAL : 0;
        return a->count ? -EINVAL : 0; }
    case W32_WIN16: {
        const struct ciuki_w32_win16_args *a = record;
        return a->action != W32_W16_RUN || a->event || a->vector || a->error_code || a->address || a->error ? -EINVAL : 0; }
    case W32_IDENTITY: case W32_COUNTER:
        return zero_bytes((const uint8_t *)record + sizeof(*h), bytes - sizeof(*h)) ? 0 : -EINVAL;
    case W32_VM_ALLOC: case W32_VM_FREE: case W32_VM_PROTECT: {
        const struct ciuki_w32_vm *a = record;
        if (a->reserved || a->old_protect || (h->operation == W32_VM_FREE && a->protect)) return -EINVAL;
        uint32_t native;
        if (h->operation != W32_VM_FREE && w32_protection(a->protect, &native)) return -EINVAL;
        if (h->operation == W32_VM_ALLOC && (a->flags & ~(W32_MEM_RESERVE | W32_MEM_COMMIT | W32_MEM_TOP_DOWN) ||
            !(a->flags & (W32_MEM_RESERVE | W32_MEM_COMMIT)))) return -EINVAL;
        if (h->operation == W32_VM_FREE && a->flags != W32_MEM_RELEASE && a->flags != W32_MEM_DECOMMIT) return -EINVAL;
        return h->operation == W32_VM_PROTECT && a->flags ? -EINVAL : 0;
    }
    case W32_VM_QUERY: return zero_bytes(&((const struct ciuki_w32_query *)record)->info, sizeof(struct ciuki_w32_memory_info)) ? 0 : -EINVAL;
    case W32_DISPATCHER: return ((const struct ciuki_w32_dispatcher *)record)->reserved ? -EINVAL : 0;
    case W32_CONTINUE: return ((const struct ciuki_w32_continue *)record)->reserved ? -EINVAL : 0;
    case W32_THREAD: {
        const struct ciuki_w32_thread *a = record;
        return a->tid || a->flags & ~(W32_THREAD_RESERVATION|W32_CREATE_SUSPENDED) ? -EINVAL : 0;
    }
    case W32_DIAGNOSTIC: {
        const struct ciuki_w32_diagnostic *a = record;
        if (a->kind < 1 || a->kind > CIUKI_W32_DIAG_PAINT || a->pid || a->tid) return -EINVAL;
        if (a->kind == CIUKI_W32_DIAG_PAINT) {
            struct ciuki_w32_paint q;memcpy(&q,a->payload,sizeof(q));
            if (q.action==CIUKI_W32_PAINT_DRAIN || q.action==CIUKI_W32_PAINT_DISCARD) {
                if (a->status) return -EINVAL;
                for (unsigned i=sizeof(q.action);i<sizeof(a->payload);i++) if (a->payload[i]) return -EINVAL;
                return 0;
            }
            if (a->status || !q.hwnd || q.action<CIUKI_W32_PAINT_BEGIN || q.action>CIUKI_W32_PAINT_CANCEL) return -EINVAL;
            unsigned used=sizeof(q);
            if (q.action==CIUKI_W32_PAINT_PUBLISH && q.wall_ms>=CIUKI_W32_PAINT_SLOW_MS)
                used+=sizeof(uint32_t); /* optional resident batch address */
            for (unsigned i=used;i<sizeof(a->payload);i++) if (a->payload[i]) return -EINVAL;
            return 0;
        }
        if (a->kind == CIUKI_W32_DIAG_TRACE) {
            struct ciuki_w32_trace r;
            memcpy(&r,a->payload,sizeof(r));
            if(a->status || r.event<CIUKI_W32_TRACE_BEGIN || r.event>CIUKI_W32_TRACE_CONTEXT)return -EINVAL;
            /* Fixed, fully zero-padded tokens. Never interpret the binary
             * payload as the observer's text-command protocol. */
            const char *names[]={r.module,r.symbol};
            const unsigned sizes[]={sizeof(r.module),sizeof(r.symbol)};
            for(unsigned k=0;k<2;k++){
                bool end=false;
                for(unsigned i=0;i<sizes[k];i++){
                    unsigned c=(uint8_t)names[k][i];
                    if(!c)end=true;
                    else if(end || !((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
                         c=='.'||c=='_'||c=='-'||c=='@'||c=='?'||c=='$'||c==':'||c=='#'||c=='~'))return -EINVAL;
                }
                if(!end)return -EINVAL;
            }
            return 0;
        }
        if (a->kind == CIUKI_W32_DIAG_UI) {
            struct ciuki_w32_ui_diagnostic ui;
            memcpy(&ui, a->payload, sizeof(ui));
            uint32_t event=ui.event & ~CIUKI_W32_UI_RESULT;
            return a->status || event < CIUKI_W32_UI_MESSAGE || event > CIUKI_W32_UI_DESTROY ||
                (event >= CIUKI_W32_UI_SHOW && (ui.event & CIUKI_W32_UI_RESULT)) ? -EINVAL : 0;
        }
        bool terminated = false;
        for (unsigned i = 0; i < sizeof(a->payload); i++) {
            uint8_t c = a->payload[i];
            if (!c) terminated = true;
            else if (terminated || c < 32 || c > 126) return -EINVAL;
        }
        return terminated ? 0 : -EINVAL;
    }
    case W32_SNAPSHOT: {
        const struct ciuki_w32_snapshot_args *a=record;
        return a->result||a->error||a->action<1||a->action>3?-EINVAL:0;
    }
    case W32_PROCESS: {
        const struct ciuki_w32_spawn_args *a=record;
        /* fx-bc-ax8: bits 0-1 inherit flags, bit 4 the standard descriptor map;
         * fx-instacc round 9: bit 5 lpApplicationName (w32_spawn_map_invalid). */
        return !a->image||!a->command||!a->environment||a->environment_bytes<2||a->environment_bytes>32768||a->inherit>1||w32_spawn_map_invalid(a->handle_flags)||a->process_handle||a->thread_handle||a->pid||a->tid||a->error?-EINVAL:0;
    }
    case W32_FILE: {
        const struct ciuki_w32_file_args *a=record;
        /* fx-areafix2: every action of enum w32_file_action. The bound stopped
         * at W32_F_COMM when fx-gap61 w32r3 added WATCH/WATCH_NEXT, so
         * FindFirstChangeNotification failed with ERROR_INVALID_PARAMETER
         * before reaching the service (trial upd12j, W32CORE exit 0x408).
         * fx-ntfswrite round 4: FSCTL and COMPRESSED_SIZE are the last. */
        return a->result||a->error||a->action<1||a->action>W32_F_COMPRESSED_SIZE?-EINVAL:0;
    }
    case W32_SYSTEM: {
        const struct ciuki_w32_system_args *a=record;
        if (a->action==W32_S_LAUNCH_FEEDBACK || a->action==W32_S_LAUNCH_IDLE)
            return a->handle||a->low||a->high||a->extra||a->result||a->error||
                (a->action==W32_S_LAUNCH_IDLE && (!win32 || a->value))?-EINVAL:0;
        if (!win32) return -EPERM;
        if (a->action==W32_S_THREAD_BACKGROUND)
            return a->handle||a->value||a->low||a->high||a->extra||a->result||a->error?-EINVAL:0;
        if (a->action==W32_S_PROCESS_INFO)
            return a->value||!a->low||a->high||a->extra!=sizeof(struct ciuki_w32_process_info)||a->result||a->error?-EINVAL:0;
        if (a->action==W32_S_THREAD_HIDE)
            return a->value||a->low||a->high||a->extra||a->result||a->error?-EINVAL:0;
        if (a->action==W32_S_PROCESS_BASIC)
            return a->value||a->low||a->high||a->extra||a->result||a->error?-EINVAL:0;
        if (a->action==W32_S_JOYSTICK)
            return a->handle||a->value>CIUKI_JOY_IDENTITY_QUERY||!a->low||a->high||
                a->extra!=(a->value==1 ? sizeof(struct ciuki_hid_caps) :
                    a->value==2 ? sizeof(struct ciuki_hid_state) :
                    a->value==CIUKI_JOY_IDENTITY_QUERY ? sizeof(struct ciuki_joystick_identity) : sizeof(struct ciuki_joystick_control))||
                a->result||a->error?-EINVAL:0;
        if (a->action==W32_S_READ_MEMORY || a->action==W32_S_WRITE_MEMORY)
            return a->result||a->error?-EINVAL:0;
        if (a->action==W32_S_EXIT_THREADS)
            return a->handle||a->low||a->high||a->extra||a->result||a->error?-EINVAL:0;
        if (a->action==W32_S_ERROR_MODE) /* fx-peimage round 2; unknown mode bits: error 87 */
            return a->handle||a->low>1||(!a->low&&a->value)||a->high||a->extra||a->result||a->error?-EINVAL:0;
        /* fx-areafix2: the time-zone record (low = struct ciuki_time_zone *,
         * extra = its size; GetTimeZoneInformation, SetTimeZoneInformation,
         * GetLocalTime) and GetSystemPowerStatus (outputs only) were refused
         * by the generic rule below (action past W32_S_WRITE_MEMORY, low set):
         * every Win32 program read UTC with no daylight time and an unknown
         * power source, and SetTimeZoneInformation failed with 87. */
        if (a->action==W32_S_TIME_ZONE)
            return a->handle||a->value||!a->low||a->high||a->extra!=sizeof(struct ciuki_time_zone)||
                a->result||a->error?-EINVAL:0;
        if (a->action==W32_S_POWER)
            return a->handle||a->value||a->low||a->high||a->extra||a->result||a->error?-EINVAL:0;
        if (a->action==W32_S_HANDLES)   /* fx-w32user: count only, or an array of `extra` entries */
            return a->handle||a->value||!a->low!=!a->extra||a->extra>W32_HANDLES_MAX||
                a->high||a->result||a->error?-EINVAL:0;
        return a->result||a->error||a->low||a->high||(a->extra&&(a->action!=W32_S_TERMINATE_THREAD||a->handle))||a->action<1||a->action>W32_S_WRITE_MEMORY?-EINVAL:0;
    }
    case W32_LOADER: {
        const struct ciuki_w32_loader_args *a=record;
        if(a->action==W32_LDR_OPEN)return !a->path||a->source||a->bytes||a->address||a->flags?-EINVAL:0;
        if(a->action==W32_LDR_IMAGE)return a->path||!a->source||!a->bytes||a->flags&~15u?-EINVAL:0;
        if(a->action==W32_LDR_HEADERS)return !a->path||a->source||a->bytes||a->address||a->flags?-EINVAL:0;
        if(a->action==W32_LDR_UNMAP)return a->path||a->source||a->bytes||!a->address||a->flags?-EINVAL:0;
        return -EINVAL;
    }
    case W32_WORD: {
        const struct ciuki_w32_word_args *a=record;
        return a->reserved||a->wake>1||(a->address&3)||!a->address?-EINVAL:0;
    }
    case W32_OBJECT: {const struct ciuki_w32_object_args *a=record;return a->reserved||a->result||a->error||a->action<1||a->action>W32_OBJ_TIMER_CANCEL?-EINVAL:0;}
    case W32_WAIT: {const struct ciuki_w32_wait_args *a=record;return (a->reserved&~(W32_WAIT_NEW_INPUT|W32_WAIT_SERVICES|W32_WAIT_SESSION))||a->result||a->error||a->count>64||a->all>1||a->alertable>1||a->wake_mask&~W32_QS_ALL?-EINVAL:0;}
    case W32_APC: {const struct ciuki_w32_apc_args *a=record;return a->result||a->error||a->action<1||a->action>3?-EINVAL:0;}
    case W32_CONTEXT: {const struct ciuki_w32_context_args *a=record;return a->result||a->error||a->action<1||a->action>4?-EINVAL:0;}
    case W32_MESSAGE: {const struct ciuki_w32_message_args *a=record;return a->result||a->error||a->action<1||a->action>W32_MSG_INPUT_IDLE||a->bits&~W32_QS_ALL?-EINVAL:0;}
    case W32_SECTION: {const struct ciuki_w32_section_args *a=record;return a->result||a->error||a->flags&~1u?-EINVAL:0;}
    case W32_VIEW: {const struct ciuki_w32_view_args *a=record;return a->reserved||a->result||a->error||a->action<1||a->action>3?-EINVAL:0;}
    case W32_SERVICE: {const struct ciuki_w32_service_args *a=record;return a->result||a->error||a->action<1||a->action>W32_SVC_NATIVE_IDENTITY?-EINVAL:0;}
    case W32_RENDER3D: {
        const struct ciuki_w32_render3d_args *a=record;
        return render3d_wire_valid(a) ? 0 : -EINVAL;
    }
    case W32_DISPLAY:
        /* fx-hlfix: one rule with the presenters' fixtures (present_abi.h);
         * a damaged FRAME is valid, its bounds are the FRAME handler's. */
        return ciuki_w32_display_record_valid(record) ? 0 : -EINVAL;
    default: return 0;
    }
}
void w32_identity(struct ciuki_w32_identity *a)
{
    memset((uint8_t *)a + 16, 0, sizeof(*a) - 16);
    a->major = 4; a->minor = 10; a->build = 2222; a->platform = 1;
    a->get_version = 0xC0000000u | (10u << 8) | 4; /* fx-installers: Windows 98 SE packed value */
    a->directx = 0x0007000a; /* installation identity, no D3D capability claim */
    a->cpu_features = (g_cpu_fxsr ? 1u : 0u) | (g_cpu_sse ? 2u : 0u);
    memcpy(a->csd, " A ", 4);
}
