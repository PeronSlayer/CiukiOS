/* Read the shortcut produced by Files; a magic prefix alone is insufficient.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_LINK_WITNESS_H
#define CIUKI_AREATEST_LINK_WITNESS_H
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../desktop/shell_link.h"
static int at_ui_has_link(const char *path, const char *target)
{
    /* The UI runner is serial; keep the 4 KiB record off its bounded stack. */
    static uint8_t bytes[DESK_LINK_BYTES+1];
    static struct desk_launch_record record;
    DIR *d=opendir(path);
    if(!d)return 0;
    int found=0;
    for(struct dirent *e; !found && (e=readdir(d));) {
        char child[192];
        if(snprintf(child,sizeof(child),"%s/%s",path,e->d_name)>=(int)sizeof(child))continue;
        int fd=open(child,O_RDONLY|O_CLOEXEC);
        if(fd<0)continue;
        size_t got=0;ssize_t n=0;
        while(got<sizeof(bytes) && (n=read(fd,bytes+got,sizeof(bytes)-got))>0)got+=(size_t)n;
        close(fd);
        found=n>=0 && got<=DESK_LINK_BYTES && desk_link_decode(bytes,(unsigned)got,&record) &&
            (!target || (!strcmp(record.target,target) && !record.arguments[0]));
    }
    closedir(d);
    return found;
}
#endif
