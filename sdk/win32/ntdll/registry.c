/* NT registry entry points over the w32srv registry protocol (f5-07A).
 * Key handles are the service's key identifiers, so ADVAPI32 accepts them as
 * HKEYs and the reverse. NtClose cannot tell a registry identifier from a
 * kernel handle by value, so keys opened here are remembered until closed;
 * ADVAPI32's RegCloseKey reports its closes through w32_registry_forget.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include <w32/ldr.h>
#include "xp_calls.h"
#include <w32/server.h>
#define STATUS_OBJECT_NAME_INVALID ((NTSTATUS)0xc0000033)
#define STATUS_OBJECT_PATH_SYNTAX_BAD ((NTSTATUS)0xc000003b)
#define STATUS_ACCESS_VIOLATION ((NTSTATUS)0xc0000005)
NTSTATUS w32_status_from_error(ULONG);
struct w32_object_attributes {
    ULONG Length;
    void *RootDirectory;
    const UNICODE_STRING *ObjectName;
    ULONG Attributes;
    void *SecurityDescriptor, *SecurityQualityOfService;
};
#define TRACKED 256u
static volatile ULONG tracked_lock;
static ULONG tracked[TRACKED];
static void lock(void) {
    while (__atomic_exchange_n(&tracked_lock, 1, __ATOMIC_ACQUIRE))
        if (w32_exit_takeover()) /* fx-exitproc: holder terminated */
            break;
}
static void unlock(void) {
    __atomic_store_n(&tracked_lock, 0, __ATOMIC_RELEASE);
}
static void remember(ULONG key) {
    lock();
    for (ULONG i = 0; i < TRACKED; i++)
        if (!tracked[i]) {
            tracked[i] = key;
            break;
        }
    unlock();
}
static int forget(ULONG key) {
    int found = 0;
    lock();
    for (ULONG i = 0; i < TRACKED && !found; i++)
        if (key && tracked[i] == key) {
            tracked[i] = 0;
            found = 1;
        }
    unlock();
    return found;
}
void w32_registry_forget(ULONG key) {
    forget(key);
}
/* Win9x registries carry no security: generic and MAXIMUM_ALLOWED rights
 * become the corresponding KEY_* rights and the WOW64 view bits, meaningless
 * on 32-bit Windows, are dropped before the service validates the mask. */
