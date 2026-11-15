/* SPDX-License-Identifier: MIT
 * fx-netnbhd: the published browse view and its single location rule.
 *
 * The netshare daemon keeps the browse list in memory (fx-netshare-io,
 * MS-BRWS 3.2) and publishes it as one struct ns_browser: 64 server records,
 * 64 workgroup records of 96 bytes each and the 16-byte selected workgroup.
 * A published entry carries NS_HELD instead of an expiry: the daemon removes
 * an entry and republishes when it expires. Every reader (the Sharing
 * window's Network Neighborhood page and Files' Find Computer) uses these
 * helpers, so the location and the record layout have one definition.
 * Private to apps/: never installed in the SDK. */
#ifndef CIUKI_NETSHARE_BROWSE_VIEW_H
#define CIUKI_NETSHARE_BROWSE_VIEW_H
#include "share.h"
#include "../../src/shared/native_locations.h"
#include <stdio.h>
#include <string.h>
#ifndef NS_PROFILES
#define NS_PROFILES "/Windows/Profiles/"
#endif
/* The view of the session the daemon serves: <USERPROFILE>/Settings/
 * browse.cache for a valid profile root, else the machine NS_CACHE. Both
 * the daemon and its readers inherit USERPROFILE from the desktop session
 * (apps/desktop/desktop.c, profile_env_add), so they resolve one file. */
static inline const char *ns_view_path(const char *profile,char out[NS_PATH])
{
    size_t prefix=sizeof(NS_PROFILES)-1;
    /* fx-layout L5: the committed root of either layout. */
    if (!profile || ((strncmp(profile,NS_PROFILES,prefix) || !profile[prefix] || strchr(profile+prefix,'/')) && !nl_location_native_path(profile)) || strstr(profile,"..") ||
        snprintf(out,NS_PATH,"%s/Settings/browse.cache",profile)>=NS_PATH) { snprintf(out,NS_PATH,"%s",NS_CACHE);return out; }
    return out;
}
/* A name must be terminated and printable; a description's control bytes
 * (a peer's announced comment) are shown as spaces instead of hiding the peer. */
static inline int ns_view_text(char *s,size_t cap,int name)
{
    if (!memchr(s,0,cap)) return 0;
    for (unsigned char *p=(unsigned char *)s;*p;p++) if (*p<32 || *p==127 || (name && *p==' ')) { if (name) return 0;*p=' '; }
    return 1;
}
/* Reads one complete view. Entries with invalid text are dropped, timed
 * entries (a view written before fx-netshare-io) only until they expire;
 * NS_HELD entries stay until the daemon republishes without them. Returns 0,
 * or -1 with an empty view when the file is absent, short, long or unreadable. */
static inline int ns_view_load(const char *path,struct ns_browser *b,uint64_t now)
{
    memset(b,0,sizeof(*b));FILE *f=fopen(path,"rb");if (!f) return -1;
    int ok=fread(b,1,sizeof(*b),f)==sizeof(*b) && fgetc(f)==EOF && !ferror(f);fclose(f);
    if (!ok || !ns_view_text(b->selected,sizeof(b->selected),1)) { memset(b,0,sizeof(*b));return -1; }
    for (unsigned list=0;list<2;list++) for (unsigned i=0;i<NS_PEERS;i++) {
        struct ns_peer *p=list ? &b->groups[i] : &b->peers[i];
        if (!ns_view_text(p->name,sizeof(p->name),1) || !ns_view_text(p->comment,sizeof(p->comment),0) ||
            !ns_view_text(p->group,sizeof(p->group),1) || (p->expires!=NS_HELD && p->expires<=now)) memset(p,0,sizeof(*p));
    }
    return 0;
}
#endif
