/* fx-inst-win16: a Win32 image a 16-bit task starts (WinExec/LoadModule of a PE) is not run by this fixture, so the
 * 16-bit stub goes on as if its engine had returned and, as the real stub does once the engine is gone, `_ISDEL.EXE`
 * (a task of its own that waits for the stub to end) deletes the expanded engine and its response file. The fixture
 * keeps a copy of the launched file and of the .INI files beside it, in LAUNCH/ on the disk, as they were at the
 * launch; fx-hlacc3: also the .DLL files beside it (the engine's support DLLs, ZData*.dll and _WUTL*.DLL). A separate file: <dirent.h> and the kernel ABI header disagree on the DT_* names.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
const char *app16_files_native(const char *,char[1024]);
static void copy_file(const char *from,const char *to) {
    FILE *in=fopen(from,"rb"),*out=in?fopen(to,"wb"):0;
    if(in && out){char buffer[4096];size_t n;while((n=fread(buffer,1,sizeof buffer,in))>0)fwrite(buffer,1,n,out);}
    if(in)fclose(in);
    if(out)fclose(out);
}
void app16_files_snapshot(const char *guest) {
    char name[1024],dir[1024],dest[1100],from[2200],to[2200];
    const char *root=app16_files_native(guest,name);
    if(!root[0])return;
    snprintf(dir,sizeof dir,"%s",name);
    char *slash=strrchr(dir,'/');
    if(!slash)return;
    *slash=0;
    snprintf(dest,sizeof dest,"%s/LAUNCH",root);
    mkdir(dest,0777);
    snprintf(to,sizeof to,"%s/%s",dest,slash+1);
    copy_file(name,to);
    DIR *d=opendir(dir);
    if(!d)return;
    for(struct dirent *e;(e=readdir(d));) {
        size_t n=strlen(e->d_name);
        if(n>4 && (!strcasecmp(e->d_name+n-4,".INI") || !strcasecmp(e->d_name+n-4,".DLL"))) {
            snprintf(from,sizeof from,"%s/%s",dir,e->d_name);
            snprintf(to,sizeof to,"%s/%s",dest,e->d_name);
            copy_file(from,to);
        }
    }
    closedir(d);
}
