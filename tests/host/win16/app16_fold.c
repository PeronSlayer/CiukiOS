/* fx-is5win16: case-insensitive names on the fixture disk. The guest disk
 * is FAT; each existing component of a fixture path takes the spelling it
 * has in the host directory (an InstallShield 5 stub writes _INS0432._MP
 * and starts _ins0432._mp). POSIX only: kept apart from the W32 headers.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <dirent.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <stdint.h>
#include <stdio.h>
#include <ctype.h>
void app16_fold(char *p,size_t start) {
    for(size_t at=start;p[at];) {
        size_t end=at;while(p[end] && p[end]!='/')end++;
        char saved=p[end];p[end]=0;struct stat st;
        if(end>at && stat(p,&st)) {
            char *slash=p+at-1;
            if(slash>=p && *slash=='/') {
                *slash=0;DIR *d=opendir(p);*slash='/';
                for(struct dirent *e;d && (e=readdir(d));)
                    if(strlen(e->d_name)==end-at && !strcasecmp(e->d_name,p+at)){memcpy(p+at,e->d_name,end-at);break;}
                if(d)closedir(d);
            }
        }
        p[end]=saved;at=saved?end+1:end;
    }
}
/* fx-wormsw16: INT 21h 4Eh/4Fh over a fixture directory. `dir` is the
 * host directory, `pattern` the DOS wildcard (8.3, '?' and '*', case
 * insensitive). Returns the `index`-th entry that matches and whose
 * attributes are admitted (normal files always; hidden/system/directory
 * only when `attributes` asks for them, MS-DOS 5 rule): its 8.3 name (a
 * long name becomes NAME~1.EXT, as the VFAT short name), attribute and
 * size. 0 when there is none. */
static int wild(const char *p,const char *n) {
    for(;*p;p++,n++) {
        if(*p=='*'){for(const char *t=n;;t++){if(wild(p+1,t))return 1;if(!*t)return 0;}}
        if(!*n)return 0;
        if(*p!='?' && toupper((unsigned char)*p)!=toupper((unsigned char)*n))return 0;
    }
    return !*n;
}
static void short_name(const char *name,char out[13]) {
    const char *dot=strrchr(name,'.');if(dot==name)dot=0;
    size_t base=dot?(size_t)(dot-name):strlen(name),ext=dot?strlen(dot+1):0;
    unsigned at=0;
    if(base<=8 && ext<=3 && !strchr(name,' ') && (!dot || !memchr(name,'.',base))) {
        for(size_t i=0;name[i];i++)out[at++]=(char)toupper((unsigned char)name[i]);out[at]=0;return;
    }
    for(size_t i=0;i<base && at<6;i++)if(name[i]!=' ' && name[i]!='.')out[at++]=(char)toupper((unsigned char)name[i]);
    out[at++]='~';out[at++]='1';
    if(dot){out[at++]='.';for(size_t i=0;i<3 && dot[1+i];i++)out[at++]=(char)toupper((unsigned char)dot[1+i]);}
    out[at]=0;
}
int app16_find(const char *dir,const char *pattern,unsigned attributes,unsigned index,char name[13],unsigned *attribute,uint32_t *size) {
    DIR *d=opendir(dir);if(!d)return 0;
    char wanted[16];snprintf(wanted,sizeof wanted,"%s",pattern);
    /* "*.*" matches every name, with or without an extension */
    int every=!strcmp(wanted,"*.*");
    unsigned seen=0;int found=0;
    for(struct dirent *e;(e=readdir(d));) {
        if(!strcmp(e->d_name,".") || !strcmp(e->d_name,".."))continue;
        char shortened[13];short_name(e->d_name,shortened);
        if(!every && !wild(wanted,shortened))continue;
        char full[1100];snprintf(full,sizeof full,"%s/%s",dir,e->d_name);struct stat st;
        if(stat(full,&st))continue;
        unsigned a=S_ISDIR(st.st_mode)?0x10:0x20;
        if((a&0x10) && !(attributes&0x10))continue;
        if(seen++!=index)continue;
        memcpy(name,shortened,13);*attribute=a;*size=S_ISDIR(st.st_mode)?0:(uint32_t)st.st_size;found=1;break;
    }
    closedir(d);return found;
}
