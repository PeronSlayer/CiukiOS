/* fx-bc-oleoop: Wine 10.0 rpcrt4's local RPC transports (ncalrpc and
 * ncacn_np, dlls/rpcrt4/rpc_transport.c after CiukiOS patch 0001) and
 * combase's start_rpcss (dlls/combase/rpc.c after patch 0002), compiled
 * from the patched upstream text that test_rpc_np_transport.py extracts,
 * over the production kernel32 named pipe layer (sdk/win32/kernel32/npipe.c,
 * files.c) and the threaded call-102 model (npipe_gate.c), with real
 * threads. i686 (-m32), ASan, UBSan and LeakSanitizer.
 *
 * Transport: endpoint creation and listening through the protseq wait
 * array (ConnectNamedPipe overlapped), the connect/handoff that spawns a
 * server connection and re-listens, message-mode RPC fragments read in two
 * parts (ERROR_MORE_DATA = STATUS_BUFFER_OVERFLOW), a read pending in the
 * overlapped worker, the zero-byte wait for incoming data, close_read
 * cancelling a blocked read, cancel_call, the manager event, a second
 * client while the first is connected, is_server_listening, towers, and a
 * clean teardown (every pipe end closed, no leaks).
 * start_rpcss: RPCSS.EXE from the system directory as a detached process,
 * the endpoint awaited, a second instance exiting 0, an init failure, and
 * no start when the endpoint already listens.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "rpc_np_shim.h"
#include <pthread.h>
#include <time.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s (error %lu)\n", __LINE__, #c, GetLastError()); abort(); } } while (0)

extern unsigned npg_live_ends;
extern unsigned npg_open_fds(void);

/* --- host model of the kernel32 core the layer and the section call --- */
static _Thread_local DWORD last_error;
DWORD WINAPI GetLastError(void) { return last_error; }
void WINAPI SetLastError(DWORD e) { last_error = e; }
int k32_status(int32_t s) { if (!s) return 1; SetLastError(87); return 0; }
int32_t w32_ciuki_call(void *record, uint32_t bytes) { (void)record; (void)bytes; return -38; }
void *k32_alloc(DWORD n) { return calloc(1, n); }
void k32_free(void *p, DWORD n) { (void)n; free(p); }
void WINAPI Sleep(DWORD ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&t, 0); }
DWORD WINAPI GetTickCount(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (DWORD)(t.tv_sec * 1000u + t.tv_nsec / 1000000);
}
BOOL WINAPI GetComputerNameA(char *name, DWORD *size) {
    if (*size < 8) return FALSE;
    strcpy(name, "CIUKIOS"); *size = 7; return TRUE;
}
DWORD WINAPI GetCurrentProcessId(void) { return 0x42; }
uint32_t w32_strlen(const char *s) { return s ? (uint32_t)strlen(s) : 0; }
void *w32_copy(void *d, const void *s, uint32_t n) { return memmove(d, s, n); }
void *w32_fill(void *d, uint8_t c, uint32_t n) { return memset(d, c, n); }
void *WINAPI I_RpcAllocate(unsigned int n) { return malloc(n); }
void WINAPI I_RpcFree(void *p) { free(p); }
void WINAPI EnterCriticalSection(CRITICAL_SECTION *cs) { (void)cs; }   /* one lock below */
void WINAPI LeaveCriticalSection(CRITICAL_SECTION *cs) { (void)cs; }

/* Events and processes: a handle table (a closed handle is invalid, never
 * reused memory), one lock and one condition for every wait. */
