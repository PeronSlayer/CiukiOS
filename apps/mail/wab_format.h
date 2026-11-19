/* SPDX-License-Identifier: MIT
 * Windows Address Book interchange formats without libc (NW-9, fx-gap61
 * round 3): the contact record of the Windows 98 / Outlook Express 5
 * Address Book and its files: the binary .wab file of Windows 98/IE4/IE5
 * (read), vCard 2.1/3.0 (read and write), LDIF (RFC 2849) and the
 * comma-separated text of the Address Book's Import/Export. Shared by Mail
 * and News (apps/mail/wab.c, over libc) and wab32.dll (sdk/win32/wab32,
 * freestanding): the code uses only the three port functions below, which
 * each program defines. */
#ifndef CIUKI_MAIL_WAB_FORMAT_H
#define CIUKI_MAIL_WAB_FORMAT_H
#include <stddef.h>
#include <stdint.h>
#ifdef WAB_FORMAT_FREESTANDING
/* wab32.dll has no errno.h: the codes keep their CiukiOS values. */
#define WAB_E2BIG 7
#define WAB_ENOMEM 12
#define WAB_EINVAL 22
#define WAB_EFBIG 27
#else
#include <errno.h>
#define WAB_E2BIG E2BIG
#define WAB_ENOMEM ENOMEM
#define WAB_EINVAL EINVAL
#define WAB_EFBIG EFBIG
#endif

enum wab_field {
    WAB_FIRST, WAB_LAST, WAB_MIDDLE, WAB_NICKNAME, WAB_COMPANY, WAB_TITLE, WAB_DEPARTMENT, WAB_EMAILS /* additional, ';' separated */,
    WAB_BUSINESS_PHONE, WAB_HOME_PHONE, WAB_MOBILE, WAB_FAX, WAB_PAGER,
    WAB_HOME_STREET, WAB_HOME_CITY, WAB_HOME_REGION, WAB_HOME_POSTAL, WAB_HOME_COUNTRY,
    WAB_WORK_STREET, WAB_WORK_CITY, WAB_WORK_REGION, WAB_WORK_POSTAL, WAB_WORK_COUNTRY,
    WAB_HOME_PAGE, WAB_WORK_PAGE, WAB_NOTES, WAB_FIELDS };
#define WAB_VALUE 256
#define WAB_OTHER 512
struct wab_contact {
    char display[96], email[160];
    char field[WAB_FIELDS][WAB_VALUE];
    /* Stored key=value pairs this record format does not interpret (named
     * properties written through wab32.dll), kept as stored so an edit in
     * the native Address Book does not drop them. Ignored by the files. */
    char other[WAB_OTHER];
};
extern const char *const wab_field_keys[WAB_FIELDS];
/* The MAPI property id (MS-OXPROPS) of each field, 0 for WAB_EMAILS
 * (PR_CONTACT_EMAIL_ADDRESSES carries it). */
extern const uint16_t wab_field_property[WAB_FIELDS];

/* Port: defined by the program that links this code. alloc returns
 * uninitialised memory or NULL; charset converts n bytes in the named MIME
 * charset to NUL-terminated UTF-8 (0, or nonzero when it does not fit). */
void *wab_port_alloc(size_t);
void wab_port_free(void *);
int wab_port_charset(const char *charset, const char *in, size_t n, char *out, size_t cap);
/* The conversion of mime_charset_utf8 (UTF-8/US-ASCII, ISO-8859-1/-15, else
 * windows-1252), for ports without a MIME library. */
int wab_charset_builtin(const char *charset, const char *in, size_t n, char *out, size_t cap);

/* Readers call add for every contact; they return the number read or -errno. */
typedef int (*wab_add_fn)(void *ctx, const struct wab_contact *);
int wab_read_binary(const unsigned char *data, size_t n, wab_add_fn, void *ctx, unsigned *skipped);
int wab_read_vcard(const char *text, size_t n, wab_add_fn, void *ctx);
int wab_read_ldif(const char *text, size_t n, wab_add_fn, void *ctx);
int wab_read_csv(const char *text, size_t n, wab_add_fn, void *ctx);
int wab_is_binary(const unsigned char *data, size_t n);              /* the .wab signature */
/* One LDAP/LDIF attribute (cn, mail, givenName, telephoneNumber...) into a contact. */
void wab_attribute(struct wab_contact *, const char *name, const char *value);
/* The phone shown in the three-column views: business, else home, else mobile. */
const char *wab_main_phone(const struct wab_contact *);
/* Writers: a buffer from wab_port_alloc (NUL-terminated, *n bytes). */
int wab_write_vcard(const struct wab_contact *, unsigned count, char **out, size_t *n);
int wab_write_ldif(const struct wab_contact *, unsigned count, char **out, size_t *n);
int wab_write_csv(const struct wab_contact *, unsigned count, char **out, size_t *n);
#endif
