/* Private diagnostic names; no wire or SDK extension.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_W32_LATENCY_H
#define CIUKI_W32_LATENCY_H
#define W32_NATIVE_DIAGNOSTIC 0x80000000u
/* fx-hlfix: a record the copy or w32_record_validate refused before
 * dispatch. Its action is the requested operation (0 when the header was
 * not read): `[3d] ops` prints a refused W32_DISPLAY as 65534.513, where it
 * used to be an anonymous 0.0 (the trial logs' 113 refusals a second). */
#define W32_REFUSED_RECORD 0xFFFEu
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
/* The operation/action pair that latency, activity and lease profiling
 * records show for one W32 call. COPIED: the record bytes were read;
 * VALID: w32_record_validate accepted them. Actions are recorded for every
 * record kind that has one (fx-hlfix: W32_DISPLAY frames read 513.3, grants
 * 513.1, palettes 513.4, instead of 513.0 for all). */
static inline void w32_record_key(const void *record, uint32_t bytes, bool copied, bool valid,
                                  uint32_t *operation, uint32_t *action)
{
    const struct ciuki_w32_header *h=record;
    *operation=0; *action=0;
    if (!copied || bytes<sizeof(*h)) { *operation=W32_REFUSED_RECORD; return; }
    if (!valid) { *operation=W32_REFUSED_RECORD; *action=h->operation&0xFFFFu; return; }
    *operation=h->operation;
    switch (h->operation) {
    case W32_FILE: *action=((const struct ciuki_w32_file_args *)record)->action; break;
    case W32_OBJECT: *action=((const struct ciuki_w32_object_args *)record)->action; break;
    case W32_SYSTEM: *action=((const struct ciuki_w32_system_args *)record)->action; break;
    case W32_MESSAGE: *action=((const struct ciuki_w32_message_args *)record)->action; break;
    case W32_SERVICE: *action=((const struct ciuki_w32_service_args *)record)->action; break;
    case W32_LDT: *action=((const struct ciuki_w32_ldt_args *)record)->action; break;
    case W32_DISPLAY: *action=((const struct ciuki_w32_display_args *)record)->action; break;
    case W32_RENDER3D: *action=((const struct ciuki_w32_render3d_args *)record)->action; break;
    case W32_APC: *action=((const struct ciuki_w32_apc_args *)record)->action; break;
    case W32_CONTEXT: *action=((const struct ciuki_w32_context_args *)record)->action; break;
    case W32_VIEW: *action=((const struct ciuki_w32_view_args *)record)->action; break;
    /* fx-gtamenu: the kind (1 text, 2 crash, 3 stub, CIUKI_W32_DIAG_UI 4,
     * _TRACE 5, _PAINT 6), so `[3d] ops` names which diagnostic a program
     * pays for (GTA III's menu: 11.0 x14826 a second on T23 boot 193). */
    case W32_DIAGNOSTIC: *action=((const struct ciuki_w32_diagnostic *)record)->kind; break;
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
        case CIUKI_SYS_WAIT_WORD: return "WaitOnAddress";
        case CIUKI_SYS_DEVCTL: return "DeviceControl";
        /* Preserve the familiar names above. Use the exact native
         * operation name for the remaining calls of a Win32 thread. */
#define NATIVE(n) case CIUKI_SYS_##n: return #n
        NATIVE(EXIT); NATIVE(DEBUG_WRITE); NATIVE(PROBE_REPORT); NATIVE(PROBE_QUERY);
        NATIVE(SPAWN); NATIVE(WAITPID); NATIVE(GETPID); NATIVE(GETPPID);
        NATIVE(THREAD_CREATE); NATIVE(THREAD_EXIT); NATIVE(TLS_SET); NATIVE(WAKE_WORD);
        NATIVE(MMAP); NATIVE(MUNMAP); NATIVE(MPROTECT); NATIVE(BRK);
        NATIVE(OPEN); NATIVE(PREAD); NATIVE(PWRITE); NATIVE(LSEEK64);
        NATIVE(FSTAT); NATIVE(STAT); NATIVE(GETDENTS); NATIVE(MKDIR); NATIVE(RMDIR);
        NATIVE(RENAME); NATIVE(UNLINK); NATIVE(DUP); NATIVE(DUP2); NATIVE(FCNTL);
        NATIVE(FTRUNCATE); NATIVE(GETCWD); NATIVE(CHDIR); NATIVE(CLOCK_GETTIME);
        NATIVE(NANOSLEEP); NATIVE(SIGACTION); NATIVE(SIGPROCMASK); NATIVE(KILL);
        NATIVE(SIGRETURN); NATIVE(UNAME); NATIVE(SURFACE_CREATE); NATIVE(SURFACE_MAP);
        NATIVE(SURFACE_INFO); NATIVE(PRESENT); NATIVE(INPUT_READ); NATIVE(CHANNEL_PAIR);
        NATIVE(THREAD_JOIN); NATIVE(THREAD_DETACH); NATIVE(DISPLAY_INFO); NATIVE(THREAD_KILL);
        NATIVE(PROC_LIST); NATIVE(PROC_TERMINATE); NATIVE(DOSVM); NATIVE(POWER);
        NATIVE(DISPLAY); NATIVE(LAUNCH_MARK); NATIVE(DEVICES); NATIVE(DISPLAY_ACCEL);
        NATIVE(SOCKET); NATIVE(BIND); NATIVE(CONNECT); NATIVE(LISTEN); NATIVE(ACCEPT);
        NATIVE(SENDTO); NATIVE(RECVFROM); NATIVE(SHUTDOWN); NATIVE(SOCKNAME);
        NATIVE(SOCKOPT); NATIVE(RESOLVE4); NATIVE(NETCTL); NATIVE(GETENTROPY);
        NATIVE(TIME); NATIVE(FILE_INFO); NATIVE(RECOVERY); NATIVE(NET_INFO);
        NATIVE(SECURITY); NATIVE(NPIPE); NATIVE(SURFACE_REOPEN); NATIVE(PRIORITY);
        NATIVE(MAILSLOT); NATIVE(DRIVER_CONTROL); NATIVE(PCCARD); NATIVE(BLOCK_JOB);
        NATIVE(ISA_DEVICE); NATIVE(NDIS_DEVICE);
#undef NATIVE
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
    case W32_REFUSED_RECORD: return "Refused";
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
#endif