#define EVENTS 64
#define EVENT_BASE 0x00e00000u
#define PROCESS_BASE 0x00f00000u
#define PROCESSES 8
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static struct { int used, manual, set; } events[EVENTS];
static struct process { int used, done, mode; DWORD exit_code; pthread_t thread; } processes[PROCESSES];
static unsigned live_events;
static int event_index(HANDLE h) {
    uintptr_t v = (uintptr_t)h;
    if (v < EVENT_BASE || v >= EVENT_BASE + 4 * EVENTS || (v & 3)) return -1;
    int i = (int)((v - EVENT_BASE) / 4);
    return events[i].used ? i : -1;
}
static struct process *process_of(HANDLE h) {
    uintptr_t v = (uintptr_t)h;
    if (v < PROCESS_BASE || v >= PROCESS_BASE + 4 * PROCESSES || (v & 3)) return 0;
    struct process *p = &processes[(v - PROCESS_BASE) / 4];
    return p->used ? p : 0;
}
static HANDLE new_event(BOOL manual, BOOL initial) {
    pthread_mutex_lock(&lock);
    for (int i = 0; i < EVENTS; i++)
        if (!events[i].used) {
            events[i].used = 1; events[i].manual = manual; events[i].set = initial; live_events++;
            pthread_mutex_unlock(&lock);
            return (HANDLE)(uintptr_t)(EVENT_BASE + 4u * i);
        }
    pthread_mutex_unlock(&lock);
    SetLastError(8);
    return 0;
}
HANDLE WINAPI CreateEventW(SECURITY_ATTRIBUTES *sa, BOOL manual, BOOL initial, const WCHAR *name) {
    (void)sa; CHECK(!name); return new_event(manual, initial);
}
HANDLE WINAPI CreateEventA(SECURITY_ATTRIBUTES *sa, BOOL manual, BOOL initial, const char *name) {
    (void)sa; CHECK(!name); return new_event(manual, initial);
}
static BOOL set_event(HANDLE h, int value) {
    pthread_mutex_lock(&lock);
    int i = event_index(h);
    if (i >= 0) { events[i].set = value; pthread_cond_broadcast(&changed); }
    pthread_mutex_unlock(&lock);
    if (i < 0) SetLastError(6);
    return i >= 0;
}
BOOL WINAPI SetEvent(HANDLE h) { return set_event(h, 1); }
BOOL WINAPI ResetEvent(HANDLE h) { return set_event(h, 0); }
static int signalled(HANDLE h, int consume) {   /* lock held */
    struct process *p = process_of(h);
    if (p) return p->done;
    int i = event_index(h);
    CHECK(i >= 0);
    if (!events[i].set) return 0;
    if (consume && !events[i].manual) events[i].set = 0;
    return 1;
}
DWORD WINAPI WaitForMultipleObjectsEx(DWORD count, const HANDLE *handles, BOOL all, DWORD ms, BOOL alertable) {
    (void)alertable;
    CHECK(!all && count);
    struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += ms / 1000; until.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&lock);
    for (;;) {
        for (DWORD i = 0; i < count; i++)
            if (signalled(handles[i], 1)) { pthread_mutex_unlock(&lock); return WAIT_OBJECT_0 + i; }
        if (ms == 0) break;
        if (ms == INFINITE) pthread_cond_wait(&changed, &lock);
        else if (pthread_cond_timedwait(&changed, &lock, &until)) break;
    }
    pthread_mutex_unlock(&lock);
    return 258;   /* WAIT_TIMEOUT */
}
DWORD WINAPI WaitForSingleObject(HANDLE h, DWORD ms) { return WaitForMultipleObjectsEx(1, &h, FALSE, ms, FALSE); }

