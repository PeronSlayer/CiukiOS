/* fx-gap61 g61w32r3 (W32-2), test-only: registers the other cryptographic provider names that the
 * reused Wine 10.0 RSAENH.DLL registers itself (dlls/rsaenh/rsaenh.rgs: the Strong, the RSA SChannel
 * and the two RSA and AES providers, Provider Types 012 and 024). The image registers only the two
 * Windows 98 providers (Base and Enhanced, Type 001); this program lets Wine's own rsaenh and advapi32
 * conformance units run their provider-specific checks against the same DLL on the H1 adapter, where
 * a failure then is the module's and not the missing registration. Nothing here is part of an image.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdint.h>
#define WINAPI __attribute__((stdcall))
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef void *HKEY;
extern LONG WINAPI RegCreateKeyExA(HKEY, const char *, DWORD, char *, DWORD, DWORD, void *, HKEY *, DWORD *);
extern LONG WINAPI RegSetValueExA(HKEY, const char *, DWORD, DWORD, const void *, DWORD);
extern LONG WINAPI RegCloseKey(HKEY);
extern void WINAPI ExitProcess(DWORD) __attribute__((noreturn));
#define HKLM ((HKEY)(uintptr_t)0x80000002u)
#define BASE "Software\\Microsoft\\Cryptography\\Defaults\\"
static unsigned length(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static LONG put(const char *path, const char *name, DWORD type, const void *data, DWORD bytes) {
    HKEY key;
    LONG e = RegCreateKeyExA(HKLM, path, 0, 0, 0, 0xf003f /* KEY_ALL_ACCESS */, 0, &key, 0);
    if (e) return e;
    e = RegSetValueExA(key, name, 0, type, data, bytes);
    RegCloseKey(key);
    return e;
}
static LONG text(const char *path, const char *name, const char *value) {
    return put(path, name, 1, value, length(value) + 1);
}
void WINAPI entry(void) {
    static const struct { const char *path; DWORD type; } providers[] = {
        {BASE "Provider\\Microsoft Strong Cryptographic Provider", 1},
        {BASE "Provider\\Microsoft RSA SChannel Cryptographic Provider", 12},
        {BASE "Provider\\Microsoft Enhanced RSA and AES Cryptographic Provider", 24},
        {BASE "Provider\\Microsoft Enhanced RSA and AES Cryptographic Provider (Prototype)", 24}};
    static const uint8_t signature[4] = {0xde, 0xad, 0xbe, 0xef};
    DWORD errors = 0;
    for (unsigned i = 0; i < sizeof(providers) / sizeof(*providers); i++) {
        errors += text(providers[i].path, "Image Path", "rsaenh.dll") != 0;
        errors += put(providers[i].path, "Signature", 3, signature, sizeof(signature)) != 0;
        errors += put(providers[i].path, "Type", 4, &providers[i].type, sizeof(DWORD)) != 0;
    }
    errors += text(BASE "Provider Types\\Type 012", "Name", "Microsoft RSA SChannel Cryptographic Provider") != 0;
    errors += text(BASE "Provider Types\\Type 012", "TypeName", "RSA SChannel") != 0;
    errors += text(BASE "Provider Types\\Type 024", "Name", "Microsoft Enhanced RSA and AES Cryptographic Provider") != 0;
    errors += text(BASE "Provider Types\\Type 024", "TypeName", "RSA Full and AES") != 0;
    ExitProcess(errors);
}