ULONG w32_registry_access(ULONG a) {
    static const ULONG map[5][2] = {{0x02000000u, 0xf003fu}, {0x80000000u, 0x20019u},
                                    {0x40000000u, 0x20006u}, {0x20000000u, 0x20019u},
                                    {0x10000000u, 0xf003fu}};
    for (unsigned i = 0; i < 5; i++)
        if (a & map[i][0])
            a = (a & ~map[i][0]) | map[i][1];
    return a & ~0x300u;
}
static int prefix(const WCHAR *s, ULONG n, const char *p, ULONG *used) {
    ULONG i = 0;
    for (; p[i]; i++) {
        if (i >= n)
            return 0;
        WCHAR c = s[i], d = (uint8_t)p[i];
        if (c >= 'a' && c <= 'z')
            c -= 32;
        if (d >= 'a' && d <= 'z')
            d -= 32;
        if (c != d)
            return 0;
    }
    if (i < n && s[i] != '\\')
        return 0;
    *used = i;
    return 1;
}
static NTSTATUS request(ULONG op, ULONG root, const WCHAR *name, ULONG chars, ULONG access,
                        struct w32r_reply *reply) {
    void *heap = NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap;
    ULONG size = sizeof(struct w32r_request) + W32R_PATH + 1;
    uint8_t *in = heap ? RtlAllocateHeap(heap, 0, size) : 0;
    if (!in)
        return STATUS_NO_MEMORY;
    char *path = (char *)in + sizeof(struct w32r_request);
    if (!w32_utf16_path(name, chars, path, W32R_PATH)) {
        RtlFreeHeap(heap, 0, in);
        return STATUS_OBJECT_NAME_INVALID;
    }
    struct w32r_request r = {.version = W32R_VERSION, .op = op, .key = root, .access = access,
                             .path_bytes = w32_strlen(path) + 1, .name_bytes = 1};
    w32_copy(in, &r, sizeof(r));
    path[r.path_bytes] = 0;
    ULONG used = 0;
    ULONG e = w32_server_exchange(in, sizeof(r) + r.path_bytes + 1, reply, sizeof(*reply), &used);
    RtlFreeHeap(heap, 0, in);
    if (!e && (used != sizeof(*reply) || reply->version != W32R_VERSION || reply->name_bytes ||
               reply->data_bytes))
        e = 13;
    if (!e)
        e = reply->error;
    return w32_status_from_error(e);
}
static void close_key(ULONG key);
static NTSTATUS open_captured(void **out, ULONG access, ULONG root, const WCHAR *name, ULONG chars,
                              ULONG op, ULONG *disposition) {
    ULONG used = 0;
    if (!root) {
        if (prefix(name, chars, "\\Registry\\Machine", &used))
            root = W32R_HKLM;
        else if (prefix(name, chars, "\\Registry\\User", &used))
            root = W32R_HKU;
        else
            return (NTSTATUS)0xc0000034;
    } else if (chars && name[0] == '\\')
        return STATUS_OBJECT_PATH_SYNTAX_BAD;
    while (used < chars && name[used] == '\\')
        used++;
    struct w32r_reply reply = {0};
    /* sec-user-05 (Windows XP): MAXIMUM_ALLOWED is the largest mask the
     * service's sec-k06 policy admits: the full mask, else KEY_READ, with
     * any explicitly named rights kept (as advapi32's open_key); a refused
     * create opens an existing key for reading, an absent one stays denied. */
    int maximum = !!(access & 0x02000000u), opened = 0;
    ULONG mask = w32_registry_access(access & ~0x02000000u);
    NTSTATUS status = request(op, root, name + used, chars - used, maximum ? mask | 0xf003fu : mask, &reply);
    if (status == (NTSTATUS)0xc0000022 && maximum && (mask | 0x20019u) != (mask | 0xf003fu)) {
        status = request(W32R_OPEN, root, name + used, chars - used, mask | 0x20019u, &reply);
        if (op == W32R_CREATE && status == (NTSTATUS)0xc0000034)
            status = (NTSTATUS)0xc0000022;
        opened = op == W32R_CREATE;
    }
    if (status)
        return status;
    void *handle = (void *)(uintptr_t)reply.key;
    ULONG result = opened ? 2 : reply.disposition;
    if (disposition) status = w32_nt_copy(disposition, &result, sizeof(result));
    if (!status) status = w32_nt_copy(out, &handle, sizeof(handle));
    if (!(reply.key & 0x80000000u) || (reply.key & 0xf0000000u)==0xa0000000u) {
        if (status) close_key(reply.key);
        else remember(reply.key);
    }
    return status;
}
static NTSTATUS open_key(void **out, ULONG access, const struct w32_object_attributes *attr,
                         ULONG op, ULONG *disposition) {
    if (!out || !attr) return STATUS_ACCESS_VIOLATION;
    NTSTATUS status = w32_nt_probe_write(out, sizeof(*out));
    if (!status && disposition) status = w32_nt_probe_write(disposition, sizeof(*disposition));
    struct w32_object_attributes attributes;
    UNICODE_STRING s;
    if (!status) status = w32_nt_copy(&attributes, attr, sizeof(attributes));
    if (status) return status;
    if (!attributes.ObjectName) return STATUS_ACCESS_VIOLATION;
    status = w32_nt_copy(&s, attributes.ObjectName, sizeof(s));
    if (status) return status;
    if (s.Length & 1 || (s.Length && !s.Buffer)) return STATUS_OBJECT_NAME_INVALID;

    /* Capture the counted name once, including for a MAXIMUM_ALLOWED retry.
     * The caller may alias the output with an input. */
    void *heap = NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap;
    WCHAR empty = 0, *name = &empty;
    if (s.Length) {
        if (!heap || !(name = RtlAllocateHeap(heap, 0, s.Length))) return STATUS_NO_MEMORY;
        status = w32_nt_copy(name, s.Buffer, s.Length);
    }
    void *null_handle = 0;
    if (!status) status = w32_nt_copy(out, &null_handle, sizeof(null_handle));
    if (!status) status = open_captured(out, access, (ULONG)(uintptr_t)attributes.RootDirectory,
                                        name, s.Length / 2, op, disposition);
    if (s.Length) RtlFreeHeap(heap, 0, name);
    return status;
}
NTSTATUS W32API NT_SERVICE(NtOpenKey)(void **key, ULONG access, const struct w32_object_attributes *attr) {
    return open_key(key, access, attr, W32R_OPEN, 0);
}
/* REG_OPTION_VOLATILE is accepted as a persistent key, as Windows 9x does;
 * link and backup options have no Win9x meaning. Class and title index are
 * not stored (classes are returned empty by the service). */
NTSTATUS W32API NT_SERVICE(NtCreateKey)(void **key, ULONG access, const struct w32_object_attributes *attr,
                            ULONG title, const UNICODE_STRING *cls, ULONG options,
                            ULONG *disposition) {
    (void)title;
    (void)cls;
    if (options & ~1u)
        return STATUS_INVALID_PARAMETER;
    return open_key(key, access, attr, W32R_CREATE, disposition);
}
/* Deletion by handle: the f5-07A service deletes only a named subkey of an
 * open key and answers ERROR_ACCESS_DENIED for an empty name, which is
 * returned here unchanged until the service accepts the empty name. */
NTSTATUS W32API NT_SERVICE(NtDeleteKey)(void *key) {
    ULONG k = (ULONG)(uintptr_t)key;
    if (!k)
        return (NTSTATUS)0xc0000008;
    struct w32r_reply reply = {0};
    return request(W32R_DELETE_KEY, k, 0, 0, 0, &reply);
}
static void close_key(ULONG key) {
    struct {
        struct w32r_request r;
        char empty[2];
    } a = {.r = {.version = W32R_VERSION, .op = W32R_CLOSE, .key = key, .path_bytes = 1,
                 .name_bytes = 1}};
    struct w32r_reply reply;
    ULONG used = 0;
    w32_server_exchange(&a, sizeof(a.r) + 2, &reply, sizeof(reply), &used);
}
int w32_nt_key_close(void *handle) {
    ULONG key = (ULONG)(uintptr_t)handle;
    if (!forget(key))
        return 0;
    close_key(key);
    return 1;
}