static pthread_mutex_t threads_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t threads_done = PTHREAD_COND_INITIALIZER;
static unsigned live_threads, started_threads;
struct start { uint32_t (*fn)(void *); void *arg; };   /* CiukiOS DWORD: uint32_t */
static void *trampoline(void *p) {
    struct start s = *(struct start *)p; free(p);
    s.fn(s.arg);
    pthread_mutex_lock(&threads_lock); live_threads--; pthread_cond_broadcast(&threads_done); pthread_mutex_unlock(&threads_lock);
    return 0;
}
#define THREAD_HANDLE ((HANDLE)(uintptr_t)0x7000)
/* fx-oopcom: npipe.c asks whether ExitProcess detaches DLLs; never here. */
unsigned char WINAPI RtlDllShutdownInProgress(void);
unsigned char WINAPI RtlDllShutdownInProgress(void) { return 0; }
HANDLE WINAPI CreateThread(SECURITY_ATTRIBUTES *sa, DWORD stack, uint32_t (*fn)(void *), void *arg, DWORD flags, DWORD *tid) {
    (void)sa; (void)stack; (void)flags;
    struct start *s = malloc(sizeof(*s)); s->fn = fn; s->arg = arg;
    pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_mutex_lock(&threads_lock); live_threads++; started_threads++; pthread_mutex_unlock(&threads_lock);
    pthread_t t; CHECK(!pthread_create(&t, &attr, trampoline, s)); pthread_attr_destroy(&attr);
    if (tid) *tid = 99;
    return THREAD_HANDLE;
}
static void join_workers(void) {
    pthread_mutex_lock(&threads_lock);
    while (live_threads) pthread_cond_wait(&threads_done, &threads_lock);
    pthread_mutex_unlock(&threads_lock);
}
extern int k32_native_std(HANDLE);
extern BOOL k32_native_close(HANDLE);
BOOL WINAPI CloseHandle(HANDLE h) {
    if (h == THREAD_HANDLE) return TRUE;
    if (k32_native_std(h) >= 0) return k32_native_close(h);
    pthread_mutex_lock(&lock);
    int i = event_index(h);
    struct process *p = process_of(h);
    if (i >= 0) { events[i].used = 0; live_events--; }
    pthread_mutex_unlock(&lock);
    if (p) { pthread_join(p->thread, 0); p->used = 0; return TRUE; }
    if (i < 0) SetLastError(6);
    return i >= 0;
}

/* --- rpcrt4 internals the section calls: test stand-ins ---------------- */
static RpcConnection *accepted;   /* RPCRT4_new_client */
static unsigned new_clients;
RPC_STATUS RPCRT4_default_impersonate_client(RpcConnection *c) { (void)c; abort(); }
RPC_STATUS RPCRT4_default_revert_to_self(RpcConnection *c) { (void)c; abort(); }
#include "rpc_np_section.c"   /* the patched upstream text: ncacn_np support, ncalrpc */

static RpcConnection *new_connection(const char *endpoint) {
    RpcConnection *c = rpcrt4_conn_np_alloc();
    CHECK(c);
    c->Endpoint = strdup(endpoint);
    c->ctx.dwLower = c->ctx.dwUpper = (ULONG_PTR)-1;
    return c;
}
RPC_STATUS RPCRT4_CreateConnection(RpcConnection **out, BOOL server, const char *protseq, const char *address,
                                   const char *endpoint, const void *options, void *auth, void *qos, const void *cookie) {
    (void)server; (void)protseq; (void)address; (void)options; (void)auth; (void)qos; (void)cookie;
    *out = new_connection(endpoint);
    return RPC_S_OK;
}
static RpcConnection *rpcrt4_spawn_connection(RpcConnection *old) {
    RpcConnection *c = new_connection(old->Endpoint);
    RPC_STATUS r = !strcmp(old->protseq->Protseq, "ncalrpc") ? rpcrt4_ncalrpc_handoff(old, c) : rpcrt4_ncacn_np_handoff(old, c);
    CHECK(r == RPC_S_OK);
    CHECK(c->NetworkAddr && !strcmp(c->NetworkAddr, "CIUKIOS"));
    return c;
}
static pthread_mutex_t clients_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t clients_changed = PTHREAD_COND_INITIALIZER;
void RPCRT4_new_client(RpcConnection *c) {
    pthread_mutex_lock(&clients_lock);
    CHECK(!accepted);
    accepted = c; new_clients++;
    pthread_cond_broadcast(&clients_changed);
    pthread_mutex_unlock(&clients_lock);
}
static RpcConnection *take_client(void) {
    pthread_mutex_lock(&clients_lock);
    while (!accepted) pthread_cond_wait(&clients_changed, &clients_lock);
    RpcConnection *c = accepted; accepted = 0;
    pthread_mutex_unlock(&clients_lock);
    return c;
}
static void free_connection(RpcConnection *c) {
    RpcConnection_np *np = (RpcConnection_np *)c;
    int listening = np->listen_event != 0;
    rpcrt4_conn_np_close(c);
    /* Closing the pipe cancels a pending listen; as on Windows, the request
     * completes into the connection's OVERLAPPED, so the memory is freed
     * only after Internal leaves STATUS_PENDING. Reads and writes complete
     * before rpcrt4_conn_np_read/write return. */
    while (listening && __atomic_load_n(&np->io_status.Internal, __ATOMIC_ACQUIRE) == STATUS_PENDING) Sleep(1);
    I_RpcFree(np->listen_pipe);
    free(c->Endpoint); free(c->NetworkAddr); free(c);
}

