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
#include "../desktop/personal_dir.h"
#include "../desktop/profile.h"
#include "../../sdk/private/machine_folders.h" /* fx-folderids */
static __attribute__((unused,noinline)) int internet_load_file(const char *path,struct cp_internet_options *out)
{
    char spelled[160];path=ciuki_settings_path(path,spelled,sizeof(spelled)); /* fx-folderids: INTERNET_OPTIONS_PATH per session */
    internet_defaults(out);FILE *f=fopen(path,"r");if(!f)return errno==ENOENT?0:-1;
    struct cp_internet_options *parsed=calloc(1,sizeof(*parsed));if(!parsed) { fclose(f);return -1; }internet_defaults(parsed);
    char line[1024];unsigned count=0;int bad=0;
    while(fgets(line,sizeof(line),f)) {
        size_t n=strlen(line);if(++count>128 || !n || (line[n-1]!='\n' && !feof(f))) { bad=1;break; }
        while(n && (line[n-1]=='\n' || line[n-1]=='\r'))line[--n]=0;
        if(!n || line[0]=='#')continue;
        char *value=strchr(line,'=');if(!value) { bad=1;break; }*value++=0;
        if(!strcmp(line,"home")) { if(strlen(value)>=sizeof(parsed->home)) { bad=1;break; }strcpy(parsed->home,value); }
        else if(!strcmp(line,"search")) { if(strlen(value)>=sizeof(parsed->search)) { bad=1;break; }strcpy(parsed->search,value); }
        else if(!strcmp(line,"proxy")) { if(strlen(value)>=sizeof(parsed->proxy)) { bad=1;break; }strcpy(parsed->proxy,value); }
        else if(!strcmp(line,"proxy_user") || !strcmp(line,"proxy_password") || !strcmp(line,"trusted") || !strcmp(line,"restricted") || !strcmp(line,"blocked") || !strcmp(line,"approved")) {
            char *dest=!strcmp(line,"proxy_user")?parsed->proxy_user:!strcmp(line,"proxy_password")?parsed->proxy_password:!strcmp(line,"trusted")?parsed->trusted:!strcmp(line,"blocked")?parsed->blocked:!strcmp(line,"approved")?parsed->approved:parsed->restricted;
            size_t cap=!strncmp(line,"proxy_",6)?sizeof(parsed->proxy_user):sizeof(parsed->trusted);
            if(strlen(value)>=cap) { bad=1;break; }strcpy(dest,value);
        }
        else if(!strcmp(line,"scripts") || !strcmp(line,"cookies") || !strcmp(line,"forms") || !strcmp(line,"downloads")) {
            unsigned *bits=!strcmp(line,"scripts")?parsed->scripts:!strcmp(line,"cookies")?parsed->cookies:!strcmp(line,"forms")?parsed->forms:parsed->downloads;
            if(strlen(value)!=4) { bad=1;break; }
            for(unsigned i=0;i<4;i++)if(value[i]!='0' && value[i]!='1')bad=1;else bits[i]=(unsigned)(value[i]-'0');
        }
        else if((!strncmp(line,"rating_path",11) && strlen(line)==12 && line[11]>='0' && (unsigned char)line[11]<'0'+PICS_SERVICES) ||
                (!strncmp(line,"rating_settings",15) && strlen(line)==16 && line[15]>='0' && (unsigned char)line[15]<'0'+PICS_SERVICES)) {
            unsigned index=(unsigned)(line[strlen(line)-1]-'0');int settings=!strncmp(line,"rating_settings",15);
            char *dest=settings?parsed->rating_settings[index]:parsed->rating_paths[index];
            size_t cap=settings?sizeof(parsed->rating_settings[index]):sizeof(parsed->rating_paths[index]);
            if(strlen(value)>=cap) { bad=1;break; }strcpy(dest,value);
        }
        else if(!strcmp(line,"ratings")) {
            if(strlen(value)!=4) { bad=1;break; }
            for(unsigned i=0;i<4;i++)if(value[i]<'0' || value[i]>'4')bad=1;else parsed->ratings[i]=(unsigned)(value[i]-'0');
        }
        /* fx-bc-nw5: the remaining IE 5 options. Older files lack them and
         * keep internet_defaults(); unknown keys stay an error. */
        else if(!strcmp(line,"languages") || !strcmp(line,"user_css") || !strcmp(line,"secure_proxy") || !strcmp(line,"proxy_exceptions")) {
            char *dest=!strcmp(line,"languages")?parsed->languages:!strcmp(line,"user_css")?parsed->user_css:!strcmp(line,"secure_proxy")?parsed->secure_proxy:parsed->proxy_exceptions;
            size_t cap=!strcmp(line,"languages")?sizeof(parsed->languages):!strcmp(line,"user_css")?sizeof(parsed->user_css):!strcmp(line,"secure_proxy")?sizeof(parsed->secure_proxy):sizeof(parsed->proxy_exceptions);
            if(strlen(value)>=cap) { bad=1;break; }strcpy(dest,value);
        }
        else if(!strcmp(line,"pac_url") || !strcmp(line,"dial_entry") || !strcmp(line,"cache_folder")) {
            char *dest=!strcmp(line,"pac_url")?parsed->pac_url:!strcmp(line,"cache_folder")?parsed->cache_folder:parsed->dial_entry;
            size_t cap=!strcmp(line,"pac_url")?sizeof(parsed->pac_url):!strcmp(line,"cache_folder")?sizeof(parsed->cache_folder):sizeof(parsed->dial_entry);
            if(strlen(value)>=cap) {bad=1;break;}strcpy(dest,value);
        }
        else if(!strcmp(line,"auto_dial") || !strcmp(line,"work_offline") || !strcmp(line,"cache_check")) {
            if(strlen(value)!=1 || *value<'0' || *value>(!strcmp(line,"cache_check")?'3':'1')) {bad=1;break;}
            if(!strcmp(line,"auto_dial"))parsed->auto_dial=(unsigned)(*value-'0');else if(!strcmp(line,"cache_check"))parsed->cache_check=(unsigned)(*value-'0');else parsed->work_offline=(unsigned)(*value-'0');
        }
        else if(!strcmp(line,"logon")) {
            if(strlen(value)!=4) { bad=1;break; }
            for(unsigned i=0;i<4;i++)if(value[i]!='0' && value[i]!='1')bad=1;else parsed->logon[i]=(unsigned)(value[i]-'0');
        }
        else if(!strcmp(line,"text_color") || !strcmp(line,"background_color") || !strcmp(line,"link_color") || !strcmp(line,"visited_color") || !strcmp(line,"hover_color")) {
            char *end;unsigned long rgb=strtoul(value,&end,16);
            if(strlen(value)!=6 || *end || rgb>0xffffff) { bad=1;break; }
            unsigned *dest=!strcmp(line,"text_color")?&parsed->text_color:!strcmp(line,"background_color")?&parsed->background_color:
                           !strcmp(line,"link_color")?&parsed->link_color:!strcmp(line,"visited_color")?&parsed->visited_color:&parsed->hover_color;
            *dest=(unsigned)rgb;
        }
        else if(!strcmp(line,"windows_colors") || !strcmp(line,"use_hover") || !strcmp(line,"ignore_colors") || !strcmp(line,"ignore_font_styles") ||
                !strcmp(line,"ignore_font_sizes") || !strcmp(line,"font_family") || !strcmp(line,"font_size") || !strcmp(line,"secure_port") ||
                !strcmp(line,"same_proxy") || !strcmp(line,"show_pictures") || !strcmp(line,"play_animations") || !strcmp(line,"print_backgrounds") ||
                !strcmp(line,"underline_links") || !strcmp(line,"address_search")) {
            static const char *const keys[]={"windows_colors","use_hover","ignore_colors","ignore_font_styles","ignore_font_sizes","font_family","font_size",
                "secure_port","same_proxy","show_pictures","play_animations","print_backgrounds","underline_links","address_search"};
            unsigned *fields[]={&parsed->windows_colors,&parsed->use_hover,&parsed->ignore_colors,&parsed->ignore_font_styles,&parsed->ignore_font_sizes,
                &parsed->font_family,&parsed->font_size,&parsed->secure_port,&parsed->same_proxy,&parsed->show_pictures,&parsed->play_animations,
                &parsed->print_backgrounds,&parsed->underline_links,&parsed->address_search};
            char *end;unsigned long number=strtoul(value,&end,10);
            if(!*value || *end || number>65535) { bad=1;break; }
            for(unsigned i=0;i<sizeof(keys)/sizeof(keys[0]);i++)if(!strcmp(line,keys[i]))*fields[i]=(unsigned)number;
        }
        else if(!strcmp(line,"port") || !strcmp(line,"cache_mb") || !strcmp(line,"history_days") || !strcmp(line,"bypass_local") || !strcmp(line,"advisor") || !strcmp(line,"unrated")) {
            char *end;unsigned long number=strtoul(value,&end,10);
            if(!*value || *end || number>65535) { bad=1;break; }
            if(!strcmp(line,"port"))parsed->port=(unsigned)number;else if(!strcmp(line,"cache_mb"))parsed->cache_mb=(unsigned)number;
            else if(!strcmp(line,"history_days"))parsed->history_days=(unsigned)number;else if(!strcmp(line,"bypass_local"))parsed->bypass_local=(unsigned)number;
            else if(!strcmp(line,"advisor"))parsed->advisor=(unsigned)number;else parsed->unrated=(unsigned)number;
        } else { bad=1;break; }
    }
    if(ferror(f))bad=1;
    if(fclose(f))bad=1;
    if(bad || !internet_valid(parsed)) { free(parsed);errno=EINVAL;return -1; }
    *out=*parsed;free(parsed);return 0;
}
static inline int internet_save_file(const char *path,const struct cp_internet_options *o)
{
    if(!internet_valid(o)) { errno=EINVAL;return -1; }
    char spelled[160];path=ciuki_settings_path(path,spelled,sizeof(spelled)); /* fx-folderids */
    char temporary[560];
    char *data=calloc(1,16384);if(!data)return -1;
    int n=snprintf(temporary,sizeof(temporary),"%s.XXXXXX",path);
    if(n<0 || (size_t)n>=sizeof(temporary)) { free(data);errno=ENAMETOOLONG;return -1; }
    n=snprintf(data,16384,"home=%s\nsearch=%s\nproxy=%s\nport=%u\ncache_mb=%u\nhistory_days=%u\nproxy_user=%s\nproxy_password=%s\ntrusted=%s\nrestricted=%s\nbypass_local=%u\nscripts=%u%u%u%u\ncookies=%u%u%u%u\nforms=%u%u%u%u\ndownloads=%u%u%u%u\nblocked=%s\n",o->home,o->search,o->proxy,o->port,o->cache_mb,o->history_days,o->proxy_user,o->proxy_password,o->trusted,o->restricted,o->bypass_local,o->scripts[0],o->scripts[1],o->scripts[2],o->scripts[3],o->cookies[0],o->cookies[1],o->cookies[2],o->cookies[3],o->forms[0],o->forms[1],o->forms[2],o->forms[3],o->downloads[0],o->downloads[1],o->downloads[2],o->downloads[3],o->blocked);
    if(n<0 || (size_t)n>=16384) { free(data);errno=EFBIG;return -1; }
    int added=snprintf(data+n,16384-(size_t)n,"approved=%s\nadvisor=%u\nunrated=%u\nratings=%u%u%u%u\n",o->approved,o->advisor,o->unrated,o->ratings[0],o->ratings[1],o->ratings[2],o->ratings[3]);
    if(added<0 || (size_t)added>=16384-(size_t)n) { free(data);errno=EFBIG;return -1; }n+=added;
    for(unsigned i=0;i<PICS_SERVICES;i++) {
        added=snprintf(data+n,16384-(size_t)n,"rating_path%u=%s\nrating_settings%u=%s\n",i,o->rating_paths[i],i,o->rating_settings[i]);
        if(added<0 || (size_t)added>=16384-(size_t)n) { free(data);errno=EFBIG;return -1; }n+=added;
    }
    added=snprintf(data+n,16384-(size_t)n,"languages=%s\nlogon=%u%u%u%u\nwindows_colors=%u\ntext_color=%06x\nbackground_color=%06x\nlink_color=%06x\n"
        "visited_color=%06x\nhover_color=%06x\nuse_hover=%u\nignore_colors=%u\nignore_font_styles=%u\nignore_font_sizes=%u\nuser_css=%s\n"
        "font_family=%u\nfont_size=%u\nsecure_proxy=%s\nsecure_port=%u\nsame_proxy=%u\nproxy_exceptions=%s\nshow_pictures=%u\n"
        "play_animations=%u\nprint_backgrounds=%u\nunderline_links=%u\naddress_search=%u\n",
        o->languages,o->logon[0],o->logon[1],o->logon[2],o->logon[3],o->windows_colors,o->text_color,o->background_color,o->link_color,
        o->visited_color,o->hover_color,o->use_hover,o->ignore_colors,o->ignore_font_styles,o->ignore_font_sizes,o->user_css,
        o->font_family,o->font_size,o->secure_proxy,o->secure_port,o->same_proxy,o->proxy_exceptions,o->show_pictures,
        o->play_animations,o->print_backgrounds,o->underline_links,o->address_search);
    if(added<0 || (size_t)added>=16384-(size_t)n) { free(data);errno=EFBIG;return -1; }n+=added;
    added=snprintf(data+n,16384-(size_t)n,"pac_url=%s\ndial_entry=%s\nauto_dial=%u\nwork_offline=%u\ncache_folder=%s\ncache_check=%u\n",o->pac_url,o->dial_entry,o->auto_dial,o->work_offline,o->cache_folder,o->cache_check);
    if(added<0 || (size_t)added>=16384-(size_t)n) {free(data);errno=EFBIG;return -1;}n+=added;
    int fd=mkstemp(temporary);if(fd<0) { free(data);return -1; }
    int error=0;size_t used=0;
    while(used<(size_t)n) { ssize_t wrote=write(fd,data+used,(size_t)n-used);if(wrote<0 && errno==EINTR)continue;if(wrote<=0) { error=wrote<0?errno:EIO;break; }used+=(size_t)wrote; }
    if(!error && fsync(fd))error=errno;
    if(close(fd) && !error)error=errno;
    if(!error && rename(temporary,path))error=errno;
    free(data);
    if(error) { unlink(temporary);errno=error;return -1; }
    return 0;
}
/* Global Internet policy may be shared, credentials never are. Both the
 * applet and browser use the same per-user proxy record. */
