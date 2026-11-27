/* tapi32.dll private state: line applications, Unimodem line devices,
 * calls and the imports of the CiukiOS Win32 personality.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_TAPI32_INTERNAL_H
#define CIUKI_TAPI32_INTERNAL_H
#include <w32/tapi.h>
#include <w32/controls.h>
#include <w32/propsheet.h>
#include "core.h"

/* ---- imports not declared by the shared w32 headers ---- */
typedef RTL_CRITICAL_SECTION TAPI_CS;
typedef struct { DWORD cb; char *lpReserved, *lpDesktop, *lpTitle; DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars,
                 dwFillAttribute, dwFlags; uint16_t wShowWindow, cbReserved2; uint8_t *lpReserved2; HANDLE hStdInput, hStdOutput, hStdError; } TAPI_STARTUPINFO;
typedef struct { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; } TAPI_PROCESS_INFORMATION;
void W32API InitializeCriticalSection(TAPI_CS *);
void W32API EnterCriticalSection(TAPI_CS *);
void W32API LeaveCriticalSection(TAPI_CS *);
void W32API DeleteCriticalSection(TAPI_CS *);
HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *, BOOL, BOOL, const char *);
BOOL W32API SetEvent(HANDLE);
BOOL W32API ResetEvent(HANDLE);
BOOL W32API SetCommState(HANDLE, const void *);
BOOL W32API SetCommTimeouts(HANDLE, const void *);
BOOL W32API EscapeCommFunction(HANDLE, DWORD);
BOOL W32API GetCommModemStatus(HANDLE, DWORD *);
BOOL W32API DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE *, DWORD, BOOL, DWORD);
HANDLE W32API GetCurrentProcess(void);
DWORD W32API GetCurrentProcessId(void);
void W32API GetLocalTime(SYSTEMTIME *);
DWORD W32API GetWindowsDirectoryA(char *, DWORD);
BOOL W32API CreateProcessA(const char *, char *, SECURITY_ATTRIBUTES *, SECURITY_ATTRIBUTES *, BOOL, DWORD, void *, const char *,
                           TAPI_STARTUPINFO *, TAPI_PROCESS_INFORMATION *);
HANDLE W32API OpenProcess(DWORD, BOOL, DWORD);
BOOL W32API GetExitCodeProcess(HANDLE, DWORD *);
HANDLE W32API GetModuleHandleA(const char *);
typedef void *HKEY;
LONG W32API RegCreateKeyExA(HKEY, const char *, DWORD, char *, DWORD, DWORD, SECURITY_ATTRIBUTES *, HKEY *, DWORD *);
LONG W32API RegOpenKeyExA(HKEY, const char *, DWORD, DWORD, HKEY *);
LONG W32API RegQueryValueExA(HKEY, const char *, DWORD *, DWORD *, uint8_t *, DWORD *);
LONG W32API RegSetValueExA(HKEY, const char *, DWORD, DWORD, const uint8_t *, DWORD);
LONG W32API RegEnumKeyExA(HKEY, DWORD, char *, DWORD *, DWORD *, char *, DWORD *, FILETIME *);
LONG W32API RegEnumValueA(HKEY, DWORD, char *, DWORD *, DWORD *, DWORD *, uint8_t *, DWORD *);
LONG W32API RegDeleteKeyA(HKEY, const char *);
LONG W32API RegDeleteValueA(HKEY, const char *);
LONG W32API RegCloseKey(HKEY);
#define TAPI_HKCU ((HKEY)(uintptr_t)0x80000001u)
#define TAPI_HKLM ((HKEY)(uintptr_t)0x80000002u)

/* ---- objects ---- */
#define TAPI_APPS 16
#define TAPI_LINES 32
#define TAPI_CALLS 32
#define TAPI_QUEUE 128
#define TAPI_LOW_VERSION 0x00010003u
#define TAPI_HIGH_VERSION 0x00020001u
#define TAPI_HANDLE_APP 0x00010000u
#define TAPI_HANDLE_LINE 0x00020000u
#define TAPI_HANDLE_CALL 0x00030000u
#define WM_TAPI_MESSAGE (WM_USER + 0x0100)

