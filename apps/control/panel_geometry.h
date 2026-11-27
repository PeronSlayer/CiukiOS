/* SPDX-License-Identifier: MIT
 * fx-settings-save: the Control Panel browser's size, a per-user window
 * placement. Read from the user's folder first, then from the machine
 * folder (the copy releases before fx-settings-save wrote for everyone);
 * a size read from the machine folder is adopted into the user's folder on
 * that first read. Written only to one folder: the user's, or the machine
 * folder for a process without a session profile. */
#ifndef CIUKI_CP_PANEL_GEOMETRY_H
#define CIUKI_CP_PANEL_GEOMETRY_H
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#ifndef CP_GEOMETRY_MIN_W
#define CP_GEOMETRY_MIN_W CP_WIDTH
#define CP_GEOMETRY_MIN_H CP_HEIGHT
#endif
static inline int cp_geometry_read(const char *folder,int *width,int *height)
{
    char path[300]; FILE *f;
    if (!folder || snprintf(path,sizeof(path),"%s/control.size",folder)>=(int)sizeof(path) || !(f=fopen(path,"r"))) return -1;
    int w,h,ok=0; char extra;
    if (fscanf(f,"%d %d %c",&w,&h,&extra)==2 && w>=CP_GEOMETRY_MIN_W && h>=CP_GEOMETRY_MIN_H && w<=1600 && h<=1200) { *width=w; *height=h; ok=1; }
    fclose(f);
    return ok ? 0 : -1;
}
/* 0 or -errno; atomic (temporary file, fsync, rename). */
static inline int cp_geometry_save(const char *folder,int width,int height)
{
    char path[300], temp[300];
    if (!folder || snprintf(path,sizeof(path),"%s/control.size",folder)>=(int)sizeof(path) ||
        snprintf(temp,sizeof(temp),"%s/control.tmp",folder)>=(int)sizeof(temp)) return -ENAMETOOLONG;
    FILE *f=fopen(temp,"w");
    if (!f) return -errno;
    int ok=fprintf(f,"%d %d\n",width,height)>0 && !fflush(f) && !fsync(fileno(f));
    int error=ok ? 0 : (errno ? errno : EIO);
    if (fclose(f) && ok) { ok=0; error=errno ? errno : EIO; }
    if (ok && rename(temp,path)) { ok=0; error=errno; }
    if (!ok) { unlink(temp); return -error; }
    return 0;
}
static inline void cp_geometry_load(const char *user,const char *machine,int *width,int *height)
{
    *width=CP_GEOMETRY_MIN_W; *height=CP_GEOMETRY_MIN_H;
    if (user && !cp_geometry_read(user,width,height)) return;
    if (!cp_geometry_read(machine,width,height) && user) (void)cp_geometry_save(user,*width,*height);
}
#endif
