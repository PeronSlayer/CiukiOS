/* SPDX-License-Identifier: MIT */
#include "accounts.h"
#include "../desktop/users.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

int acct_import_g32(const void *bytes, size_t n, const struct acct_import_options *options,
                    struct acct_db *out, struct acct_import_map maps[16], unsigned *count)
{
    if (!bytes || !options || !out || !maps || !count || n > 1400) return -EINVAL;
    struct users_db old = {0};
    int e = users_decode(&old, bytes, n);
    if (e) { acct_wipe(&old, sizeof(old)); return -EIO; }
    if (!old.count) { acct_wipe(&old, sizeof(old)); return -ENOENT; } /* empty G32 store: nothing to import */
    for (unsigned i = 1; i < old.count; ++i) {
        struct users_record record = old.records[i];
        unsigned j = i;
        while (j && old.records[j - 1].id > record.id) { old.records[j] = old.records[j - 1]; --j; }
        old.records[j] = record;
        acct_wipe(&record, sizeof(record));
    }
    int chosen = -1;
    for (unsigned i = 0; i < old.count; ++i)
        if (old.records[i].id == options->first_legacy_id) chosen = (int)i;
    if (chosen < 0) { acct_wipe(&old, sizeof(old)); return -EINVAL; }
    /* The caller's records serve as the draft and map; both are wiped on
     * failure (no 4.7 KiB database copy on the target stack). */
    struct acct_db *draft_p = out; struct acct_import_map *mapping = maps;
    memset(draft_p, 0, sizeof(*draft_p)); memset(mapping, 0, 16 * sizeof(*mapping));
#define draft (*draft_p)
    draft.generation = 1; draft.origin = ACCT_UPGRADE; draft.flags = ACCT_MIGRATED;
    draft.next_uid = 1000 + old.count; draft.count = old.count + 2;
    draft.records[0].uid = 500; draft.records[0].flags = ACCT_BUILTIN; draft.records[0].groups = ACCT_ADMIN;
    strcpy(draft.records[0].name, "CiukiAdministrator");
    draft.records[1].uid = 501; draft.records[1].flags = ACCT_BUILTIN; draft.records[1].groups = ACCT_GUEST;
    strcpy(draft.records[1].name, "Guest");
    unsigned next = 3;
    for (unsigned i = 0; i < old.count; ++i) {
        const struct users_record *source = &old.records[i];
        const char *name = options->replacement_names[i][0] ? options->replacement_names[i] : source->name;
        if (!acct_name_valid(name) || acct_reserved_name(name)) { e = -EINVAL; break; }
        unsigned index = i == (unsigned)chosen ? 2 : next++;
        struct acct_record *r = &draft.records[index];
        r->uid = 998 + index; r->legacy_id = source->id;
        r->groups = i == (unsigned)chosen ? ACCT_ADMIN : ACCT_STANDARD;
        r->flags = ACCT_PASSWORD_SET | ACCT_CHANGE_REQUIRED;
        r->kdf = 1; r->iterations = ACCT_ITERATIONS;
        strcpy(r->name, name); memcpy(r->salt, source->salt, 16); memcpy(r->verifier, source->verifier, 32);
        uint8_t blank[32];
        e = acct_derive("", r->salt, ACCT_ITERATIONS, blank);
        /* Password length is absent from v1. All imported credentials stay disabled
         * until explicit trusted enrollment, including nonempty old secrets. */
        acct_wipe(blank, sizeof(blank));
        if (e) break;
        mapping[i].legacy_id = source->id; mapping[i].uid = r->uid;
        /* The G32 profile keeps the root it has: the legacy numeric root of
         * its old id, on either layout (a retained import, never a new one). */
        e = acct_profile_root(0, source->id, NULL, NULL, mapping[i].root);
        if (e) break;
    }
    if (!e) for (unsigned i = 2; i < draft.count; ++i)
        for (unsigned j = 2; j < i; ++j)
            if (acct_name_equal(draft.records[i].name, draft.records[j].name)) e = -EEXIST;
    if (!e) *count = old.count;
    else { acct_wipe(&draft, sizeof(draft)); acct_wipe(mapping, 16 * sizeof(*mapping)); }
#undef draft
    acct_wipe(&old, sizeof(old));
    return e;
}
