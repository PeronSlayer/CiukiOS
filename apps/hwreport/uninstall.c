/* SPDX-License-Identifier: MIT
 * fx-testerlogs round 4 (lead item): provenance from the Uninstall key.
 *
 * Add/Remove Programs lists the programs registered under
 * Software\Microsoft\Windows\CurrentVersion\Uninstall of HKEY_LOCAL_MACHINE
 * and HKEY_CURRENT_USER (Windows 98 Resource Kit ch. 31, wrkc31_10.htm:
 * the Install/Uninstall list of Add/Remove Programs is that key; Microsoft
 * Learn "Uninstall Registry Key":
 * DisplayIcon, UninstallString, InstallLocation). The collector reads the
 * same keys as the Control Panel does (apps/desktop/win32_registry.c
 * uninstall_list), through the registry broker of libreg
 * (reg_remote_win32, the W32R protocol of <w32/server.h>), read access only:
 * the executables an entry names and the program files of its
 * InstallLocation (one level) become known program names, so a game
 * installed outside the program roots keeps its name in the archive. Only
 * names are taken; nothing is launched or written. */
#include "collect.h"
#include <w32/server.h>
#include "../../sdk/libreg/transport.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static const char uninstall_key[]="Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
struct response { struct w32r_reply header; uint8_t bytes[W32R_MAX-sizeof(struct w32r_reply)]; };
static struct reg_remote broker={.fd=-1};
/* One W32R request (KEY_READ), as win32_registry.c call_access. */
static uint32_t call(struct response *r,unsigned op,uint32_t key,const char *path,const char *name,unsigned index)
{
    if (!path) path="";
    if (!name) name="";
    size_t p=strlen(path)+1, n=strlen(name)+1;
    if (p>W32R_PATH || n>W32R_NAME) return 87;
    size_t size=sizeof(struct w32r_request)+p+n;
    uint8_t *wire=malloc(size); if (!wire) return 8;
    struct w32r_request a={.version=W32R_VERSION,.op=op,.key=key,.index=index,.access=0x20019,
                           .path_bytes=(uint32_t)p,.name_bytes=(uint32_t)n};
    memcpy(wire,&a,sizeof(a)); memcpy(wire+sizeof(a),path,p); memcpy(wire+sizeof(a)+p,name,n);
    size_t used=0;
    int e=reg_remote_win32(&broker,wire,size,r,sizeof(*r),&used);
    free(wire);
    if (e) return errno==EACCES || errno==EPERM ? 5 : errno==ENOMEM ? 8 : 1062;
    if (used<sizeof(r->header) || r->header.version!=W32R_VERSION || r->header.name_bytes>=W32R_NAME ||
        r->header.data_bytes>W32R_DATA) return 13;
    size_t names=r->header.name_bytes || (op==W32R_ENUM_VALUE && !r->header.error) ? r->header.name_bytes+1 : 0;
    if (used!=sizeof(r->header)+names+r->header.data_bytes || (names && r->bytes[names-1])) return 13;
    return r->header.error;
}
/* A REG_SZ or REG_EXPAND_SZ value (UTF-16LE) as UTF-8; 0 or a Win32 error. */
static uint32_t string(struct response *r,uint32_t key,const char *name,char *out,size_t cap)
{
    out[0]=0;
    uint32_t e=call(r,W32R_QUERY,key,NULL,name,0);
    if (e) return e;
    size_t count=r->header.data_bytes;
    if ((r->header.type!=1 && r->header.type!=2) || r->header.name_bytes || count%2) return 13;
    size_t at=0;
    for (size_t i=0;i+1<count;i+=2) {
        uint32_t c=r->bytes[i]|(uint32_t)r->bytes[i+1]<<8;
        if (!c) break;
        if (c>=0xd800 && c<=0xdfff) c='?';   /* a name is only compared, never shown */
        unsigned bytes=c<128 ? 1 : c<2048 ? 2 : 3;
        if (at+bytes>=cap) return 234;
        if (bytes==1) out[at++]=(char)c;
        else {
            out[at++]=(char)((bytes==2 ? 0xc0 : 0xe0)|(c>>(6*(bytes-1))));
            for (unsigned j=bytes-1;j;j--) out[at++]=(char)(0x80|((c>>(6*(j-1)))&63));
        }
    }
    out[at]=0;
    return 0;
}
/* InstallLocation on the system drive ("C:\Games\Quake") as the native
 * path the walk can list ("/Games/Quake"); other drives are not walked. */
static int native_folder(const char *windows,char *out,size_t cap)
{
    if (!((windows[0]=='C' || windows[0]=='c') && windows[1]==':' && (windows[2]=='\\' || windows[2]=='/'))) return -ENOENT;
    size_t n=strlen(windows+2); if (n+1>cap) return -ENAMETOOLONG;
    for (size_t i=0;i<=n;i++) out[i]=windows[2+i]=='\\' ? '/' : windows[2+i];
    while (n>1 && out[n-1]=='/') out[--n]=0;
    return 0;
}
#define UNINSTALL_ENTRIES 1024u
int hr_collect_uninstall(struct hr_identity *id)
{
    if (!id) return -EINVAL;
    struct response *r=malloc(sizeof(*r)); if (!r) return -ENOMEM;
    char *value=malloc(1300); if (!value) { free(r); return -ENOMEM; }
    const uint32_t hives[]={W32R_HKLM,W32R_HKCU};
    uint32_t error=0; unsigned entries=0;
    for (unsigned h=0;h<2 && !error;h++) {
        uint32_t e=call(r,W32R_OPEN,hives[h],uninstall_key,NULL,0);
        if (e==2) continue;
        if (e) { error=e; break; }
        uint32_t root=r->header.key;
        for (unsigned index=0;!error;index++) {
            e=call(r,W32R_ENUM_KEY,root,NULL,NULL,index);
            if (e==259) break;                               /* ERROR_NO_MORE_ITEMS */
            if (e) { error=e; break; }
            if (++entries>UNINSTALL_ENTRIES) { id->program_overflow++; break; }
            char sub[W32R_NAME]; size_t n=r->header.name_bytes;
            if (!n || n>=sizeof(sub)) continue;
            memcpy(sub,r->bytes,n); sub[n]=0;
            if (strchr(sub,'\\')) continue;
            e=call(r,W32R_OPEN,root,sub,NULL,0);
            if (e==2) continue;
            if (e) { error=e; break; }
            uint32_t key=r->header.key;
            if (!string(r,key,"UninstallString",value,1300)) (void)hr_identity_program_command(id,value);
            if (!string(r,key,"DisplayIcon",value,1300)) (void)hr_identity_program_command(id,value);
            char folder[300];
            if (!string(r,key,"InstallLocation",value,1300) && !native_folder(value,folder,sizeof(folder)))
                hr_collect_program_folder(id,folder);
            e=call(r,W32R_CLOSE,key,NULL,NULL,0);
            if (e) error=e;
        }
        (void)call(r,W32R_CLOSE,root,NULL,NULL,0);
    }
    free(value); free(r);
    return error==0 ? 0 : error==5 ? -EACCES : error==8 ? -ENOMEM : error==1062 ? -EPIPE : -EIO;
}
