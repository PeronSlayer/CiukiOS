/* wab32.dll internals (fx-bc-net7 round 4, NW-9).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_WAB32_INTERNAL_H
#define CIUKI_WAB32_INTERNAL_H
#include <w32/wab.h>

/* ---- memory (mapi.c) ---- */
/* MAPI buffer chains: AllocateMore blocks belong to the AllocateBuffer block
 * they were linked to and are freed with it (MAPIAllocateBuffer rules). */
SCODE W32API wab_allocate_buffer(ULONG, void **);
SCODE W32API wab_allocate_more(ULONG, void *, void **);
ULONG W32API wab_free_buffer(void *);
struct wab_mem { WAB_ALLOCATEBUFFER alloc; WAB_ALLOCATEMORE more; WAB_FREEBUFFER free; };
void *wab_heap(uint32_t);            /* zeroed private heap block */
void wab_heap_free(void *);
void wab_bytes_copy(void *, const void *, uint32_t);
int wab_bytes_equal(const void *, const void *, uint32_t);

/* ---- text (mapi.c) ---- */
uint32_t wab_wlen(const WCHAR *);
int wab_wcmp(const WCHAR *, const WCHAR *, int fold);                 /* 0 when equal */
int wab_wfind(const WCHAR *hay, const WCHAR *needle, int fold, int prefix);
WCHAR *wab_wdup_utf8(const char *, uint32_t n);                       /* NUL-terminated copy */
WCHAR *wab_wdup_ansi(const char *);
WCHAR *wab_wdup(const WCHAR *);
int wab_w_to_utf8(const WCHAR *, char *, uint32_t capacity);          /* -1 when it does not fit */
char *wab_ansi_dup(const WCHAR *, const struct wab_mem *, void *parent);  /* MAPI buffer */

/* ---- property bags (mapi.c) ---- */
/* Strings are kept as UTF-16 and as PT_UNICODE / PT_MV_UNICODE tags; MV
 * values keep their items back to back ([u32 length][bytes] for binaries,
 * NUL-terminated UTF-16 for strings, int32 for longs). */
struct wab_prop { ULONG tag; uint32_t count, size; uint8_t *data; };
struct wab_bag { unsigned n, capacity; struct wab_prop *p; };
void wab_bag_clear(struct wab_bag *);
struct wab_prop *wab_bag_find(const struct wab_bag *, ULONG tag);     /* by id, compatible type */
HRESULT wab_bag_set(struct wab_bag *, const SPropValue *);
HRESULT wab_bag_set_long(struct wab_bag *, ULONG tag, int32_t);
HRESULT wab_bag_set_binary(struct wab_bag *, ULONG tag, const void *, uint32_t);
HRESULT wab_bag_set_utf8(struct wab_bag *, ULONG tag, const char *);
HRESULT wab_bag_set_wstr(struct wab_bag *, ULONG tag, const WCHAR *);
HRESULT wab_bag_set_mv_utf8(struct wab_bag *, ULONG tag, const char *const *, unsigned count);
void wab_bag_delete(struct wab_bag *, ULONG tag);
HRESULT wab_bag_copy(struct wab_bag *, const struct wab_bag *);
const WCHAR *wab_bag_wstr(const struct wab_bag *, ULONG tag);          /* NULL without a string */
int32_t wab_bag_long(const struct wab_bag *, ULONG tag, int32_t fallback);
/* One value as the caller asked for it (PT_UNSPECIFIED: stored type, strings
 * per unicode); 0 or -1 (PT_ERROR MAPI_E_NOT_FOUND written). */
int wab_emit(const struct wab_prop *, ULONG requested, int unicode, SPropValue *, const struct wab_mem *, void *parent);
/* GetProps over a bag (NULL tags: every property). */
HRESULT wab_get_props(const struct wab_bag *, const SPropTagArray *, ULONG flags, ULONG *count, SPropValue **, const struct wab_mem *);
HRESULT wab_get_prop_list(const struct wab_bag *, ULONG flags, SPropTagArray **, const struct wab_mem *);
int wab_restrict(const struct wab_bag *, const SRestriction *, unsigned depth);  /* 1 match, 0 no, -1 unsupported */

/* ---- tables (table.c) ---- */
struct wab_session;
void *wab_table_new(struct wab_session *, struct wab_bag *rows, unsigned count, const ULONG *columns, unsigned ncolumns, int unicode);

/* ---- the Address Book store (store.c) ---- */
#define WAB_CONTACTS 1024
#define WAB_GROUPS 64
#define WAB_MEMBERS 64
#define WAB_EXTRA 1024
/* fx-gap61 round 4: every contact and group has a stable entry id (1..0x7fffffff),
 * given once when it is added and kept by every edit (contacts.tsv version 3,
 * groups.tsv version 2, apps/files/people.h); next_id and next_group are the
 * ids the next added contact and group get. A version 1/2 contacts file or
 * a version 1 groups file reads as ids 1..n in file order (the migration). */
