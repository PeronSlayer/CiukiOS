/* Private Control Panel component catalogue. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CONTROL_COMPONENTS_H
#define CIUKI_CONTROL_COMPONENTS_H
#include <stddef.h>
#include <stdint.h>
#define CP_COMPONENT_MAX 16u
#define CP_COMPONENT_CATALOG "/system/SETUP.LST"
enum cp_component_action { CP_COMPONENT_REMOVE=0, CP_COMPONENT_ADD=1 };
/* Private UI outcomes, outside errno: newlib does not define ENOMEDIUM or
 * ESTALE. These never cross a kernel or SDK boundary. */
#define CP_COMPONENT_NO_CD (-10001)
#define CP_COMPONENT_WRONG_CD (-10002)
struct cp_component {
    char id[32];
    char title[96];
    char description[256];
    char warning[256];
    unsigned requires; /* catalogue row bitmask */
    uint64_t bytes;
    unsigned files, present, pending; /* file/verification state disagreement */
    unsigned retry_action; /* 0: none, 1: remove, 2: add; private durable callback intent */
    unsigned required; /* fx-sshchk decision 1: a CiukiOS system part, always installed, never removed */
};
struct cp_component_store {
    const char *root; /* empty natively; host fixture prefix */
    const char *cd;   /* mounted ISO root, with COMPONEN/; NULL when absent */
    const char *retry_path; /* caller-owned profile file; host fixture default when NULL */
    void *ctx;
    int (*admin)(void *); /* live query, required again before mutation */
    int (*cleanup)(void *, const char *); /* existing uninstall shortcut/icon cleanup */
    int (*restored)(void *, const char *); /* recreate a shipped program's default link */
    int (*service)(void *, const char *, const char *, const char *, int); /* SYSTEM job */
    void (*progress)(void *, unsigned, unsigned);
};
int cp_components_list(struct cp_component_store *, struct cp_component *, unsigned);
int cp_components_change(struct cp_component_store *, const char *, int);
#endif