static inline int internet_proxy_path(char path[600],int create)
{
    const char *root=getenv("USERPROFILE");
    /* fx-layout L5: a native session's roaming application data
     * (contract folder 16); layout 0 keeps <profile>/Application Data. */
    int native=profile_native(profile_root_path());
    if(!native && (!root || strncmp(root,"/Windows/Profiles/",18) || !root[18] || strlen(root)>=96 || strstr(root,"/.."))) { errno=EACCES;return -1; }
    snprintf(path,600,"%s%s/NetSurf",root,nl_name_profile_suffix(16,native));
    if(create) {
        for(char *p=path+1;*p;p++)if(*p=='/') {
            *p=0;int error=mkdir(path,0700) && errno!=EEXIST;*p='/';if(error)return -1;
        }
        if(mkdir(path,0700) && errno!=EEXIST)return -1;
    }
    strcat(path,"/Proxy.cfg");return 0;
}
/* fx-settings-save: Internet Options are per user, like Internet Explorer's
 * HKCU\Software\Microsoft\Windows\CurrentVersion\Internet Settings (home
 * page, proxy, cache, history, the zone lists and their settings: zones
 * are per user unless the Security_HKLM_only policy is set, KB 182569).
 * Content Advisor stays per machine (HKLM ...\Policies\Ratings) and only an
 * administrator changes it. INTERNET_OPTIONS_PATH is the machine file: the
 * defaults every user starts from and the Content Advisor policy. The
 * user's own file is <personal directory>/internet.cfg (personal_dir.h);
 * on the first read in a profile it is created from the machine values. */
