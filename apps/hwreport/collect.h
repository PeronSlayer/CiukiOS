/* SPDX-License-Identifier: MIT
 * fx-testerlogs: the running system's side of "Collect logs for CiukiOS"
 * (hwreport --collect): the bundle's sources over the SYSTEM log service,
 * the names to remove, the live states and the destinations. */
#ifndef CIUKI_HWREPORT_COLLECT_H
#define CIUKI_HWREPORT_COLLECT_H
#include "bundle.h"
#include "native.h"
#define HR_DESTS 28u
enum { HR_DEST_DRIVE, HR_DEST_USB, HR_DEST_FLOPPY, HR_DEST_NETWORK, HR_DEST_DOCUMENTS };
struct hr_dest {
    char root[96];      /* directory the file goes to */
    unsigned drive;     /* 0..25, or 26 for a folder */
    unsigned kind;      /* HR_DEST_* */
    uint32_t generation;/* removable media generation at listing time */
    uint64_t free;      /* bytes, valid when free_known */
    int free_known;
};
struct hr_collect {
    struct hr_bundle_io io;
    struct hr_identity id;
    struct hr_bundle_plan plan;
    struct hr_dest dests[HR_DESTS];
    unsigned dest_count, selected, mode, level;
    char *report, *state;
    size_t report_length, state_length;
    int report_error, state_error, plan_error;
    char *manifest;     /* HARDWARE/HWMANIFEST.JSON, filtered with the other extras */
    size_t manifest_length;
    int manifest_error;
    struct hr_bundle_result result;
    int saved;          /* 0, or the error of the last save */
    char saved_path[128];
    unsigned stale_removed; /* round 4: leftovers of interrupted collections removed by the last save */
};
/* Gathers everything (worker thread): identity, live state, hardware
 * report (from native), destinations and the plan for the first one. */
void hr_collect_prepare(struct hr_collect *, struct hr_native *native);
/* Re-plans after the destination changed: COMPACT when the full upper
 * bound would not fit (a floppy, a nearly full stick). */
void hr_collect_select(struct hr_collect *, unsigned dest);
/* Writes this collection's own CIUKxxxx.TMP (exclusive), syncs, checks the
 * medium is still the same and Cancel was not pressed, then publishes it:
 * an atomic replacement of CIUKILOG.ZIP on FAT; elsewhere the first name
 * of CIUKILOG.ZIP, CIUKIL01.ZIP ... it creates exclusively, then one rename
 * (round 4) (worker thread). First removes what interrupted collections
 * left there (hr_collect_stale). 0 or negative errno; saved_path names it. */
int hr_collect_save(struct hr_collect *, const struct hr_bundle_progress *);
void hr_collect_free(struct hr_collect *);
/* Host tests reuse the source adapter over a folder (no log service). */
void hr_collect_io(struct hr_bundle_io *);
int hr_collect_identity(struct hr_identity *);
/* Round 3 (P1-2): the names of the program and module files under the
 * program and system roots and in this profile's installed-programs ledger
 * (hr_collect_identity calls it). */
void hr_collect_programs(struct hr_identity *);
/* Round 4: stale CIUKxxxx.TMP and empty CIUKILOG.ZIP/CIUKILnn.ZIP claims in
 * root older than 15 minutes (or dated in the future): removed; count. */
int hr_collect_stale(const char *root, int64_t now);
/* Round 4: the Uninstall key's programs (uninstall.c; weak, absent in host
 * builds) and one InstallLocation folder's program files. */
int hr_collect_uninstall(struct hr_identity *);
void hr_collect_program_folder(struct hr_identity *, const char *folder);
#endif
