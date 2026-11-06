/* Private diagnostic names; no wire or SDK extension.
 * SPDX-License-Identifier: GPL-2.0-only */
#define W32_NATIVE_DIAGNOSTIC 0x80000000u
/* Only semantically deliberate waits receive a blocked-time allowance.
 * File/provider/namespace and service transactions must still be diagnosed. */
static inline void w32_latency_expect(struct task *task, const void *record)
{
    const struct ciuki_w32_header *h=record;
    if (h->operation==W32_WAIT) {
        task->w32_deliberate_wait=true;
        task->w32_wait_timeout=((const struct ciuki_w32_wait_args *)record)->timeout;
    } else if (h->operation==W32_WORD && !((const struct ciuki_w32_word_args *)record)->wake) {
        task->w32_deliberate_wait=true;
        task->w32_wait_timeout=W32_INFINITE;
    } else if (h->operation==W32_SERVICE &&
        ((const struct ciuki_w32_service_args *)record)->action==W32_SVC_WAIT) {
        task->w32_deliberate_wait=true;
        task->w32_wait_timeout=((const struct ciuki_w32_service_args *)record)->pid;
    }
}
static inline bool w32_latency_slow(const struct task *task, uint64_t elapsed, uint64_t blocked)
{
    if (!task->w32_deliberate_wait) return elapsed>250;
    /* Widen before adding the grace period; INFINITE is never a deadline.
     * Clamp accounting to elapsed so a bad sample cannot underflow. */
    if (task->w32_wait_timeout!=W32_INFINITE &&
        elapsed>(uint64_t)task->w32_wait_timeout+250) return true;
    return elapsed-(blocked<elapsed ? blocked : elapsed)>250;
}
static inline const char *w32_file_name(uint32_t action)
{
    switch (action) {
    case W32_F_OPEN: return "CreateFile";
    case W32_F_READ: return "ReadFile";
    case W32_F_WRITE: return "WriteFile";
    case W32_F_FLUSH: return "FlushFileBuffers";
    case W32_F_SEEK: return "SetFilePointer";
    case W32_F_STAT: return "GetFileInformation";
    case W32_F_TRUNCATE: return "SetEndOfFile";
    case W32_F_LOCK: return "LockFile";
    case W32_F_UNLOCK: return "UnlockFile";
    default: return "File";
    }
}
static inline const char *w32_call_name(uint32_t operation, uint32_t action)
{
    if (operation==W32_FILE) return w32_file_name(action);
    if (operation==W32_NATIVE_DIAGNOSTIC) {
        switch (action) {
        case CIUKI_SYS_SLEEP_MS: return "Sleep";
        case CIUKI_SYS_YIELD: return "Yield";
        case CIUKI_SYS_CHANNEL_SEND: return "IPCSend";
        case CIUKI_SYS_CHANNEL_RECV: return "IPCReceive";
        case CIUKI_SYS_READ: return "NativeRead";
        case CIUKI_SYS_WRITE: return "NativeWrite";
        case CIUKI_SYS_CLOSE: return "NativeClose";
        case CIUKI_SYS_FSYNC: return "NativeSync";
        case CIUKI_SYS_POLL: return "Poll";
        default: return "Native";
        }
    }
    if (operation==W32_OBJECT && action==W32_OBJ_CLOSE) return "CloseHandle";
    if (operation==W32_OBJECT && action==W32_OBJ_DUPLICATE) return "DuplicateHandle";
    if (operation==W32_MESSAGE && (action==W32_MSG_SEND || action==W32_MSG_START)) return "SendMessage";
    if (operation==W32_MESSAGE && action==W32_MSG_INPUT_IDLE) return "WaitForInputIdle";
    if (operation==W32_SERVICE && action==W32_SVC_CONNECT) return "ServiceConnect";
    switch (operation) {
#define NAME(op,name) case op: return name
    NAME(W32_COMPAT,"Compat"); NAME(W32_REPORT,"Report");
    NAME(W32_SNAPSHOT,"Snapshot"); NAME(W32_PROCESS,"Process");
    NAME(W32_SYSTEM,"System"); NAME(W32_LOADER,"Loader");
    NAME(W32_WORD,"WaitOnAddress"); NAME(W32_OBJECT,"Object");
    NAME(W32_WAIT,"Wait"); NAME(W32_APC,"APC");
    NAME(W32_CONTEXT,"Context"); NAME(W32_MESSAGE,"Message");
    NAME(W32_SECTION,"Section"); NAME(W32_VIEW,"View");
    NAME(W32_SERVICE,"Service"); NAME(W32_RENDER3D,"Render3D");
    NAME(W32_DISPLAY,"Display"); NAME(W32_IDENTITY,"Identity");
    NAME(W32_COUNTER,"Counter"); NAME(W32_VM_ALLOC,"VirtualAlloc");
    NAME(W32_VM_FREE,"VirtualFree"); NAME(W32_VM_PROTECT,"VirtualProtect");
    NAME(W32_VM_QUERY,"VirtualQuery"); NAME(W32_DISPATCHER,"Dispatcher");
    NAME(W32_CONTINUE,"Continue"); NAME(W32_RAISE,"RaiseException");
    NAME(W32_THREAD,"CreateThread"); NAME(W32_DIAGNOSTIC,"Diagnostic");
    NAME(W32_LDT,"Win16Ldt"); NAME(W32_WIN16,"Win16Run");
#undef NAME
    default: return "Invalid";
    }
}
static inline const char *w32_wait_name(uint32_t kind, uint64_t blocked, uint32_t operation)
{
    switch (kind) {
    case 1: return "namespace";
    case 2: return "drive";
    case 3: return "provider";
    case 4: return "transport";
    case 5: return "cache";
    case 6: return "ipc";
    }
    if (!blocked) return "none";
    if (operation==W32_SERVICE) return "server";
    if (operation==W32_MESSAGE) return "message";
    if (operation==W32_WORD) return "lock";
    return "thread";
}
