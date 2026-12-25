/* fx-comclean round 2: the reference notes of Wine patch 0054, compiled from
 * the patched Wine 10.0 text (test_rpc_np_transport.py extracts the sections)
 * over a minimal Win32 model: RPCSS's per-process signed counts, their caps,
 * the process identity of a set (a handle RPCSS waits on), and combase's
 * rule that a loss reaches the server only after RPCSS applied its note.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int32_t LONG, HRESULT, BOOL;
typedef uint32_t DWORD, ULONG, RPC_STATUS;
typedef uint16_t WORD, WCHAR;
typedef uintptr_t DWORD_PTR, ULONG_PTR;
typedef uint64_t OXID;
typedef void *HANDLE, *handle_t;
typedef struct { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID;
typedef GUID IPID;
typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY;
struct _CRITICAL_SECTION;
typedef struct {
    WORD Type, CreatorBackTraceIndex;
    struct _CRITICAL_SECTION *CriticalSection;
    LIST_ENTRY ProcessLocksList;
    DWORD EntryCount, ContentionCount;
    DWORD_PTR Spare[2];
} CRITICAL_SECTION_DEBUG;
typedef struct _CRITICAL_SECTION {
    CRITICAL_SECTION_DEBUG *DebugInfo;
    LONG LockCount, RecursionCount;
    HANDLE OwningThread, LockSemaphore;
    ULONG_PTR SpinCount;
} CRITICAL_SECTION;

#define WINAPI
#define __cdecl
#define TRUE 1
#define FALSE 0
#define S_OK ((HRESULT)0)
#define E_INVALIDARG ((HRESULT)0x80070057)
#define E_ACCESSDENIED ((HRESULT)0x80070005)
#define E_OUTOFMEMORY ((HRESULT)0x8007000e)
#define HRESULT_FROM_WIN32(x) ((HRESULT)(((x) & 0x0000ffff) | 0x80070000))
#define RPC_S_OK 0
#define RPC_S_INVALID_BINDING 1702
#define RPC_S_SERVER_UNAVAILABLE 1722
#define RPC_S_CALL_FAILED 1726
#define SYNCHRONIZE 0x00100000
#define MAXIMUM_WAIT_OBJECTS 64
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define IsEqualGUID(a, b) (!memcmp((a), (b), sizeof(GUID)))
#define WARN(...) ((void)0)
#include "list.h"

/* --- the Win32 model ---------------------------------------------------- */
#define SELF_PID 4u
struct process { DWORD pid; int ended, opened; };
static struct process processes[200];
static unsigned process_count, threads_created, events_set, locks_held;
static ULONG transport_pid;          /* 0: the transport names no caller */

static struct process *process_of(DWORD pid, int create) {
    for (unsigned i = 0; i < process_count; i++)
        if (processes[i].pid == pid && !processes[i].ended) return &processes[i];
    if (!create) return 0;
    assert(process_count < sizeof(processes) / sizeof(processes[0]));
    processes[process_count].pid = pid;
    return &processes[process_count++];
}
static HANDLE OpenProcess(DWORD access, BOOL inherit, DWORD pid) {
    assert(access == SYNCHRONIZE && !inherit);
    struct process *p = process_of(pid, 0);
    if (!p) return 0;
    p->opened++;
    return p;
}
static DWORD WaitForSingleObject(HANDLE h, DWORD timeout) {
    assert(!timeout);
    return ((struct process *)h)->ended ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}
static int event_object;
static HANDLE CreateEventW(void *sa, BOOL manual, BOOL initial, const WCHAR *name) {
    (void)sa; (void)manual; (void)initial; (void)name;
    return &event_object;
}
static BOOL SetEvent(HANDLE h) { assert(h == &event_object); events_set++; return TRUE; }
static int thread_object;
static HANDLE CreateThread(void *sa, DWORD stack, DWORD (*start)(void *), void *arg, DWORD flags, DWORD *id) {
    (void)sa; (void)stack; (void)start; (void)arg; (void)flags; (void)id;
    threads_created++;
    return &thread_object;
}
static BOOL CloseHandle(HANDLE h) { (void)h; return TRUE; }
static DWORD GetCurrentProcessId(void) { return SELF_PID; }
static void EnterCriticalSection(CRITICAL_SECTION *cs) { (void)cs; assert(!locks_held++); }
static void LeaveCriticalSection(CRITICAL_SECTION *cs) { (void)cs; assert(locks_held--); }
static RPC_STATUS I_RpcBindingInqLocalClientPID(handle_t h, ULONG *pid) {
    (void)h;
    if (!transport_pid) return RPC_S_INVALID_BINDING;
    *pid = transport_pid;
    return RPC_S_OK;
}

/* --- RPCSS: programs/rpcss/rpcss_main.c (patch 0054) ---------------------- */
#include "rpcss_refs_section.c"
static DWORD WINAPI ref_sets_watch(void *arg) { (void)arg; return 0; }

