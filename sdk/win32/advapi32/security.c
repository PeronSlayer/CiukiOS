/* Security data structures, hardware profile, random bytes and the typed
 * W21 service/NT-security/MSI failures of ADVAPI32 for the reused Wine
 * 10.0 DLLs (f5-20A). SIDs, ACLs and security descriptors are built in the
 * NT layout; FAT objects enforce none of them (decision
 * core-security-structures). Windows 9x has no Service Control Manager
 * and no MSI: those calls fail with ERROR_CALL_NOT_IMPLEMENTED. The
 * read-only token/SID view of the kernel credential is identity.c
 * (sec-user-05).
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include "internal.h"
#include <ciuki/abi.h> /* CIUKI_SYS_GETENTROPY */
#include <ciuki/w32_diagnostics.h> /* fx-safedisc round 4: the secdrv@1 shim */
#ifdef W32_HOST_MODEL
#define IMPORT
#else
#define IMPORT __declspec(dllimport)
#endif
IMPORT uint32_t w32_shim_stub(volatile uint32_t *, const char *, const char *, uint32_t);
IMPORT void w32_report_refusal(uint32_t, const char *, uint32_t);
IMPORT const struct ciuki_w32_compat *w32_shim_current(void);
static int fail(uint32_t e) {
  w32r_last_error(e);
  return 0;
}
/* SID: revision 1, at most 15 subauthorities. */
static uint32_t sid_length(const uint8_t *sid) {
  return sid && sid[0] == 1 && sid[1] <= 15 ? 8u + 4u * sid[1] : 0;
}
uint32_t W32API GetLengthSid(const void *sid) {
  const uint8_t *s = sid;
  return s ? 8u + 4u * s[1] : 0;
}
/* fx-is5boot (InstallShield 5 engine imports). EqualSid compares two valid
 * SIDs byte for byte and clears the last error, as Windows and Wine
 * (kernelbase EqualSid over RtlEqualSid); an invalid SID is ERROR_INVALID_SID.
 * sec-user-05: AllocateAndInitializeSid/FreeSid and the other SID helpers
 * are in identity.c. */