/* The listening thread of one protseq (rpc_server.c's server loop). */
static volatile int stop;
static void *listener(void *arg) {
    RpcServerProtseq *ps = arg;
    void *array = 0;
    unsigned int count;
    for (;;) {
        array = rpcrt4_protseq_np_get_wait_array(ps, array, &count);
        CHECK(array && count >= 1);
        int r = rpcrt4_protseq_np_wait_for_new_connection(ps, count, array);
        CHECK(r >= 0);
        if (!r && stop) break;
    }
    rpcrt4_protseq_np_free_wait_array(ps, array);
    return 0;
}
static RpcServerProtseq *new_protseq(const char *name) {
    RpcServerProtseq *ps = rpcrt4_protseq_np_alloc();
    CHECK(ps && CONTAINING_RECORD(ps, RpcServerProtseq_np, common)->mgr_event);
    list_init(&ps->listeners);
    ps->Protseq = name;
    return ps;
}
static void free_protseq(RpcServerProtseq *ps) {
    RpcConnection *c, *next;
    LIST_FOR_EACH_ENTRY_SAFE(c, next, &ps->listeners, RpcConnection, protseq_entry) {
        list_remove(&c->protseq_entry);
        free_connection(c);
    }
    RpcServerProtseq_np *np = CONTAINING_RECORD(ps, RpcServerProtseq_np, common);
    CloseHandle(np->mgr_event);
    free(np);
}

/* An RPC fragment: the 16-byte common header, then the body. */
static void fragment(unsigned char *p, unsigned n, unsigned char tag) {
    for (unsigned i = 0; i < n; i++) p[i] = (unsigned char)(tag + i * 7);
    p[8] = (unsigned char)n; p[9] = (unsigned char)(n >> 8);
}
static void read_fragment(RpcConnection *c, unsigned n, unsigned char tag) {
    unsigned char want[512], got[512];
    fragment(want, n, tag);
    memset(got, 0, sizeof(got));
    /* rpc_message.c RPCRT4_receive_fragment: header first, then the rest of
     * the same message: the first read stops inside the message. */
    CHECK(rpcrt4_conn_np_read(c, got, 16) == 16);
    CHECK(rpcrt4_conn_np_read(c, got + 16, n - 16) == (int)(n - 16));
    CHECK(!memcmp(want, got, n));
}
static void write_fragment(RpcConnection *c, unsigned n, unsigned char tag) {
    unsigned char p[512];
    fragment(p, n, tag);
    CHECK(rpcrt4_conn_np_write(c, p, n) == (int)n);
}
struct pending { RpcConnection *c; unsigned n; unsigned char tag; int result; };
static void *pending_read(void *arg) {
    struct pending *r = arg;
    unsigned char got[512];
    r->result = rpcrt4_conn_np_read(r->c, got, r->n);
    if (r->result == (int)r->n) {
        unsigned char want[512]; fragment(want, r->n, r->tag);
        if (memcmp(want, got, r->n)) r->result = -2;
    }
    return 0;
}