static const IPID remunk = {1, 2, 3, {4}};
static IPID ipid_n(unsigned n) { IPID i = {0x1000 + n, 5, 6, {7, 8}}; return i; }
static struct ref_set *set_of(DWORD pid) {
    struct ref_set *s, *found = 0;
    LIST_FOR_EACH_ENTRY(s, &ref_sets, struct ref_set, entry)
        if (s->pid == pid && !((struct process *)s->process)->ended) found = s;
    return found;
}
static LONG held(DWORD pid, OXID oxid, unsigned n) {
    struct ref_set *s = set_of(pid);
    IPID i = ipid_n(n);
    for (unsigned k = 0; s && k < s->count; k++)
        if (s->refs[k].oxid == oxid && IsEqualGUID(&s->refs[k].ipid, &i)) return s->refs[k].refs;
    return 0;
}
static HRESULT note(DWORD pid, OXID oxid, unsigned n, LONG delta) {
    IPID i = ipid_n(n);
    return irpcss_refs_note(0, pid, oxid, &remunk, &i, delta);
}

static void rpcss_tests(void) {
    process_of(100, 1);
    process_of(101, 1);
    /* Signed counts: notes in any order sum exactly; zero removes the entry. */
    assert(note(100, 7, 1, -5) == S_OK && held(100, 7, 1) == -5);
    assert(note(100, 7, 1, 5) == S_OK && held(100, 7, 1) == 0 && set_of(100)->count == 0);
    assert(note(100, 7, 1, 5) == S_OK && note(100, 7, 1, 5) == S_OK && note(100, 7, 1, -3) == S_OK);
    assert(held(100, 7, 1) == 7);
    assert(note(100, 8, 1, 2) == S_OK && held(100, 8, 1) == 2 && held(100, 7, 1) == 7);   /* per OXID */
    assert(note(101, 7, 1, 4) == S_OK && held(101, 7, 1) == 4 && held(100, 7, 1) == 7);   /* per process */
    assert(threads_created == 1 && events_set == 2);   /* one watcher; it learns of each new set */
    /* Caps: one note and one balance at most 0x10000 references either way. */
    assert(note(100, 9, 1, 0x10001) == E_INVALIDARG && note(100, 9, 1, -0x10001) == E_INVALIDARG);
    assert(note(100, 9, 1, 0x10000) == S_OK && note(100, 9, 1, 1) == E_INVALIDARG && held(100, 9, 1) == 0x10000);
    assert(note(100, 9, 2, -0x10000) == S_OK && note(100, 9, 2, -1) == E_INVALIDARG && held(100, 9, 2) == -0x10000);
    assert(note(100, 9, 1, (LONG)0x80000000) == E_INVALIDARG);
    /* Refused outright: no process, RPCSS itself, no change, no interface. */
    IPID i = ipid_n(1);
    assert(note(0, 7, 1, 1) == E_INVALIDARG && note(SELF_PID, 7, 1, 1) == E_INVALIDARG);
    assert(note(100, 7, 1, 0) == E_INVALIDARG);
    assert(irpcss_refs_note(0, 100, 7, 0, &i, 1) == E_INVALIDARG && irpcss_refs_note(0, 100, 7, &remunk, 0, 1) == E_INVALIDARG);
    /* A transport that names its caller: only the caller's own set. */
    transport_pid = 101;
    assert(note(100, 7, 1, 1) == E_ACCESSDENIED && held(100, 7, 1) == 7);
    assert(note(101, 7, 1, 1) == S_OK && held(101, 7, 1) == 5);
    transport_pid = 0;
    /* A process RPCSS cannot open gets no set. */
    unsigned sets = ref_sets_count;
    assert(note(555, 7, 1, 1) == E_ACCESSDENIED && ref_sets_count == sets);
    /* A set whose process has ended is the watcher's: a later caller with the
     * same id (another process, or a note that arrived after the end) gets a
     * new set, and the ended one keeps what it held. */
    struct ref_set *old = set_of(101);
    processes[1].ended = 1;
    process_of(101, 1);
    assert(note(101, 7, 1, 3) == S_OK && set_of(101) != old && held(101, 7, 1) == 3);
    assert(old->count == 1 && old->refs[0].refs == 5 && ref_sets_count == sets + 1);
    /* At most 63 watched processes (one WaitForMultipleObjects with its event). */
    for (DWORD pid = 1000; ref_sets_count < MAXIMUM_WAIT_OBJECTS - 1; pid++) {
        process_of(pid, 1);
        assert(note(pid, 7, 1, 1) == S_OK);
    }
    process_of(2000, 1);
    assert(note(2000, 7, 1, 1) == E_ACCESSDENIED && ref_sets_count == MAXIMUM_WAIT_OBJECTS - 1);
    /* At most 4096 interfaces per process. */
    for (unsigned n = 10; set_of(100)->count < 4096; n++) assert(note(100, 11, n, 1) == S_OK);
    assert(note(100, 11, 9000, 1) == E_OUTOFMEMORY && note(100, 11, 10, 1) == S_OK);
    assert(!locks_held);
    printf("PASS rpcss reference notes sets=%u\n", ref_sets_count);
}

