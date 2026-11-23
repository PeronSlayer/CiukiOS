/* SPDX-License-Identifier: LGPL-2.1-or-later
 * H1-only transport of the adapter's PE ntdll (never part of an image): it
 * replaces services/ciuki_stub.c and ntdll/server.c. CIUKI_SYS_W32 records
 * and w32srv exchanges go to the adapter host through two function pointers
 * the host stores in its gate page (0x7ffe0200) before any PE code runs;
 * without them a record fails with ENOSYS and an exchange with 1062. */
#include <w32/ntdll.h>
#define H1_HOOKS ((void *volatile *)(uintptr_t)0x7ffe0200u)
int32_t w32_ciuki_call(void *record, uint32_t size) {
    int32_t (*hook)(void *, uint32_t) = (int32_t (*)(void *, uint32_t))H1_HOOKS[0];
    return hook ? hook(record, size) : -38;
}
uint32_t w32_server_exchange(const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used) {
    uint32_t (*hook)(const void *, uint32_t, void *, uint32_t, uint32_t *) =
        (uint32_t (*)(const void *, uint32_t, void *, uint32_t, uint32_t *))H1_HOOKS[1];
    if (used)
        *used = 0;
    return hook ? hook(in, n, out, cap, used) : 1062;
}
/* fx-q3resp: ntdll's modal exchange (server.c) pumps the caller's messages
 * while a reply is pending. H1's hook answers synchronously, so there is
 * nothing to pump. */
uint32_t w32_server_exchange_modal(const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used,
                                   int (*pump)(void *), void *context) {
    (void)pump; (void)context;
    return w32_server_exchange(in, n, out, cap, used);
}
/* fx-xf5 round 3: ntdll's hive exchange (server.c): RegLoadKey's request
 * with the open hive file and its log (Win32 handles), through the third
 * gate-page hook (upper_h1.c h1_hive); without it 1062. */
uint32_t w32_registry_hive_exchange(const uint32_t files[2], const void *in, uint32_t n, void *out, uint32_t cap,
                                    uint32_t *used) {
    uint32_t (*hook)(const uint32_t *, const void *, uint32_t, void *, uint32_t, uint32_t *) =
        (uint32_t (*)(const uint32_t *, const void *, uint32_t, void *, uint32_t, uint32_t *))H1_HOOKS[2];
    if (used)
        *used = 0;
    return hook ? hook(files, in, n, out, cap, used) : 1062;
}
/* sec-user-05: ntdll's RB_MACHINE_ID export (server.c). H1 has no REGISTRY
 * broker, so the per-install machine SID is unavailable, as without the
 * service on a real system: ERROR_SERVICE_NOT_ACTIVE, never a made-up SID. */
uint32_t w32_registry_machine(uint32_t out[8]) {
    (void)out;
    return 1062;
}
/* H1 replies synchronously, with no pending channel transaction to abandon.
 * Keep the production exit path's loader-lock acquisition before peer exit. */
int w32_server_exit_lock(void) {
    RTL_CRITICAL_SECTION *lock = NtCurrentTeb()->ProcessEnvironmentBlock->FastPebLock;
    if (!lock)
        return 0;
    RtlEnterCriticalSection(lock);
    return 1;
}
void w32_server_exit_abandon(void) {}