int W32API EqualSid(const void *a, const void *b) {
  uint32_t n = sid_length(a), m = sid_length(b);
  if (!n || !m)
    return fail(1337);
  w32r_last_error(0);
  const uint8_t *x = a, *y = b;
  if (n != m)
    return 0;
  for (uint32_t i = 0; i < n; i++)
    if (x[i] != y[i])
      return 0;
  return 1;
}
/* ACL header: revision, sbz1, size, ACE count, sbz2. */
int W32API InitializeAcl(void *acl, uint32_t length, uint32_t revision) {
  if (!acl || (revision != 2 && revision != 4) || length > 0xffff)
    return fail(87);
  if (length < 8)
    return fail(122);
  uint8_t *a = acl;
  w32_fill(a, 0, 8);
  a[0] = (uint8_t)revision;
  w32_put16(a + 2, (uint16_t)(length & ~3u));
  return 1;
}
static int add_ace(void *acl, uint32_t revision, uint32_t flags, uint32_t mask, const void *sid,
                   uint8_t type) {
  uint8_t *a = acl;
  uint32_t length = sid_length(sid);
  if (!a || (a[0] != 2 && a[0] != 4) || w32_u16(a + 2) < 8)
    return fail(1336);
  if (revision != 2 && revision != 4)
    return fail(1336);
  if (!length)
    return fail(1337);
  if (flags & ~0x1fu)
    return fail(87);
  uint32_t size = w32_u16(a + 2), count = w32_u16(a + 4), at = 8;
  for (uint32_t i = 0; i < count; i++) {
    if (at + 4 > size || w32_u16(a + at + 2) < 4 || w32_u16(a + at + 2) > size - at)
      return fail(1336);
    at += w32_u16(a + at + 2);
  }
  uint32_t ace = 8 + length;
  if (at + ace > size)
    return fail(1344);
  a[at] = type;
  a[at + 1] = (uint8_t)flags;
  w32_put16(a + at + 2, (uint16_t)ace);
  w32_put32(a + at + 4, mask);
  w32_copy(a + at + 8, sid, length);
  w32_put16(a + 4, (uint16_t)(count + 1));
  if (revision > a[0])
    a[0] = (uint8_t)revision;
  return 1;
}
int W32API AddAccessAllowedAce(void *acl, uint32_t revision, uint32_t mask, const void *sid) {
  return add_ace(acl, revision, 0, mask, sid, 0);
}
int W32API AddAccessAllowedAceEx(void *acl, uint32_t revision, uint32_t flags, uint32_t mask,
                                 const void *sid) {
  return add_ace(acl, revision, flags, mask, sid, 0);
}
int W32API AddAccessDeniedAce(void *acl, uint32_t revision, uint32_t mask, const void *sid) {
  return add_ace(acl, revision, 0, mask, sid, 1);
}
int W32API AddAccessDeniedAceEx(void *acl, uint32_t revision, uint32_t flags, uint32_t mask,
                                const void *sid) {
  return add_ace(acl, revision, flags, mask, sid, 1);
}
/* Absolute descriptor: revision 1, sbz1, control, owner, group, SACL, DACL. */
struct descriptor {
  uint8_t revision, sbz1;
  uint16_t control;
  void *owner, *group, *sacl, *dacl;
};
int W32API InitializeSecurityDescriptor(void *sd, uint32_t revision) {
  if (!sd)
    return fail(87);
  if (revision != 1)
    return fail(1305);
  w32_fill(sd, 0, sizeof(struct descriptor));
  ((struct descriptor *)sd)->revision = 1;
  return 1;
}
static struct descriptor *absolute(void *sd) {
  struct descriptor *d = sd;
  if (!d) {
    fail(87);
    return 0;
  }
  if (d->revision != 1) {
    fail(1305);
    return 0;
  }
  if (d->control & 0x8000) {
    fail(1338);
    return 0;
  }
  return d;
}
/* SE_DACL_PRESENT 4, SE_DACL_DEFAULTED 8, SE_OWNER_DEFAULTED 1. */
int W32API SetSecurityDescriptorDacl(void *sd, int present, void *dacl, int defaulted) {
  struct descriptor *d = absolute(sd);
  if (!d)
    return 0;
  d->control = (uint16_t)((d->control & ~0xcu) | (present ? 4 : 0) |
                          (present && defaulted ? 8 : 0));
  d->dacl = present ? dacl : 0;
  return 1;
}
int W32API SetSecurityDescriptorOwner(void *sd, void *owner, int defaulted) {
  struct descriptor *d = absolute(sd);
  if (!d)
    return 0;
  d->control = (uint16_t)((d->control & ~1u) | (defaulted ? 1 : 0));
  d->owner = owner;
  return 1;
}
/* HW_PROFILE_INFOA: one undockable configuration, "Original Configuration"
 * (the Windows 98 default profile name), a fixed CiukiOS profile GUID. */
int W32API GetCurrentHwProfileA(void *info) {
  static const char guid[] = "{6B2E6E3C-0A6F-4B4E-9C1D-43494B494F53}";
  static const char name[] = "Original Configuration";
  uint8_t *p = info;
  if (!p)
    return fail(87);
  w32_fill(p, 0, 124);
  w32_put32(p, 4 | 2);
  w32_copy(p + 4, guid, sizeof(guid));
  w32_copy(p + 43, name, sizeof(name));
  return 1;
}
/* RtlGenRandom (SystemFunction036), fx-gap61 w32r4 (lead decision): the
 * bytes come from the kernel's strong entropy service, CIUKI_SYS_GETENTROPY
 * (91; ebx buffer, ecx at most 256 bytes, edx 0; negative errno, -EAGAIN while
 * the pool is not seeded), the source the CryptoAPI provider already uses
 * (third_party/wine/patches/0043, fill_random_buffer). Ported from Wine 10.0
 * dlls/advapi32/crypt.c SystemFunction036: the request is served in chunks of
 * the service's maximum and a failure returns FALSE with NTE_FAIL. Unlike
 * Wine, no bytes are buffered in the process: every chunk is written by the
 * kernel straight into the caller's buffer, so nothing is reused or left in
 * process memory. A pool still seeding at boot (-EAGAIN) is retried for at
 * most two seconds (the logon that starts Win32 programs already waits for
 * the seed, so a program normally never sees it). Before, a SplitMix64
 * generator over a TSC seed answered: predictable, not cryptographic. */
