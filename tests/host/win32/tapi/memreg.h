/* In-memory two-root registry for the telephony host tests.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef TAPI_MEMREG_H
#define TAPI_MEMREG_H
#include "../../../../sdk/win32/tapi32/core.h"
struct memreg;
struct memreg *memreg_new(void);
void memreg_free(struct memreg *);
void memreg_bind(struct memreg *, struct tc_registry *);
int memreg_key_exists(struct memreg *, int root, const char *key);
unsigned memreg_values(struct memreg *);
/* raw helpers for tests and the advapi32 fake */
int memreg_get(struct memreg *, int, const char *, const char *, uint32_t *, void *, uint32_t *);
int memreg_set(struct memreg *, int, const char *, const char *, uint32_t, const void *, uint32_t);
int memreg_enum_keys(struct memreg *, int, const char *, unsigned, char *, unsigned);
int memreg_enum_values(struct memreg *, int, const char *, unsigned, char *, unsigned, uint32_t *, void *, uint32_t *);
int memreg_delete_tree(struct memreg *, int, const char *);
int memreg_delete_value(struct memreg *, int, const char *, const char *);
int memreg_create_key(struct memreg *, int, const char *);
void memreg_fail_writes(struct memreg *, int after);
#endif
