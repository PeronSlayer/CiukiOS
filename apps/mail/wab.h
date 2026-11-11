/* SPDX-License-Identifier: MIT
 * Windows Address Book (NW-9): the full contact record of the Windows 98 /
 * Outlook Express 5 Address Book (names, several e-mail addresses, home and
 * business addresses and telephones, company, web pages, notes) kept in the
 * per-user address book shared with Find People (apps/files/people.c,
 * contacts.tsv version 2: the WAB fields travel in people_contact.extra),
 * and its interchange: the binary .wab file of Windows 98/IE4/IE5 (import),
 * vCard 2.1/3.0 (.vcf), LDIF (RFC 2849) and the comma-separated text file of
 * the Address Book's Import/Export (both directions). */
#ifndef CIUKI_MAIL_WAB_H
#define CIUKI_MAIL_WAB_H
#include "../files/people.h"
#include <stddef.h>
enum wab_field {
    WAB_FIRST, WAB_LAST, WAB_MIDDLE, WAB_NICKNAME, WAB_COMPANY, WAB_TITLE, WAB_DEPARTMENT, WAB_EMAILS /* additional, ';' separated */,
    WAB_BUSINESS_PHONE, WAB_HOME_PHONE, WAB_MOBILE, WAB_FAX, WAB_PAGER,
    WAB_HOME_STREET, WAB_HOME_CITY, WAB_HOME_REGION, WAB_HOME_POSTAL, WAB_HOME_COUNTRY,
    WAB_WORK_STREET, WAB_WORK_CITY, WAB_WORK_REGION, WAB_WORK_POSTAL, WAB_WORK_COUNTRY,
    WAB_HOME_PAGE, WAB_WORK_PAGE, WAB_NOTES, WAB_FIELDS };
#define WAB_VALUE 256
struct wab_contact {
    char display[96], email[160];
    char field[WAB_FIELDS][WAB_VALUE];
};
extern const char *const wab_field_keys[WAB_FIELDS];
/* people_contact <-> full record. to_people fails -E2BIG when the extra
 * fields do not fit the store's record. */
void wab_from_people(const struct people_contact *, struct wab_contact *);
int wab_to_people(const struct wab_contact *, struct people_contact *);
/* The phone shown in the three-column views: business, else home, else mobile. */
const char *wab_main_phone(const struct wab_contact *);
/* Import: each parser calls add for every contact; returns the number read or -errno. */
typedef int (*wab_add_fn)(void *ctx, const struct wab_contact *);
int wab_read_binary(const unsigned char *data, size_t n, wab_add_fn, void *ctx, unsigned *skipped);
int wab_read_vcard(const char *text, size_t n, wab_add_fn, void *ctx);
int wab_read_ldif(const char *text, size_t n, wab_add_fn, void *ctx);
int wab_read_csv(const char *text, size_t n, wab_add_fn, void *ctx);
/* One LDAP/LDIF attribute (cn, mail, givenName, telephoneNumber...) into a contact. */
void wab_attribute(struct wab_contact *, const char *name, const char *value);
/* Export to a malloc'd buffer. */
int wab_write_vcard(const struct wab_contact *, unsigned count, char **out, size_t *n);
int wab_write_ldif(const struct wab_contact *, unsigned count, char **out, size_t *n);
int wab_write_csv(const struct wab_contact *, unsigned count, char **out, size_t *n);
/* Imports a file by its content (.wab signature, vCard, LDIF, else CSV) into
 * the address book directory; duplicates (same name and e-mail) are skipped.
 * Returns the number added; *skipped counts duplicates and unsupported records. */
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
struct wab_group { char name[96]; unsigned count; char member[WAB_GROUP_MEMBERS][256]; };
int wab_groups_load(const char *directory, struct wab_group *, unsigned capacity);   /* count, 0 without a file */
int wab_groups_save(const char *directory, const struct wab_group *, unsigned count);
/* Sets the members from a typed list resolved against the book; -ENOENT names an unknown entry in *bad. */
int wab_group_set_members(struct wab_group *, const struct people_book *, const char *typed, char *bad, size_t bad_capacity);
/* The members as one comma-separated list (for the group dialog and the composer). */
int wab_group_list(const struct wab_group *, char *out, size_t capacity);
/* Replaces each group name of a typed recipient list by its members. */
int wab_expand_groups(const struct wab_group *, unsigned count, const char *typed, char *out, size_t capacity);
#endif
