/* fx-ndis round 31 (lead decision 3): the component list Device Manager
 * (or the Network control panel) gives ndhelper.exe for a notify object's
 * run: the component being installed or removed, the components and
 * adapters already installed that it can see through INetCfg, and the
 * pre-assigned instances INetCfgClassSetup::Install may create (one per
 * line, each with its instance GUID and parameter key, so the REGISTRY
 * broker attributes the new component's registry writes to it).
 *
 *   CiukiOS-NetCfg 2
 *   C <class> <guid> <id> <bind> <devnode> <paramkey> <upper> <lower> <chars> <display>
 *   I <class> <guid> <id> <bind> <devnode> <paramkey> <upper> <lower> <chars> <display>
 *   N <component> <clsid> <dll>
 *
 * Fields are separated by one tab; "-" is an empty field; class is
 * net, nettrans, netclient or netservice; chars the NCF_* bits in hex. The
 * first C line is the component the notify object belongs to. Lines end
 * with LF (a CR before it is ignored). ANSI, the system code page. At most
 * NCX_COMPONENTS lines of each kind.
 *
 * fx-ndis round 32 (agent I): version 2 adds N lines, the notify object of
 * another listed component (component: the decimal index of its C line, an
 * earlier line, at most one N line each; clsid its Ndi\ClsID; dll the
 * Win32 path of a verified copy of its Ndi\ComponentDll, at most
 * NCX_PATH-1 bytes), so INetCfgComponent::RaisePropertyUi can create that
 * component's own object as NetCfg does. Component 0's object is named by
 * the command line. A version-1 list (no N line) is still read; the writer
 * produces version 2. Freestanding.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDHELPER_NETCFG_LIST_H
#define CIUKI_NDHELPER_NETCFG_LIST_H
#include "netcfg.h"
#define NCX_LIST_MAGIC "CiukiOS-NetCfg 2"
#define NCX_LIST_MAGIC_V1 "CiukiOS-NetCfg 1"
#define NCX_LIST_MAX (2u*NCX_COMPONENTS*(10u*NCX_TEXT+NCX_TEXT)+NCX_COMPONENTS*(NCX_PATH+48u)+64u)
struct ncx_list_notify { uint8_t present; struct ncx_guid clsid; char dll[NCX_PATH]; };
struct ncx_list {
    unsigned count, slots, version;
    struct ncx_component_desc component[NCX_COMPONENTS];
    struct ncx_component_desc slot[NCX_COMPONENTS];
    uint8_t used[NCX_COMPONENTS];
    struct ncx_list_notify notify[NCX_COMPONENTS];   /* by C line index (version 2) */
};
/* 0, or -1 when the text is malformed or exceeds the bounds. */
int ncx_list_parse(const char *text, size_t bytes, struct ncx_list *out);
/* Append one line to out (cap bytes, terminated); 'C' or 'I'. Returns the
 * new length, or 0 when a field holds a tab or newline, or is too long. */
size_t ncx_list_line(char *out, size_t used, size_t cap, char kind, const struct ncx_component_desc *);
/* fx-ndis round 32 (agent I): append the N line of component index's
 * notify object (after its C line); the new length, or 0 when the DLL path
 * is empty, too long or holds a control byte, or out is full. */
size_t ncx_list_notify_line(char *out, size_t used, size_t cap, unsigned index, const struct ncx_guid *clsid, const char *dll);
/* The first unused slot of class cls whose ID is id (case-insensitive),
 * marked used; -1 when none. */
int ncx_list_take(struct ncx_list *, unsigned cls, const char *id);
/* fx-ndis round 33 (agent D, lead decision 5): SelectAndInstall's Have
 * Disk, as the class installer's Select dialog offers it (Microsoft
 * "SetupDiSelectDevice": DI_SHOWOEM, "Have Disk"): the helper asks the
 * Control Panel, which runs the installation, to browse (Windows 98's
 * "Install From Disk") and to choose a component of the class from that
 * location. The request is a file of the private folder:
 *
 *   CiukiOS-HaveDisk 1
 *   <class>
 *
 * and the answer, written there by the Control Panel, the I lines of the
 * chosen component (its pre-assigned instances), or CANCEL, then END:
 *
 *   CiukiOS-HaveDisk 1
 *   I <fields as above> ...      or      CANCEL
 *   END
 *
 * request: the length written to out (0 when it does not fit). */
#define NCX_HAVEDISK_MAGIC "CiukiOS-HaveDisk 1"
#define NCX_HAVEDISK_REQUEST "havedisk.req"
#define NCX_HAVEDISK_ANSWER "havedisk.ans"
size_t ncx_havedisk_request(char *out, size_t cap, unsigned cls);
/* The request's class; -1 when malformed. */
int ncx_havedisk_request_parse(const char *text, size_t bytes, unsigned *cls);
/* The answer's first line (length, 0 when it does not fit); then
 * ncx_list_line 'I' lines; then ncx_havedisk_answer_end (cancel: the
 * CANCEL line before END). */
size_t ncx_havedisk_answer_begin(char *out, size_t cap);
size_t ncx_havedisk_answer_end(char *out, size_t used, size_t cap, int cancel);
/* Read an answer into l's slots (after the existing ones; every line of
 * class cls): >0 the lines added (*first the first one's slot index), 0
 * cancelled, -1 malformed or another class or no room, -2 incomplete (no
 * END line yet: the writer is not done). */
int ncx_havedisk_answer_parse(const char *text, size_t bytes, unsigned cls, struct ncx_list *l, unsigned *first);
#endif
