/* fx-ndis round 31 (lead decision 3): the component list Device Manager
 * (or the Network control panel) gives ndhelper.exe for a notify object's
 * run: the component being installed or removed, the components and
 * adapters already installed that it can see through INetCfg, and the
 * pre-assigned instances INetCfgClassSetup::Install may create (one per
 * line, each with its instance GUID and parameter key, so the REGISTRY
 * broker attributes the new component's registry writes to it).
 *
 *   CiukiOS-NetCfg 1
 *   C <class> <guid> <id> <bind> <devnode> <paramkey> <upper> <lower> <chars> <display>
 *   I <class> <guid> <id> <bind> <devnode> <paramkey> <upper> <lower> <chars> <display>
 *
 * Fields are separated by one tab; "-" is an empty field; class is
 * net, nettrans, netclient or netservice; chars the NCF_* bits in hex. The
 * first C line is the component the notify object belongs to. Lines end
 * with LF (a CR before it is ignored). ANSI, the system code page. At most
 * NCX_COMPONENTS lines of each kind. Freestanding.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDHELPER_NETCFG_LIST_H
#define CIUKI_NDHELPER_NETCFG_LIST_H
#include "netcfg.h"
#define NCX_LIST_MAGIC "CiukiOS-NetCfg 1"
#define NCX_LIST_MAX (2u*NCX_COMPONENTS*(10u*NCX_TEXT+NCX_TEXT)+64u)
struct ncx_list {
    unsigned count, slots;
    struct ncx_component_desc component[NCX_COMPONENTS];
    struct ncx_component_desc slot[NCX_COMPONENTS];
    uint8_t used[NCX_COMPONENTS];
};
/* 0, or -1 when the text is malformed or exceeds the bounds. */
int ncx_list_parse(const char *text, size_t bytes, struct ncx_list *out);
/* Append one line to out (cap bytes, terminated); 'C' or 'I'. Returns the
 * new length, or 0 when a field holds a tab or newline, or is too long. */
size_t ncx_list_line(char *out, size_t used, size_t cap, char kind, const struct ncx_component_desc *);
/* The first unused slot of class cls whose ID is id (case-insensitive),
 * marked used; -1 when none. */
int ncx_list_take(struct ncx_list *, unsigned cls, const char *id);
#endif
