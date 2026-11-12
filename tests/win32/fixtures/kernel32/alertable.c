/* fx-w32gate8: alertable waits and OLE remoting on the H1 game-exec host.
 * kernel32 registers its APC dispatcher before each alertable wait and
 * fails the wait when the registration fails; Wine's RPC server thread
 * waits alertably, so an OLE marshal (CoMarshalInterface, RegisterDragDrop,
 * OleSetClipboard) depends on it. Each case writes one line:
 *   ALERTABLE case=<name> result=PASS|FAIL value=<n> [error=<n>]
 *   ALERTABLE done errors=<n>
 * Expected values are the documented Windows answers (WaitForSingleObjectEx,
 * WaitForMultipleObjectsEx, SleepEx, QueueUserAPC, CoMarshalInterface on
 * Microsoft Learn). QueueUserAPC either queues the APC (Windows, the
 * production kernel: the next alertable SleepEx runs it and returns
 * WAIT_IO_COMPLETION) or is refused with ERROR_CALL_NOT_IMPLEMENTED (a
 * host that delivers no APC); it is never accepted and then not run.
 * Test-only; never part of an image.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stddef.h>
#include <stdint.h>
#define WINAPI __attribute__((stdcall))
typedef uint32_t DWORD, UINT, ULONG;
typedef int32_t BOOL, LONG, HRESULT;
typedef void *HANDLE;
typedef uintptr_t ULONG_PTR;

/* KERNEL32 */
HANDLE WINAPI GetStdHandle(DWORD);
BOOL WINAPI WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
void WINAPI ExitProcess(UINT);
HANDLE WINAPI CreateEventA(void *, BOOL, BOOL, const char *);
BOOL WINAPI SetEvent(HANDLE);
BOOL WINAPI CloseHandle(HANDLE);
DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
DWORD WINAPI WaitForSingleObjectEx(HANDLE, DWORD, BOOL);
DWORD WINAPI WaitForMultipleObjectsEx(DWORD, const HANDLE *, BOOL, DWORD, BOOL);
DWORD WINAPI SleepEx(DWORD, BOOL);
void WINAPI Sleep(DWORD);
DWORD WINAPI GetLastError(void);
void WINAPI SetLastError(DWORD);
HANDLE WINAPI GetCurrentThread(void);
HANDLE WINAPI CreateThread(void *, DWORD, DWORD(WINAPI *)(void *), void *, DWORD, DWORD *);
BOOL WINAPI GetExitCodeThread(HANDLE, DWORD *);
DWORD WINAPI QueueUserAPC(void(WINAPI *)(ULONG_PTR), HANDLE, ULONG_PTR);

/* OLE32 */
typedef struct { DWORD a; uint16_t b, c; uint8_t d[8]; } GUID;
typedef struct unknown { const struct unknown_vtbl *vtbl; } IUnknown;
struct unknown_vtbl {
    HRESULT(WINAPI *QueryInterface)(IUnknown *, const GUID *, void **);
    ULONG(WINAPI *AddRef)(IUnknown *);
    ULONG(WINAPI *Release)(IUnknown *);
};
typedef struct { int64_t value; } LARGE_INTEGER;
typedef struct stream { const struct stream_vtbl *vtbl; } IStream;
struct stream_vtbl {
    HRESULT(WINAPI *QueryInterface)(IStream *, const GUID *, void **);
    ULONG(WINAPI *AddRef)(IStream *);
    ULONG(WINAPI *Release)(IStream *);
    HRESULT(WINAPI *Read)(IStream *, void *, ULONG, ULONG *);
    HRESULT(WINAPI *Write)(IStream *, const void *, ULONG, ULONG *);
    HRESULT(WINAPI *Seek)(IStream *, LARGE_INTEGER, DWORD, void *);
};
HRESULT WINAPI CoInitialize(void *);
void WINAPI CoUninitialize(void);
HRESULT WINAPI CreateStreamOnHGlobal(HANDLE, BOOL, IStream **);
HRESULT WINAPI CoMarshalInterface(IStream *, const GUID *, IUnknown *, DWORD, void *, DWORD);
HRESULT WINAPI CoReleaseMarshalData(IStream *);

#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define WAIT_IO_COMPLETION 192u
#define INFINITE 0xffffffffu
#define MSHCTX_LOCAL 0u
#define MSHLFLAGS_NORMAL 0u

