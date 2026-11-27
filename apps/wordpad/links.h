/* SPDX-License-Identifier: MIT
 * Linked-object source of RTF \objdata (WordPad Edit > Links, automatic updates).
 * Sources: [MS-OLEDS] 2.2 ObjectHeader, 2.2.5 EmbeddedObject, 2.2.6 LinkedObject,
 * 2.3.3 OLEStream and 2.3.3.1 MONIKERSTREAM; [MS-OSHARED] 2.3.7.8 FileMoniker.
 * Read-only and bounded; independent of the toolkit. */
#ifndef CIUKI_WORDPAD_LINKS_H
#define CIUKI_WORDPAD_LINKS_H
#include <stddef.h>
#include <stdint.h>
#define WP_LINK_PATH 1024
/* OLEUPDATE (oleidl.h): the Links dialog's Automatic and Manual. */
enum { WP_OLEUPDATE_ALWAYS = 1, WP_OLEUPDATE_ONCALL = 3 };
struct wp_link_info {
    char source[WP_LINK_PATH];   /* UTF-8 Windows path of the source document */
    char item[256];              /* OLE1 item name (a range, a page), may be empty */
    unsigned update;             /* the object's own LinkUpdateOption hint, 0 when absent */
    uint64_t remote_update;      /* RemoteUpdateTime FILETIME (100 ns since 1601), 0 when absent */
    int ole2;                    /* 1: OLE2 storage (\1Ole stream), 0: OLE1 LinkedObject */
};
/* 0, -ENOENT (an embedded object, not a link), -EINVAL (malformed), -ENOTSUP
 * (a moniker other than a file moniker) or -ENOMEM. */
int wp_link_info(const uint8_t *objdata, size_t len, struct wp_link_info *);
/* FILETIME -> seconds since 1970 (0 for 0 or before 1970). */
int64_t wp_filetime_unix(uint64_t);
#endif
