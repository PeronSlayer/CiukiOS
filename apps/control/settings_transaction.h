/* SPDX-License-Identifier: MIT
 * Nonblocking cross-process guard for property-sheet read/merge/write.
 * Contention is a retryable Apply failure; never wait on the UI thread. */
#ifndef CIUKI_CONTROL_SETTINGS_TRANSACTION_H
#define CIUKI_CONTROL_SETTINGS_TRANSACTION_H
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
struct cp_settings_guard { char path[512]; int held; };
static int cp_settings_guard_begin(struct cp_settings_guard *g,const char *destination)
{
    if(g->held) { errno=EBUSY; return -1; }
    int n=snprintf(g->path,sizeof(g->path),"%s.cpl-lock",destination);
    if(n<0 || (size_t)n>=sizeof(g->path)) { errno=ENAMETOOLONG; return -1; }
    char parent[512]; memcpy(parent,g->path,(size_t)n+1);
    char *slash=strrchr(parent,'/');
    if(slash && slash!=parent) { *slash=0; if(mkdir(parent,0755) && errno!=EEXIST) return -1; }
    int fd=open(g->path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    if(fd<0) { if(errno==EEXIST) errno=EBUSY; return -1; }
    if(close(fd)) { int error=errno; unlink(g->path); errno=error; return -1; }
    g->held=1; return 0;
}
static void cp_settings_guard_end(struct cp_settings_guard *g)
{
    if(g->held) { unlink(g->path); g->held=0; }
}
#endif
