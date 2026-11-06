/* SPDX-License-Identifier: MIT
 * PWL-like per-user list, protected by the existing profile ownership store.
 * Only one-way LM hashes are retained, as required by share-level SMB1. */
#include "share.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
void ns_wipe(void *p,size_t n) { volatile uint8_t *v=p;while (n--) *v++=0; }
static int location(char out[NS_PATH],unsigned slot)
{
#if defined(__CIUKIOS__) && !defined(__linux__)
    const char *profile=getenv("USERPROFILE");
    if (!profile || strncmp(profile,"/Windows/Profiles/",18) || !profile[18] ||
        strchr(profile+18,'/') || strstr(profile,"..")) { errno=EACCES;return -1; }
    if (snprintf(out,NS_PATH,"%s/Settings/Security",profile)>=NS_PATH) { errno=ENAMETOOLONG;return -1; }
#else
    const char *profile=getenv("NS_TEST_SECURITY");
    if (!profile || *profile!='/') { errno=EACCES;return -1; }
    if (snprintf(out,NS_PATH,"%s/Security",profile)>=NS_PATH) { errno=ENAMETOOLONG;return -1; }
#endif
    if (mkdir(out,0700) && errno!=EEXIST) return -1;
    size_t n=strlen(out);if (n+20>=NS_PATH) { errno=ENAMETOOLONG;return -1; }
    snprintf(out+n,NS_PATH-n,"/sharing.%u.pwl",slot);return 0;
}
int ns_secrets(const struct ns_config *in,struct ns_config *out,int write_record)
{
    int protected=0;for (unsigned i=0;i<NS_SHARES;i++) protected|=in->shares[i].present && (in->shares[i].read_set || in->shares[i].full_set);
    if (in->owner!=(uint32_t)getuid()) { errno=EACCES;return -1; }
    *out=*in;
    /* Even an unprotected configuration must never serialize stale hashes. */
    for (unsigned i=0;i<NS_SHARES;i++) { ns_wipe(out->shares[i].read_hash,16);ns_wipe(out->shares[i].full_hash,16); }
    if (!protected) return 0;
    char path[NS_PATH],temp[NS_PATH+8];if (location(path,in->generation&1u)) return -1;
    if (write_record) {
        snprintf(temp,sizeof(temp),"%s.tmp",path);int fd=open(temp,O_WRONLY|O_CREAT|O_TRUNC,0600);if (fd<0) return -1;
        size_t at=0;int error=0;
        while (at<sizeof(*in)) { ssize_t n=write(fd,(const uint8_t *)in+at,sizeof(*in)-at);if (n<0 && errno==EINTR) continue;if (n<=0) { error=n<0 ? errno : EIO;break; }at+=(size_t)n; }
        if (!error && fsync(fd)) error=errno;if (close(fd) && !error) error=errno;
        if (!error && rename(temp,path)) error=errno;
        if (!error && ns_durable(path)) error=errno;
        if (error) { unlink(temp);errno=error;return -1; }return 0;
    }
    struct ns_config *secret=malloc(sizeof(*secret)),*public=malloc(sizeof(*public));
    if (!secret || !public) { free(secret);free(public);return -1; }
    FILE *f=fopen(path,"rb");int error=0;
    if (!f) error=errno;
    else { if (fread(secret,1,sizeof(*secret),f)!=sizeof(*secret) || fgetc(f)!=EOF || ferror(f)) error=EIO;if (fclose(f) && !error) error=errno; }
    if (!error) {
        *public=*secret;
        for (unsigned i=0;i<NS_SHARES;i++) { ns_wipe(public->shares[i].read_hash,16);ns_wipe(public->shares[i].full_hash,16); }
        if (memcmp(public,out,sizeof(*out))) error=EACCES;
        else *out=*secret;
    }
    ns_wipe(secret,sizeof(*secret));ns_wipe(public,sizeof(*public));free(secret);free(public);
    if (error) { errno=error;return -1; }return 0;
}

const char *ns_cache_path(void)
{
    static char path[NS_PATH];const char *profile=getenv("USERPROFILE");
    if (!profile || strncmp(profile,"/Windows/Profiles/",18) || !profile[18] || strchr(profile+18,'/') || strstr(profile,"..") ||
        snprintf(path,sizeof(path),"%s/Settings/browse.cache",profile)>=(int)sizeof(path)) return NS_CACHE;
    return path;
}

int ns_durable(const char *path)
{
    int fd=open(path,O_RDONLY);if (fd<0) return -1;int error=fsync(fd) ? errno : 0;if (close(fd) && !error) error=errno;
#if !defined(__CIUKIOS__) || defined(__linux__)
    char parent[NS_PATH];if (strlen(path)>=sizeof(parent)) { errno=ENAMETOOLONG;return -1; }strcpy(parent,path);char *slash=strrchr(parent,'/');if (!slash) strcpy(parent,".");else if (slash==parent) slash[1]=0;else *slash=0;
    if (!error) { fd=open(parent,O_RDONLY);if (fd<0) error=errno;else { if (fsync(fd)) error=errno;if (close(fd) && !error) error=errno; } }
#endif
    /* Native FSYNC also flushes the volume's namespace metadata. */
    if (error) { errno=error;return -1; }return 0;
}
void ns_secrets_prune(const struct ns_config *c)
{
    for (unsigned i=0;i<NS_SHARES;i++) if (c->shares[i].present && (c->shares[i].read_set || c->shares[i].full_set)) return;
    for (unsigned slot=0;slot<2;slot++) { char path[NS_PATH];if (!location(path,slot)) (void)unlink(path); }
}
