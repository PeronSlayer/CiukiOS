/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Private HHCTRL <-> hosted NetSurf protocol. Existing CiukiOS channels and
 * surfaces carry all data; this adds no kernel ABI or public SDK record. */
#ifndef CIUKI_HELP_BRIDGE_H
#define CIUKI_HELP_BRIDGE_H
#include <ciuki/abi.h>
#include <string.h>
#include "winhelp_wire.h"
#define CIUKI_HELP_MAGIC 0x48575031u
#define CIUKI_HELP_URL_MAX 2048u
#define CIUKI_HELP_BODY_MAX (8u*1024u*1024u)
enum { CIUKI_HELP_FETCH=1, CIUKI_HELP_BODY, CIUKI_HELP_NAVIGATE, CIUKI_HELP_ACTION, CIUKI_HELP_LOCATION,
       /* fx-mail round 2, the Mail and News message view (netsurf --mail-view),
        * child to host on the store channel, text fragments as FETCH:
        * BLOCKED a remote or local resource was refused (the first since the
        * last NAVIGATE; the host shows its information bar), OPEN a link the
        * user followed (the host opens it outside the view or refuses it). */
       CIUKI_HELP_BLOCKED, CIUKI_HELP_OPEN,
       /* fx-mail round 3, host to child on the store channel, text fragments
        * as FETCH, sent before the NAVIGATE of a message: PARTS with an empty
        * text starts the message's list, each further PARTS adds one URI a
        * body part of the message carries as its Content-Location (RFC 2557),
        * the document URI first. The view fetches those URIs from the host,
        * never from the network (at most CIUKI_HELP_PARTS_MAX).
        * fx-mail round 4 (lead decision D12): the document is shown at a
        * thismessage: URI and its own location is not listed; BASE, host to
        * child after the empty PARTS and before the NAVIGATE, carries the
        * text "<document URI> <base>": the thismessage: URI the document is
        * shown at (it holds no space), one space, and the HTML part's
        * resolved Content-Location (RFC 2557 section 5). The view resolves
        * that document's relative references against the base (a <base>
        * element inside still wins) while the document keeps its own URI as
        * its address. The base grants no fetch: an unlisted URI under it is
        * refused like any remote one. An empty PARTS clears the base; no
        * BASE means the document URI is the base. */
       CIUKI_HELP_PARTS, CIUKI_HELP_BASE };
#define CIUKI_HELP_PARTS_MAX 40u
/* ACTION values: 0 back, 1 forward, 4 reload, 5 stop, 6 print (HHCTRL), and
 * fx-mail round 2: 7 show the blocked content of this message (remote
 * resources allowed until the next NAVIGATE) and reload it.
 * fx-mail round 3: 8 copy the selection to the clipboard (the view's
 * clipboard requests go to the host), 9 select all. */
#define CIUKI_HELP_ACTION_PRINT 6u
#define CIUKI_HELP_ACTION_SHOW_BLOCKED 7u
#define CIUKI_HELP_ACTION_COPY 8u
#define CIUKI_HELP_ACTION_SELECT_ALL 9u
/* Header: magic, operation, token, total bytes, fragment offset. Payload
 * follows at byte 20. BODY: status, body bytes, NUL-terminated MIME type,
 * optional one surface descriptor. Fragments are contiguous per token. */
static inline void ciuki_help_message(struct ciuki_message *m,unsigned op,uint32_t token)
{
    memset(m,0,sizeof(*m)); m->length=20;
    ciuki_wh_put32(m->data,CIUKI_HELP_MAGIC); ciuki_wh_put32(m->data+4,op);
    ciuki_wh_put32(m->data+8,token);
}
static inline int ciuki_help_valid(const struct ciuki_message *m)
{ return m && m->length>=20 && m->length<=256 && m->fd_count<=1 && ciuki_wh_u32(m->data)==CIUKI_HELP_MAGIC; }
static inline int ciuki_help_fragment(const struct ciuki_message *m,unsigned op,
    uint32_t *token,uint32_t *expected,size_t *used,char text[CIUKI_HELP_URL_MAX])
{
    uint32_t id,total,offset; size_t n;
    if (!ciuki_help_valid(m) || m->fd_count || ciuki_wh_u32(m->data+4)!=op) return -1;
    id=ciuki_wh_u32(m->data+8); total=ciuki_wh_u32(m->data+12); offset=ciuki_wh_u32(m->data+16); n=m->length-20;
    if (!id || !total || total>CIUKI_HELP_URL_MAX || offset>total || n>total-offset || !n) return -1;
    if (!offset) { *used=0; *token=id; *expected=total; }
    if (*token!=id || *expected!=total || offset!=*used) return -1;
    memcpy(text+offset,m->data+20,n); *used+=n;
    if (*used<total) return 0;
    return text[total-1]==0 && !memchr(text,0,total-1) ? 1 : -1;
}
#endif