static inline const char *internet_user_path(char out[600])
{ return desk_personal_path(out,600,"internet.cfg"); }
static inline void internet_machine_fields(struct cp_internet_options *to,const struct cp_internet_options *from)
{
    to->advisor=from->advisor; to->unrated=from->unrated;
    memcpy(to->ratings,from->ratings,sizeof(to->ratings));
    memcpy(to->approved,from->approved,sizeof(to->approved));
    memcpy(to->rating_paths,from->rating_paths,sizeof(to->rating_paths));
    memcpy(to->rating_settings,from->rating_settings,sizeof(to->rating_settings));
}
static inline int internet_machine_changed(const struct cp_internet_options *a,const struct cp_internet_options *b)
{
    return a->advisor!=b->advisor || a->unrated!=b->unrated || memcmp(a->ratings,b->ratings,sizeof(a->ratings)) ||
           strcmp(a->approved,b->approved) || memcmp(a->rating_paths,b->rating_paths,sizeof(a->rating_paths)) ||
           memcmp(a->rating_settings,b->rating_settings,sizeof(a->rating_settings));
}
static __attribute__((unused,noinline)) int internet_load(const char *path,struct cp_internet_options *out)
{
    int result=internet_load_file(path,out);
    if(result) { out->policy_error=1;return result; }
    if(strcmp(path,INTERNET_OPTIONS_PATH))return 0;
    char user[600];
    if(internet_user_path(user)) {
        struct cp_internet_options *own=calloc(1,sizeof(*own));if(!own)return -1;
        struct stat st;
        if(stat(user,&st)) {
            /* First read in this profile: adopt the machine values. */
            if(errno==ENOENT) { *own=*out;own->proxy_user[0]=own->proxy_password[0]=0;(void)internet_save_file(user,own); }
        } else if(!internet_load_file(user,own)) {
            internet_machine_fields(own,out);*out=*own;
        }
        /* An unreadable or damaged own file leaves the machine values. */
        memset(own,0,sizeof(*own));free(own);
    }
    out->proxy_user[0]=out->proxy_password[0]=0;
    char private_path[600];struct cp_internet_options *credentials=calloc(1,sizeof(*credentials));if(!credentials)return -1;
    if(!internet_proxy_path(private_path,0) && !internet_load_file(private_path,credentials) &&
       !strcmp(credentials->proxy,out->proxy) && credentials->port==out->port) {
        strcpy(out->proxy_user,credentials->proxy_user);strcpy(out->proxy_password,credentials->proxy_password);
    }
    memset(credentials,0,sizeof(*credentials));free(credentials);return 0;
}
/* The user's options go to the user's file; the machine file is written
 * only when a Content Advisor field changed (an administrator: the Control
 * Panel refuses the change for other accounts, and the kernel the write),
 * keeping its own defaults for the other fields. A process without a
 * session profile writes the machine file, as before. */
