/* SPDX-License-Identifier: MIT */
#include "offline_cache.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include "src/kernel/include/ciuki/sha256.h"
#include "apps/control/profile_lock.h"
#define CACHE_ENTRY_MAX (8u*1024u*1024u)
#ifdef CIUKI_HOST
#define cache_stat lstat
#define CACHE_READ_FLAGS (O_RDONLY|O_NOFOLLOW)
#else
/* The native FAT namespace exposes no POSIX symbolic-link operation. */
#define cache_stat stat
#define CACHE_READ_FLAGS O_RDONLY
#endif
static int directory(char *out,size_t cap,const char *profile)
{ int n=snprintf(out,cap,"%s",profile);if(n<0 || (size_t)n>=cap)return -1;return mkdir(out,0700) && errno!=EEXIST?-1:0; }
static int filename(char *out,size_t cap,const char *dir,const char *url)
{
    uint8_t digest[32];struct sha256_ctx hash;sha256_init(&hash);sha256_update(&hash,url,strlen(url));sha256_final(&hash,digest);
    size_t n=strlen(dir);if(n+70>=cap)return -1;memcpy(out,dir,n);out[n++]='/';
    for(unsigned i=0;i<32;i++){out[n++]="0123456789abcdef"[digest[i]>>4];out[n++]="0123456789abcdef"[digest[i]&15];}
    memcpy(out+n,".tif",5);return 0;
}
static int entry_name(const char *s)
{ if(strlen(s)!=68 || strcmp(s+64,".tif"))return 0;for(unsigned i=0;i<64;i++)if(!strchr("0123456789abcdef",s[i]))return 0;return 1; }
/* Serialize quota eviction/publication between browser processes. */
static __attribute__((noinline)) int reserve(const char *dir,size_t limit,size_t bytes)
{
    if(bytes>limit)return -1;
    for(;;) {
        DIR *d=opendir(dir);if(!d)return -1;
        size_t total=0;time_t oldest=0;char victim[640]={0};struct dirent *e;int failed=0;
        while((e=readdir(d)))if(entry_name(e->d_name)) {
            char path[640];struct stat st;int n=snprintf(path,sizeof(path),"%s/%s",dir,e->d_name);
            if(n<0 || (size_t)n>=sizeof(path) || cache_stat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<0) {failed=1;break;}
            if((uint64_t)st.st_size>SIZE_MAX-total) {failed=1;break;}total+=(size_t)st.st_size;
            if(!victim[0] || st.st_mtime<oldest) {oldest=st.st_mtime;strcpy(victim,path);}
        }
        closedir(d);if(failed)return -1;if(total<=limit-bytes)return 0;
        if(!victim[0] || unlink(victim))return -1;
    }
}
int ciuki_offline_begin(struct ciuki_offline_cache *c,const char *profile,const char *url,size_t limit)
{
    memset(c,0,sizeof(*c));c->denied=1;char dir[600];
    if(!profile || !*profile || !limit || limit>16u*1024u*1024u || strlen(url)>4096 || strchr(url,'\n') || strchr(url,'\r') ||
       directory(dir,sizeof(dir),profile) || filename(c->target,sizeof(c->target),dir,url))return -1;
    /* Retire only dead writers' partial records; other browser windows own
     * their temporary files until publication or cancellation. */
    DIR *old=opendir(dir);if(old) {
        struct dirent *entry;
        while((entry=readdir(old)))if(!strncmp(entry->d_name,".incoming-",10)) {
            char *end;long pid=strtol(entry->d_name+10,&end,10);
            if(pid>0 && *end=='-' && kill((pid_t)pid,0) && errno==ESRCH) {
                char stale[640];int n=snprintf(stale,sizeof(stale),"%s/%s",dir,entry->d_name);
                if(n>0 && (size_t)n<sizeof(stale))unlink(stale);
            }
        }
        closedir(old);
    }
    int n=snprintf(c->temporary,sizeof(c->temporary),"%s/.incoming-%ld-XXXXXX",dir,(long)getpid());if(n<0 || (size_t)n>=sizeof(c->temporary))return -1;
    int fd=mkstemp(c->temporary);if(fd<0)return -1;
    c->file=fdopen(fd,"w+b");if(!c->file) {close(fd);unlink(c->temporary);return -1;}
    c->quota=limit;c->limit=limit<CACHE_ENTRY_MAX?limit:CACHE_ENTRY_MAX;c->denied=0;
    /* Key stored too: verify hash collisions and refuse partial/foreign files. */
    n=fprintf(c->file,"Ciuki-TIF-1\n%s\n",url);if(n<0)c->denied=1;else c->bytes=(size_t)n;
    c->digest_at=ftell(c->file);
    if(fputs("0000000000000000000000000000000000000000000000000000000000000000\n",c->file)==EOF)c->denied=1;
    c->bytes+=65;c->payload_at=ftell(c->file);
    return c->denied?-1:0;
}
static int payload_digest(FILE *f,long at,char hex[65])
{
    if(fseek(f,at,SEEK_SET))return -1;
    struct sha256_ctx hash;sha256_init(&hash);unsigned char bytes[512];size_t n;
    while((n=fread(bytes,1,sizeof(bytes),f)))sha256_update(&hash,bytes,n);
    if(ferror(f))return -1;uint8_t digest[32];sha256_final(&hash,digest);sha256_hex(digest,hex);return 0;
}
static void append(struct ciuki_offline_cache *c,const void *p,size_t n)
{ if(c->file && !c->denied) {if(c->bytes>c->limit || n>c->limit-c->bytes || fwrite(p,1,n,c->file)!=n)c->denied=1;else c->bytes+=n;} }
void ciuki_offline_header(struct ciuki_offline_cache *c,const void *bytes,size_t n)
{
    const char *p=bytes;if(!c->file || c->denied)return;
    if(n>=5 && !memcmp(p,"HTTP/",5)) {if(n<12 || memcmp(p+9,"200",3)) {c->denied=1;unlink(c->target);}else append(c,"HTTP/1.0 200 OK\r\n",17);return;}
    /* Entity bytes have already been decoded; transport framing is rebuilt. */
    if((n>=15 && !strncasecmp(p,"Content-Length:",15)) || (n>=18 && !strncasecmp(p,"Transfer-Encoding:",18)) ||
       (n>=17 && !strncasecmp(p,"Content-Encoding:",17)) || (n>=11 && !strncasecmp(p,"Connection:",11)))return;
    if((n>=11 && !strncasecmp(p,"Set-Cookie:",11)) || (n>=5 && !strncasecmp(p,"Vary:",5)) ||
       (n>=17 && !strncasecmp(p,"WWW-Authenticate:",17))) {c->denied=1;unlink(c->target);return;}
    if(n>=14 && !strncasecmp(p,"Cache-Control:",14)) {
        if(n>8192){c->denied=1;return;}char *text=malloc(n+1);if(!text){c->denied=1;return;}
        for(size_t i=0;i<n;i++){unsigned x=(unsigned char)p[i];text[i]=(char)(x>='A'&&x<='Z'?x+32:x);}text[n]=0;
        int denied=strstr(text,"no-store") || strstr(text,"private") || strstr(text,"no-cache") || strstr(text,"must-revalidate");free(text);
        if(denied) {c->denied=1;unlink(c->target);return;}
    }
    append(c,p,n);
}
void ciuki_offline_data(struct ciuki_offline_cache *c,const void *p,size_t n) {append(c,p,n);}
static __attribute__((noinline)) int acquire(const char *dir,struct internet_profile_lock *lock)
{ return internet_profile_lock(dir,lock); }
void ciuki_offline_finish(struct ciuki_offline_cache *c,int complete)
{
    if(!c->file)return;
    int ok=complete && !c->denied && !fflush(c->file);char digest[65];
    if(ok && (payload_digest(c->file,c->payload_at,digest) || fseek(c->file,c->digest_at,SEEK_SET) ||
       fwrite(digest,1,64,c->file)!=64 || fflush(c->file) || fsync(fileno(c->file))))ok=0;
    if(fclose(c->file))ok=0;c->file=NULL;
    char dir[640];strcpy(dir,c->target);char *slash=strrchr(dir,'/');if(slash)*slash=0;else ok=0;
    struct internet_profile_lock lock={0};
    if(ok && acquire(dir,&lock))ok=0;
    if(ok) {
        /* The final quota is the configured disk quota, not entry limit. */
        if(reserve(dir,c->quota,c->bytes) || rename(c->temporary,c->target))ok=0;
        if(ok) {int fd=open(dir,O_RDONLY|O_DIRECTORY);if(fd>=0){(void)fsync(fd);close(fd);}}
    }
    internet_profile_unlock(&lock);if(!ok)unlink(c->temporary);
}
FILE *ciuki_offline_open(const char *profile,const char *url,size_t limit)
{
    char dir[600],path[640];if(!limit || !profile || directory(dir,sizeof(dir),profile) || filename(path,sizeof(path),dir,url))return NULL;
    int fd=open(path,CACHE_READ_FLAGS);if(fd<0)return NULL;
    struct stat st;if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<0 || (uint64_t)st.st_size>limit || (uint64_t)st.st_size>CACHE_ENTRY_MAX){close(fd);return NULL;}
    FILE *f=fdopen(fd,"rb");if(!f){close(fd);return NULL;}
    char *line=malloc(4100);if(!line){fclose(f);return NULL;}
    int valid=fgets(line,4100,f) && !strcmp(line,"Ciuki-TIF-1\n") && fgets(line,4100,f) && strlen(line)==strlen(url)+1 && !memcmp(line,url,strlen(url)) && line[strlen(url)]=='\n';
    free(line);if(!valid){fclose(f);return NULL;}
    char expected[66],digest[65];
    if(!fgets(expected,sizeof(expected),f) || strlen(expected)!=65 || expected[64]!='\n') {fclose(f);return NULL;}
    long at=ftell(f);
    if(payload_digest(f,at,digest) || memcmp(expected,digest,64) || fseek(f,at,SEEK_SET)){fclose(f);return NULL;}
    return f;
}
/* Explicit max-age freshness only. Without a usable lifetime, the browser
 * rechecks online. Stale copies remain available during Work Offline. */
