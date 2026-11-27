/* Private MS-DOS mode record and DFM1 migration helpers. DFP4 embeds this
 * record in the program profile; DFM1 files are read only for older profiles.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_DOSMODE_SETTINGS_H
#define CIUKI_DOSBOX_DOSMODE_SETTINGS_H
#include "settings.h"
#include "autorun.h"
#include <stdint.h>
#include <fcntl.h>

#define DOSBOX_DOSMODE_MAGIC 0x314d4644u /* DFM1 */
#define DOSBOX_DOSMODE_TEXT 1024u        /* each of CONFIG.SYS and AUTOEXEC.BAT, NUL included */
#define DOSBOX_DOSMODE_LINES 24u         /* per file */
#define DOSBOX_DOSMODE_CONFIG_LINE 127u  /* a DOS CONFIG.SYS line */

struct dosbox_dosmode {
    uint32_t magic;
    char key[97];
    uint32_t enabled, warn, custom;   /* custom: 0 current configuration, 1 a new one */
    char config[DOSBOX_DOSMODE_TEXT], autoexec[DOSBOX_DOSMODE_TEXT];
};

static inline void dosbox_dosmode_default(struct dosbox_dosmode *p, const char *key)
{
    memset(p,0,sizeof(*p)); p->magic=DOSBOX_DOSMODE_MAGIC; p->warn=1;
    snprintf(p->key,sizeof(p->key),"%s",key ? key : "");
}
static inline int dosbox_dosmode_path(const char *key, char *path, size_t size)
{
    uint64_t hash=UINT64_C(14695981039346656037);
    for (const unsigned char *s=(const unsigned char *)key;*s;s++) { hash^=*s; hash*=UINT64_C(1099511628211); }
    int n=dosbox_settings_spell(snprintf(path,size,DOSBOX_SETTINGS_DIR "/dos-mode-%016llx.cfg",(unsigned long long)hash),path,size);
    if (n<0 || (size_t)n>=size) { errno=ENAMETOOLONG; return -1; }
    return 0;
}
/* 0, or the 1-based line that is too long, untypable or past the line count;
 * -1 without a terminating NUL. Printable ASCII and LF only: every
 * character the DOS Box types (autorun.h dosbox_key_for) and nothing else. */
static inline int dosbox_dosmode_text_error(const char *text, size_t line_max)
{
    if (!memchr(text,0,DOSBOX_DOSMODE_TEXT)) return -1;
    unsigned line=1, newlines=0; size_t length=0;
    for (const char *s=text;*s;s++) {
        /* A final newline after the last line is allowed. */
        if (*s=='\n') { if (++newlines>DOSBOX_DOSMODE_LINES) return (int)line+1; line++; length=0; continue; }
        if (line>DOSBOX_DOSMODE_LINES) return (int)line;
        int shift;
        if ((unsigned char)*s<32 || (unsigned char)*s>126 || !dosbox_key_for(*s,&shift) || ++length>line_max) return (int)line;
    }
    return 0;
}
static inline int dosbox_dosmode_default_record(const struct dosbox_dosmode *p)
{ return !p->enabled && p->warn && !p->custom && !p->config[0] && !p->autoexec[0]; }
static inline int dosbox_dosmode_valid(const struct dosbox_dosmode *p)
{
    if (p->magic!=DOSBOX_DOSMODE_MAGIC || !memchr(p->key,0,sizeof(p->key)) || !p->key[0] ||
        p->enabled>1 || p->warn>1 || p->custom>1) return 0;
    /* The DOS prompt itself is never a single-application program: Restart
     * in MS-DOS mode (Shut Down) is its MS-DOS mode. */
    if (p->enabled && p->key[0]=='@') return 0;
    return !dosbox_dosmode_text_error(p->config,DOSBOX_DOSMODE_CONFIG_LINE) &&
           !dosbox_dosmode_text_error(p->autoexec,DOSBOX_COMMAND_MAX);
}
/* 1 loaded, 0 missing, -1 invalid/I/O. The caller keeps the defaults. */
static inline int dosbox_dosmode_load(struct dosbox_dosmode *p)
{
    char path[192]; struct dosbox_dosmode next;
    if (dosbox_dosmode_path(p->key,path,sizeof(path))) return -1;
    FILE *f=fopen(path,"rb"); if (!f) return errno==ENOENT ? 0 : -1;
    size_t n=fread(&next,1,sizeof(next),f);
    int extra=fgetc(f), error=ferror(f), close_error=fclose(f);
    if (n!=sizeof(next) || extra!=EOF || error || close_error || !dosbox_dosmode_valid(&next) || strcmp(next.key,p->key)) {
        errno=EINVAL; return -1;
    }
    *p=next; return 1;
}
/* Atomic replace, as dosbox_profile_save; a default record removes the file
 * (nothing to remember). A record of another key at this hash is refused. */
static inline int dosbox_dosmode_save(const struct dosbox_dosmode *p)
{
    if (!dosbox_dosmode_valid(p)) { errno=EINVAL; return -1; }
    char path[192],temp[224];
    if (dosbox_dosmode_path(p->key,path,sizeof(path))) return -1;
    FILE *old=fopen(path,"rb");
    if (old) {
        struct dosbox_dosmode previous;
        size_t n=fread(&previous,1,sizeof(previous),old); int error=ferror(old); fclose(old);
        if (error) { errno=EIO; return -1; }
        if (n==sizeof(previous) && memchr(previous.key,0,sizeof(previous.key)) && strcmp(previous.key,p->key)) {
            errno=EEXIST; return -1;
        }
    } else if (errno!=ENOENT) return -1;
    if (dosbox_dosmode_default_record(p)) return unlink(path) && errno!=ENOENT ? -1 : 0;
    char folder[96];
    if (mkdir(dosbox_settings_dir(folder,sizeof(folder)),0755) && errno!=EEXIST) return -1;
    snprintf(temp,sizeof(temp),"%s.tmp.%lu",path,(unsigned long)getpid());
    int fd=open(temp,O_WRONLY|O_CREAT|O_EXCL,0600); if (fd<0) return -1;
    const unsigned char *bytes=(const unsigned char *)p; size_t at=0;
    while (at<sizeof(*p)) {
        ssize_t n=write(fd,bytes+at,sizeof(*p)-at);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) { int e=n<0 ? errno : EIO; close(fd); unlink(temp); errno=e; return -1; }
        at+=(size_t)n;
    }
    if (fsync(fd)) { int e=errno; close(fd); unlink(temp); errno=e; return -1; }
    if (close(fd)) { int e=errno; unlink(temp); errno=e; return -1; }
    if (rename(temp,path)) { int e=errno; unlink(temp); errno=e; return -1; }
    return 0;
}

#endif
