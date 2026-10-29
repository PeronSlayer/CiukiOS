/* Private durable storage for Internet preferences. SPDX-License-Identifier: MIT */
#ifndef CIUKI_INTERNET_STORAGE_H
#define CIUKI_INTERNET_STORAGE_H
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include "internet_options.h"
static inline int internet_load_file(const char *path,struct cp_internet_options *out)
{
    internet_defaults(out);FILE *f=fopen(path,"r");if(!f)return errno==ENOENT?0:-1;
    struct cp_internet_options parsed;internet_defaults(&parsed);
    char line[600];unsigned count=0;int bad=0;
    while(fgets(line,sizeof(line),f)) {
        size_t n=strlen(line);if(++count>32 || !n || (line[n-1]!='\n' && !feof(f))) { bad=1;break; }
        while(n && (line[n-1]=='\n' || line[n-1]=='\r'))line[--n]=0;
        if(!n || line[0]=='#')continue;
        char *value=strchr(line,'=');if(!value) { bad=1;break; }*value++=0;
        if(!strcmp(line,"home")) { if(strlen(value)>=sizeof(parsed.home)) { bad=1;break; }strcpy(parsed.home,value); }
        else if(!strcmp(line,"search")) { if(strlen(value)>=sizeof(parsed.search)) { bad=1;break; }strcpy(parsed.search,value); }
        else if(!strcmp(line,"proxy")) { if(strlen(value)>=sizeof(parsed.proxy)) { bad=1;break; }strcpy(parsed.proxy,value); }
        else if(!strcmp(line,"proxy_user") || !strcmp(line,"proxy_password") || !strcmp(line,"trusted") || !strcmp(line,"restricted")) {
            char *dest=!strcmp(line,"proxy_user")?parsed.proxy_user:!strcmp(line,"proxy_password")?parsed.proxy_password:!strcmp(line,"trusted")?parsed.trusted:parsed.restricted;
            size_t cap=!strncmp(line,"proxy_",6)?sizeof(parsed.proxy_user):sizeof(parsed.trusted);
            if(strlen(value)>=cap) { bad=1;break; }strcpy(dest,value);
        }
        else if(!strcmp(line,"scripts")) {
            if(strlen(value)!=4) { bad=1;break; }
            for(unsigned i=0;i<4;i++)if(value[i]!='0' && value[i]!='1')bad=1;else parsed.scripts[i]=(unsigned)(value[i]-'0');
        }
        else if(!strcmp(line,"port") || !strcmp(line,"cache_mb") || !strcmp(line,"history_days") || !strcmp(line,"bypass_local")) {
            char *end;unsigned long number=strtoul(value,&end,10);
            if(!*value || *end || number>65535) { bad=1;break; }
            if(!strcmp(line,"port"))parsed.port=(unsigned)number;else if(!strcmp(line,"cache_mb"))parsed.cache_mb=(unsigned)number;
            else if(!strcmp(line,"history_days"))parsed.history_days=(unsigned)number;else parsed.bypass_local=(unsigned)number;
        } else { bad=1;break; }
    }
    if(ferror(f))bad=1;
    if(fclose(f))bad=1;
    if(bad || !internet_valid(&parsed)) { errno=EINVAL;return -1; }
    *out=parsed;return 0;
}
static inline int internet_save_file(const char *path,const struct cp_internet_options *o)
{
    if(!internet_valid(o)) { errno=EINVAL;return -1; }
    char temporary[560],data[3072];
    int n=snprintf(temporary,sizeof(temporary),"%s.XXXXXX",path);
    if(n<0 || (size_t)n>=sizeof(temporary)) { errno=ENAMETOOLONG;return -1; }
    n=snprintf(data,sizeof(data),"home=%s\nsearch=%s\nproxy=%s\nport=%u\ncache_mb=%u\nhistory_days=%u\nproxy_user=%s\nproxy_password=%s\ntrusted=%s\nrestricted=%s\nbypass_local=%u\nscripts=%u%u%u%u\n",o->home,o->search,o->proxy,o->port,o->cache_mb,o->history_days,o->proxy_user,o->proxy_password,o->trusted,o->restricted,o->bypass_local,o->scripts[0],o->scripts[1],o->scripts[2],o->scripts[3]);
    if(n<0 || (size_t)n>=sizeof(data)) { errno=EFBIG;return -1; }
    int fd=mkstemp(temporary);if(fd<0)return -1;
    int error=0;size_t used=0;
    while(used<(size_t)n) { ssize_t wrote=write(fd,data+used,(size_t)n-used);if(wrote<0 && errno==EINTR)continue;if(wrote<=0) { error=wrote<0?errno:EIO;break; }used+=(size_t)wrote; }
    if(!error && fsync(fd))error=errno;
    if(close(fd) && !error)error=errno;
    if(!error && rename(temporary,path))error=errno;
    if(error) { unlink(temporary);errno=error;return -1; }
    return 0;
}
/* Global Internet policy may be shared, credentials never are. Both the
 * applet and browser use the same per-user proxy record. */
static inline int internet_proxy_path(char path[600],int create)
{
    const char *root=getenv("USERPROFILE");
    if(!root || strncmp(root,"/Windows/Profiles/",18) || !root[18] || strlen(root)>=96 || strstr(root,"/..")) { errno=EACCES;return -1; }
    snprintf(path,600,"%s/Application Data/NetSurf",root);
    if(create) {
        for(char *p=path+1;*p;p++)if(*p=='/') {
            *p=0;int error=mkdir(path,0700) && errno!=EEXIST;*p='/';if(error)return -1;
        }
        if(mkdir(path,0700) && errno!=EEXIST)return -1;
    }
    strcat(path,"/Proxy.cfg");return 0;
}
static inline int internet_load(const char *path,struct cp_internet_options *out)
{
    int result=internet_load_file(path,out);
    if(result || strcmp(path,INTERNET_OPTIONS_PATH))return result;
    out->proxy_user[0]=out->proxy_password[0]=0;
    char private_path[600];struct cp_internet_options credentials;
    if(!internet_proxy_path(private_path,0) && !internet_load_file(private_path,&credentials) &&
       !strcmp(credentials.proxy,out->proxy) && credentials.port==out->port) {
        strcpy(out->proxy_user,credentials.proxy_user);strcpy(out->proxy_password,credentials.proxy_password);
    }
    memset(&credentials,0,sizeof(credentials));return 0;
}
static inline int internet_save(const char *path,const struct cp_internet_options *o)
{
    if(strcmp(path,INTERNET_OPTIONS_PATH))return internet_save_file(path,o);
    if(!internet_valid(o)) { errno=EINVAL;return -1; }
    char private_path[600];
    if(internet_proxy_path(private_path,1)) {
        if(o->proxy_user[0] || o->proxy_password[0])return -1;
    } else if(internet_save_file(private_path,o))return -1;
    struct cp_internet_options policy=*o;policy.proxy_user[0]=policy.proxy_password[0]=0;
    return internet_save_file(path,&policy);
}
#endif
