/* Private local address book and Find People controller. SPDX-License-Identifier: MIT */
#ifndef CIUKI_FIND_PEOPLE_H
#define CIUKI_FIND_PEOPLE_H
#include "../libdeskui/deskui.h"
#define PEOPLE_CONTACTS 1024
#define PEOPLE_DATA "CiukiOS/Address Book"  /* l10n-ignore */
/* net7 (NW-9): version 2 records add the Windows Address Book fields as
 * tab-separated key=value pairs (apps/mail/wab.c); version 1 files load.
 * fx-gap61 round 4: version 3 ("CiukiOS Address Book 3 next=<n>") starts
 * each record with its entry id, a decimal number given once when the
 * contact is added and never changed by an edit (Windows entry ids are
 * stable); next is the id the next added contact gets, so a deleted id is
 * never given again. Version 1 and 2 files read as ids 1..count in file
 * order (the one-time migration: the first write stores them), which is
 * how wab32.dll reads them too. */
#define PEOPLE_EXTRA 1024
#define PEOPLE_ID_MAX 0x7fffffffu
struct people_contact { char name[96], email[160], phone[64], extra[PEOPLE_EXTRA]; uint32_t id; };
struct people_book { unsigned count; uint32_t next_id; struct people_contact contact[PEOPLE_CONTACTS]; };
int people_load(const char *directory,struct people_book *);
/* Reload and mutate under a lock. A stale/ambiguous original fails EAGAIN
 * (an original with a nonzero id must also have that id). NULL before adds
 * (the contact gets the next id); NULL after removes; otherwise replaces
 * the original and keeps its id (after->id is ignored). */
int people_change(const char *directory,const struct people_contact *before,const struct people_contact *after);
/* net7: adds contacts in one locked rewrite, skipping exact duplicates (same
 * name and e-mail). Stops with ENOSPC at PEOPLE_CONTACTS; *added counts the
 * contacts written, *skipped the duplicates and the ones that did not fit. */
int people_add_many(const char *directory,const struct people_contact *list,unsigned count,unsigned *added,unsigned *skipped);
unsigned people_search(const struct people_book *,const char *name,unsigned indices[PEOPLE_CONTACTS]);
enum { PEOPLE_FILTER=1900,PEOPLE_FIND,PEOPLE_LIST,PEOPLE_NAME,PEOPLE_EMAIL,PEOPLE_PHONE,
       PEOPLE_NEW,PEOPLE_SAVE,PEOPLE_DELETE,PEOPLE_STATUS };
struct people_app {
    struct du_ui *ui;
    char directory[256];
    struct people_book book;
    struct people_contact original;
    struct du_item items[PEOPLE_CONTACTS];
    unsigned indices[PEOPLE_CONTACTS],matches;
    int selected,ready;
};
void people_attach(struct people_app *,struct du_ui *,const char *directory);
#endif
