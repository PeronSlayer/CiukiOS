/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Actual patched Lobby A/W methods and global queue engine. Separate forked
 * endpoints share only the mapped Wine arena and the kernel-object model.
 * Win32 handles are scoped to process tables; process objects outlive PID reuse.
 */
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#define COBJMACROS
#define INITGUID
#include "windef.h"
#include "winbase.h"
static DWORD WINAPI model_current_id(void);
#define GetCurrentProcessId model_current_id
#include "channel-under-test.c"

#define HANDLES 512
#define OBJECTS 1024
struct object { int refs, kind; DWORD pid; atomic_int signal; };
struct process { DWORD pid; int handle[HANDLES]; };
struct kernel {
    pthread_mutex_t semaphore, handles_lock;
    struct object object[OBJECTS];
    struct process process[4];
};
static struct kernel *kernel;
static DWORD identity;
static int fail_duplicate, fail_signal;
static DWORD WINAPI model_current_id(void) { return identity; }
static struct process *table(DWORD pid)
{
    for (unsigned i = 0; i < 4; i++) if (kernel->process[i].pid == pid) return &kernel->process[i];
    abort();
}
static int process_object(DWORD pid)
{
    for (unsigned i = 1; i < OBJECTS; i++)
        if (kernel->object[i].refs && kernel->object[i].kind == 1 && kernel->object[i].pid == pid)
            return i;
    abort();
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
    HANDLE handle = kernel->object[object].signal ? NULL : install(identity, object);
    pthread_mutex_unlock(&kernel->handles_lock);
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
        assert(timeout == INFINITE);
        assert(!pthread_mutex_lock(&kernel->semaphore));
        return WAIT_OBJECT_0;
    }
    int object = lookup(identity, handle);
    if (!object) return WAIT_FAILED;
    assert(timeout == 0);
    return kernel->object[object].signal ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}
BOOL WINAPI ReleaseSemaphore(HANDLE handle, LONG count, LONG *old)
{
    assert(handle == (HANDLE)1 && count == 1 && !old);
    assert(!pthread_mutex_unlock(&kernel->semaphore));
    return TRUE;
}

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
    assert(receive_message(wide, id, 0, &kind, NULL, &size) == DPERR_BUFFERTOOSMALL);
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
    child_die(); close(input); close(output); exit(0);
}
int main(void)
{
    alarm(30);
    kernel = mmap(NULL, sizeof(*kernel), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    assert(kernel != MAP_FAILED);
    pthread_mutexattr_t attr; assert(!pthread_mutexattr_init(&attr));
    assert(!pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED));
    assert(!pthread_mutex_init(&kernel->semaphore, &attr));
    assert(!pthread_mutex_init(&kernel->handles_lock, &attr));
    pthread_mutexattr_destroy(&attr);
    lpSharedStaticData = mmap(NULL, dwTotalSharedSize, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    assert(lpSharedStaticData != MAP_FAILED);
    lpMemArea = (void *)((BYTE *)lpSharedStaticData + dwStaticSharedSize);
    lobbyData = lpSharedStaticData; hDplayxSema = (HANDLE)1;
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
    kernel->object[4] = (struct object){.kind = 1, .pid = pid, .refs = 1};
    assert(send_message(0, pid, 0, message, 1) == DPERR_APPNOTSTARTED);
    expect_message(0, pid, 0, "last", 5);
    system.dwType = DPLSYS_APPTERMINATED;
    expect_message(1, pid, DPLMSG_SYSTEM, &system, sizeof(system));
    assert(!blocks() && !lobbyData[0].dwAppID && !handles(pid));
    assert(handles(parent) == 1 && base_handles == 2);
    CloseHandle(event); assert(!handles(parent));
    /* A live child unloads its DLL: retain only the parent's terminal queue. */
    assert(DPLAYX_CreateLobbyApplication(0xffff));
    identity = 0xffff;
    DPLAYX_AcquireSemaphore(); DPLAYX_ChildDied(&lobbyData[0], 1); DPLAYX_ReleaseSemaphore();
    assert(send_message(1, 0, 0, "closed", 7) == DPERR_APPNOTSTARTED);
    identity = parent;
    expect_message(0, 0xffff, DPLMSG_SYSTEM, &system, sizeof(system));
    assert(!blocks() && !handles(0xffff) && !handles(parent));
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
    if (!WIFEXITED(status) || WEXITSTATUS(status))
    {
        puts("CHECK lobby channel: all parent/child functional and ownership assertions reached; child exit check failed");
        fflush(stdout);
        return 1;
    }
    puts("PASS patched Wine lobby channel: forked parent/child, A/W copied FIFO, fragments, size queries, flags, isolation, notifications/rearm, rollback, quotas, lifecycle and PID reuse");
    fflush(stdout);
    return 0;
}
