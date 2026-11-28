/* Local-only package importer. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DRIVER_PACK_H
#define CIUKI_DRIVER_PACK_H
#include "../../src/kernel/ndis/package.h"
#define DP_INF_LIMIT (512u*1024)
#define DP_PATH 256u
struct dp_plan {
    struct ndp_manifest manifest;
    char source[NDP_FILES][192];
    /* Preview-only media alternatives. Not part of the installed manifest or
     * any public ABI. Preview freezes the chosen source before staging. */
    char cabinet[NDP_FILES][192];
    uint32_t cabinet_only[NDP_FILES],source_size[NDP_FILES];
};
/* Fetch relative INF bytes from the selected directory. Caller frees output. */
typedef int (*dp_fetch)(void *,const char *,uint8_t **,size_t *);
int dp_parse(struct dp_plan *,const char *inf,const struct ndp_device *,unsigned nt_minor,dp_fetch,void *,char reason[160]);
/* NT installation language, not the process/UI language. Supported machine
 * locales share CP1252. dp_parse supplies the default English locale. */
int dp_parse_language(struct dp_plan *,const char *,const struct ndp_device *,unsigned nt_minor,
                      uint32_t language,dp_fetch,void *,char reason[160]);
/* Machine settings only. Missing file uses English; other I/O errors refuse.
 * The explicit path also permits host fixtures without touching host settings. */
int dp_machine_language(const char *path,uint32_t *language);
/* Trusted installer participant: read only an immutable, completely staged
 * package by installed basename. Reparse its actual INFs at the installer's
 * NT 5.2 target and compare every declaration/selection/private value, not
 * just the caller's seal. The reader must pin a snapshot for the whole call.
 * This is validation, never authority to mutate registry or system files. */
int dp_verify_staged(const struct ndp_manifest *,ndp_reader,void *,char reason[160]);
/* Native adapter. The selected directory can be on local FAT or a mounted CD.
 * Scan returns individual candidates; choosing one never chooses a duplicate. */
int dp_scan(const char *root,char names[][192],unsigned capacity);
int dp_preview(struct dp_plan *,const char *root,const char *inf,const struct ndp_device *,char reason[160]);
int dp_install(const struct dp_plan *,const char *root,const char *store,char reason[160]);
int dp_uninstall(const struct ndp_device *,const char *store,char reason[160]);
typedef int (*dp_busy_check)(void *,const struct ndp_device *);
int dp_uninstall_checked(const struct ndp_device *,const char *store,dp_busy_check,void *,char reason[160]);
int dp_installed(const struct ndp_device *,const char *store);
int dp_details(const struct ndp_device *,const char *store,struct ndp_manifest *);
/* fx-ndis round 11: 1 when another package's DelService deleted this
 * adapter's driver service (by: that package), 0 when not, or -errno. */
int dp_service_deleted(const struct ndp_device *,const char *store,char by[64]);
/* Installed packages (G30 Add New Hardware catalogue): display name and service of each valid manifest in the
 * store, sorted by name. Returns the count, 0 for a missing store, or -errno. */
struct dp_entry { char name[128], service[64]; };
int dp_catalog(const char *store,struct dp_entry *out,unsigned capacity);
/* Test-only failure injection is supplied through this callback, NULL in production. */
typedef int (*dp_fault)(const char *operation,void *);
void dp_test_fault(dp_fault,void *);
#endif
