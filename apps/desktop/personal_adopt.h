/* SPDX-License-Identifier: MIT
 * fx-settings-save-2: first-read migration of a per-user settings file over
 * POSIX calls. When the user's own copy does not exist yet, the copy an
 * earlier release kept elsewhere (the machine folder /system/settings, or
 * the program's former $HOME file) is adopted: copied to the user's location
 * through a temporary and a rename, never modified or removed at the source
 * (a machine file stays the default of the other users; a standard user may
 * not remove it anyway). The Windows 98 analogue is the default profile's
 * values becoming the user's own User.dat values at the first logon
 * (Windows 98 Resource Kit, chapter 31, HKEY_USERS\Default).
 * Returns 0 when the user's copy exists afterwards, -ENOENT when no source
 * exists, else -errno; the caller reads the user's copy, or the source when
 * the adoption failed (a read never fails because a write did). */
#ifndef CIUKI_PERSONAL_ADOPT_H
#define CIUKI_PERSONAL_ADOPT_H
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../sdk/private/machine_folders.h" /* fx-folderids */

#define DESK_ADOPT_MAX (256u*1024u)   /* settings files are small; anything larger is not one */
static inline int desk_personal_adopt(const char *user,const char *source)
{
    struct stat st;
    if (!user || !*user) return -EINVAL;
    if (!stat(user,&st)) return S_ISREG(st.st_mode) ? 0 : -EISDIR;
    if (errno!=ENOENT) return -errno;
    if (!source || !*source || !strcmp(source,user)) return -ENOENT;
    /* fx-folderids: a machine source in this session's SETTINGS folder. */
    char spelled[256]; source=ciuki_settings_path(source,spelled,sizeof(spelled));
    int in=open(source,O_RDONLY|O_CLOEXEC);
    if (in<0) return -errno;
    if (fstat(in,&st) || !S_ISREG(st.st_mode) || st.st_size<0 || (unsigned long long)st.st_size>DESK_ADOPT_MAX) {
        close(in); return -EINVAL;
    }
    char temporary[320];
    int n=snprintf(temporary,sizeof(temporary),"%s.%ld.adopt",user,(long)getpid());
    if (n<0 || (size_t)n>=sizeof(temporary)) { close(in); return -ENAMETOOLONG; }
    int out=open(temporary,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    if (out<0) { int e=-errno; close(in); return e; }
    /* 1 KiB: the helper is inlined into callers under the desktop's 4 KiB
     * frame limit (-Wframe-larger-than); a migration copies once per user. */
    char block[1024]; int e=0;
    for (;;) {
        ssize_t got=read(in,block,sizeof(block));
        if (got<0 && errno==EINTR) continue;
        if (got<0) { e=-errno; break; }
        if (!got) break;
        for (ssize_t done=0;done<got;) {
            ssize_t w=write(out,block+done,(size_t)(got-done));
            if (w<0 && errno==EINTR) continue;
            if (w<=0) { e=w<0 ? -errno : -EIO; break; }
            done+=w;
        }
        if (e) break;
    }
    close(in);
    if (!e && fsync(out)) e=-errno;
    if (close(out) && !e) e=-errno;
    if (!e && rename(temporary,user)) e=-errno;
    if (e) unlink(temporary);
    return e;
}
#endif