static void transport(const char *protseq_name, const char *endpoint, const char *pipe) {
    RpcServerProtseq *ps = new_protseq(protseq_name);
    unsigned clients_before = new_clients;
    int lrpc = !strcmp(protseq_name, "ncalrpc");
    RPC_STATUS r = lrpc ? rpcrt4_protseq_ncalrpc_open_endpoint(ps, endpoint)
                        : rpcrt4_protseq_ncacn_np_open_endpoint(ps, endpoint);
    CHECK(r == RPC_S_OK);
    RpcConnection_np *listening = LIST_ENTRY(list_head(&ps->listeners), RpcConnection_np, common.protseq_entry);
    CHECK(!strcmp(listening->listen_pipe, pipe));
    CHECK((lrpc ? rpcrt4_ncalrpc_np_is_server_listening(endpoint) : rpcrt4_ncacn_np_is_server_listening(endpoint)) == RPC_S_OK);
    CHECK((lrpc ? rpcrt4_ncalrpc_np_is_server_listening("absent") : rpcrt4_ncacn_np_is_server_listening("\\pipe\\absent")) ==
          RPC_S_NOT_LISTENING);
    stop = 0;
    pthread_t thread;
    CHECK(!pthread_create(&thread, 0, listener, ps));

    /* Client 1: connect, request in two reads, reply pending in a worker. */
    RpcConnection *client = new_connection(endpoint);
    CHECK((lrpc ? rpcrt4_ncalrpc_open(client) : rpcrt4_ncacn_np_open(client)) == RPC_S_OK);
    RpcConnection *server = take_client();
    CHECK(((RpcConnection_np *)server)->pipe && !((RpcConnection_np *)server)->listen_pipe);
    write_fragment(client, 120, 1);
    write_fragment(client, 40, 2);   /* message boundaries are kept */
    read_fragment(server, 120, 1);
    read_fragment(server, 40, 2);
    struct pending reply = { client, 200, 3, 0 };
    pthread_t reader;
    CHECK(!pthread_create(&reader, 0, pending_read, &reply));
    Sleep(20);   /* the read is now pending in the overlapped worker */
    write_fragment(server, 200, 3);
    pthread_join(reader, 0);
    CHECK(reply.result == 200);
    /* wait_for_incoming_data: a zero-byte read waits and consumes nothing. */
    write_fragment(server, 64, 4);
    CHECK(rpcrt4_conn_np_wait_for_incoming_data(client) == 0);
    read_fragment(client, 64, 4);

    /* Client 2 while client 1 stays connected: the handoff re-listened. */
    RpcConnection *client2 = new_connection(endpoint);
    CHECK((lrpc ? rpcrt4_ncalrpc_open(client2) : rpcrt4_ncacn_np_open(client2)) == RPC_S_OK);
    RpcConnection *server2 = take_client();
    write_fragment(client2, 48, 5);
    read_fragment(server2, 48, 5);
    write_fragment(server, 32, 6);   /* connection 1 is unaffected */
    read_fragment(client, 32, 6);

    /* close_read: a read blocked on the server connection returns -1. */
    struct pending blocked = { server2, 64, 7, 0 };
    CHECK(!pthread_create(&reader, 0, pending_read, &blocked));
    Sleep(20);
    rpcrt4_conn_np_close_read(server2);
    pthread_join(reader, 0);
    CHECK(blocked.result == -1);
    CHECK(rpcrt4_conn_np_read(server2, 0, 0) == -1);   /* stays closed */
    /* cancel_call aborts a client read. */
    struct pending cancelled = { client2, 64, 8, 0 };
    CHECK(!pthread_create(&reader, 0, pending_read, &cancelled));
    Sleep(20);
    rpcrt4_conn_np_cancel_call(client2);
    pthread_join(reader, 0);
    CHECK(cancelled.result == -1);

    /* The peer's close: a read reports failure. */
    free_connection(client2);
    free_connection(server2);
    free_connection(client);
    struct pending broken = { server, 16, 9, 0 };
    pending_read(&broken);
    CHECK(broken.result == -1);
    free_connection(server);

    /* The manager event wakes the listener. */
    stop = 1;
    rpcrt4_protseq_np_signal_state_changed(ps);
    pthread_join(thread, 0);
    free_protseq(ps);
    join_workers();
    CHECK(new_clients == clients_before + 2);
    printf("PASS rpcrt4 %s endpoint=%s connections=2 fragments=8 cancel=2\n", protseq_name, endpoint);
}

