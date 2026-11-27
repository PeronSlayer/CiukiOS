/* SPDX-License-Identifier: MIT -- My Documents redirection, independent of HOME. */
#ifndef CIUKI_DOCUMENTS_H
#define CIUKI_DOCUMENTS_H
#include "profile.h"
static inline int documents_record_at(char *out,size_t cap,const char *settings)
{
    const char *slash=strrchr(settings,'/');
    int n=slash ? snprintf(out,cap,"%.*s/documents.target",(int)(slash-settings),settings) : -1;
    return n<0 || (size_t)n>=cap ? -ENAMETOOLONG : 0;
}
static inline int documents_record(char *out,size_t cap)
{ return documents_record_at(out,cap,profile_settings()); }
static inline const char *documents_read_at(char path[161],const char *settings,const char *fallback)
{
    char record[200];
    if (documents_record_at(record,sizeof(record),settings)) return fallback;
    FILE *f=fopen(record,"rb"); if (!f) return fallback;
    size_t n=fread(path,1,161,f); int bad=ferror(f); fclose(f);
    if (bad || memchr(path,0,n) || n<2 || n==161 || path[0]!='/' || path[n-1]!='\n') return fallback;
    path[--n]=0;
    for (size_t i=0;i<n;i++) if ((unsigned char)path[i]<32 || path[i]=='\\') return fallback;
    return path;
}
static inline const char *profile_documents(char out[161])
{ return documents_read_at(out,profile_settings(),profile_home()); }
static inline int documents_set(const char *path)
{
    size_t n=strlen(path); struct stat st;
    if (!n || n>=160 || path[0]!='/') return -EINVAL;
    for (const unsigned char *c=(const unsigned char *)path;*c;c++) if (*c<32 || *c==127 || *c=='\\') return -EINVAL;
    if (stat(path,&st)) return -errno;
    if (!S_ISDIR(st.st_mode)) return -ENOTDIR;
    char record[200],temporary[224]; int e=documents_record(record,sizeof(record)); if (e) return e;
    FILE *f=NULL;
    for (unsigned i=0;i<1000;i++) {
        snprintf(temporary,sizeof(temporary),"%s.%u.new",record,i);
        f=fopen(temporary,"wx"); if (f || errno!=EEXIST) break;
    }
    if (!f) return -errno;
    if (fwrite(path,1,n,f)!=n || fputc('\n',f)==EOF || fflush(f)) e=-EIO;
    /* Explicit declarations avoid the kernel ABI's host unistd macro collision. */
    extern int fsync(int); extern int fileno(FILE *);
    if (!e && fsync(fileno(f))) e=-errno;
    if (fclose(f) && !e) e=-errno;
    if (!e && rename(temporary,record)) e=-errno;
    if (e) (void)remove(temporary);
    return e;
}
#endif