#ifdef W32_HOST_MODEL
int32_t w32r_entropy(void *, uint32_t); /* the host fixture's model of call 91 */
#else
extern uint32_t w32r_gate(uint32_t, uint32_t, uint32_t, uint32_t);
static int32_t w32r_entropy(void *p, uint32_t n) {
  return (int32_t)w32r_gate(CIUKI_SYS_GETENTROPY, (uint32_t)(uintptr_t)p, n, 0);
}
#endif
uint8_t W32API SystemFunction036(void *buffer, uint32_t length) {
  uint8_t *p = buffer;
  if (!length)
    return 1;
  if (!p) {
    w32r_last_error(0x80090020u); /* NTE_FAIL */
    return 0;
  }
  unsigned waited = 0;
  while (length) {
    uint32_t chunk = length > 256 ? 256 : length;
    int32_t e = w32r_entropy(p, chunk);
    if (e == -11 /* EAGAIN */ && waited < 2000) {
      w32r_pause();
      waited++;
      continue;
    }
    if (e) {
      w32r_last_error(0x80090020u); /* NTE_FAIL, as Wine */
      return 0;
    }
    p += chunk;
    length -= chunk;
  }
  return 1;
}
#define W21(name, convention)                                                  \
  static volatile uint32_t once;                                               \
  return w32_shim_stub(&once, "advapi32.dll", name, convention)
/* fx-safedisc round 4 (path B): in a process whose shim set has secdrv@1
 * (a SafeDisc 2 title answered as Windows XP), the Service Control Manager
 * answers for one service, Secdrv, as Windows XP with Macrovision's driver
 * preinstalled and started (Microsoft Security Bulletin MS07-067: the
 * driver ships with Windows XP; service name Secdrv): a kernel driver
 * (SERVICE_KERNEL_DRIVER 1), demand start, SERVICE_RUNNING. drvmgt.dll's
 * Setup makes sure the service runs (SafeDiscShim, Wine bug 30155). Nothing
 * is installed, started, stopped or deleted: StartService answers
 * ERROR_SERVICE_ALREADY_RUNNING, CreateService of Secdrv
 * ERROR_SERVICE_EXISTS, any other service ERROR_SERVICE_DOES_NOT_EXIST.
 * Round 5 (lead decision 2026-12-09): a stop and DeleteService succeed
 * without doing anything, as Windows XP answers the title's own drvmgt.dll
 * (its administrator removes the service it set up). The stop is answered
 * with SERVICE_STOPPED, and this process's later status queries report
 * SERVICE_STOPPED until a StartService, which then succeeds (the driver
 * "starts" again), so a caller that waits for the stop to complete sees
 * it; a second stop or an interrogation of the stopped service answers
 * ERROR_SERVICE_NOT_ACTIVE, as XP does. Nothing outside the process
 * changes. The device itself is
 * KERNEL32's (ntdevice.c). Every other process keeps the Windows 98
 * answers below (ERROR_CALL_NOT_IMPLEMENTED; no SCM on Windows 9x). */
#define SCM_MANAGER ((void *)(uintptr_t)0x5C4D0001u)
#define SCM_SECDRV ((void *)(uintptr_t)0x5C4D0002u)
#define SCM_ERROR_ACCESS_DENIED 5u
#define SCM_ERROR_INVALID_HANDLE 6u
#define SCM_ERROR_INVALID_PARAMETER 87u
#define SCM_ERROR_INSUFFICIENT_BUFFER 122u
#define SCM_ERROR_INVALID_LEVEL 124u
#define SCM_ERROR_INVALID_SERVICE_CONTROL 1052u
#define SCM_ERROR_SERVICE_ALREADY_RUNNING 1056u
#define SCM_ERROR_SERVICE_DOES_NOT_EXIST 1060u
#define SCM_ERROR_SERVICE_EXISTS 1073u
#define SCM_ERROR_SERVICE_NOT_ACTIVE 1062u
/* Round 5: this process's view of the Secdrv service after a stop. */
static volatile int scm_secdrv_stopped;
static int scm_secdrv(void) {
  const struct ciuki_w32_compat *s = w32_shim_current();
  return s && (s->mask & W32_SHIM_BIT(W32_SH_SECDRV)) != 0;
}
static int scm_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
/* Whether a name (ANSI, or UTF-16 when wide) is "Secdrv", any case. */
static int scm_is_secdrv(const void *name, int wide) {
  static const char want[] = "secdrv";
  if (!name) return 0;
  for (unsigned i = 0; i < sizeof(want); i++) {
    unsigned c = wide ? ((const WCHAR *)name)[i] : ((const unsigned char *)name)[i];
    if (c > 127 || scm_lower((int)c) != want[i]) return 0;
  }
  return 1;
}
static void *scm_fail(uint32_t e) {
  w32r_last_error(e);
  return 0;
}
/* SERVICE_STATUS: type, state, controls accepted, Win32 and service exit
 * codes, check point, wait hint (SERVICE_STATUS_PROCESS adds the process
 * id, 0 for a driver, and the flags). */