static inline int internet_save(const char *path,const struct cp_internet_options *o)
{
    if(strcmp(path,INTERNET_OPTIONS_PATH))return internet_save_file(path,o);
    if(!internet_valid(o)) { errno=EINVAL;return -1; }
    char private_path[600];
    if(internet_proxy_path(private_path,1)) {
        if(o->proxy_user[0] || o->proxy_password[0])return -1;
    } else if(internet_save_file(private_path,o))return -1;
    struct cp_internet_options *policy=malloc(sizeof(*policy));if(!policy)return -1;*policy=*o;policy->proxy_user[0]=policy->proxy_password[0]=0;
    char user[600];int result;
    if(!internet_user_path(user)) result=internet_save_file(path,policy);
    else if(!(result=internet_save_file(user,policy))) {
        struct cp_internet_options *machine=calloc(1,sizeof(*machine));
        if(!machine) result=-1;
        else {
            if(internet_load_file(path,machine)) internet_defaults(machine);
            if(internet_machine_changed(machine,policy)) { internet_machine_fields(machine,policy);result=internet_save_file(path,machine); }
            memset(machine,0,sizeof(*machine));free(machine);
        }
    }
    int error=errno;memset(policy,0,sizeof(*policy));free(policy);errno=error;return result;
}
#endif
