/* fx-hlfps: the ".csym" function table of CiukiOS's own Win32 modules
 * (scripts/win32/symtab.py appends it after the link, from lld-link's map).
 * The lease profiler's 10-second hot list (core/lease_perf.inc, "[prof-hot]")
 * names a sampled address as function+offset with it. CiukiOS builds the
 * table into its own modules; a program's module or a reused Wine DLL has
 * none and is named by module and RVA (a module that carried a valid table
 * would be read the same bounded way, diagnostics.c w32_profile_symbol).
 *
 * Layout, little endian: a 16-byte header (magic "CSYM", version 1, count,
 * offset of the names from the section), COUNT entries {rva, offset of the
 * name from the names} in ascending RVA, then NUL-terminated names. The
 * reader takes nothing on trust: the header against the section's size, each
 * entry and name inside it, at most CSYM_PROBES reads of an entry, a name of
 * at most CSYM_NAME - 1 bytes reduced to [A-Za-z0-9_$@?.].
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_W32_CSYM_H
#define CIUKI_W32_CSYM_H
#include <stdbool.h>
#include <stdint.h>

#define CSYM_MAGIC 0x4d595343u /* "CSYM" */
#define CSYM_VERSION 1u
#define CSYM_COUNT_MAX 32768u
#define CSYM_NAME 48u
#define CSYM_PROBES 16u /* log2(CSYM_COUNT_MAX) + 1 */

struct csym_header {
    uint32_t magic, version, count, names;
};
/* Reads BYTES at ADDRESS (an address of the section's owner) into DST; 0 on
 * success. The kernel passes the process's own memory (ua_read). */
typedef int (*csym_read_fn)(void *context, void *dst, uint32_t address, uint32_t bytes);

static inline bool csym_header_valid(const struct csym_header *h, uint32_t section_bytes)
{
    return h->magic == CSYM_MAGIC && h->version == CSYM_VERSION && h->count && h->count <= CSYM_COUNT_MAX &&
           section_bytes >= 16 && h->names >= 16 && (h->names - 16) / 8 >= h->count &&
           h->names < section_bytes;
}

/* The function containing RVA: the entry with the greatest RVA not above it.
 * SECTION is the address of the section, BYTES its size, H its header (read
 * and checked by the caller). False when no entry starts at or below RVA or
 * a read fails. */
static inline bool csym_find(csym_read_fn read, void *context, uint32_t section, uint32_t bytes,
                             const struct csym_header *h, uint32_t rva, char name[CSYM_NAME], uint32_t *offset)
{
    uint32_t low = 0, high = h->count, found = UINT32_MAX, at = 0, entry[2];
    for (unsigned probes = 0; low < high && probes < CSYM_PROBES; probes++) {
        uint32_t mid = low + (high - low) / 2;
        if (read(context, entry, section + 16 + 8 * mid, 8))
            return false;
        if (entry[0] <= rva) {
            found = mid; at = entry[0]; low = mid + 1;
        } else
            high = mid;
    }
    if (found == UINT32_MAX || low < high)
        return false;
    if (read(context, entry, section + 16 + 8 * found, 8) || entry[0] != at)
        return false;
    uint32_t from = h->names, left = bytes - h->names;
    if (entry[1] >= left)
        return false;
    from += entry[1];
    left -= entry[1];
    uint32_t n = left < CSYM_NAME - 1 ? left : CSYM_NAME - 1;
    char raw[CSYM_NAME];
    if (read(context, raw, section + from, n))
        return false;
    unsigned i = 0;
    for (; i < n && raw[i]; i++) {
        char c = raw[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                  c == '$' || c == '@' || c == '?' || c == '.';
        name[i] = ok ? c : '_';
    }
    name[i] = 0;
    if (!i)
        return false;
    *offset = rva - at;
    return true;
}
#endif