int ciuki_offline_fresh(FILE *f)
{
    long at=ftell(f);char line[512];uint64_t lifetime=0,age=0;int allowed=1;
    while(fgets(line,sizeof(line),f)) {
        size_t n=strlen(line);if(!n || line[n-1]!='\n') {allowed=0;break;}
        if(!strcmp(line,"\r\n"))break;
        for(size_t i=0;i<n;i++)if(line[i]>='A' && line[i]<='Z')line[i]+=32;
        if(!strncmp(line,"cache-control:",14)) {
            if(strstr(line,"no-cache"))allowed=0;
            char *p=strstr(line,"max-age=");if(p) {p+=8;if(*p=='"')p++;char *end;unsigned long seconds=strtoul(p,&end,10);if(end!=p && seconds<=31536000)lifetime=seconds;}
        } else if(!strncmp(line,"age:",4)) {unsigned long seconds=strtoul(line+4,NULL,10);if(seconds>31536000)allowed=0;else age=seconds;}
        else if(!strncmp(line,"date:",5)) {
            /* RFC 9110 IMF-fixdate; invalid/obsolete forms force revalidation. */
            char week[4],month[4],zone[4];unsigned day,year,hour,minute,second;
            if(sscanf(line+5," %3[^,], %u %3s %u %u:%u:%u %3s",week,&day,month,&year,&hour,&minute,&second,zone)==8) {
                const char *months="janfebmaraprmayjunjulaugsepoctnovdec",*m=strstr(months,month);
                if(strlen(month)!=3 || !m || (m-months)%3 || year<1970 || year>9999 || day<1 || day>31 || hour>23 || minute>59 || second>60 || strcmp(zone,"gmt"))allowed=0;
                else {
                    /* Days from Gregorian civil date; independent of local TZ. */
                    int y=(int)year,mon=(int)(m-months)/3+1;y-=mon<=2;
                    int era=y/400;unsigned yo=(unsigned)(y-era*400),doy=(153u*(unsigned)(mon+(mon>2?-3:9))+2)/5+day-1;
                    int64_t days=(int64_t)era*146097+yo*365+yo/4-yo/100+doy-719468;
                    int64_t stamp=days*86400+hour*3600+minute*60+second;
                    struct stat st;if(fstat(fileno(f),&st))allowed=0;else if((int64_t)st.st_mtime>stamp && (uint64_t)((int64_t)st.st_mtime-stamp)>age)age=(uint64_t)((int64_t)st.st_mtime-stamp);
                }
            } else allowed=0;
        }
    }
    struct stat st;time_t now=time(NULL);if(fstat(fileno(f),&st) || now<st.st_mtime || now<=0)allowed=0;
    else age+=(uint64_t)(now-st.st_mtime);
    if(ferror(f) || fseek(f,at,SEEK_SET))return 0;
    return allowed && lifetime>age;
}
