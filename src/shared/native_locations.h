/* Private location facts shared by kernel and application adapters.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_NATIVE_LOCATIONS_H
#define CIUKI_NATIVE_LOCATIONS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* No activation or identity inference here: these are paths for consumers
 * already given their committed session layout by the common resolver. */
static inline const char *nl_name_machine_path(uint32_t id,bool native)
{
    static const struct { uint32_t id; const char *native,*legacy; } paths[]={
#include "native_machine_locations.inc"
    };
    for(size_t i=0;i<sizeof(paths)/sizeof(*paths);i++)
        if(paths[i].id==id) return native?paths[i].native:paths[i].legacy;
    return NULL;
}
/* Location suffixes keyed by the immutable folder IDs. This header carries
 * no credentials, OWNER keys or publication authority. All clients still
 * authorize the resulting object through the common filesystem boundary. */
static inline const char *nl_name_profile_suffix(uint32_t id,bool native)
{
    static const char *const paths[]={
        "", "/Desktop", "/Documents", "/Documents/Saves", "/Pictures", "/Music", "/Videos", "/Downloads",
        "/Start Menu", "/Start Menu/Programs", "/Start Menu/Programs/StartUp", "/AppData", "/AppData/Roaming",
        "/AppData/Local", "/AppData/Local/Temp", "/AppData/Local/CiukiOS/Logs",
        "/AppData/Local/Temporary Internet Files", "/AppData/Local/Cookies", "/AppData/Local/History",
        "/Favorites", "/Recent", "/SendTo", "/Templates", "/NetHood", "/PrintHood",
        "/Settings", "/Settings/Registry", "/Settings/Restart", "/Settings/DOS"
    };
    if(id<4 || id>32) return NULL;
    if(!native) switch(id) {
    case 5: return "/Documents/Desktop";
    case 8: return "/Documents/Pictures";
    case 9: return "/Documents/Music";
    case 10: return "/Documents/Videos";
    case 11: case 15: return NULL; /* no invented layout-zero default */
    case 16: return "/Application Data";
    case 17: return "/Local Settings/Application Data";
    case 18: return "/Local Settings/Temp";
    case 19: return "/Local Settings/Application Data/CiukiOS/Logs";
    case 20: return "/Temporary Internet Files";
    case 21: return "/Cookies";
    case 22: return "/History";
    }
    return paths[id-4];
}
/* This is syntax for selecting location defaults, never ownership authority.
 * Every input is a padded 64-byte committed-root field or a local copy. */
static inline bool nl_location_native_root(const char root[64])
{
    static const char base[]="/CiukiOS/Users/";
    if(!root) return false;
    size_t length=0;
    while(length<64 && root[length]) length++;
    if(length<=sizeof(base)-1 || length>55) return false;
    for(size_t i=0;i<sizeof(base)-1;i++) if(root[i]!=base[i]) return false;
    for(size_t i=length;i<64;i++) if(root[i]) return false;
    const char *name=root+sizeof(base)-1;
    size_t count=length-(sizeof(base)-1);
    for(size_t i=0;i<count;i++) {
        unsigned c=(unsigned char)name[i];
        if(!((c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || c=='-' || c=='_')) return false;
    }
    if(count==3 || count==4) {
        unsigned a=(unsigned char)name[0]&~32u,b=(unsigned char)name[1]&~32u,c=(unsigned char)name[2]&~32u;
        if(count==3 && ((a=='C' && b=='O' && c=='N') || (a=='P' && b=='R' && c=='N') ||
           (a=='A' && b=='U' && c=='X') || (a=='N' && b=='U' && c=='L'))) return false;
        if(count==4 && name[3]>='1' && name[3]<='9' &&
           ((a=='C' && b=='O' && c=='M') || (a=='L' && b=='P' && c=='T'))) return false;
    }
    return true;
}
/* fx-layout L5 (additive): the same shape test for a NUL-terminated string
 * in a buffer of any size (an environment value, a wire field copied out).
 * Syntax only, as above. */
static inline bool nl_location_native_path(const char *root)
{
    char padded[64]={0};
    size_t n=0;
    if(!root) return false;
    while(n<sizeof(padded) && root[n]) n++;
    if(n>=sizeof(padded)) return false;
    for(size_t i=0;i<n;i++) padded[i]=root[i];
    return nl_location_native_root(padded);
}
#endif