static void unavailable(void) {
    /* ncacn_np does not wait for an absent server; a busy-free absent
     * ncalrpc endpoint is the same failure after WaitNamedPipe. */
    RpcConnection *c = new_connection("\\pipe\\nobody");
    CHECK(rpcrt4_ncacn_np_open(c) == RPC_S_SERVER_UNAVAILABLE);
    free_connection(c);
    c = new_connection("nobody");
    CHECK(rpcrt4_ncalrpc_open(c) == RPC_S_SERVER_UNAVAILABLE);
    free_connection(c);
    /* A duplicate ncalrpc endpoint in the same name space is still created
     * (Wine passes no FILE_FLAG_FIRST_PIPE_INSTANCE). */
    printf("PASS rpcrt4 unavailable servers\n");
}

static void towers(void) {
    unsigned char tower[256];
    char *address = 0, *endpoint = 0;
    size_t n = rpcrt4_ncalrpc_get_top_of_tower(0, 0, "irpcss");
    CHECK(n == sizeof(twr_empty_floor_t) + 7 && n <= sizeof(tower));
    CHECK(rpcrt4_ncalrpc_get_top_of_tower(tower, 0, "irpcss") == n);
    CHECK(rpcrt4_ncalrpc_parse_top_of_tower(tower, n, &address, &endpoint) == RPC_S_OK);
    CHECK(!address && !strcmp(endpoint, "irpcss"));
    I_RpcFree(endpoint);
    CHECK(rpcrt4_ncalrpc_parse_top_of_tower(tower, n - 1, 0, 0) == EPT_S_NOT_REGISTERED);
    n = rpcrt4_ncacn_np_get_top_of_tower(tower, "CIUKIOS", "\\pipe\\epmapper");
    CHECK(rpcrt4_ncacn_np_parse_top_of_tower(tower, n, &address, &endpoint) == RPC_S_OK);
    CHECK(!strcmp(address, "CIUKIOS") && !strcmp(endpoint, "\\pipe\\epmapper"));
    I_RpcFree(address); I_RpcFree(endpoint);
    ULONG level = 0, service = 0, pid = 1;
    CHECK(rpcrt4_ncalrpc_inquire_auth_client(0, 0, 0, &level, &service, 0, 0) == RPC_S_OK);
    CHECK(level == RPC_C_AUTHN_LEVEL_PKT_PRIVACY && service == RPC_C_AUTHN_WINNT);
    CHECK(rpcrt4_ncalrpc_inquire_client_pid(0, &pid) == RPC_S_INVALID_BINDING);
    RpcConnection *c = new_connection("x");
    CHECK(rpcrt4_conn_np_impersonate_client(c) == RPC_S_OK && rpcrt4_conn_np_revert_to_self(c) == RPC_S_OK);
    free_connection(c);
    printf("PASS rpcrt4 towers and local identity\n");
}

