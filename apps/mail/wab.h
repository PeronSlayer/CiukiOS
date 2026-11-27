/* SPDX-License-Identifier: MIT
 * Windows Address Book (NW-9): the full contact record of the Windows 98 /
 * Outlook Express 5 Address Book (names, several e-mail addresses, home and
 * business addresses and telephones, company, web pages, notes) kept in the
 * per-user address book shared with Find People (apps/files/people.c,
 * contacts.tsv version 2: the WAB fields travel in people_contact.extra),
 * and its interchange: the binary .wab file of Windows 98/IE4/IE5 (import),
 * vCard 2.1/3.0 (.vcf), LDIF (RFC 2849) and the comma-separated text file of
 * the Address Book's Import/Export (both directions). The formats are in
 * wab_format.c (libc-free, shared with wab32.dll); writers return buffers
 * from malloc (the port of this program). */
#ifndef CIUKI_MAIL_WAB_H
#define CIUKI_MAIL_WAB_H
#include "../files/people.h"
#include "wab_format.h"
#include <stddef.h>
/* people_contact <-> full record. to_people fails -E2BIG when the extra
 * fields do not fit the store's record. */
void wab_from_people(const struct people_contact *, struct wab_contact *);
int wab_to_people(const struct wab_contact *, struct people_contact *);
/* Imports a file by its content (.wab signature, vCard, LDIF, else CSV) into
 * the address book directory; duplicates (same name and e-mail) are skipped.
 * The distribution lists of a .wab file become groups (one whose name is
 * taken is skipped). Returns the number of contacts and groups added;
 * *skipped counts duplicates, unsupported records and dropped members. */
int wab_import_file(const char *directory, const char *path, unsigned *skipped);
int wab_export_file(const char *directory, const char *path, int format);   /* 0 CSV, 1 vCard, 2 LDIF */
/* Address completion for the mail composer: contacts whose display name,
 * nickname or e-mail starts with prefix, as "Name <address>" entries. */
int wab_complete(const struct people_book *, const char *prefix, char (*out)[256], unsigned capacity);
/* Resolves a typed recipient list against the book ("Ann" -> "Ann Devon <ann@x>"). */
int wab_resolve(const struct people_book *, const char *typed, char *out, size_t capacity);

/* Groups (distribution lists) of the Address Book (round 3, groups.c):
 * <book>/groups.tsv, "CiukiOS Address Book Groups 1", one group per line:
 * the name, then each member as "Name <address>" (or a bare address),
 * tab-separated. Members are resolved when the group is saved, so a group
 * keeps working when a contact is renamed. */
#define WAB_GROUPS 64
#define WAB_GROUP_MEMBERS 64
/* fx-gap61 round 4: version 2 ("CiukiOS Address Book Groups 2 next=<n>")
 * starts each line with the group's stable entry id (as contacts.tsv
 * version 3); version 1 files read as ids 1..n. id 0 is a new group: save
 * gives it the next id and writes it back into the array. */
struct wab_group { char name[96]; unsigned count; char member[WAB_GROUP_MEMBERS][256]; uint32_t id; };
int wab_groups_load(const char *directory, struct wab_group *, unsigned capacity);   /* count, 0 without a file */
int wab_groups_save(const char *directory, struct wab_group *, unsigned count);
/* Sets the members from a typed list resolved against the book; -ENOENT names an unknown entry in *bad. */
int wab_group_set_members(struct wab_group *, const struct people_book *, const char *typed, char *bad, size_t bad_capacity);
/* The members as one comma-separated list (for the group dialog and the composer). */
int wab_group_list(const struct wab_group *, char *out, size_t capacity);
/* Replaces each group name of a typed recipient list by its members. */
int wab_expand_groups(const struct wab_group *, unsigned count, const char *typed, char *out, size_t capacity);
#endif
