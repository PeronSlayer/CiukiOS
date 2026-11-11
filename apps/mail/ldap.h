/* SPDX-License-Identifier: MIT
 * LDAP directory services of the Address Book and Find People (NW-9):
 * an LDAPv3 client (RFC 4511) with simple bind (anonymous or with a user)
 * and a whole-subtree substring search on names and e-mail addresses,
 * BER-encoded with definite lengths (X.690). Results become WAB contacts. */
#ifndef CIUKI_MAIL_LDAP_H
#define CIUKI_MAIL_LDAP_H
#include "session.h"
#include "wab.h"
#define LDAP_DIRECTORIES 8
struct ldap_directory {
    char name[64], server[128], base[128], user[128];
    unsigned port, timeout_s, max_results;
};
int ldap_search(struct mail_net *, const struct ldap_directory *, const char *password, const char *query,
                struct wab_contact *out, unsigned capacity, unsigned *count);
/* directories.cfg next to contacts.tsv. */
int ldap_directories_load(const char *directory, struct ldap_directory *, unsigned capacity);
int ldap_directories_save(const char *directory, const struct ldap_directory *, unsigned count);
int ldap_directory_valid(const struct ldap_directory *);
/* Exposed for the tests: BER encoding of a search request. */
int ldap_encode_search(unsigned id, const struct ldap_directory *, const char *query, unsigned char *out, size_t capacity);
#endif