#define WAB_ID_MAX 0x7fffffffu
struct wab_rec { char name[96], email[160], phone[64], extra[WAB_EXTRA]; uint32_t id; };
struct wab_grp { char name[96]; unsigned count; char member[WAB_MEMBERS][256]; uint32_t id; };
struct wab_store { unsigned contacts, groups; struct wab_rec *rec; struct wab_grp *grp; uint32_t next_id, next_group; };
int wab_store_path(char out[260]);                                   /* the per-user book directory */
void wab_make_dirs(char *path);                                      /* creates each missing folder of a drive path */
HRESULT wab_store_load(const char *dir, struct wab_store *);
void wab_store_free(struct wab_store *);
HRESULT wab_store_lock(const char *dir, char owner[300]);
void wab_store_unlock(const char *dir, const char *owner);
/* Saves the store; a program's own store (<file>.ciukiwab) then writes its .wab file (wabfile.c). */
HRESULT wab_store_save(const char *dir, const struct wab_store *, int contacts, int groups);
HRESULT wab_store_save_only(const char *dir, const struct wab_store *, int contacts, int groups);
/* Adds a record or a group at the end with the next id; MAPI_E_TOO_BIG when full. */
HRESULT wab_store_add_contact(struct wab_store *, const struct wab_rec *, unsigned *index);
HRESULT wab_store_add_group(struct wab_store *, unsigned *index);
/* Contact record <-> MAPI properties. */
HRESULT wab_rec_to_bag(const struct wab_rec *, struct wab_bag *);
HRESULT wab_bag_to_rec(const struct wab_bag *, struct wab_rec *);
int wab_rec_equal(const struct wab_rec *, const struct wab_rec *);
/* Group members: "Name <address>" or a bare address. */
void wab_member_split(const char *member, char *name, uint32_t name_capacity, char *address, uint32_t address_capacity);

/* ---- entry identifiers (store.c) ---- */
enum { WAB_EID_NONE, WAB_EID_ROOT, WAB_EID_CONTACT, WAB_EID_GROUP, WAB_EID_ONEOFF, WAB_EID_TEMPLATE_USER, WAB_EID_TEMPLATE_DL };
#define WAB_EID_SIZE 36
void wab_eid_make(uint8_t out[WAB_EID_SIZE], unsigned kind, const struct wab_store *, unsigned index);
int wab_eid_kind(const uint8_t *, ULONG cb);
int wab_eid_find(const uint8_t *, ULONG cb, const struct wab_store *);   /* index or -1 */
/* One-off ([MS-OXCDATA] 2.2.5.1); the strings come back as UTF-16. */
HRESULT wab_oneoff_make(const WCHAR *name, const WCHAR *type, const WCHAR *address, int unicode, int no_rich, uint8_t **out, uint32_t *n);
int wab_oneoff_parse(const uint8_t *, ULONG cb, WCHAR **name, WCHAR **type, WCHAR **address);

/* ---- files (store.c) ---- */
HRESULT wab_read_file(const char *path, char **data, uint32_t *size, uint32_t limit);  /* S_OK and *data NULL when missing */
HRESULT wab_write_file(const char *path, const void *, uint32_t);                   /* created or overwritten */

/* ---- interchange (vcard.c over apps/mail/wab_format.c) ---- */
struct wab_contact;
void wab_contact_from_rec(const struct wab_rec *, struct wab_contact *);
HRESULT wab_contact_to_rec(const struct wab_contact *, struct wab_rec *);
HRESULT wab_vcard_contact(const char *text, uint32_t n, struct wab_contact *);   /* the first card */
/* dir: the store whose names.tsv maps the named properties registered under
 * HKLM\Software\Microsoft\WAB\WAB4\NamedVCardProps (fx-gap61 round 4). */
HRESULT wab_vcard_write(const char *dir, const struct wab_bag *, const char *path);
HRESULT wab_vcard_read(const char *dir, const char *text, uint32_t n, struct wab_bag *);   /* the first card; MAPI_E_INVALID_PARAMETER without one */
/* ---- binary .wab files (wabfile.c) ---- */
/* Import progress (IWABObject::Import with MAPI_DIALOG): step is called with 0 first, then as records are added. */
struct wab_import_progress { void (*step)(struct wab_import_progress *, unsigned done, unsigned total); HANDLE window; };
/* Adds the contacts and distribution lists of a binary .wab file to the
 * store at dir (under its lock); a contact with the same name and e-mail,
 * or a group whose name is taken, is skipped. */
HRESULT wab_import_binary(const char *dir, const char *data, uint32_t n, struct wab_import_progress *, unsigned *added, unsigned *skipped);
/* A program's own .wab file (WAB_PARAM.szFileName): the store <file>.ciukiwab follows it. */
int wab_store_file(const char *dir, char file[260]);                   /* 0 and the file of a program's store */
HRESULT wab_file_open(const char *file, const char *dir);              /* WABOpen: read the file in, or create it */
HRESULT wab_file_write_back(const char *dir, const struct wab_store *);  /* under the store lock */

