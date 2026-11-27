/* fx-bc-oleoop: the Windows/rpcrt4 declarations that the patched Wine 10.0
 * sources under test need (the ncacn_np/ncalrpc section of
 * dlls/rpcrt4/rpc_transport.c after patch 0001, and combase's start_rpcss
 * after patch 0002), declared with the Win32 names and layouts so that the
 * Wine text compiles unchanged on the i686 host (-m32). The kernel32
 * functions resolve to the production sdk/win32/kernel32 named pipe layer
 * (npipe.c, files.c) over the call-102 model; the rpcrt4 internals the
 * section calls are test stand-ins in rpc_np_transport_test.c.
 * Values: Microsoft winerror.h/ntstatus.h/winbase.h, Wine 10.0
 * dlls/rpcrt4/epm_towers.h and rpc_defs.h.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef RPC_NP_SHIM_H
#define RPC_NP_SHIM_H
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WINAPI /* W32_HOST_MODEL: the layer under test is built with W32API empty */
typedef int BOOL;
typedef unsigned long DWORD, ULONG;
typedef long LONG, NTSTATUS;
typedef uintptr_t ULONG_PTR;
typedef void *HANDLE, *LPVOID;
typedef char *LPSTR;
typedef const char *LPCSTR;
typedef uint16_t WCHAR; /* L"" literals need -fshort-wchar */
typedef long RPC_STATUS;
typedef unsigned char u_int8;
typedef unsigned short u_int16;
typedef void *RPC_AUTHZ_HANDLE;
typedef unsigned short *RPC_WSTR;
#define TRUE 1
#define FALSE 0
#define INFINITE 0xffffffffu
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define MAX_PATH 260
#define MAX_COMPUTERNAME_LENGTH 15
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define CONTAINING_RECORD(address, type, field) ((type *)((char *)(address) - offsetof(type, field)))

/* winbase.h: the Win32 OVERLAPPED (CiukiOS w32/kernel32.h has the same layout). */
typedef struct _OVERLAPPED {
    ULONG_PTR Internal, InternalHigh;
    DWORD Offset, OffsetHigh;
    HANDLE hEvent;
} OVERLAPPED;
typedef struct { DWORD nLength; void *lpSecurityDescriptor; BOOL bInheritHandle; } SECURITY_ATTRIBUTES;
typedef struct { DWORD cb; void *reserved[16]; } STARTUPINFOW;
typedef struct { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; } PROCESS_INFORMATION;
typedef struct { void *debug; LONG lock_count, recursion; HANDLE owner, sem; ULONG_PTR spin; } CRITICAL_SECTION;

#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define OPEN_EXISTING 3
#define FILE_FLAG_OVERLAPPED 0x40000000u
#define PIPE_ACCESS_DUPLEX 3u
#define PIPE_TYPE_MESSAGE 4u
#define PIPE_READMODE_MESSAGE 2u
#define PIPE_UNLIMITED_INSTANCES 255u
#define NMPWAIT_WAIT_FOREVER 0xffffffffu
#define NMPWAIT_USE_DEFAULT_WAIT 0u
#define SECURITY_ANONYMOUS 0u
#define SECURITY_IDENTIFICATION 0x00010000u
#define SECURITY_IMPERSONATION 0x00020000u
#define SECURITY_DELEGATION 0x00030000u
#define SECURITY_CONTEXT_TRACKING 0x00040000u
#define SECURITY_SQOS_PRESENT 0x00100000u
#define DETACHED_PROCESS 0x00000008u
#define WAIT_OBJECT_0 0u
#define WAIT_IO_COMPLETION 0xc0u
#define WAIT_FAILED 0xffffffffu
#define ERROR_FILE_EXISTS 80u
#define ERROR_PIPE_BUSY 231u
#define ERROR_MORE_DATA 234u
#define ERROR_PIPE_CONNECTED 535u
#define ERROR_OPERATION_ABORTED 995u
#define ERROR_IO_PENDING 997u
#define ERROR_ALREADY_EXISTS 183u
#define STATUS_SUCCESS 0x00000000
#define STATUS_PENDING 0x00000103
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001)
#define STATUS_PIPE_CONNECTED 0x00000106

/* The production kernel32 layer under test and the host model. */
HANDLE WINAPI CreateNamedPipeA(const char *, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, SECURITY_ATTRIBUTES *);
HANDLE WINAPI CreateFileA(const char *, DWORD, DWORD, SECURITY_ATTRIBUTES *, DWORD, DWORD, HANDLE);
BOOL WINAPI ConnectNamedPipe(HANDLE, OVERLAPPED *);
BOOL WINAPI WaitNamedPipeA(const char *, DWORD);
BOOL WINAPI WaitNamedPipeW(const WCHAR *, DWORD);
BOOL WINAPI SetNamedPipeHandleState(HANDLE, DWORD *, DWORD *, DWORD *);
BOOL WINAPI ReadFile(HANDLE, void *, DWORD, DWORD *, OVERLAPPED *);
BOOL WINAPI WriteFile(HANDLE, const void *, DWORD, DWORD *, OVERLAPPED *);
BOOL WINAPI GetOverlappedResult(HANDLE, OVERLAPPED *, DWORD *, BOOL);
BOOL WINAPI CancelIoEx(HANDLE, OVERLAPPED *);
BOOL WINAPI FlushFileBuffers(HANDLE);
BOOL WINAPI CloseHandle(HANDLE);
DWORD WINAPI GetLastError(void);
void WINAPI SetLastError(DWORD);
HANDLE WINAPI CreateEventW(SECURITY_ATTRIBUTES *, BOOL, BOOL, const WCHAR *);
BOOL WINAPI SetEvent(HANDLE);
DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
DWORD WINAPI WaitForMultipleObjectsEx(DWORD, const HANDLE *, BOOL, DWORD, BOOL);
BOOL WINAPI GetComputerNameA(char *, DWORD *);
DWORD WINAPI GetCurrentProcessId(void);
DWORD WINAPI GetTickCount(void);
void WINAPI Sleep(DWORD);
DWORD WINAPI GetSystemDirectoryW(WCHAR *, DWORD);
WCHAR *WINAPI lstrcatW(WCHAR *, const WCHAR *);
BOOL WINAPI CreateProcessW(const WCHAR *, WCHAR *, SECURITY_ATTRIBUTES *, SECURITY_ATTRIBUTES *, BOOL, DWORD,
                           void *, const WCHAR *, STARTUPINFOW *, PROCESS_INFORMATION *);
