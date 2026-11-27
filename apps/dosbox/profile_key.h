/* Stable original-path DOS profile identity, separate from guest commands.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_PROFILE_KEY_H
#define CIUKI_DOSBOX_PROFILE_KEY_H
#include <errno.h>
#include <stdio.h>
#include <string.h>
static inline int dosbox_path_key(const char *path,size_t n,char key[97])
{
    if(!n){memcpy(key,"@PROMPT",8);return 0;}
    if(n>96){errno=EINVAL;return -1;}
    for(size_t i=0;i<n;i++){
        unsigned char c=(unsigned char)path[i];
        if(c<32 || c>126 || c=='"'){errno=EINVAL;return -1;}
        if(c=='/')c='\\';
        key[i]=(char)(c>='a' && c<='z' ? c-32 : c);
    }
    key[n]=0;return 0;
}
/* Legacy typed commands identify the executable before their argument tail. */
static inline int dosbox_program_key(const char *command,char key[97])
{ return dosbox_path_key(command,strcspn(command," \t"),key); }
/* Files Properties and startup use the same original-path identity. FAT
 * aliases and guest drive mappings apply only to typed startup commands. */
static inline int dosbox_native_key(const char *path,char key[97])
{
    char command[97];
    if(!path || path[0]!='/'){errno=EINVAL;return -1;}
    int n=!strncmp(path,"/mnt/",5) && path[5]>='a' && path[5]<='z' && path[6]=='/' ?
        snprintf(command,sizeof(command),"%c:%s",path[5]-'a'+'A',path+6) : snprintf(command,sizeof(command),"C:%s",path);
    if(n<0 || (size_t)n>=sizeof(command)){errno=ENAMETOOLONG;return -1;}
    return dosbox_path_key(command,(size_t)n,key);
}
#endif