static HANDLE out;
static char line[256];
static unsigned used, errors;
static void put(const char *s) {
    for (; *s && used < sizeof(line) - 2; s++)
        line[used++] = *s;
}
static void put_n(DWORD v) {
    char t[12];
    unsigned k = 0;
    do
        t[k++] = (char)('0' + v % 10);
    while ((v /= 10) && k < sizeof(t));
    while (k && used < sizeof(line) - 2)
        line[used++] = t[--k];
}
static void flush(void) {
    DWORD wrote;
    line[used++] = '\n';
    WriteFile(out, line, used, &wrote, 0);
    used = 0;
}
static void report(const char *name, int pass, DWORD value, DWORD error) {
    put("ALERTABLE case=");
    put(name);
    put(pass ? " result=PASS value=" : " result=FAIL value=");
    put_n(value);
    put(" error=");
    put_n(error);
    flush();
    errors += !pass;
}

static const GUID iid_unknown = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static LONG refs = 1;
static HRESULT WINAPI unk_query(IUnknown *self, const GUID *iid, void **object) {
    const uint8_t *a = (const uint8_t *)iid, *b = (const uint8_t *)&iid_unknown;
    for (unsigned i = 0; i < sizeof(GUID); i++)
        if (a[i] != b[i]) {
            *object = 0;
            return (HRESULT)0x80004002u; /* E_NOINTERFACE */
        }
    *object = self;
    refs++;
    return 0;
}
static ULONG WINAPI unk_addref(IUnknown *self) { (void)self; return (ULONG)++refs; }
static ULONG WINAPI unk_release(IUnknown *self) { (void)self; return (ULONG)--refs; }
static const struct unknown_vtbl unk_vtbl = {unk_query, unk_addref, unk_release};
static IUnknown object = {&unk_vtbl};

static HANDLE worker_event;
static DWORD WINAPI worker(void *arg) {
    (void)arg;
    return WaitForSingleObjectEx(worker_event, INFINITE, 1);
}
static volatile DWORD apc_ran;
static void WINAPI apc(ULONG_PTR value) { apc_ran = (DWORD)value; }

void WINAPI entry(void) {
    out = GetStdHandle((DWORD)-11);
    HANDLE event = CreateEventA(0, 1, 0, 0);
    SetLastError(0);
    DWORD r = WaitForSingleObjectEx(event, 0, 1);
    report("single-timeout", r == WAIT_TIMEOUT, r, GetLastError());
    SetEvent(event);
    SetLastError(0);
    r = WaitForMultipleObjectsEx(1, &event, 0, INFINITE, 1);
    report("multiple-signaled", r == WAIT_OBJECT_0, r, GetLastError());
    r = SleepEx(1, 1);
    report("sleepex", r == 0, r, 0);

    worker_event = CreateEventA(0, 1, 0, 0);
    DWORD tid = 0, code = ~0u;
    HANDLE thread = CreateThread(0, 0, worker, 0, 0, &tid);
    Sleep(20);
    SetEvent(worker_event);
    r = thread ? WaitForSingleObject(thread, 10000) : ~0u;
    if (thread)
        GetExitCodeThread(thread, &code);
    report("worker-alertable", r == WAIT_OBJECT_0 && code == WAIT_OBJECT_0, code, r);

    SetLastError(0);
    DWORD queued = QueueUserAPC(apc, GetCurrentThread(), 7);
    DWORD error = GetLastError();
    if (queued) {
        r = SleepEx(0, 1);
        report("apc-delivered", r == WAIT_IO_COMPLETION && apc_ran == 7, r, apc_ran);
    } else
        report("apc-refused", error == 120 && !apc_ran, queued, error);

    /* Standard marshalling starts the apartment's RPC server (combase
     * rpc_start_remoting -> RpcServerRegisterIfEx -> RPCRT4_start_listen),
     * which waits for its server thread's first alertable wait. */
    HRESULT hr = CoInitialize(0);
    IStream *stream = 0;
    HRESULT made = hr >= 0 ? CreateStreamOnHGlobal(0, 1, &stream) : hr;
    HRESULT marshal = made >= 0 ? CoMarshalInterface(stream, &iid_unknown, &object, MSHCTX_LOCAL, 0,
                                                     MSHLFLAGS_NORMAL) : made;
    report("ole-marshal", marshal == 0, (DWORD)marshal, (DWORD)hr);
    if (marshal == 0) {
        LARGE_INTEGER zero = {0};
        stream->vtbl->Seek(stream, zero, 0, 0);
        HRESULT released = CoReleaseMarshalData(stream);
        report("ole-release", released == 0, (DWORD)released, 0);
    }
    if (stream)
        stream->vtbl->Release(stream);
    if (hr >= 0)
        CoUninitialize();
    CloseHandle(event);
    put("ALERTABLE done errors=");
    put_n(errors);
    flush();
    ExitProcess(errors);
}
