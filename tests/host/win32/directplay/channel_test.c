/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Actual patched Lobby A/W methods and global queue engine. Separate forked
 * endpoints share only the mapped Wine arena and the kernel-object model.
 * Win32 handles are scoped to process tables; process objects outlive PID reuse.
 */
#include <assert.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#define COBJMACROS
#define INITGUID
#include "windef.h"
#include "winbase.h"
static DWORD WINAPI model_current_id(void);
static DWORD WINAPI model_get_error(void);
static void WINAPI model_set_error(DWORD);
#define GetCurrentProcessId model_current_id
#define GetLastError model_get_error
#define SetLastError model_set_error
#include "channel-under-test.c"

#define HANDLES 512
#define OBJECTS 1024
struct object { int refs, kind; DWORD pid; atomic_int signal; char name[64]; };
struct process { DWORD pid; int handle[HANDLES]; };
struct kernel {
    pthread_mutex_t semaphore, handles_lock;
    struct object object[OBJECTS];
    struct process process[4];
};
static struct kernel *kernel;
static DWORD identity;
static int fail_duplicate, fail_signal;
static int deny_token_open;
static unsigned mutation_stop;
static atomic_uint lock_calls, lock_timeouts, module_refs;
static pthread_t message_worker;
static unsigned child_exit_failures;
static atomic_int hold_ready, hold_release;
static void model_checkpoint(unsigned point)
{
    if (mutation_stop == point) pthread_exit((void *)1);
}
static DWORD model_error;
static DWORD WINAPI model_get_error(void) { return model_error; }
static void WINAPI model_set_error(DWORD error) { model_error = error; }
static DWORD WINAPI model_current_id(void) { return identity; }
static struct process *table(DWORD pid)
{
    for (unsigned i = 0; i < 4; i++) if (kernel->process[i].pid == pid) return &kernel->process[i];
    abort();
}
static int process_object(DWORD pid)
{
    int dead = 0;
    for (unsigned i = 1; i < OBJECTS; i++)
        if (kernel->object[i].refs && kernel->object[i].kind == 1 && kernel->object[i].pid == pid)
        {
            if (!kernel->object[i].signal) return i;
            dead = i;
        }
    return dead;
}
static int lookup(DWORD pid, HANDLE handle)
{
    if (handle == (HANDLE)(LONG_PTR)-1) return process_object(pid);
    ULONG_PTR n = (ULONG_PTR)handle;
    if (n < 1000 || n >= 1000 + HANDLES) return 0;
    return table(pid)->handle[n - 1000];
}
static HANDLE install(DWORD pid, int object)
{
    struct process *process = table(pid);
    for (unsigned i = 0; i < HANDLES; i++) if (!process->handle[i])
    {
        process->handle[i] = object;
        kernel->object[object].refs++;
        return (HANDLE)(ULONG_PTR)(i + 1000);
    }
    abort();
}
static void close_in(DWORD pid, HANDLE handle)
{
    int object = lookup(pid, handle);
    assert(object && handle != (HANDLE)(LONG_PTR)-1);
    assert(kernel->object[object].refs > 0);
    kernel->object[object].refs--;
    table(pid)->handle[(ULONG_PTR)handle - 1000] = 0;
}
static DWORD process_id(HANDLE handle)
{
    int object = lookup(identity, handle);
    if (!object || kernel->object[object].kind != 1 || kernel->object[object].signal) return 0;
    return kernel->object[object].pid;
}
BOOL WINAPI CloseHandle(HANDLE handle)
{
    if (handle == (HANDLE)1 || handle == (HANDLE)2) return TRUE;
    pthread_mutex_lock(&kernel->handles_lock);
    close_in(identity, handle);
    pthread_mutex_unlock(&kernel->handles_lock);
    return TRUE;
}
HANDLE WINAPI OpenProcess(DWORD access, BOOL inherit, DWORD pid)
{
    (void)access; assert(!inherit);
    pthread_mutex_lock(&kernel->handles_lock);
    int object = process_object(pid);
    HANDLE handle = !object || kernel->object[object].signal ? NULL : install(identity, object);
    pthread_mutex_unlock(&kernel->handles_lock);
    if (!handle) SetLastError(ERROR_INVALID_PARAMETER);
    return handle;
}
BOOL WINAPI DuplicateHandle(HANDLE source, HANDLE handle, HANDLE destination,
                             HANDLE *out, DWORD access, BOOL inherit, DWORD flags)
{
    assert(!inherit);
    if (handle == GetCurrentProcess() && !flags) assert(access == (PROCESS_DUP_HANDLE | SYNCHRONIZE));
    if (fail_duplicate && !--fail_duplicate) return FALSE;
    pthread_mutex_lock(&kernel->handles_lock);
    DWORD src = process_id(source), dst = process_id(destination);
    int object = src ? lookup(src, handle) : 0;
    if (object && dst)
    {
        *out = install(dst, object);
        if (flags & DUPLICATE_CLOSE_SOURCE) close_in(src, handle);
    }
    pthread_mutex_unlock(&kernel->handles_lock);
    return object && dst;
}
HANDLE WINAPI CreateEventW(SECURITY_ATTRIBUTES *security, BOOL manual, BOOL initial, const WCHAR *name)
{
    (void)security; assert(manual && !name);
    pthread_mutex_lock(&kernel->handles_lock);
    HANDLE handle = NULL;
    for (unsigned i = 1; i < OBJECTS; i++) if (!kernel->object[i].refs)
    {
        kernel->object[i] = (struct object){.kind = 2, .signal = initial};
        handle = install(identity, i);
        break;
    }
    pthread_mutex_unlock(&kernel->handles_lock);
    assert(handle); return handle;
}
HANDLE WINAPI CreateEventA(SECURITY_ATTRIBUTES *security, BOOL manual, BOOL initial, const char *name)
{
    HANDLE handle = CreateEventW(security, manual, initial, NULL);
    if (name) strcpy(kernel->object[lookup(identity, handle)].name, name);
    SetLastError(0);
    return handle;
}
HANDLE WINAPI OpenEventA(DWORD access, BOOL inherit, const char *name)
{
    assert(access == SYNCHRONIZE && !inherit && name);
    if (deny_token_open) { SetLastError(ERROR_ACCESS_DENIED); return NULL; }
    pthread_mutex_lock(&kernel->handles_lock);
    HANDLE handle = NULL;
    for (unsigned i = 1; i < OBJECTS; i++)
        if (kernel->object[i].refs && kernel->object[i].kind == 2 && !strcmp(kernel->object[i].name, name))
        {
            handle = install(identity, i); break;
        }
    pthread_mutex_unlock(&kernel->handles_lock);
    if (!handle) SetLastError(ERROR_FILE_NOT_FOUND);
    return handle;
}
BOOL WINAPI SetEvent(HANDLE handle)
{
    if (fail_signal) { fail_signal = 0; return FALSE; }
    int object = lookup(identity, handle);
    if (!object || kernel->object[object].kind != 2) return FALSE;
    kernel->object[object].signal = 1;
    return TRUE;
}
BOOL WINAPI ResetEvent(HANDLE handle)
{
    int object = lookup(identity, handle);
    if (!object || kernel->object[object].kind != 2) return FALSE;
    kernel->object[object].signal = 0;
    return TRUE;
}
DWORD WINAPI WaitForSingleObject(HANDLE handle, DWORD timeout)
{
    if (handle == (HANDLE)1)
    {
        lock_calls++;
        assert(timeout != INFINITE);
        struct timespec until; assert(!clock_gettime(CLOCK_REALTIME, &until));
        until.tv_nsec += timeout * 1000000;
        until.tv_sec += until.tv_nsec / 1000000000; until.tv_nsec %= 1000000000;
        int rc = timeout ? pthread_mutex_timedlock(&kernel->semaphore, &until) : pthread_mutex_trylock(&kernel->semaphore);
        if (rc == ETIMEDOUT || rc == EBUSY) { lock_timeouts++; return WAIT_TIMEOUT; }
        if (rc == EOWNERDEAD)
        {
            assert(!pthread_mutex_consistent(&kernel->semaphore));
            return WAIT_ABANDONED;
        }
        assert(!rc);
        return WAIT_OBJECT_0;
    }
    int object = lookup(identity, handle);
    if (!object) return WAIT_FAILED;
    assert(timeout != INFINITE);
    for (DWORD elapsed = 0; ; elapsed++)
    {
        if (kernel->object[object].signal) return WAIT_OBJECT_0;
        if (elapsed == timeout) return WAIT_TIMEOUT;
        struct timespec pause = {.tv_nsec = 1000000}; nanosleep(&pause, NULL);
    }
}
DWORD WINAPI WaitForMultipleObjects(DWORD count, const HANDLE *events, BOOL all, DWORD timeout)
{
    assert(!all && timeout == INFINITE);
    for (;;)
    {
        for (unsigned i = 0; i < count; i++)
        {
            DWORD wait = WaitForSingleObject(events[i], 0);
            if (wait == WAIT_OBJECT_0) return WAIT_OBJECT_0 + i;
            assert(wait == WAIT_TIMEOUT);
        }
        struct timespec pause = {.tv_nsec = 1000000}; nanosleep(&pause, NULL);
    }
}
BOOL WINAPI GetModuleHandleExW(DWORD flags, const WCHAR *address, HMODULE *module)
{
    assert(flags == GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS && address);
    module_refs++; *module = (HMODULE)123; return TRUE;
}
BOOL WINAPI FreeLibrary(HMODULE module)
{
    assert(module == (HMODULE)123 && module_refs); module_refs--; return TRUE;
}
void WINAPI FreeLibraryAndExitThread(HMODULE module, DWORD code)
{
    assert(!code); FreeLibrary(module); pthread_exit(NULL);
}
struct thread_start { LPTHREAD_START_ROUTINE function; void *argument; };
static void *start_message_worker(void *context)
{
    struct thread_start start = *(struct thread_start *)context;
    free(context); start.function(start.argument); abort();
}
HANDLE WINAPI CreateThread(SECURITY_ATTRIBUTES *security, SIZE_T stack,
                          LPTHREAD_START_ROUTINE function, void *argument, DWORD flags, DWORD *id)
{
    assert(!security && !stack && !flags);
    struct thread_start *start = malloc(sizeof(*start)); assert(start);
    *start = (struct thread_start){function, argument};
    assert(!pthread_create(&message_worker, NULL, start_message_worker, start));
    *id = 99;
    return CreateEventW(NULL, TRUE, FALSE, NULL); /* disposable thread-handle model */
}
BOOL WINAPI ReleaseMutex(HANDLE handle)
{
    assert(handle == (HANDLE)1);
    assert(!pthread_mutex_unlock(&kernel->semaphore));
    return TRUE;
}
BOOL WINAPI UnmapViewOfFile(const void *address) { assert(address == lpSharedStaticData); return TRUE; }

