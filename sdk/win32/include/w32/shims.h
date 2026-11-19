/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_SHIMS_H
#define W32_SHIMS_H
#include <w32/ldr.h>
#include <ciuki/w32_diagnostics.h>
#define W32_SHIM_TEXT_MAX 65536u
#define W32_SHIM_LINE_MAX 1024u
struct w32_shim_identity {
    const char *exe;
    uint32_t timestamp, image_size, file_size;
    char sha256[65];
};
/* fx-hlplay-gl: an entry's `registry-once=` value. Process-local (never part
 * of the kernel's ciuki_w32_compat record): HKCU values the loader writes
 * once per user profile before the program's entry point, the state a
 * Windows 98 user reaches by choosing a setting once in the program's own
 * dialog. Items "HKCU\<key path>\<value>=dword:<n>" or "=sz:<text>", joined
 * by ';'. */
#define W32_SHIM_REGISTRY_MAX 256u
#define W32_SHIM_REGISTRY_ITEMS 8u
#define W32_SHIM_REGISTRY_MARKER "Software\\CiukiOS\\Compatibility\\RegistryOnce"
struct w32_shim_match {
    struct ciuki_w32_compat settings;
    uint32_t rank, conflicts;
    char registry[W32_SHIM_REGISTRY_MAX];
};
struct w32_shim_registry_api {
    LONG (W32API *create)(uint32_t, const char *, uint32_t, char *, uint32_t, uint32_t, void *, uint32_t *, uint32_t *);
    LONG (W32API *query)(uint32_t, const char *, void *, uint32_t *, uint8_t *, uint32_t *);
    LONG (W32API *set)(uint32_t, const char *, uint32_t, uint32_t, const uint8_t *, uint32_t);
    LONG (W32API *close)(uint32_t);
};
enum { W32_SHIM_REGISTRY_FAILED, W32_SHIM_REGISTRY_APPLIED, W32_SHIM_REGISTRY_PRESENT, W32_SHIM_REGISTRY_NONE };
extern char w32_shim_registry[W32_SHIM_REGISTRY_MAX];
extern char w32_shim_registry_marker[160];
int w32_shim_registry_valid(const char *, uint32_t);
int w32_shim_registry_marker_name(char *, uint32_t, const char *, uint32_t, const char *);
int w32_shim_registry_apply(const char *, const char *, const struct w32_shim_registry_api *);
extern const char *const w32_shim_names[W32_SHIM_COUNT];
extern const uint32_t w32_shim_versions[W32_SHIM_COUNT];
extern struct ciuki_w32_compat w32_shims;
const struct ciuki_w32_compat *w32_shim_current(void);
int w32_shim_list(const char *, struct ciuki_w32_compat *);
int w32_shim_parse(const void *, uint32_t, const struct w32_shim_identity *, struct w32_shim_match *);
int w32_shim_format(const struct ciuki_w32_compat *, char *, uint32_t);
int w32_shim_native(const char *);
int w32_shim_ddraw_importer(const char *); /* fx-d3dinteg */
int w32_shim_w_stub(const char *);
int w32_shim_start(struct w32_loader *, const char *);
void w32_shim_version(struct ciuki_w32_identity *);
uint32_t w32_shim_stub(volatile uint32_t *, const char *, const char *, uint32_t);
void w32_report_exception(struct w32_exception *, struct w32_context *);
void w32_report_refusal(uint32_t, const char *, uint32_t);
#endif