/* --- combase: dlls/combase/rpc.c rpcss_note_refs (patch 0054) -------------- */
/* Wine's __TRY/__EXCEPT outside MSVC is setjmp-based (wine/exception.h); the
 * RPC runtime raises transport failures, RPCSS's own answer is returned. */
#include <setjmp.h>
static jmp_buf rpc_jump;
static DWORD rpc_code;
#define irpcss_refs_note client_refs_note
#define __TRY if (!setjmp(rpc_jump)) {
#define __EXCEPT(filter) } else {
#define __ENDTRY }
#define GetExceptionCode() rpc_code
#define InterlockedIncrement(p) __atomic_add_fetch((p), 1, __ATOMIC_SEQ_CST)
#define InterlockedDecrement(p) __atomic_sub_fetch((p), 1, __ATOMIC_SEQ_CST)
#define InterlockedExchange(p, v) __atomic_exchange_n((p), (v), __ATOMIC_SEQ_CST)
static LONG InterlockedCompareExchange(LONG *p, LONG value, LONG compare) {
    __atomic_compare_exchange_n(p, &compare, value, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return compare;
}
static handle_t get_irpcss_handle(void) { return 0; }
static HRESULT answer = S_OK;   /* RPCSS's answer to the next note */
static DWORD raise_code;        /* or the RPC exception the call raises */
static int nested_loss, nested_result = -1;
BOOL rpcss_note_refs(OXID oxid, const IPID *remunknown, const IPID *ipid, LONG delta);
static void script(HRESULT hr, DWORD code) { answer = hr; raise_code = code; }
static HRESULT client_refs_note(handle_t h, DWORD pid, OXID oxid, const IPID *remunknown, const IPID *ipid, LONG delta) {
    (void)h;
    assert(pid == SELF_PID);
    if (nested_loss && delta > 0) {
        /* another thread's loss note fails while this gain is on its way */
        jmp_buf outer;
        HRESULT outer_answer = answer;
        DWORD outer_code = raise_code;
        memcpy(outer, rpc_jump, sizeof(outer));
        nested_loss = 0;
        script(S_OK, RPC_S_CALL_FAILED);
        nested_result = rpcss_note_refs(oxid, remunknown, ipid, -1);
        memcpy(rpc_jump, outer, sizeof(outer));
        script(outer_answer, outer_code);
    }
    if (raise_code) {
        rpc_code = raise_code;
        longjmp(rpc_jump, 1);
    }
    return answer;
}
#include "rpcss_note_section.c"

static void combase_tests(void) {
    IPID i = ipid_n(1);
    assert(rpcss_note_refs(7, &remunk, &i, 0));
    /* No RPCSS (the connection fails): it holds nothing of this process, so
     * losses go ahead, as before patch 0054. */
    script(S_OK, RPC_S_SERVER_UNAVAILABLE);
    assert(rpcss_note_refs(7, &remunk, &i, -5));
    assert(!rpcss_note_refs(7, &remunk, &i, 5));
    assert(rpcss_note_refs(7, &remunk, &i, -5) && !refs_may_be_held);
    /* RPCSS refuses this process (another user's, the set limit, a cap):
     * nothing was applied, and its releases go ahead. */
    script(E_ACCESSDENIED, 0);
    assert(!rpcss_note_refs(7, &remunk, &i, 5));
    assert(rpcss_note_refs(7, &remunk, &i, -5) && !refs_may_be_held);
    /* A loss whose note fails while a gain may be on its way at RPCSS; the
     * gain's own call fails after it was sent (outcome unknown). */
    nested_loss = 1;
    script(S_OK, RPC_S_CALL_FAILED);
    assert(!rpcss_note_refs(7, &remunk, &i, 5));
    assert(nested_result == 0 && !gains_in_flight && refs_may_be_held);
    /* RPCSS may hold a gain: a loss goes ahead only once its note is applied. */
    assert(!rpcss_note_refs(7, &remunk, &i, -5));
    script(S_OK, RPC_S_SERVER_UNAVAILABLE);
    assert(!rpcss_note_refs(7, &remunk, &i, -5));
    script(E_INVALIDARG, 0);   /* refused by RPCSS (a cap) */
    assert(!rpcss_note_refs(7, &remunk, &i, -5));
    script(S_OK, 0);
    assert(rpcss_note_refs(7, &remunk, &i, -5) && rpcss_note_refs(7, &remunk, &i, 5));
    printf("PASS combase reference notes\n");
}

int main(void) {
    rpcss_tests();
    combase_tests();
    return 0;
}
