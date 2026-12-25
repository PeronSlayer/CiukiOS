/* Native Chrome startup and fallback writer, with only filesystem/service
 * boundaries replaced. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "src/shared/native_locations.h"
#include "sdk/netsurf/port/profile_argument.h"
static const char *profile_path;
static bool profile_requested, netsurf_log_named;
static bool ciuki_mail_view,test_requested;
static int ciuki_help_store,ciuki_browser_channel;
static const char *exit_reason;
static int (*ciuki_browser_web_argument)(const char *);
static int area_print_root(const char *arg) { (void)arg;assert(0);return -1; }
static int ciuki_help_arguments(const char *arg) { (void)arg;assert(0);return -1; }
static const char *ciuki_netsurf_log_path;
static unsigned service_calls, opened, created;
static int service_error;
static char actual_path[256];
static const char *output;
#define CIUKI_SYSTEM_LOG_USER 1u
#define CIUKI_NETSURF_LOG_MAX (64u*1024u)
static int ciuki_system_log_write(unsigned scope,const char *name,unsigned flags,const void *data,size_t size,unsigned limit)
{
    assert(scope==CIUKI_SYSTEM_LOG_USER && !strcmp(name,"NETSURF.LOG") && !flags && data && size && limit==CIUKI_NETSURF_LOG_MAX);
    service_calls++;errno=service_error;return service_error ? -1:0;
}
static int log_stat(const char *path,struct stat *st)
{
    memset(st,0,sizeof(*st));
    if(strstr(path,".LOG")) { errno=ENOENT; return -1; }
    st->st_mode=S_IFDIR;return 0;
}
static int log_mkdir(const char *path,mode_t mode)
{ (void)path;assert(mode==0700);created++;return 0; }
static int log_open(const char *path,int flags,mode_t mode)
{
    assert(mode==0666);snprintf(actual_path,sizeof(actual_path),"%s",path);opened++;
    return open(output,flags,0600);
}
static void ciuki_write_all(int fd,const void *bytes,size_t size)
{ assert(write(fd,bytes,size)==(ssize_t)size); }
#define stat(...) log_stat(__VA_ARGS__)
#define mkdir log_mkdir
#define open log_open
#include "chrome_paths_impl.h"
#include "chrome_arguments_impl.h"
#undef stat
#undef mkdir
#undef open
int main(int argc,char **argv)
{
    assert(argc==2);output=argv[1];
    const char *roots[]={"/Windows/Profiles/u000003e8","/CiukiOS/Users/CiukiUser"};
    for(unsigned root=0;root<2;root++)
        for(unsigned explicit=0;explicit<2;explicit++)
            for(unsigned error=0;error<3;error++) {
                assert(!setenv("USERPROFILE",roots[root],1));
                profile_requested=false;profile_path="/Documents/NetSurf";
                ciuki_netsurf_log_path="/system/logs/NETSURF.LOG";
                service_error=error==0 ? ENOSYS:error==1 ? ENODEV:0;
                opened=created=service_calls=0;actual_path[0]=0;
                char *args[]={"netsurf","--ciuki-profile=/private/print-profile","about:blank",NULL};
                int count=explicit ? 3:2;
                if(!explicit) {args[1]=args[2];args[2]=NULL;}
                assert(!native_arguments(&count,args) && count==2 && !strcmp(args[1],"about:blank") && !args[2]);
                assert(profile_requested==(explicit!=0));
                assert(!ciuki_mail_view && !test_requested && !ciuki_help_store && !ciuki_browser_channel && !exit_reason);
                if(explicit)assert(!strcmp(profile_path,"/private/print-profile"));
                else assert(profile_path==user_profile_path && strstr(profile_path,"/NetSurf"));
                netsurf_log("fallback-test\n");
                assert(service_calls==1 && !created);
                assert(opened==(service_error ? 1u:0u));
                if(service_error) {
                    char expected[256];snprintf(expected,sizeof(expected),"%s%s/NETSURF.LOG",roots[root],nl_name_profile_suffix(19,root!=0));
                    assert(!strcmp(actual_path,expected));
                }
            }
    FILE *f=fopen(output,"rb");assert(f);char text[4096]={0};assert(fread(text,1,sizeof(text)-1,f)>0);fclose(f);
    assert(strstr(text,"fallback-test\n"));
    puts("PASS native NetSurf explicit/default profile: ENOSYS/ENODEV per-user fallback, service success, both layouts");
}
