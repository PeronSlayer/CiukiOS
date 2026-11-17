/* fx-is5win16: the Win16 search order, shared by the PE host's module
 * opener (main.c) and KERNEL.OpenFile (files.c). Pure: no host state.
 * SPDX-License-Identifier: MIT */
#include "host.h"
/* fx-is5win16: the Windows 3.1 search order for a filename without a path
 * (Microsoft Windows 3.1 Programmer's Reference, Volume 2: LoadLibrary,
 * LoadModule, OpenFile and WinExec give the same list): 1. the current
 * directory, 2. the Windows directory, 3. the Windows system directory,
 * 4. the directory of the current task's executable, 5. the PATH
 * directories (6. network mappings: none here). Windows 95 keeps it for
 * 16-bit modules (Microsoft KB Q141969). A name with a path is only
 * probed as given. `extension` is appended to a last component without
 * one (".DLL" for libraries). The probe fills `out` with the qualified
 * name of an existing file. */
uint32_t w16_search(const char *name,const char *extension,const char *application,const char *windows,
                    const char *system,const char *path,w16_probe_fn probe,void *cookie,char *out,uint32_t cap) {
    char file[W16_MODULE_PATH],candidate[W16_MODULE_PATH];unsigned n=0,dot=0,directory=0;
    if(!name || !probe || !out || !cap)return 0;
    for(;name[n];n++) {
        if(n+1>=sizeof(file))return 0;
        file[n]=name[n];
        if(name[n]=='\\' || name[n]=='/' || name[n]==':'){directory=1;dot=0;}
        else if(name[n]=='.')dot=1;
    }
    if(!n)return 0;
    if(!dot && extension)for(unsigned j=0;extension[j];j++){if(n+1>=sizeof(file))return 0;file[n++]=extension[j];}
    file[n]=0;
    if(directory)return probe(cookie,file,out,cap)?1:0;
    const char *order[4]={0,windows,system,application};
    for(unsigned k=0;k<4;k++) {
        const char *base=order[k];unsigned m=0;
        if(k) {
            if(!base || !base[0])continue;
            unsigned end=0;
            /* the task's directory is the executable's path without its name */
            for(unsigned j=0;base[j];j++)if(k<3 || base[j]=='\\' || base[j]=='/' || base[j]==':')end=j+1;
            if(k==3 && !end)continue;
            if(end+n+2>sizeof(candidate))continue;
            for(;m<end;m++)candidate[m]=base[m];
            if(candidate[m-1]!='\\' && candidate[m-1]!='/' && candidate[m-1]!=':')candidate[m++]='\\';
        }
        for(unsigned j=0;j<=n;j++)candidate[m+j]=file[j];
        if(probe(cookie,candidate,out,cap))return 1;
    }
    for(const char *at=path;at && *at;) {
        unsigned m=0;
        while(*at && *at!=';'){if(m+n+2<sizeof(candidate))candidate[m]=*at;m++;at++;}
        if(*at==';')at++;
        if(!m || m+n+2>=sizeof(candidate))continue;
        if(candidate[m-1]!='\\' && candidate[m-1]!='/')candidate[m++]='\\';
        for(unsigned j=0;j<=n;j++)candidate[m+j]=file[j];
        if(probe(cookie,candidate,out,cap))return 1;
    }
    return 0;
}