/* ---- named properties (vcard.c): <book>\names.tsv maps ids 0x8000.. to names ---- */
#define WAB_NAMED_FIRST 0x8000u
#define WAB_NAMED_LAST 0xfffeu
HRESULT wab_names_to_ids(const char *dir, ULONG count, MAPINAMEID **names, ULONG flags, SPropTagArray **out, const struct wab_mem *);
HRESULT wab_ids_to_names(const char *dir, SPropTagArray **tags, const WAB_GUID *set, ULONG *count, MAPINAMEID ***out, const struct wab_mem *);

/* ---- LDAP URLs (ldapurl.c, fx-gap61 round 4) ---- */
struct wab_ldap_url { char host[128], dn[256], attributes[256], filter[512]; unsigned port; int scope, server_only; };   /* scope 0 base, 1 one, 2 sub */
#define WAB_LDAP_HITS 100
struct wab_ldap_hits { unsigned count; struct wab_contact *contact; };   /* contact: WAB_LDAP_HITS, allocated on first use */
int wab_ldap_parse(const char *url, struct wab_ldap_url *);              /* RFC 4516; -1 not an ldap:// URL we can use */
HRESULT wab_ldap_search(const struct wab_ldap_url *, const char *base, int scope, const char *filter, struct wab_ldap_hits *);
void wab_ldap_find_filter(const char criteria[5][96], char *out, uint32_t cap);   /* Find People's fields as a filter */

/* ---- dialogs (dialogs.c): USER modal dialogs and property sheets ---- */
struct wab_contact;
/* The entries a picker shows: contacts first, then groups; label is
 * "Name <address>" (or the group name), member the form a group stores. */
struct wab_ui_book { unsigned count, contacts; char (*label)[256]; char (*member)[256]; };
struct wab_ui_pick {
    const struct wab_ui_book *book;
    unsigned wells, focus;                    /* 0 wells: the browse-only Address Book window */
    const char **titles;                      /* one per well ("To", "Cc", "Bcc") */
    const char *caption;
    unsigned *chosen[3], chosen_count[3];     /* book indices per well (allocated by wab_ui_pick) */
    void *ctx;
    int (*new_contact)(void *ctx, HANDLE owner);                   /* 1 when the book changed */
    int (*properties)(void *ctx, HANDLE owner, unsigned index);    /* 1 when the entry changed */
};
struct wab_ui_find {
    const struct wab_ui_book *book;
    const char *look_in;                      /* "Look in:" (NULL: the Address Book); results already in found/result are shown at once */
    char criteria[5][96];                     /* Name, E-mail, Address, Phone, Other */
    unsigned found, *result;                  /* result: book indices, capacity book->count */
    void *ctx;
    unsigned (*search)(void *ctx, struct wab_ui_find *);
    int (*properties)(void *ctx, HANDLE owner, unsigned index);
};
/* fx-gap61 round 4: an entry's NetMeeting servers and Digital IDs, kept
 * beside the store under its stable id (<book>\entries\<id>, dialogs.c).
 * open with a NULL dir or id 0 starts empty (a new entry, a vCard); save
 * writes a changed set, under the id the entry has once it is saved. */
struct entry_extra;
struct entry_extra *wab_extra_open(const char *dir, uint32_t id);
int wab_extra_save(struct entry_extra *, const char *dir, uint32_t id);
void wab_extra_close(struct entry_extra *);
void wab_extra_remove(const char *dir, uint32_t id);              /* the entry was deleted */
/* 1 OK, 0 Cancel, 2 "Add to Address Book" (add_button), -1 failure.
 * The sheet's pages: Personal, Home, Business, Other, NetMeeting, Digital IDs. */
int wab_ui_properties(HANDLE owner, struct wab_contact *, int read_only, int add_button, struct entry_extra *);
int wab_ui_group(HANDLE owner, char name[96], char (*member)[256], unsigned *count, const struct wab_ui_book *);
int wab_ui_pick(HANDLE owner, struct wab_ui_pick *);                  /* 1 OK, 0 Cancel/Close */
void wab_ui_pick_free(struct wab_ui_pick *);
int wab_ui_find(HANDLE owner, struct wab_ui_find *);
/* The Import progress window: a modeless dialog with a progress bar, shown by begin and closed by end. */
void wab_ui_progress_begin(HANDLE owner, struct wab_import_progress *);
void wab_ui_progress_end(struct wab_import_progress *);
HRESULT wab_open_dialog(HANDLE owner, char *out, uint32_t capacity);   /* MAPI_E_USER_CANCEL when cancelled */

/* ---- objects (wab32.c) ---- */
struct wab_session {
    LONG refs;
    struct wab_mem mem;
    char dir[260];
};
void wab_session_ref(struct wab_session *);
void wab_session_unref(struct wab_session *);
#endif