static IDirectPlayLobbyImpl lobby;
static HRESULT send_message(int wide, DWORD id, DWORD flags, const void *bytes, DWORD size)
{
    if (wide) return IDirectPlayLobby3Impl_SendLobbyMessage(&lobby.IDirectPlayLobby3_iface, flags, id, (void *)bytes, size);
    return IDirectPlayLobby3AImpl_SendLobbyMessage(&lobby.IDirectPlayLobby3A_iface, flags, id, (void *)bytes, size);
}
static HRESULT receive_message(int wide, DWORD id, DWORD flags, DWORD *kind, void *bytes, DWORD *size)
{
    if (wide) return IDirectPlayLobby3Impl_ReceiveLobbyMessage(&lobby.IDirectPlayLobby3_iface, flags, id, kind, bytes, size);
    return IDirectPlayLobby3AImpl_ReceiveLobbyMessage(&lobby.IDirectPlayLobby3A_iface, flags, id, kind, bytes, size);
}
static HRESULT set_event(int wide, DWORD id, HANDLE event)
{
    if (wide) return IDirectPlayLobby3Impl_SetLobbyMessageEvent(&lobby.IDirectPlayLobby3_iface, 0, id, event);
    return IDirectPlayLobby3AImpl_SetLobbyMessageEvent(&lobby.IDirectPlayLobby3A_iface, 0, id, event);
}
static void expect_message(int wide, DWORD id, DWORD flag, const void *bytes, DWORD length)
{
    BYTE buffer[DPL_MESSAGE_BYTES]; DWORD size = 0, kind = 99;
    HRESULT hr = receive_message(wide, id, 0, &kind, NULL, &size);
    if (hr != DPERR_BUFFERTOOSMALL)
        fprintf(stderr, "query failed: self=%u app=%u expected bytes=%u first=%02x hr=%08x\n", identity, id, length, *(const BYTE *)bytes, (unsigned)hr);
    assert(hr == DPERR_BUFFERTOOSMALL);
    assert(size == length && kind == flag);
    size--;
    memset(buffer, 0xaa, sizeof(buffer));
    assert(receive_message(!wide, id, 0, &kind, buffer, &size) == DPERR_BUFFERTOOSMALL);
    assert(size == length && buffer[0] == 0xaa);
    size = sizeof(buffer);
    assert(receive_message(wide, id, 0, &kind, buffer, &size) == DP_OK);
    assert(kind == flag && size == length && !memcmp(buffer, bytes, size));
}
static unsigned blocks(void)
{
    unsigned used = 0; for (unsigned i = 0; i < dwMaxBlock; i++) used += !!lpMemArea[i].used; return used;
}
static unsigned handles(DWORD pid)
{
    unsigned count = 0; for (unsigned i = 0; i < HANDLES; i++) count += !!table(pid)->handle[i]; return count;
}
static void *interrupted(void *context)
{
    DWORD id = (ULONG_PTR)context;
    BYTE bytes[32]; DWORD size = sizeof(bytes), kind;
    if (mutation_stop <= 2) send_message(0, id, 0, "interrupted", 12);
    else if (mutation_stop == 3 || mutation_stop == 5) receive_message(1, id, 0, &kind, bytes, &size);
    else DPLAYX_LobbySystemMessage(id, DPLSYS_APPTERMINATED);
    abort(); /* every chosen instruction boundary must actually be reached */
}
static void child_die(void);
static void *holder(void *unused)
{
    (void)unused;
    assert(DPLAYX_Lock(100)); atomic_store(&hold_ready, 1);
    while (!atomic_load(&hold_release)) sched_yield();
    DPLAYX_Unlock(); return NULL;
}
static void interrupted_transactions(DWORD parent)
{
    DWORD peer = 0xffff, kind = 0, size = 0;
    DPLCONNECTION conn = {.dwSize = sizeof(conn)};
    DPSESSIONDESC2 session = {.dwSize = sizeof(session)}; conn.lpSessionDesc = &session;
    assert(DPLAYX_CreateLobbyApplication(peer));
    assert(DPLAYX_SetConnectionSettingsA(0, peer, &conn) == DP_OK);
    HANDLE event = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(set_event(0, peer, event) == DP_OK);
    identity = peer; assert(set_event(1, 0, event = CreateEventW(NULL, TRUE, FALSE, NULL)) == DP_OK);
    CloseHandle(event); identity = parent;
    unsigned baseline = blocks();
    for (unsigned point = 1; point <= 4; point++)
    {
        identity = peer;
        assert(send_message(0, 0, 0, "stable", 7) == DP_OK);
        identity = parent;
        if (point == 2 || point == 4) assert(send_message(1, peer, 0, "to-child", 9) == DP_OK);
        unsigned before = blocks();
        mutation_stop = point;
        pthread_t worker; assert(!pthread_create(&worker, NULL, interrupted, (void *)(ULONG_PTR)peer));
        void *result; assert(!pthread_join(worker, &result) && result == (void *)1);
        mutation_stop = 0;
        /* This actual API acquisition receives WAIT_ABANDONED. It must roll
         * back pool allocation, old-tail links, dequeue and death/drain state. */
        size = 0;
        assert(receive_message(0, peer, 0, &kind, NULL, &size) == DPERR_BUFFERTOOSMALL);
        assert(blocks() == before && !lobbyData[0].terminated);
        expect_message(1, peer, 0, "stable", 7);
        assert(receive_message(0, peer, 0, &kind, NULL, &size) == DPERR_NOMESSAGES);
        identity = peer;
        if (point == 2 || point == 4) expect_message(0, 0, 0, "to-child", 9);
        assert(receive_message(0, 0, 0, &kind, NULL, &size) == DPERR_NOMESSAGES);
        identity = parent;
        assert(blocks() == baseline);
    }
    /* A live guard owner cannot be taken over. Send times out; both detach
     * forms return without waiting for it or reading its mutable structures. */
    pthread_t worker; atomic_store(&hold_ready, 0); atomic_store(&hold_release, 0);
    assert(!pthread_create(&worker, NULL, holder, NULL));
    while (!atomic_load(&hold_ready)) sched_yield();
    assert(send_message(0, peer, 0, "busy", 5) == DPERR_GENERIC);
    unsigned before = lock_calls;
    assert(model_detach((void *)1) && lock_calls == before && !free_connections_calls);
    struct dpl_journal *saved = journal;
    void *saved_mapping = lpSharedStaticData;
    hDplayxSharedMem = (HANDLE)2;
    assert(!DPLAYX_DestructData() && lock_calls == before + 1);
    journal = saved;
    lpSharedStaticData = saved_mapping;
    atomic_store(&hold_release, 1); assert(!pthread_join(worker, NULL));
    /* Termination is queued, but both getters must reject the freed settings. */
    DPLAYX_LobbySystemMessage(peer, DPLSYS_APPTERMINATED);
    assert(lobbyData[0].terminated && !lobbyData[0].lpConn && lobbyData[0].queue[0].head);
    for (unsigned wide = 0; wide < 2; wide++)
        for (unsigned output = 0; output < 2; output++)
        {
            BYTE bytes[1024]; memset(bytes, 0xa5, sizeof(bytes)); size = sizeof(bytes);
            HRESULT hr = wide ? DPLAYX_GetConnectionSettingsW(peer, output ? bytes : NULL, &size) :
                                DPLAYX_GetConnectionSettingsA(peer, output ? bytes : NULL, &size);
            assert(hr == DPERR_APPNOTSTARTED && bytes[0] == 0xa5 && size == sizeof(bytes));
        }
    DPLMSG_SYSTEMMESSAGE terminal = {DPLSYS_APPTERMINATED, {0}};
    expect_message(0, peer, DPLMSG_SYSTEM, &terminal, sizeof(terminal));
    /* Caller event is the only handle not owned by the channel. */
    assert(handles(parent) == 1 && !handles(peer) && !blocks());
    for (unsigned i = 0; i < HANDLES; i++) if (table(parent)->handle[i])
        CloseHandle((HANDLE)(ULONG_PTR)(1000 + i));
    puts("CHECK recovery: abandoned allocation/append/dequeue/drain, bounded live-owner/detach, terminal A/W settings");
}
static void orphaned_pairs(DWORD parent)
{
    DWORD peer = 0xffff, keeper = 0xfffe;
    kernel->process[3].pid = keeper;
    kernel->object[5] = (struct object){.kind = 1, .pid = keeper, .refs = 1};
    for (unsigned cycle = 0; cycle < 40; cycle++)
    {
        kernel->object[1].signal = kernel->object[3].signal = 0;
        identity = parent;
        assert(DPLAYX_CreateLobbyApplication(peer));
        assert(send_message(0, peer, 0, "orphan-child", 13) == DP_OK);
        identity = peer;
        assert(send_message(1, 0, 0, "orphan-parent", 14) == DP_OK);
        child_die(); identity = parent; child_die();
        identity = keeper;
        DWORD size = 0, kind = 0;
        if (!cycle)
        {
            deny_token_open = 1;
            assert(receive_message(0, 0, 0, &kind, NULL, &size) == DPERR_NOTLOBBIED);
            assert(lobbyData[0].dwAppID && blocks() == 2);
            deny_token_open = 0;
            kernel->object[6] = (struct object){.kind = 1, .pid = parent, .refs = 1};
            /* Both original endpoint tokens disappeared. A reused live PID
             * must neither pin the old reservation nor authorize foreign closes. */
        }
        assert(receive_message(0, 0, 0, &kind, NULL, &size) == DPERR_NOTLOBBIED);
        for (unsigned i = 0; i < numSupportedLobbies; i++) assert(!lobbyData[i].dwAppID);
        assert(!blocks() && !handles(parent) && !handles(peer) && !handles(keeper));
        kernel->object[6].signal = 1;
    }
    puts("CHECK orphans: keeper reclaimed 40 dead parent/child pairs without endpoint callbacks or foreign closes");
    kernel->object[1].signal = kernel->object[3].signal = 0;
    identity = parent;
}
static void lifecycle_quota(DWORD parent)
{
    DWORD peer = 0xffff;
    assert(DPLAYX_CreateLobbyApplication(peer));
    DPLAYX_LobbySystemMessage(peer, DPLSYS_CONNECTIONSETTINGSREAD);
    identity = peer;
    for (unsigned i = 0; i < DPL_MESSAGE_COUNT; i++) assert(send_message(i & 1, 0, 0, &i, sizeof(i)) == DP_OK);
    assert(send_message(1, 0, 0, "overflow", 9) == DPERR_OUTOFMEMORY);
    assert(DPLAYX_Lock(100)); DPLAYX_ChildDied(&lobbyData[0], 1); DPLAYX_Unlock();
    assert(lobbyData[0].queue[0].count == DPL_MESSAGE_COUNT + DPL_SYSTEM_RESERVE);
    assert(lobbyData[0].queue[0].applications == DPL_MESSAGE_COUNT);
    identity = parent;
    DPLMSG_SYSTEMMESSAGE message = {DPLSYS_CONNECTIONSETTINGSREAD, {0}};
    expect_message(0, peer, DPLMSG_SYSTEM, &message, sizeof(message));
    for (unsigned i = 0; i < DPL_MESSAGE_COUNT; i++) expect_message(i & 1, peer, 0, &i, sizeof(i));
    message.dwType = DPLSYS_APPTERMINATED;
    expect_message(1, peer, DPLMSG_SYSTEM, &message, sizeof(message));
    assert(!blocks() && !handles(peer) && !handles(parent));
    puts("CHECK quota: 16 application messages plus both lifecycle entries, FIFO preserved");
}
static void step(int fd)
{
    char byte = 'x'; assert(write(fd, &byte, 1) == 1);
}
static void wait_step(int fd)
{
    char byte; assert(read(fd, &byte, 1) == 1 && byte == 'x');
}
static void child_die(void)
{
    pthread_mutex_lock(&kernel->handles_lock);
    int object = process_object(identity);
    kernel->object[object].signal = 1;
    for (unsigned i = 0; i < HANDLES; i++) if (table(identity)->handle[i])
        close_in(identity, (HANDLE)(ULONG_PTR)(i + 1000));
    pthread_mutex_unlock(&kernel->handles_lock);
}
static void child(int input, int output)
{
    identity = getpid(); wait_step(input);
    DWORD size = 0, kind = 0;
    assert(receive_message(0, 0, 0, &kind, NULL, &size) == DPERR_NOMESSAGES);
    /* The inherited connection-setting handoff remains copied. */
    assert(DPLAYX_GetConnectionSettingsA(0, NULL, &size) == DPERR_BUFFERTOOSMALL);
    _Alignas(DPLCONNECTION) BYTE settings[508]; DWORD cap = sizeof(settings);
    assert(DPLAYX_GetConnectionSettingsA(0, settings, &cap) == DP_OK);
    assert(((DPLCONNECTION *)settings)->dwFlags == 17);
    /* The pending settings-read message must not reduce the 16 app slots. */
    for (unsigned i = 0; i < DPL_MESSAGE_COUNT; i++)
        assert(send_message(i & 1, 0, 0, &i, sizeof(i)) == DP_OK);
    assert(send_message(0, 0, 0, "overflow", 9) == DPERR_OUTOFMEMORY);
    HANDLE event = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(set_event(1, 0, event) == DP_OK);
    CloseHandle(event); /* implementation owns copies, not this caller handle */
    step(output); wait_step(input);
    BYTE long_message[DPL_MESSAGE_BYTES]; for (unsigned i = 0; i < sizeof(long_message); i++) long_message[i] = i;
    expect_message(1, 0, DPLMSG_STANDARD, long_message, sizeof(long_message));
    assert(WaitForSingleObject(lobbyData[0].queue[1].event, 0) == WAIT_TIMEOUT);
    step(output); wait_step(input);
    for (unsigned i = 0; i < DPL_MESSAGE_COUNT; i++) expect_message(i & 1, 0, 0, &i, sizeof(i));
    assert(send_message(0, 0, DPLMSG_STANDARD, "reply", 6) == DP_OK);
    step(output); wait_step(input);
    /* Abrupt death: leave copied data and both event registrations pending. */
    assert(send_message(1, 0, 0, "last", 5) == DP_OK);
    /* Die with the interprocess guard held and a mutation not committed. The
     * parent must recover the old FIFO and discard these extra copied bytes. */
    assert(DPLAYX_Lock(100));
    assert(DPLAYX_Enqueue(&lobbyData[0], 0, 0, "uncommitted", 12) == DP_OK);
    child_die(); close(input); close(output); exit(0);
}
struct notices { HANDLE start, death, read, process, abort; };
static struct notices prepare_notices(DWORD peer)
{
    struct notices n = {CreateEventW(NULL, TRUE, FALSE, NULL),
                        CreateEventW(NULL, TRUE, FALSE, NULL),
                        CreateEventW(NULL, TRUE, FALSE, NULL),
                        OpenProcess(PROCESS_DUP_HANDLE | SYNCHRONIZE, FALSE, peer),
                        CreateEventW(NULL, TRUE, FALSE, NULL)};
    HANDLE remote[3], local[] = {n.start, n.death, n.read};
    for (unsigned i = 0; i < 3; i++)
        assert(DuplicateHandle(GetCurrentProcess(), local[i], n.process, &remote[i],
                               0, FALSE, DUPLICATE_SAME_ACCESS));
    assert(DPLAYX_SetLobbyHandles(peer, remote[0], remote[1], remote[2]));
    return n;
}
static void start_notifications(DWORD peer, struct notices *n)
{
    assert(CreateLobbyMessageReceptionThread(NULL, n->start, n->death, n->read,
                                             n->process, n->abort, peer));
    CloseHandle(n->process); /* worker retains its own process reference */
}
static void finish_notifications(struct notices *n)
{
    assert(!pthread_join(message_worker, NULL) && !module_refs);
    CloseHandle(n->abort);
}
static void contended_child_unload(DWORD parent)
{
    DWORD peer = 0xffff;
    assert(DPLAYX_CreateLobbyApplication(peer));
    DPSESSIONDESC2 session = {.dwSize = sizeof(session)};
    DPLCONNECTION conn = {.dwSize = sizeof(conn), .lpSessionDesc = &session};
    assert(DPLAYX_SetConnectionSettingsA(0, peer, &conn) == DP_OK);
    assert(send_message(0, peer, 0, "discard on unload", 18) == DP_OK);
    HANDLE event = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(set_event(0, peer, event) == DP_OK);
    struct notices n = prepare_notices(peer);
    int command[2], reply[2]; assert(!pipe(command) && !pipe(reply));
    pid_t child_pid = fork(); assert(child_pid >= 0);
    if (!child_pid)
    {
        close(command[1]); close(reply[0]); identity = peer;
        assert(DPLAYX_Lock(100));
        unsigned before = handles(peer);
        fail_duplicate = 1;
        assert(!DPLAYX_ArmUnloadNotice() && !hDplayxUnloadEvent && handles(peer) == before);
        assert(DPLAYX_ArmUnloadNotice()); DPLAYX_Unlock();
        step(reply[1]); wait_step(command[0]);
        hDplayxSharedMem = (HANDLE)2;
        before = lock_calls;
        assert(!model_detach(NULL) && lock_calls == before + 1 && !lpSharedStaticData);
        step(reply[1]);
        wait_step(command[0]); /* remain alive until the parent finishes cleanup */
        assert(!handles(peer));
        close(command[0]); close(reply[1]); exit(0);
    }
    close(command[0]); close(reply[1]); wait_step(reply[0]);
    pthread_t guard; atomic_store(&hold_ready, 0); atomic_store(&hold_release, 0);
    assert(!pthread_create(&guard, NULL, holder, NULL));
    while (!atomic_load(&hold_ready)) sched_yield();
    start_notifications(peer, &n);
    step(command[1]); wait_step(reply[0]);
    assert(WaitForSingleObject(event, 20) == WAIT_TIMEOUT);
    assert(!kernel->object[process_object(peer)].signal);
    atomic_store(&hold_release, 1); assert(!pthread_join(guard, NULL));
    /* No parent channel API occurs between releasing the guard and wakeup. */
    assert(WaitForSingleObject(event, 2000) == WAIT_OBJECT_0);
    finish_notifications(&n);
    assert(lobbyData[0].terminated && !lobbyData[0].lpConn && !handles(peer) && !blocks());
    DPLMSG_SYSTEMMESSAGE terminal = {DPLSYS_APPTERMINATED, {0}};
    expect_message(0, peer, DPLMSG_SYSTEM, &terminal, sizeof(terminal));
    assert(!lobbyData[0].dwAppID && handles(parent) == 1);
    CloseHandle(event); assert(!handles(parent));
    step(command[1]); int status; assert(waitpid(child_pid, &status, 0) == child_pid);
    assert(WIFEXITED(status));
    if (WEXITSTATUS(status)) child_exit_failures++;
    close(command[1]); close(reply[0]);
    puts("CHECK contended unload: live child detached, worker delivered termination and retired every owned handle/token/setting/payload");
}
static void terminal_lock_retries(DWORD parent)
{
    DWORD peer = 0xffff;
    assert(DPLAYX_CreateLobbyApplication(peer));
    HANDLE event = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(set_event(1, peer, event) == DP_OK);
    struct notices n = prepare_notices(peer);
    pthread_t guard; atomic_store(&hold_ready, 0); atomic_store(&hold_release, 0);
    assert(!pthread_create(&guard, NULL, holder, NULL));
    while (!atomic_load(&hold_ready)) sched_yield();
    identity = peer; child_die(); identity = parent;
    unsigned before = lock_timeouts;
    start_notifications(peer, &n);
    for (unsigned elapsed = 0; lock_timeouts < before + 2 && elapsed < 2000; elapsed++)
    {
        struct timespec pause = {.tv_nsec = 1000000}; nanosleep(&pause, NULL);
    }
    assert(lock_timeouts >= before + 2 && module_refs == 1);
    assert(WaitForSingleObject(event, 0) == WAIT_TIMEOUT && !lobbyData[0].terminated);
    atomic_store(&hold_release, 1); assert(!pthread_join(guard, NULL));
    /* The waiting worker must retry without a parent API driving recovery. */
    assert(WaitForSingleObject(event, 2000) == WAIT_OBJECT_0);
    finish_notifications(&n);
    DPLMSG_SYSTEMMESSAGE terminal = {DPLSYS_APPTERMINATED, {0}};
    expect_message(1, peer, DPLMSG_SYSTEM, &terminal, sizeof(terminal));
    DWORD size = 0, kind = 0;
    assert(receive_message(0, peer, 0, &kind, NULL, &size) == DPERR_APPNOTSTARTED);
    CloseHandle(event);
    assert(!lobbyData[0].dwAppID && !blocks() && !handles(peer) && !handles(parent));
    kernel->object[3].signal = 0;
    puts("CHECK terminal retry: two real mutex timeouts, retained worker module, eventual event and exactly one terminal message");
}
static void third_process_rearm(DWORD parent)
{
    DWORD peer = 0xffff, keeper = 0xfffe;
    kernel->process[3].pid = keeper;
    kernel->object[5] = (struct object){.kind = 1, .pid = keeper, .refs = 1};
    assert(DPLAYX_CreateLobbyApplication(peer));
    HANDLE event[2];
    event[0] = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(set_event(0, peer, event[0]) == DP_OK);
    identity = peer; event[1] = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(set_event(1, 0, event[1]) == DP_OK);
    for (unsigned receiver = 0; receiver < 2; receiver++)
    {
        identity = receiver ? parent : peer;
        assert(send_message(0, receiver ? peer : 0, 0, "restored", 9) == DP_OK);
        identity = receiver ? peer : parent;
        DWORD appid = receiver ? 0 : peer;
        assert(WaitForSingleObject(event[receiver], 0) == WAIT_OBJECT_0);
        mutation_stop = 5;
        pthread_t worker; assert(!pthread_create(&worker, NULL, interrupted, (void *)(ULONG_PTR)appid));
        void *result; assert(!pthread_join(worker, &result) && result == (void *)1);
        mutation_stop = 0;
        assert(WaitForSingleObject(event[receiver], 0) == WAIT_TIMEOUT);
        pid_t recovery = fork(); assert(recovery >= 0);
        if (!recovery)
        {
            identity = keeper;
            assert(DPLAYX_Lock(100)); DPLAYX_Unlock();
            assert(!handles(keeper)); exit(0);
        }
        int status; assert(waitpid(recovery, &status, 0) == recovery);
        assert(WIFEXITED(status));
        if (WEXITSTATUS(status)) child_exit_failures++;
        /* Neither endpoint has entered a channel API since the rollback. */
        assert(WaitForSingleObject(event[receiver], 0) == WAIT_OBJECT_0);
        expect_message(1, appid, 0, "restored", 9);
        assert(WaitForSingleObject(event[receiver], 0) == WAIT_TIMEOUT);
    }
    /* A dead receiver's PID and numeric event value may both be reused.
     * The third process must reject that new table without the old token. */
    identity = peer; CloseHandle(event[1]); child_die();
    kernel->object[901] = (struct object){.kind = 1, .pid = peer, .refs = 1};
    HANDLE stale = lobbyData[0].queue[1].event, decoy;
    do { decoy = CreateEventW(NULL, TRUE, TRUE, NULL); } while (decoy != stale);
    identity = keeper;
    assert(DPLAYX_Lock(100)); DPLAYX_RepairEvents(&lobbyData[0]); DPLAYX_Unlock();
    assert(!handles(keeper));
    identity = peer; assert(WaitForSingleObject(decoy, 0) == WAIT_OBJECT_0);
    for (unsigned i = 0; i < HANDLES; i++) if (table(peer)->handle[i])
        CloseHandle((HANDLE)(ULONG_PTR)(1000 + i));
    identity = parent; DPLAYX_ReleaseLobbyApplication(peer); CloseHandle(event[0]);
    kernel->object[901].signal = 1; kernel->object[3].signal = 0;
    assert(!blocks() && !handles(peer) && !handles(parent) && !handles(keeper));
    puts("CHECK third-process rollback: interrupted after final event reset, both receiver directions rearmed before endpoint API calls, reused PID/handle rejected");
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    alarm(30);
    kernel = mmap(NULL, sizeof(*kernel), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    assert(kernel != MAP_FAILED);
    pthread_mutexattr_t attr; assert(!pthread_mutexattr_init(&attr));
    assert(!pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED));
    assert(!pthread_mutexattr_setrobust(&attr, PTHREAD_MUTEX_ROBUST));
    assert(!pthread_mutex_init(&kernel->semaphore, &attr));
    assert(!pthread_mutexattr_setrobust(&attr, PTHREAD_MUTEX_STALLED));
    assert(!pthread_mutex_init(&kernel->handles_lock, &attr));
    pthread_mutexattr_destroy(&attr);
    lpSharedStaticData = mmap(NULL, dwTotalSharedSize, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    assert(lpSharedStaticData != MAP_FAILED);
    lpMemArea = (void *)((BYTE *)lpSharedStaticData + dwStaticSharedSize);
    lobbyData = lpSharedStaticData; hDplayxSema = (HANDLE)1;
    journal = (void *)((BYTE *)lpSharedStaticData + dwStaticSharedSize / 2 + numSupportedSessions * sizeof(DPSESSIONDESC2));
    identity = getpid(); DWORD parent = identity;
    kernel->process[0].pid = identity;
    kernel->object[1] = (struct object){.kind = 1, .pid = identity, .refs = 1};
    int to_child[2], to_parent[2]; assert(!pipe(to_child) && !pipe(to_parent));
    pid_t pid = fork(); assert(pid >= 0);
    if (!pid) { close(to_child[1]); close(to_parent[0]); child(to_child[0], to_parent[1]); }
    kernel->process[1].pid = pid;
    kernel->object[2] = (struct object){.kind = 1, .pid = pid, .refs = 1};
    kernel->process[2].pid = 0xffff;
    kernel->object[3] = (struct object){.kind = 1, .pid = 0xffff, .refs = 1};
    close(to_child[0]); close(to_parent[1]);
    fail_duplicate = 1;
    assert(!DPLAYX_CreateLobbyApplication(pid) && !handles(parent) && !blocks());
    assert(DPLAYX_CreateLobbyApplication(pid));
    assert(!DPLAYX_CreateLobbyApplication(pid));
    unsigned base_handles = handles(parent) + handles(pid);
    DPSESSIONDESC2 session = {.dwSize = sizeof(session)};
    DPLCONNECTION connection = {.dwSize = sizeof(connection), .dwFlags = 17, .lpSessionDesc = &session};
    assert(DPLAYX_SetConnectionSettingsA(0, pid, &connection) == DP_OK);
    connection.dwFlags = 99;
    step(to_child[1]); wait_step(to_parent[0]);
    DPLMSG_SYSTEMMESSAGE system = {DPLSYS_CONNECTIONSETTINGSREAD, {0}};
    expect_message(0, pid, DPLMSG_SYSTEM, &system, sizeof(system));
    for (unsigned i = 0; i < DPL_MESSAGE_COUNT; i++) expect_message(i & 1, pid, 0, &i, sizeof(i));
    unsigned baseline = blocks();
    BYTE message[DPL_MESSAGE_BYTES]; for (unsigned i = 0; i < sizeof(message); i++) message[i] = i;
    DWORD size = 0, flags = 0;
    for (int wide = 0; wide < 2; wide++)
    {
        assert(send_message(wide, pid, DPLMSG_SYSTEM, message, 1) == DPERR_INVALIDFLAGS);
        assert(send_message(wide, pid, 0, NULL, 1) == DPERR_INVALIDPARAMS);
        assert(send_message(wide, pid, 0, message, 0) == DPERR_INVALIDPARAMS);
        assert(send_message(wide, pid, 0, message, DPL_MESSAGE_BYTES + 1) == DPERR_BUFFERTOOLARGE);
        assert(receive_message(wide, pid, 1, &flags, NULL, &size) == DPERR_INVALIDFLAGS);
        assert(receive_message(wide, pid, 0, NULL, NULL, &size) == DPERR_INVALIDPARAMS);
        assert(receive_message(wide, pid, 0, &flags, NULL, NULL) == DPERR_INVALIDPARAMS);
    }
    assert(send_message(0, 0, 0, message, 1) == DPERR_NOTLOBBIED);
    assert(send_message(0, pid + 100, 0, message, 1) == DPERR_APPNOTSTARTED);
    identity = 0xffff;
    assert(send_message(0, pid, 0, message, 1) == DPERR_NOTLOBBIED);
    assert(set_event(0, pid, NULL) == DPERR_NOTLOBBIED);
    DPLAYX_ReleaseLobbyApplication(pid); assert(lobbyData[0].dwAppID == (DWORD)pid);
    identity = parent;
    /* Two simultaneously reserved children have separate receive queues. */
    assert(DPLAYX_CreateLobbyApplication(0xffff));
    assert(send_message(1, 0xffff, 0, "isolated", 9) == DP_OK);
    identity = 0xffff;
    expect_message(0, 0, 0, "isolated", 9);
    identity = parent;
    DPLAYX_ReleaseLobbyApplication(0xffff);
    assert(!lobbyData[1].dwAppID && lobbyData[0].dwAppID == (DWORD)pid && blocks() == baseline);
    /* Force failure after one allocated fragment; all allocated fragments roll back. */
    for (unsigned i = 0; i < dwMaxBlock; i++) if (!lpMemArea[i].used) lpMemArea[i].used = 2;
    lpMemArea[dwMaxBlock - 1].used = 0;
    assert(send_message(0, pid, 0, message, sizeof(message)) == DPERR_OUTOFMEMORY);
    assert(!lpMemArea[dwMaxBlock - 1].used && !lobbyData[0].queue[1].head);
    for (unsigned i = 0; i < dwMaxBlock; i++) if (lpMemArea[i].used == 2) lpMemArea[i].used = 0;
    assert(blocks() == baseline);
    fail_signal = 1;
    assert(send_message(0, pid, 0, message, sizeof(message)) == DPERR_GENERIC && blocks() == baseline);
    assert(send_message(0, pid, DPLMSG_STANDARD, message, sizeof(message)) == DP_OK);
    memset(message, 0xcc, sizeof(message)); /* a copied message */
    step(to_child[1]);
    wait_step(to_parent[0]);
    for (unsigned i = 0; i < DPL_MESSAGE_COUNT; i++)
        assert(send_message(i & 1, pid, 0, &i, sizeof(i)) == DP_OK);
    assert(send_message(0, pid, 0, message, 1) == DPERR_OUTOFMEMORY);
    step(to_child[1]);
    wait_step(to_parent[0]);
    assert(blocks() == baseline + 1);
    HANDLE event = CreateEventW(NULL, TRUE, FALSE, NULL);
    assert(set_event(0, pid, event) == DP_OK);
    assert(WaitForSingleObject(event, 0) == WAIT_OBJECT_0); /* already queued */
    expect_message(0, pid, DPLMSG_STANDARD, "reply", 6);
    assert(WaitForSingleObject(event, 0) == WAIT_TIMEOUT);
    unsigned held = handles(parent) + handles(pid);
    fail_duplicate = 2;
    assert(set_event(1, pid, event) == DPERR_INVALIDPARAMS);
    assert(handles(parent) + handles(pid) == held);
    assert(set_event(1, pid, GetCurrentProcess()) == DPERR_INVALIDPARAMS);
    assert(handles(parent) + handles(pid) == held);
    assert(set_event(1, pid, NULL) == DP_OK);
    assert(set_event(1, pid, event) == DP_OK);
    DPLAYX_LobbySystemMessage(pid, DPLSYS_CONNECTIONSETTINGSREAD);
    assert(receive_message(1, pid, 0, &flags, NULL, &size) == DPERR_NOMESSAGES);
    DPLAYX_LobbySystemMessage(pid, DPLSYS_CONNECTIONSETTINGSREAD); /* one notification */
    assert(receive_message(0, pid, 0, &flags, NULL, &size) == DPERR_NOMESSAGES);
    step(to_child[1]); int status; assert(waitpid(pid, &status, 0) == pid);
    close(to_child[1]); close(to_parent[0]);
    /* Reuse its PID: cleanup must use the signalled original process object. */
    assert(!kernel->object[900].refs);
    kernel->object[900] = (struct object){.kind = 1, .pid = pid, .refs = 1};
    assert(send_message(0, pid, 0, message, 1) == DPERR_APPNOTSTARTED);
    expect_message(0, pid, 0, "last", 5);
    system.dwType = DPLSYS_APPTERMINATED;
    expect_message(1, pid, DPLMSG_SYSTEM, &system, sizeof(system));
    assert(!blocks() && !lobbyData[0].dwAppID && !handles(pid));
    assert(handles(parent) == 1 && base_handles == 4);
    CloseHandle(event); assert(!handles(parent));
    /* A live child unloads its DLL: retain only the parent's terminal queue. */
    assert(DPLAYX_CreateLobbyApplication(0xffff));
    identity = 0xffff;
    assert(DPLAYX_Lock(100)); DPLAYX_ChildDied(&lobbyData[0], 1); DPLAYX_ReleaseSemaphore();
    assert(send_message(1, 0, 0, "closed", 7) == DPERR_APPNOTSTARTED);
    identity = parent;
    expect_message(0, 0xffff, DPLMSG_SYSTEM, &system, sizeof(system));
    assert(!blocks() && !handles(0xffff) && !handles(parent));
    lifecycle_quota(parent);
    interrupted_transactions(parent);
    contended_child_unload(parent);
    terminal_lock_retries(parent);
    third_process_rearm(parent);
    orphaned_pairs(parent);
    /* Independent second application, a live peer, and parent death. */
    assert(DPLAYX_CreateLobbyApplication(0xffff));
    assert(send_message(0, 0xffff, 0, "second", 7) == DP_OK);
    identity = 0xffff;
    expect_message(1, 0, 0, "second", 7);
    assert(send_message(1, 0, 0, "pending", 8) == DP_OK);
    identity = parent;
    child_die(); /* parent process closes all its owned handles */
    identity = 0xffff;
    assert(send_message(0, 0, 0, "orphan", 7) == DPERR_NOTLOBBIED);
    assert(!blocks() && !handles(0xffff) && !lobbyData[0].dwAppID);

    pthread_mutex_destroy(&kernel->semaphore); pthread_mutex_destroy(&kernel->handles_lock);
    munmap(lpSharedStaticData, dwTotalSharedSize); munmap(kernel, sizeof(*kernel));
    /* Do not bypass the child's sanitizer exit checks. Finish the parent's
     * independent cleanup/isolation assertions, then fail if the child failed. */
    if (!WIFEXITED(status) || WEXITSTATUS(status) || child_exit_failures)
    {
        puts("CHECK lobby channel: all parent/child functional and ownership assertions reached; child exit check failed");
        fflush(stdout);
        return 1;
    }
    puts("PASS patched Wine lobby channel: forked parent/child, A/W copied FIFO, fragments, size queries, flags, isolation, notifications/rearm, rollback, quotas, lifecycle and PID reuse");
    fflush(stdout);
    return 0;
}