BOOL WINAPI GetExitCodeProcess(HANDLE, DWORD *);
void WINAPI EnterCriticalSection(CRITICAL_SECTION *);
void WINAPI LeaveCriticalSection(CRITICAL_SECTION *);
#define InterlockedExchangePointer(p, v) __atomic_exchange_n((p), (v), __ATOMIC_SEQ_CST)
#define InterlockedIncrement(p) __atomic_add_fetch((p), 1, __ATOMIC_SEQ_CST)
#define InterlockedExchangeAdd(p, v) __atomic_fetch_add((p), (v), __ATOMIC_SEQ_CST)

/* Wine debug channels: silent, arguments still type-checked by the compiler. */
static inline void wine_dbg_silent(const char *format, ...) { (void)format; }
#define TRACE(...) wine_dbg_silent(__VA_ARGS__)
#define WARN(...) wine_dbg_silent(__VA_ARGS__)
#define FIXME(...) wine_dbg_silent(__VA_ARGS__)
#define ERR(...) wine_dbg_silent(__VA_ARGS__)
static inline const char *debugstr_w(const WCHAR *s) { (void)s; return "w"; }

/* rpc.h / rpcdce.h / winerror.h */
#define RPC_S_OK 0
#define RPC_S_INVALID_BINDING 1702
#define RPC_S_NOT_LISTENING 1715
#define RPC_S_CANT_CREATE_ENDPOINT 1720
#define RPC_S_OUT_OF_RESOURCES 1721
#define RPC_S_SERVER_UNAVAILABLE 1722
#define RPC_S_SERVER_TOO_BUSY 1723
#define RPC_S_DUPLICATE_ENDPOINT 1740
#define EPT_S_NOT_REGISTERED 1753
#define RPC_S_NO_CONTEXT_AVAILABLE 1764
#define RPC_C_IMP_LEVEL_DEFAULT 0
#define RPC_C_IMP_LEVEL_ANONYMOUS 1
#define RPC_C_IMP_LEVEL_IDENTIFY 2
#define RPC_C_IMP_LEVEL_IMPERSONATE 3
#define RPC_C_IMP_LEVEL_DELEGATE 4
#define RPC_C_QOS_IDENTITY_DYNAMIC 1
#define RPC_C_AUTHN_LEVEL_PKT_PRIVACY 6
#define RPC_C_AUTHN_WINNT 10
#define RPC_C_AUTHZ_NONE 0
#define RPC_MAX_PACKET_SIZE 0x16D0
void *WINAPI I_RpcAllocate(unsigned int);
void WINAPI I_RpcFree(void *);

/* Wine dlls/rpcrt4/epm_towers.h */
#define EPM_PROTOCOL_NCACN 0x0b
#define EPM_PROTOCOL_NCALRPC 0x0c
#define EPM_PROTOCOL_SMB 0x0f
#define EPM_PROTOCOL_PIPE 0x10
#define EPM_PROTOCOL_NETBIOS 0x11
#pragma pack(push, 1)
typedef struct { u_int16 count_lhs; u_int8 protid; u_int16 count_rhs; } twr_empty_floor_t;
#pragma pack(pop)

/* The rpcrt4 connection records the section uses (fields it touches). */
#include "list.h" /* Wine 10.0 include/wine/list.h, extracted by the test */
typedef struct { ULONG ImpersonationType, IdentityTracking; } RPC_SECURITY_QOS;
typedef struct { RPC_SECURITY_QOS *qos; } RpcQualityOfService;
typedef struct { ULONG_PTR dwLower, dwUpper; } CtxtHandle;
#define SecIsValidHandle(h) ((h)->dwLower != (ULONG_PTR)-1 || (h)->dwUpper != (ULONG_PTR)-1)
typedef struct _RpcServerProtseq RpcServerProtseq;
typedef struct _RpcConnection {
    char *Endpoint, *NetworkAddr;
    RpcQualityOfService *QOS;
    void *AuthInfo;
    CtxtHandle ctx;
    struct list protseq_entry;
    RpcServerProtseq *protseq;
} RpcConnection;
struct _RpcServerProtseq {
    CRITICAL_SECTION cs;
    struct list listeners;
    const char *Protseq;
};
typedef struct RpcPktHdr RpcPktHdr;
typedef struct RpcAuthVerifier RpcAuthVerifier;
enum secure_packet_direction { SECURE_PACKET_SEND, SECURE_PACKET_RECEIVE };
RPC_STATUS RPCRT4_CreateConnection(RpcConnection **, BOOL, const char *, const char *, const char *, const void *,
                                   void *, void *, const void *);
void RPCRT4_new_client(RpcConnection *);
RPC_STATUS RPCRT4_default_impersonate_client(RpcConnection *);
RPC_STATUS RPCRT4_default_revert_to_self(RpcConnection *);
static RpcConnection *rpcrt4_spawn_connection(RpcConnection *old_connection);
#endif
