/* fx-ndis round 33 (agent D, lead decision 5): the Network panel's choices
 * among any number of entries (the component types, a folder's models, the
 * installed components, a component's bindings) are list boxes, as Windows
 * 98 shows them ("Select Network Component Type", "Select Network
 * Protocol"/"Client"/"Service"/"adapters": a list box with OK and Cancel;
 * Windows 98 Resource Kit, chapter 17, "Installing Network Components").
 * They replace round 32's message-box pages with "More...". The list holds
 * every entry (memory-bounded by the caller's arrays); the selection starts
 * on the first entry and follows the user's; OK (button 0) or a double
 * click picks the selected entry. Header-only: driver_pack_ui.c and host
 * tests.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_CONTROL_NETC_CHOICE_H
#define CIUKI_CONTROL_NETC_CHOICE_H
/* The entry a closed list box chose: the selected entry for OK (button 0),
 * -1 for Cancel, a closed box (button < 0) or no valid selection. */
static inline int netc_pick(int button,int selected,unsigned total)
{ return !button && selected>=0 && (unsigned)selected<total?selected:-1; }
/* The selection after a list event (index), or the previous one when the
 * index names no entry. */
static inline int netc_select(int previous,int index,unsigned total)
{ return index>=0 && (unsigned)index<total?index:previous; }
#endif
