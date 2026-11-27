/* Pristine ATOM tables; use the compiler's defined offsetof operation for
 * the release's null-pointer member/subtraction macro. Identical indices.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_ATOMBIOS_VIEW_H
#define CIUKI_ATOMBIOS_VIEW_H
#include "../upstream/src/AtomBios/includes/atombios.h"
#undef GetIndexIntoMasterTable
#define GetIndexIntoMasterTable(kind, field) \
    (__builtin_offsetof(ATOM_MASTER_LIST_OF_##kind##_TABLES, field) / sizeof(USHORT))
#endif