static void scm_status(uint32_t *s, unsigned words) {
  const uint32_t running[9] = {1, 4, 1, 0, 0, 0, 0, 0, 0}, stopped[9] = {1, 1, 0, 0, 0, 0, 0, 0, 0};
  const uint32_t *now = scm_secdrv_stopped ? stopped : running;
  for (unsigned i = 0; i < words; i++) s[i] = now[i];
}
/* StartService: already running, or (round 5) running again after this
 * process's stop. */
static int scm_start(void *service) {
  if (service != SCM_SECDRV) return fail(SCM_ERROR_INVALID_HANDLE);
  if (!scm_secdrv_stopped) return fail(SCM_ERROR_SERVICE_ALREADY_RUNNING);
  scm_secdrv_stopped = 0;
  w32r_last_error(0);
  return 1;
}
static void *scm_open_manager(void) {
  w32r_last_error(0);
  return SCM_MANAGER;
}
static void *scm_open_service(void *manager, const void *name, int wide) {
  if (manager != SCM_MANAGER) return scm_fail(SCM_ERROR_INVALID_HANDLE);
  if (!name) return scm_fail(SCM_ERROR_INVALID_PARAMETER);
  if (!scm_is_secdrv(name, wide)) return scm_fail(SCM_ERROR_SERVICE_DOES_NOT_EXIST);
  w32r_last_error(0);
  return SCM_SECDRV;
}
void *W32API OpenSCManagerW(const WCHAR *machine, const WCHAR *database, uint32_t access) {
  (void)machine;
  (void)database;
  (void)access;
  if (scm_secdrv()) return scm_open_manager();
  static volatile uint32_t once;
  return (void *)(uintptr_t)w32_shim_stub(&once, "advapi32.dll", "OpenSCManagerW", 0);
}
void *W32API OpenSCManagerA(const char *machine, const char *database, uint32_t access) {
  (void)machine;
  (void)database;
  (void)access;
  if (scm_secdrv()) return scm_open_manager();
  static volatile uint32_t once;
  return (void *)(uintptr_t)w32_shim_stub(&once, "advapi32.dll", "OpenSCManagerA", 0);
}
void *W32API OpenServiceW(void *manager, const WCHAR *name, uint32_t access) {
  (void)access;
  if (scm_secdrv()) return scm_open_service(manager, name, 1);
  static volatile uint32_t once;
  return (void *)(uintptr_t)w32_shim_stub(&once, "advapi32.dll", "OpenServiceW", 0);
}
void *W32API OpenServiceA(void *manager, const char *name, uint32_t access) {
  (void)access;
  if (scm_secdrv()) return scm_open_service(manager, name, 0);
  static volatile uint32_t once;
  return (void *)(uintptr_t)w32_shim_stub(&once, "advapi32.dll", "OpenServiceA", 0);
}
int W32API ControlService(void *service, uint32_t control, void *status) {
  if (scm_secdrv()) {
    if (service != SCM_SECDRV) return fail(SCM_ERROR_INVALID_HANDLE);
    if (control != 1 && control != 4) return fail(SCM_ERROR_INVALID_SERVICE_CONTROL);   /* STOP and INTERROGATE */
    if (!status) return fail(SCM_ERROR_INVALID_PARAMETER);
    if (scm_secdrv_stopped) return fail(SCM_ERROR_SERVICE_NOT_ACTIVE);
    if (control == 1) scm_secdrv_stopped = 1;   /* round 5: answered as done; nothing is unloaded */
    scm_status(status, 7);
    w32r_last_error(0);
    return 1;
  }
  (void)control;
  (void)status;
  W21("ControlService", 0);
}
int W32API DeleteService(void *service) {
  if (scm_secdrv()) {   /* round 5: answered as done; nothing is deleted */
    if (service != SCM_SECDRV) return fail(SCM_ERROR_INVALID_HANDLE);
    w32r_last_error(0);
    return 1;
  }
  W21("DeleteService", 0);
}
int W32API CloseServiceHandle(void *handle) {
  if (scm_secdrv()) {
    if (handle != SCM_MANAGER && handle != SCM_SECDRV) return fail(SCM_ERROR_INVALID_HANDLE);
    w32r_last_error(0);
    return 1;
  }
  W21("CloseServiceHandle", 0);
}
/* A kernel or file-system driver service is the documented driver refusal
 * (ERROR_ACCESS_DENIED), as for CreateServiceA. */