struct tapi_message { DWORD device, id; DWORD_PTR instance, p1, p2, p3; };
struct tapi_app {
    int used; DWORD handle, options, version;
    LINECALLBACK callback; HANDLE instance;
    HWND window; HANDLE event;
    char name[TAPIMAXAPPNAMESIZE];
    struct tapi_message queue[TAPI_QUEUE]; unsigned head, tail;
    /* assisted telephony */
    DWORD request_modes; HANDLE request_thread, request_stop;
};
enum { DEV_IDLE, DEV_DIALING, DEV_DATA, DEV_VOICE, DEV_OFFHOOK };
enum { CMD_NONE, CMD_DIAL, CMD_ANSWER, CMD_DROP, CMD_DIALMORE };
struct tapi_device {
    struct tc_modem modem;          /* registry configuration */
    struct tc_modem config;         /* lineSetDevConfig override for this process */
    int has_config;
    HANDLE port, worker, wake;
    char pending[256]; unsigned pending_used;
    unsigned monitors;              /* owner opens wanting inbound calls */
    int monitoring, stopping, state, hanging_up;
    struct tapi_call *active;       /* the device's single call */
    unsigned command; DWORD command_request; char command_digits[TC_ADDRESS];
    DWORD last_ring, rings;
    HANDLE log;
    DWORD statusflags, port_timeout;
    /* worker-owned: the configuration snapshot of the running command (taken
     * under the lock), calling-card numbers masked in the modem log */
    struct tc_modem snap;
    char secrets[TC_CARDS][TC_SHORT * 2]; unsigned secret_count; int withhold;
    int exited, abandoned;   /* tapi_device_stop timed out: the worker cleans up itself */
};
struct tapi_line {
    int used; DWORD handle, device, version, privileges, media_modes;
    struct tapi_app *app; DWORD_PTR instance;
    DWORD line_states, address_states, num_rings;
};
struct tapi_call {
    int used; DWORD handle; struct tapi_line *line;
    DWORD state, state_mode, media_mode, bearer_mode, origin, reason, privilege, app_specific, rate;
    int voice, inbound, drop_requested, deallocated;
    DWORD dial_request, drop_request, answer_request;
    char dialable[TC_ADDRESS], called[TC_ADDRESS], comment[TAPIMAXCOMMENTSIZE];
    struct tc_connect connect;
    SYSTEMTIME entered;
};

/* globals (tapi32.c) */
extern TAPI_CS tapi_lock;
extern struct tapi_app tapi_apps[TAPI_APPS];
extern struct tapi_line tapi_lines[TAPI_LINES];
extern struct tapi_call tapi_calls[TAPI_CALLS];
extern struct tapi_device tapi_devices[TC_MODEMS];
extern unsigned tapi_device_count;
extern HANDLE tapi_module;

/* tapi32.c */
void tapi_init_once(void);
void *tapi_alloc(DWORD);
void tapi_free(void *);
DWORD tapi_next_request(void);
DWORD tapi_new_handle(DWORD kind);
struct tapi_app *tapi_app_get(HLINEAPP);
struct tapi_line *tapi_line_get(HLINE);
struct tapi_call *tapi_call_get(HCALL);
void tapi_post(struct tapi_app *, DWORD device, DWORD id, DWORD_PTR instance, DWORD_PTR p1, DWORD_PTR p2, DWORD_PTR p3);
void tapi_post_line(struct tapi_line *, DWORD id, DWORD_PTR p1, DWORD_PTR p2, DWORD_PTR p3);
void tapi_call_state(struct tapi_call *, DWORD state, DWORD mode);
void tapi_reply(struct tapi_line *, DWORD request, LONG result);
void tapi_load_devices(void);
LONG tapi_check_version(DWORD);
/* registry.c */
void tapi_registry(struct tc_registry *);
int tapi_settings_load(struct tc_settings *);
int tapi_settings_save(const struct tc_settings *);
/* device.c */
LONG tapi_device_start(struct tapi_device *);
void tapi_device_wake(struct tapi_device *);
void tapi_device_stop(struct tapi_device *);
extern DWORD tapi_stop_timeout;   /* milliseconds; host tests shorten it */
void tapi_device_monitor(struct tapi_device *, int on);
const struct tc_modem *tapi_device_modem(struct tapi_device *);
int tapi_log_path(const char *name, char *path, unsigned cap);
int tapi_port_identify(const char *port, char *out, unsigned cap);
/* ui.c */
LONG tapi_dialing_dialog(HWND, const char *address, int control_panel);
LONG tapi_modem_dialog(HWND, struct tc_modem *, int persistent);
LONG tapi_modems_dialog(HWND);
/* assisted.c */
void tapi_requests_stop(struct tapi_app *);
/* text helpers */
int tapi_wide_to_ansi(const WCHAR *, char *, unsigned);
int tapi_ansi_to_wide(const char *, WCHAR *, unsigned);
LONG tapi_var_check(void *, DWORD fixed);
void tapi_fill_secret(void *, DWORD);
LONG tapi_widen(void *, DWORD fixed, const DWORD *size_fields, unsigned count);
LONG tapi_widen_entries(void *, DWORD off1, DWORD n1, DWORD size1, const DWORD *f1, unsigned k1,
                        DWORD off2, DWORD n2, DWORD size2, const DWORD *f2, unsigned k2);
void tapi_translate_changed(void);
int tapi_var_add(void *base, DWORD *size_field, DWORD *offset_field, const void *data, DWORD bytes);
#endif
