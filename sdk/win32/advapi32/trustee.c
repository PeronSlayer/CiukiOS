/* Windows 98 ADVAPI32 4.80 trustee and access-mask helpers (fx-w32exports).
 * Pure structure builders over caller memory, identical on Windows 98 and NT
 * (Microsoft Learn "BuildTrusteeWithNameA", "BuildExplicitAccessWithNameA",
 * "GetTrusteeNameA", "MapGenericMask"; Wine 10.0 dlls/advapi32/security.c).
 * The ACL operations that consume them stay ERROR_CALL_NOT_IMPLEMENTED on
 * Windows 98 (scripts/win32/win98_exports.py).
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include "internal.h"

/* accctrl.h TRUSTEE (A and W share the layout) and EXPLICIT_ACCESS. */
struct trustee {
  struct trustee *multiple;
  uint32_t operation, form, type;
  void *name;
};
struct explicit_access {
  uint32_t permissions, mode, inheritance;
  struct trustee trustee;
};
enum { NO_MULTIPLE_TRUSTEE, TRUSTEE_IS_IMPERSONATE };
enum { TRUSTEE_IS_SID, TRUSTEE_IS_NAME };
#define TRUSTEE_IS_UNKNOWN 0u

static void trustee(struct trustee *t, struct trustee *multiple, uint32_t form, void *name) {
  if (!t)
    return;
  t->multiple = multiple;
  t->operation = multiple ? TRUSTEE_IS_IMPERSONATE : NO_MULTIPLE_TRUSTEE;
  t->form = form;
  t->type = TRUSTEE_IS_UNKNOWN;
  t->name = name;
}
static void explicit_access(struct explicit_access *e, void *name, struct trustee *multiple,
                            uint32_t permissions, uint32_t mode, uint32_t inheritance) {
  if (!e)
    return;
  e->permissions = permissions;
  e->mode = mode;
  e->inheritance = inheritance;
  trustee(&e->trustee, multiple, TRUSTEE_IS_NAME, name);
}
void W32API BuildTrusteeWithNameA(struct trustee *t, char *name) {
  trustee(t, 0, TRUSTEE_IS_NAME, name);
}
void W32API BuildTrusteeWithNameW(struct trustee *t, WCHAR *name) {
  trustee(t, 0, TRUSTEE_IS_NAME, name);
}
void W32API BuildTrusteeWithSidA(struct trustee *t, void *sid) {
  trustee(t, 0, TRUSTEE_IS_SID, sid);
}
void W32API BuildTrusteeWithSidW(struct trustee *t, void *sid) {
  trustee(t, 0, TRUSTEE_IS_SID, sid);
}
static void impersonate(struct trustee *t, struct trustee *other) {
  if (!t)
    return;
  t->multiple = other;
  t->operation = TRUSTEE_IS_IMPERSONATE;
}
void W32API BuildImpersonateTrusteeA(struct trustee *t, struct trustee *other) {
  impersonate(t, other);
}
void W32API BuildImpersonateTrusteeW(struct trustee *t, struct trustee *other) {
  impersonate(t, other);
}
void W32API BuildExplicitAccessWithNameA(struct explicit_access *e, char *name,
                                         uint32_t permissions, uint32_t mode,
                                         uint32_t inheritance) {
  explicit_access(e, name, 0, permissions, mode, inheritance);
}
void W32API BuildExplicitAccessWithNameW(struct explicit_access *e, WCHAR *name,
                                         uint32_t permissions, uint32_t mode,
                                         uint32_t inheritance) {
  explicit_access(e, name, 0, permissions, mode, inheritance);
}
void W32API BuildImpersonateExplicitAccessWithNameA(struct explicit_access *e, char *name,
                                                    struct trustee *other, uint32_t permissions,
                                                    uint32_t mode, uint32_t inheritance) {
  explicit_access(e, name, other, permissions, mode, inheritance);
}
void W32API BuildImpersonateExplicitAccessWithNameW(struct explicit_access *e, WCHAR *name,
                                                    struct trustee *other, uint32_t permissions,
                                                    uint32_t mode, uint32_t inheritance) {
  explicit_access(e, name, other, permissions, mode, inheritance);
}
char *W32API GetTrusteeNameA(struct trustee *t) { return t ? t->name : 0; }
WCHAR *W32API GetTrusteeNameW(struct trustee *t) { return t ? t->name : 0; }
uint32_t W32API GetTrusteeTypeA(struct trustee *t) { return t ? t->type : TRUSTEE_IS_UNKNOWN; }
uint32_t W32API GetTrusteeTypeW(struct trustee *t) { return t ? t->type : TRUSTEE_IS_UNKNOWN; }
struct trustee *W32API GetMultipleTrusteeA(struct trustee *t) { return t ? t->multiple : 0; }
struct trustee *W32API GetMultipleTrusteeW(struct trustee *t) { return t ? t->multiple : 0; }
uint32_t W32API GetMultipleTrusteeOperationA(struct trustee *t) {
  return t ? t->operation : NO_MULTIPLE_TRUSTEE;
}
uint32_t W32API GetMultipleTrusteeOperationW(struct trustee *t) {
  return t ? t->operation : NO_MULTIPLE_TRUSTEE;
}
/* GENERIC_READ/WRITE/EXECUTE/ALL to the object's specific rights. */
struct generic_mapping {
  uint32_t read, write, execute, all;
};
void W32API MapGenericMask(uint32_t *mask, const struct generic_mapping *map) {
  if (!mask || !map)
    return;
  if (*mask & 0x80000000u)
    *mask |= map->read;
  if (*mask & 0x40000000u)
    *mask |= map->write;
  if (*mask & 0x20000000u)
    *mask |= map->execute;
  if (*mask & 0x10000000u)
    *mask |= map->all;
  *mask &= 0x0fffffffu;
}