void *W32API CreateServiceW(void *manager, const WCHAR *name, const WCHAR *display,
                            uint32_t access, uint32_t type, uint32_t start, uint32_t error,
                            const WCHAR *binary, const WCHAR *group, uint32_t *tag,
                            const WCHAR *dependencies, const WCHAR *user, const WCHAR *password) {
  (void)display;
  (void)access;
  (void)start;
  (void)error;
  (void)binary;
  (void)group;
  (void)tag;
  (void)dependencies;
  (void)user;
  (void)password;
  /* fx-safedisc round 4: the preinstalled Secdrv exists already. */
  if (scm_secdrv() && manager == SCM_MANAGER && scm_is_secdrv(name, 1)) return scm_fail(SCM_ERROR_SERVICE_EXISTS);
  static volatile uint32_t once;
  if (type & 3) {
    w32_report_refusal(2, "advapi32.dll", 5);
    return (void *)(uintptr_t)w32_shim_stub(&once, "advapi32.dll", "CreateServiceW", 5);
  }
  return (void *)(uintptr_t)w32_shim_stub(&once, "advapi32.dll", "CreateServiceW", 0);
}
/* The Windows 98 export (q3exec, below), with the same driver refusal. */
void *W32API CreateServiceA(void *manager, const char *name, const char *display,
                            uint32_t access, uint32_t type, uint32_t start, uint32_t error,
                            const char *binary, const char *group, uint32_t *tag,
                            const char *dependencies, const char *user, const char *password) {
  (void)display;
  (void)access;
  (void)start;
  (void)error;
  (void)binary;
  (void)group;
  (void)tag;
  (void)dependencies;
  (void)user;
  (void)password;
  if (scm_secdrv() && manager == SCM_MANAGER && scm_is_secdrv(name, 0)) return scm_fail(SCM_ERROR_SERVICE_EXISTS);
  static volatile uint32_t once;
  if (type & 3) {
    w32_report_refusal(2, "advapi32.dll", 5);
    return (void *)(uintptr_t)w32_shim_stub(&once, "advapi32.dll", "CreateServiceA", 5);
  }
  return (void *)(uintptr_t)w32_shim_stub(&once, "advapi32.dll", "CreateServiceA", 0);
}
int W32API ChangeServiceConfigW(void *service, uint32_t type, uint32_t start, uint32_t error,
                                const WCHAR *binary, const WCHAR *group, uint32_t *tag,
                                const WCHAR *dependencies, const WCHAR *user,
                                const WCHAR *password, const WCHAR *display) {
  (void)service;
  (void)type;
  (void)start;
  (void)error;
  (void)binary;
  (void)group;
  (void)tag;
  (void)dependencies;
  (void)user;
  (void)password;
  (void)display;
  W21("ChangeServiceConfigW", 0);
}
int W32API ChangeServiceConfig2W(void *service, uint32_t level, void *info) {
  (void)service;
  (void)level;
  (void)info;
  W21("ChangeServiceConfig2W", 0);
}
int W32API QueryServiceConfigW(void *service, void *config, uint32_t bytes, uint32_t *needed) {
  (void)service;
  (void)config;
  (void)bytes;
  (void)needed;
  W21("QueryServiceConfigW", 0);
}
int W32API QueryServiceStatusEx(void *service, uint32_t level, void *status, uint32_t bytes,
                                uint32_t *needed) {
  if (scm_secdrv()) {   /* SC_STATUS_PROCESS_INFO: SERVICE_STATUS_PROCESS, 36 bytes */
    if (service != SCM_SECDRV) return fail(SCM_ERROR_INVALID_HANDLE);
    if (level) return fail(SCM_ERROR_INVALID_LEVEL);
    if (needed) *needed = 36;
    if (bytes < 36) return fail(SCM_ERROR_INSUFFICIENT_BUFFER);
    if (!status) return fail(SCM_ERROR_INVALID_PARAMETER);
    scm_status(status, 9);
    return 1;
  }
  (void)level;
  (void)status;
  (void)bytes;
  (void)needed;
  W21("QueryServiceStatusEx", 0);
}
int W32API StartServiceW(void *service, uint32_t count, const WCHAR **arguments) {
  (void)count;
  (void)arguments;
  if (scm_secdrv()) return scm_start(service);
  W21("StartServiceW", 0);
}
/* q3exec: Windows 98's ADVAPI32 exports the service-control ANSI entry
 * points as failures with ERROR_CALL_NOT_IMPLEMENTED (no service manager on
 * 9x). The MindVision VISE 3.x engine of the Quake III Arena demo installer
 * (vise32ex.dll) imports both statically next to the census entries
 * (OpenSCManagerA, CreateServiceA, ControlService...); without the exports
 * its LoadLibrary fails with ERROR_PROC_NOT_FOUND (127) before any code runs. */
