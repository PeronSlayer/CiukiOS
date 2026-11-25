/* SPDX-License-Identifier: MIT
 * fx-hwevidence: the machine-readable hardware manifest of a tester bundle
 * (HARDWARE/HWMANIFEST.JSON in CIUKILOG.ZIP, fx-testerlogs), read on the
 * host by scripts/hwledger.py to update config/hardware-support.json.
 *
 * One JSON object (RFC 8259), one record per line, schema
 * "ciukios-hwmanifest/1" (docs/design/hardware-baseline.md, "Hardware
 * evidence"). It carries only what identifies hardware and its state:
 * PCI/USB IDs with subsystem and revision, the SMBIOS board/BIOS identity,
 * the CPUID signature and feature words, VBE and the EDID vendor/product,
 * the driver that owns each device and its state, and the failures. Never
 * the EDID serial or raw EDID block, SMBIOS serials/UUID (not collected),
 * boot options, network addresses, volume labels or file names. Strings are
 * printable ASCII with '"' and '\\' replaced by '?', so the bundle's privacy
 * filter (scrub.c) can rewrite a value without breaking the JSON. */
#ifndef CIUKI_HWREPORT_HWMANIFEST_H
#define CIUKI_HWREPORT_HWMANIFEST_H
#include "report.h"
#define HR_MANIFEST_SCHEMA "ciukios-hwmanifest/1"
#define HR_MANIFEST_MAX (128u * 1024u)
/* Formats the manifest into out (cap bytes, NUL terminated). 0, -EINVAL for
 * a record whose version/size/count is wrong, -ENOSPC when it does not fit
 * (out is then empty). Missing sources are written as null, never invented. */
int hr_manifest_format(const struct hr_source *, char *out, size_t cap, size_t *length);
#endif
