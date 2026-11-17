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