/* --- start_rpcss (combase, patch 0002) ------------------------------------ */
enum { RPCSS_LISTENS, RPCSS_SECOND_INSTANCE, RPCSS_FAILS, RPCSS_NEVER };
static int rpcss_mode, rpcss_starts;
static WCHAR rpcss_command[MAX_PATH];
static DWORD rpcss_flags;
static HANDLE rpcss_pipe = INVALID_HANDLE_VALUE;
static void *rpcss_process(void *arg) {
    struct process *p = arg;
    Sleep(30);
    if (p->mode == RPCSS_LISTENS || p->mode == RPCSS_SECOND_INSTANCE) {
        if (p->mode == RPCSS_SECOND_INSTANCE) {   /* this one exits; the first one listens later */
            pthread_mutex_lock(&lock); p->done = 1; p->exit_code = 0; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock);
            Sleep(60);
        }
        rpcss_pipe = CreateNamedPipeA("\\\\.\\pipe\\lrpc\\irpcss", PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                                      PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, PIPE_UNLIMITED_INSTANCES,
                                      RPC_MAX_PACKET_SIZE, RPC_MAX_PACKET_SIZE, 5000, 0);
        CHECK(rpcss_pipe != INVALID_HANDLE_VALUE);
        if (p->mode == RPCSS_SECOND_INSTANCE) return 0;
        return 0;   /* stays "running" (done = 0) */
    }
    pthread_mutex_lock(&lock);
    p->done = 1; p->exit_code = p->mode == RPCSS_FAILS ? 2 : 0;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
    return 0;
}
/* GetSystemDirectoryW and lstrcatW: production wide.c over files.c. */
BOOL WINAPI CreateProcessW(const WCHAR *app, WCHAR *cmd, SECURITY_ATTRIBUTES *pa, SECURITY_ATTRIBUTES *ta, BOOL inherit,
                           DWORD flags, void *env, const WCHAR *dir, STARTUPINFOW *si, PROCESS_INFORMATION *pi) {
    (void)pa; (void)ta; (void)env; (void)dir;
    CHECK(app && !cmd && !inherit && si && si->cb == sizeof(*si));
    unsigned i = 0;
    for (; app[i] && i + 1 < MAX_PATH; i++) rpcss_command[i] = app[i];
    rpcss_command[i] = 0;
    rpcss_flags = flags;
    rpcss_starts++;
    for (int k = 0; k < PROCESSES; k++)
        if (!processes[k].used) {
            processes[k] = (struct process){ .used = 1, .mode = rpcss_mode };
            CHECK(!pthread_create(&processes[k].thread, 0, rpcss_process, &processes[k]));
            pi->hProcess = (HANDLE)(uintptr_t)(PROCESS_BASE + 4u * k);
            pi->hThread = THREAD_HANDLE;
            return TRUE;
        }
    SetLastError(8);
    return FALSE;
}
BOOL WINAPI GetExitCodeProcess(HANDLE h, DWORD *code) {
    struct process *p = process_of(h);
    if (!p) { SetLastError(6); return FALSE; }
    pthread_mutex_lock(&lock); *code = p->done ? p->exit_code : 259; pthread_mutex_unlock(&lock);
    return TRUE;
}
#include "start_rpcss_section.c"   /* the patched upstream start_rpcss */

static int command_is(const char *s) {
    for (unsigned i = 0;; i++) {
        if (rpcss_command[i] != (WCHAR)(unsigned char)s[i]) return 0;
        if (!s[i]) return 1;
    }
}
static void rpcss(void) {
    rpcss_mode = RPCSS_LISTENS;
    CHECK(start_rpcss());
    CHECK(rpcss_starts == 1 && command_is("C:\\WINDOWS\\SYSTEM\\rpcss.exe") && rpcss_flags == DETACHED_PROCESS);
    /* The endpoint listens: the failure the caller saw is real, no restart. */
    CHECK(!start_rpcss() && rpcss_starts == 1);
    CHECK(CloseHandle(rpcss_pipe));
    rpcss_pipe = INVALID_HANDLE_VALUE;
    /* A second instance exits with 0; the first one's endpoint is awaited. */
    rpcss_mode = RPCSS_SECOND_INSTANCE;
    CHECK(start_rpcss() && rpcss_starts == 2);
    CHECK(CloseHandle(rpcss_pipe));
    rpcss_pipe = INVALID_HANDLE_VALUE;
    /* Initialisation failure: no endpoint, the start fails at once. */
    rpcss_mode = RPCSS_FAILS;
    DWORD started = GetTickCount();
    CHECK(!start_rpcss() && rpcss_starts == 3);
    CHECK(GetTickCount() - started < 5000);
    for (int k = 0; k < PROCESSES; k++)
        if (processes[k].used && processes[k].mode == RPCSS_LISTENS) CloseHandle((HANDLE)(uintptr_t)(PROCESS_BASE + 4u * k));
    printf("PASS combase start_rpcss starts=3\n");
}

int main(void) {
    setvbuf(stdout, 0, _IONBF, 0);
    towers();
    unavailable();
    transport("ncalrpc", "irpcss", "\\\\.\\pipe\\lrpc\\irpcss");
    transport("ncacn_np", "\\pipe\\epmapper", "\\\\.\\pipe\\epmapper");
    rpcss();
    join_workers();
    CHECK(npg_open_fds() == 0 && npg_live_ends == 0);
    CHECK(live_events == 0);
    printf("PASS rpc local transport workers=%u\n", started_threads);
    return 0;
}