int W32API QueryServiceStatus(void *service, void *status) {
  if (scm_secdrv()) {
    if (service != SCM_SECDRV) return fail(SCM_ERROR_INVALID_HANDLE);
    if (!status) return fail(SCM_ERROR_INVALID_PARAMETER);
    scm_status(status, 7);
    return 1;
  }
  W21("QueryServiceStatus", 0);
}
int W32API StartServiceA(void *service, uint32_t count, const char **arguments) {
  (void)count;
  (void)arguments;
  if (scm_secdrv()) return scm_start(service);
  W21("StartServiceA", 0);
}
/* fx-inst-msi: ConvertSidToStringSidA/W are implemented in sidstring.c
 * (the sec-user-05 SIDs have a string form; Wine 10.0 MSI keys on it). */
int W32API CreateProcessAsUserW(void *token, const WCHAR *application, WCHAR *command,
                                void *process, void *thread, int inherit, uint32_t flags,
                                void *environment, const WCHAR *directory, void *startup,
                                void *information) {
  (void)token;
  (void)application;
  (void)command;
  (void)process;
  (void)thread;
  (void)inherit;
  (void)flags;
  (void)environment;
  (void)directory;
  (void)startup;
  (void)information;
  W21("CreateProcessAsUserW", 0);
}
int W32API GetFileSecurityW(const WCHAR *file, uint32_t information, void *sd, uint32_t bytes,
                            uint32_t *needed) {
  (void)file;
  (void)information;
  (void)sd;
  (void)bytes;
  (void)needed;
  W21("GetFileSecurityW", 0);
}
/* f5-20B (amendment 1, item 2): the ANSI form fails like the Unicode one;
 * Windows 98 keeps no file security on FAT. */
int W32API GetFileSecurityA(const char *file, uint32_t information, void *sd, uint32_t bytes,
                            uint32_t *needed) {
  (void)file;
  (void)information;
  (void)sd;
  (void)bytes;
  (void)needed;
  W21("GetFileSecurityA", 0);
}
int W32API SetFileSecurityW(const WCHAR *file, uint32_t information, void *sd) {
  (void)file;
  (void)information;
  (void)sd;
  W21("SetFileSecurityW", 0);
}
/* NSIS 2.51 eagerly imports A even on its 9x path. Supply the same typed
 * refusal as W; accepting an ACL on FAT would report unenforced security. */
int W32API SetFileSecurityA(const char *file, uint32_t information, void *sd) {
  (void)file;
  (void)information;
  (void)sd;
  W21("SetFileSecurityA", 0);
}
/* sec-user-05: LookupPrivilegeValueA/W resolve the frozen local privilege
 * view in identity.c. */
/* MSI advertised shortcuts: W32_REFUSE_MSI, the UINT error result. */
uint32_t W32API CommandLineFromMsiDescriptor(const WCHAR *descriptor, WCHAR *command,
                                             uint32_t *length) {
  (void)descriptor;
  (void)command;
  (void)length;
  W21("CommandLineFromMsiDescriptor", 3);
}
