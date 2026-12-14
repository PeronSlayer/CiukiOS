/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_SHIMS_H
#define W32_SHIMS_H
#include <w32/ldr.h>
#include <ciuki/w32_diagnostics.h>
#define W32_SHIM_TEXT_MAX 65536u
#define W32_SHIM_LINE_MAX 1024u
/* fx-peimage round 2: besides the file size, TimeDateStamp, SizeOfImage and
 * (for a snapshot) the SHA-256 of the loader view, the identity carries the
 * attributes Windows' application compatibility matching uses (apphelp
 * SdbGetFileAttributes: PE_CHECKSUM, BIN_FILE_VERSION, BIN_PRODUCT_VERSION
 * and the version resource strings), from W32_COMPAT action 3, read from the
 * headers and the version resource only. sha256 is empty for a demand-paged
 * image (its view is never read whole). Strings are ASCII (other characters
 * '?'), trailing blanks removed, at most W32_SHIM_STRING_MAX - 1 bytes. */
#define W32_SHIM_STRINGS 7u
#define W32_SHIM_STRING_MAX 64u
enum w32_shim_string { W32_SHIM_COMPANY_NAME, W32_SHIM_FILE_DESCRIPTION, W32_SHIM_FILE_VERSION,
    W32_SHIM_INTERNAL_NAME, W32_SHIM_ORIGINAL_FILENAME, W32_SHIM_PRODUCT_NAME, W32_SHIM_PRODUCT_VERSION };
#define W32_SHIM_ID_CHECKSUM 1u /* checksum valid */
#define W32_SHIM_ID_VERSION 2u  /* a VS_FIXEDFILEINFO was found */
#define W32_SHIM_ID_STRINGS 4u  /* a StringFileInfo table was found */
/* fx-safedisc round 4: W32_COMPAT_SAFEDISC2, the SafeDisc 2 wrapper's
 * sections; an entry keys on it with protection=safedisc2. */
#define W32_SHIM_ID_SAFEDISC2 8u
struct w32_shim_identity {
    const char *exe;
    uint32_t timestamp, image_size, file_size;
    char sha256[65];
    uint32_t attributes, checksum;
    uint32_t file_version[2], product_version[2]; /* MS, LS */
    char strings[W32_SHIM_STRINGS][W32_SHIM_STRING_MAX];
};
extern const char *const w32_shim_string_names[W32_SHIM_STRINGS];
/* Fill id's version fields from VS_VERSIONINFO bytes (RT_VERSION data). */
void w32_shim_version_info(const void *data, uint32_t bytes, struct w32_shim_identity *id);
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
