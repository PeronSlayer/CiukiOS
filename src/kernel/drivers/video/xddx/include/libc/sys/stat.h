/* Filesystem metadata vocabulary of the DDX ports (kernel build only). */
#ifndef XDDX_STAT_H
#define XDDX_STAT_H
#include <sys/types.h>
/* POSIX <sys/stat.h> record for code that probes a path (xf86-video-intel
 * 2.21.15 uxa/intel_display.c backlight interfaces); the server has no file
 * namespace, so the probe (xddx_no_file_stat) fails with ENOENT and never
 * fills it. */
#if __STDC_HOSTED__
#include_next <sys/stat.h>
#else
struct stat {
    unsigned long st_dev, st_ino;
    unsigned st_mode, st_nlink, st_uid, st_gid;
    unsigned long st_rdev;
    long long st_size;
    long st_atime, st_mtime, st_ctime;
};
#endif
#endif
