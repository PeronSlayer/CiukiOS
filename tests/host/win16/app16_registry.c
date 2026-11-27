/* fx-inst-win16: the registration database of the Win16 fixture runs
 * (SHELL.DLL RegOpenKey/RegCreateKey/RegCloseKey/RegDeleteKey/RegSetValue/
 * RegQueryValue/RegEnumKey, the Windows 3.1 REG.DAT API that installers use
 * for OLE and file-association entries) as a small in-memory tree under
 * HKEY_CLASSES_ROOT (80000000h; the Win16 value 1 is mapped by the bridge).
 * Key handles are small integers; the models of advapi32 itself are tested
 * elsewhere (tests/host/win32/advapi32). SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <w32/kernel32.h>

#define KEYS 512
#define HANDLES 128
static struct {char path[200];char value[200];int used,has_value;} keys[KEYS];
static int handles[HANDLES];

static int find(const char *path) {
    for(int i=0;i<KEYS;i++)if(keys[i].used && !strcmp(keys[i].path,path))return i;
    return -1;
}
/* The full path of a key under a handle: HKCR is "", a handle is its path. */
static int join(uint32_t hkey,const char *sub,char *out,size_t cap) {
    const char *base="";
    if(hkey!=0x80000000u) {
        if(hkey<0x1000 || hkey-0x1000>=HANDLES || !handles[hkey-0x1000])return 0;
        base=keys[handles[hkey-0x1000]-1].path;
    }
    if(!sub)sub="";
    while(*sub=='\\')sub++;
    int n=snprintf(out,cap,"%s%s%s",base,*base && *sub?"\\":"",sub);
    return n>=0 && (size_t)n<cap;
}
static uint32_t handle_for(int key) {
    for(int i=0;i<HANDLES;i++)if(handles[i]==key+1)return 0x1000u+(uint32_t)i;
    for(int i=0;i<HANDLES;i++)if(!handles[i]){handles[i]=key+1;return 0x1000u+(uint32_t)i;}
    return 0;
}
static int ensure(const char *path) {
    char partial[200];
    for(size_t n=0;;n++) {
        if(path[n]=='\\' || !path[n]) {
            memcpy(partial,path,n);partial[n]=0;
            if(n && find(partial)<0) {
                int free_key=-1;for(int i=0;i<KEYS;i++)if(!keys[i].used){free_key=i;break;}
                if(free_key<0)return -1;
                memset(&keys[free_key],0,sizeof(keys[free_key]));keys[free_key].used=1;strcpy(keys[free_key].path,partial);
            }
            if(!path[n])break;
        }
    }
    return find(path);
}
uint32_t W32API RegOpenKeyA(uint32_t hkey,const char *sub,uint32_t *out) {
    char path[200];int k;
    if(!join(hkey,sub,path,sizeof path))return 6;
    if(!path[0]){*out=0x80000000u;return 0;}
    if((k=find(path))<0)return 2;
    *out=handle_for(k);return *out?0:8;
}
uint32_t W32API RegCreateKeyA(uint32_t hkey,const char *sub,uint32_t *out) {
    char path[200];int k;
    if(!join(hkey,sub,path,sizeof path))return 6;
    if(!path[0]){*out=0x80000000u;return 0;}
    if((k=ensure(path))<0)return 8;
    *out=handle_for(k);return *out?0:8;
}
uint32_t W32API RegCloseKey(uint32_t hkey) {
    if(hkey==0x80000000u)return 0;
    if(hkey<0x1000 || hkey-0x1000>=HANDLES || !handles[hkey-0x1000])return 6;
    handles[hkey-0x1000]=0;return 0;
}
uint32_t W32API RegDeleteKeyA(uint32_t hkey,const char *sub) {
    char path[200],prefix[205];int k;
    if(!join(hkey,sub,path,sizeof path) || !path[0])return 6;
    if((k=find(path))<0)return 2;
    snprintf(prefix,sizeof prefix,"%s\\",path);
    for(int i=0;i<KEYS;i++)if(keys[i].used && !strncmp(keys[i].path,prefix,strlen(prefix)))return 5;
    for(int i=0;i<HANDLES;i++)if(handles[i]==k+1)handles[i]=0;
    keys[k].used=0;return 0;
}
uint32_t W32API RegSetValueA(uint32_t hkey,const char *sub,uint32_t type,const char *data,uint32_t length) {
    char path[200];int k;(void)length;
    if(type!=1)return 87;
    if(!join(hkey,sub,path,sizeof path) || !path[0])return 6;
    if((k=ensure(path))<0)return 8;
    snprintf(keys[k].value,sizeof keys[k].value,"%s",data?data:"");keys[k].has_value=1;return 0;
}
uint32_t W32API RegQueryValueA(uint32_t hkey,const char *sub,char *out,uint32_t *size) {
    char path[200];int k;
    if(!join(hkey,sub,path,sizeof path))return 6;
    if(!path[0])k=-2;else if((k=find(path))<0)return 2;
    const char *value=k>=0 && keys[k].has_value?keys[k].value:"";
    uint32_t need=(uint32_t)strlen(value)+1;
    if(!out){*size=need;return 0;}
    if(*size<need){*size=need;return 234;}
    memcpy(out,value,need);*size=need;return 0;
}
uint32_t W32API RegEnumKeyA(uint32_t hkey,uint32_t index,char *out,uint32_t cap) {
    char base[200],prefix[205];
    if(!join(hkey,"",base,sizeof base))return 6;
    snprintf(prefix,sizeof prefix,"%s%s",base,base[0]?"\\":"");
    size_t prefix_length=strlen(prefix);uint32_t seen=0;
    for(int i=0;i<KEYS;i++) {
        if(!keys[i].used || strncmp(keys[i].path,prefix,prefix_length) || !keys[i].path[prefix_length])continue;
        if(strchr(keys[i].path+prefix_length,'\\'))continue;
        if(seen++==index) {
            const char *name=keys[i].path+prefix_length;
            if(strlen(name)+1>cap)return 234;
            strcpy(out,name);return 0;
        }
    }
    return 259;                                            /* ERROR_NO_MORE_ITEMS */
}
