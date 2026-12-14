/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21: the order in which the print worker tries its network providers (Windows 98's Multiple Provider Router).
 *
 * Sources. Microsoft Q155857 ("Windows 95 Multiple Provider Router and Network Call Order"): the router passes a call to each installed provider one at a time in
 * a defined order, providers with lower values first, and stops at the first that resolves it; the order is kept per provider under
 * HKLM\System\CurrentControlSet\Services\<provider> (CallOrder; the article's defaults are NetWare 0x20 before Microsoft 0x40) and the only way to change it is
 * the registry. The provider service keys of Windows 98 are MSNP32 (Microsoft Network) and NWNP32 (NetWare), Windows 98 Resource Kit appendix D
 * (Msbatch.inf entries "Services\MSNP32\NetworkProvider", "Services\NWNP32\NetworkProvider"). Microsoft's Authentication Registry Keys documents
 * HKLM\System\CurrentControlSet\Control\NetworkProvider\Order\ProviderOrder as a comma-separated REG_SZ list called in the order given (NT family; Wine's mpr
 * reads the same value). The lead's decision for this lane (2026-11-28) is the Control\NetworkProvider\Order key with Microsoft Network first by default.
 *
 * Resolution (cp_provider_order_resolve): a ProviderOrder list names the providers in order (MSNP32 and LanmanWorkstation are the Microsoft Network, NWNP32 and
 * NWCWorkstation the NetWare client; other names are other providers and are skipped; the first known name decides, and a list that names none is absent);
 * without it, the two CallOrder values decide when both exist (the lower first; equal: Microsoft Network); without either the default is Microsoft Network first.
 * The registry reader that produces these inputs for the print worker is cp_provider_order_read (the registry broker's read protocol). */
#ifndef CIUKI_LIBPRINT_NETPRINT_ORDER_H
#define CIUKI_LIBPRINT_NETPRINT_ORDER_H
#include <stddef.h>
#include <stdint.h>

enum cp_provider { CP_PROVIDER_SMB = 0, CP_PROVIDER_NETWARE = 1 };
#define CP_ORDER_PATH "System\\CurrentControlSet\\Control\\NetworkProvider\\Order"
#define CP_ORDER_VALUE "ProviderOrder"
#define CP_ORDER_MSNP32 "System\\CurrentControlSet\\Services\\MSNP32\\NetworkProvider"
#define CP_ORDER_NWNP32 "System\\CurrentControlSet\\Services\\NWNP32\\NetworkProvider"
#define CP_ORDER_CALL_VALUE "CallOrder"
/* `provider_order`: the ProviderOrder text or NULL; `ms_call`/`nw_call`: the CallOrder values or NULL when absent. */
enum cp_provider cp_provider_order_resolve(const char *provider_order, const uint32_t *ms_call, const uint32_t *nw_call);
/* The registry read behind it: 0 and the first provider (an absent or unreadable key is the default: Microsoft Network first, with *source 0), or -errno of a
 * transport that failed outright. *source: 0 default, 1 ProviderOrder, 2 CallOrder. Native builds read through the registry broker (W32R_OPEN/W32R_QUERY);
 * host builds call the reader installed with cp_provider_order_reader. */
struct cp_order_reader {
    void *ctx;
    /* A REG_SZ (kind 1), a 4-byte number (kind 2: REG_DWORD, or a 4-byte REG_BINARY as Windows 9x's RegEntry::GetNumber accepts) or a REG_BINARY of exactly cap bytes (kind 3, fx-pointprint
     * c31: NWREDIR.VXD's one-byte FirstNetworkDrive) value of HKLM: 0 (value in out, at most cap bytes with a NUL for text, 4 bytes for a number, cap bytes for binary), -ENOENT, or -errno. */
    int (*read)(void *ctx, const char *key, const char *value, int kind, void *out, size_t cap);
};
int cp_provider_order_read(const struct cp_order_reader *, enum cp_provider *first, int *source);
const struct cp_order_reader *cp_provider_order_native(void);
#if defined(__i386__) || defined(CP_ORDER_W32R)
struct reg_remote;
struct cp_order_reader cp_provider_order_over(struct reg_remote *link);
#endif
#endif
