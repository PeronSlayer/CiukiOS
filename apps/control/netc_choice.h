/* fx-ndis round 32 (agent I): the Network panel's choice among any number
 * of entries (installed components, or a component's bindings: one per
 * installed adapter, then "All adapters") in message boxes of at most four
 * buttons (du_message): every entry and Cancel when three or fewer,
 * otherwise NETC_PAGE entries per page, "More..." (the next entries,
 * wrapping to the first) and Cancel. Memory-bounded by the caller's list
 * (no count bound of its own). Header-only: driver_pack_ui.c and host tests.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_CONTROL_NETC_CHOICE_H
#define CIUKI_CONTROL_NETC_CHOICE_H
#define NETC_PAGE 2u
/* The entries a page shows and whether it has "More...". */
static inline unsigned netc_shown(unsigned total) { return total>3?NETC_PAGE:total; }
static inline unsigned netc_more(unsigned total) { return total>3; }
/* Entry k of the page starting at page (wrapping), k < netc_shown(total). */
static inline unsigned netc_entry(unsigned page,unsigned k,unsigned total) { return total?(page+k)%total:0; }
/* The button chosen: the entry's index, -1 Cancel (or none, or a closed
 * box), -2 "More..." (*page advanced: show the choice again). */
static inline int netc_pick(unsigned *page,int button,unsigned total)
{
    const unsigned shown=netc_shown(total),more=netc_more(total);
    if(button<0 || !total) return -1;
    if(*page>=total) *page=0;
    if((unsigned)button<shown) return (int)netc_entry(*page,(unsigned)button,total);
    if(more && (unsigned)button==shown) { *page=(*page+NETC_PAGE)%total;return -2; }
    return -1;
}
#endif
