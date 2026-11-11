/* Cross-process browser window names (fx-bc-nw5). SPDX-License-Identifier: GPL-2.0-only
 * See window_names.h. Writes are atomic (temporary file then rename) so a
 * reader never sees a partial entry or command. */
#include "window_names.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
int getentropy(void *,size_t);
#define MAGIC "CiukiWindowName1"
#define COMMAND "CiukiWindowCommand1"
static int directory(const char *profile,char *out,size_t cap)
{
    int n=snprintf(out,cap,"%s/Windows",profile);
    if(n<0 || (size_t)n>=cap) { errno=ENAMETOOLONG;return -1; }
    if(mkdir(out,0700) && errno!=EEXIST)return -1;
    return 0;
}
static bool alive(long pid) { return pid>0 && (pid==(long)getpid() || !kill((pid_t)pid,0) || errno!=ESRCH); }
bool ciuki_window_handle_valid(const char *h)
{
    if(!h || strlen(h)!=CIUKI_WINDOW_HANDLE-1)return false;
    for(const char *p=h;*p;p++)if(!((*p>='0'&&*p<='9')||(*p>='a'&&*p<='f')))return false;
    return true;
}
/* Names are arbitrary text in HTML; bound them and keep them one line. */
bool ciuki_window_name_valid(const char *s)
{
    if(!s || strlen(s)>=CIUKI_WINDOW_NAME)return false;
    for(const unsigned char *p=(const void *)s;*p;p++)if(*p<32 || *p==127)return false;
    return true;
}
int ciuki_window_handle(char handle[CIUKI_WINDOW_HANDLE])
{
    unsigned char random[8];if(getentropy(random,sizeof(random)))return -1;
    for(unsigned i=0;i<8;i++)snprintf(handle+2*i,3,"%02x",random[i]);
    return 0;
}
static int publish(const char *folder,const char *name,const char *text)
{
    char temporary[700],final[700];
    int a=snprintf(temporary,sizeof(temporary),"%s/.tmp-XXXXXX",folder),b=snprintf(final,sizeof(final),"%s/%s",folder,name);
    if(a<0 || b<0 || (size_t)a>=sizeof(temporary) || (size_t)b>=sizeof(final)) { errno=ENAMETOOLONG;return -1; }
    int fd=mkstemp(temporary);if(fd<0)return -1;
    size_t n=strlen(text);int error=write(fd,text,n)!=(ssize_t)n;
    if(close(fd))error=1;
    if(error || rename(temporary,final)) { unlink(temporary);if(!errno)errno=EIO;return -1; }
    return 0;
}
int ciuki_window_register(const char *profile,const struct ciuki_window_entry *e)
{
    char folder[640],text[CIUKI_WINDOW_NAME+96],name[32];
    if(!ciuki_window_handle_valid(e->handle) || !ciuki_window_name_valid(e->name)) { errno=EINVAL;return -1; }
    if(directory(profile,folder,sizeof(folder)))return -1;
    snprintf(text,sizeof(text),MAGIC "\n%s\n%u\n%s\n",e->handle,e->script?1u:0u,e->name);
    snprintf(name,sizeof(name),"W-%ld",(long)getpid());
    return publish(folder,name,text);
}
void ciuki_window_unregister(const char *profile)
{
    char folder[640],path[700];if(directory(profile,folder,sizeof(folder)))return;
    snprintf(path,sizeof(path),"%s/W-%ld",folder,(long)getpid());unlink(path);
    /* Commands nobody will read any more. */
    DIR *d=opendir(folder);if(!d)return;
    char prefix[40];snprintf(prefix,sizeof(prefix),"M-%ld-",(long)getpid());
    struct dirent *x;while((x=readdir(d)))if(!strncmp(x->d_name,prefix,strlen(prefix))) { snprintf(path,sizeof(path),"%s/%s",folder,x->d_name);unlink(path); }
    closedir(d);
}
static int read_small(const char *path,char *out,size_t cap)
{
    int fd=open(path,O_RDONLY);if(fd<0)return -1;
    struct stat st;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<0 || (size_t)st.st_size>=cap) { close(fd);return -1; }
    ssize_t n=read(fd,out,cap-1);close(fd);
    if(n<0)return -1;
    out[n]=0;return (int)n;
}
static int parse_entry(char *text,struct ciuki_window_entry *e)
{
    char *line[4];char *p=text;
    for(unsigned i=0;i<4;i++) { line[i]=p;char *end=strchr(p,'\n');if(!end)return -1;*end=0;p=end+1; }
    if(*p || strcmp(line[0],MAGIC) || !ciuki_window_handle_valid(line[1]) || (strcmp(line[2],"0") && strcmp(line[2],"1")) || !ciuki_window_name_valid(line[3]))return -1;
    strcpy(e->handle,line[1]);e->script=line[2][0]=='1';strcpy(e->name,line[3]);return 0;
}
int ciuki_window_find(const char *profile,const char *name,const char *handle,struct ciuki_window_entry *out)
{
    char folder[640];if(directory(profile,folder,sizeof(folder)))return -1;
    if((!name || !*name) && !handle)return -1;
    DIR *d=opendir(folder);if(!d)return -1;
    int found=-1;struct dirent *x;
    while(found && (x=readdir(d))) {
        if(strncmp(x->d_name,"W-",2))continue;
        char *end;long pid=strtol(x->d_name+2,&end,10);
        if(*end || pid<=0 || pid==(long)getpid())continue;
        char path[700],text[CIUKI_WINDOW_NAME+128];snprintf(path,sizeof(path),"%s/%s",folder,x->d_name);
        if(!alive(pid)) { unlink(path);continue; }
        struct ciuki_window_entry e={.pid=pid};
        if(read_small(path,text,sizeof(text))<0 || parse_entry(text,&e))continue;
        if(handle ? !strcmp(e.handle,handle) : !strcmp(e.name,name)) { *out=e;found=0; }
    }
    closedir(d);return found;
}
int ciuki_window_send(const char *profile,long pid,const char *kind,const char *argument)
{
    if(strcmp(kind,"navigate") && strcmp(kind,"close") && strcmp(kind,"focus")) { errno=EINVAL;return -1; }
    if(!argument)argument="";
    if(strlen(argument)>=32 || strchr(argument,'\n')) { errno=EINVAL;return -1; }
    char folder[640],name[48],text[96],suffix[CIUKI_WINDOW_HANDLE];
    if(directory(profile,folder,sizeof(folder)) || ciuki_window_handle(suffix))return -1;
    snprintf(name,sizeof(name),"M-%ld-%s",pid,suffix);
    snprintf(text,sizeof(text),COMMAND "\n%s\n%s\n",kind,argument);
    return publish(folder,name,text);
}
int ciuki_window_receive(const char *profile,char kind[16],char argument[32])
{
    char folder[640];if(directory(profile,folder,sizeof(folder)))return -1;
    DIR *d=opendir(folder);if(!d)return -1;
    char prefix[40],path[700],text[128];snprintf(prefix,sizeof(prefix),"M-%ld-",(long)getpid());
    int result=0;struct dirent *x;
    while(!result && (x=readdir(d))) {
        if(strncmp(x->d_name,prefix,strlen(prefix)))continue;
        snprintf(path,sizeof(path),"%s/%s",folder,x->d_name);
        int n=read_small(path,text,sizeof(text));
        /* Consume before dispatch: a command is never replayed. */
        if(unlink(path) || n<0)continue;
        char *a=strchr(text,'\n'),*b=a?strchr(a+1,'\n'):NULL,*c=b?strchr(b+1,'\n'):NULL;
        if(!c || c[1])continue;
        *a=*b=*c=0;
        if(strcmp(text,COMMAND) || strlen(a+1)>=16 || strlen(b+1)>=32)continue;
        strcpy(kind,a+1);strcpy(argument,b+1);result=1;
    }
    closedir(d);return result;
}
