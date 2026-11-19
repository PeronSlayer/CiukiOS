/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "sdk/netsurf/port/profile.h"
static int writer(const char *path,void *context)
{
    FILE *out=fopen(path,"w");assert(out);fputs(context,out);assert(!fclose(out));return 0;
}
static int failure(const char *path,void *unused)
{ (void)unused;writer(path,"partial");errno=ENOSPC;return -1; }
int main(int argc,char **argv)
{
    assert(argc==2 && !ciuki_profile_init(argv[1]));
    assert(!ciuki_profile_replace("Choices",writer,"enable_javascript:false\n"));
    assert(ciuki_profile_replace("Choices",failure,NULL)==-1 && errno==ENOSPC);
    char data[64]={0};FILE *f=fopen(ciuki_profile_path("Choices"),"r");assert(f);assert(fgets(data,sizeof(data),f));fclose(f);
    assert(!strcmp(data,"enable_javascript:false\n"));
    for(unsigned i=0;i<2005;i++) { char url[96];snprintf(url,sizeof(url),"file:///Documents/%u.html?a=1&b=2",i);assert(!ciuki_profile_visit(url)); }
    assert(!ciuki_profile_history_save());
    assert(!ciuki_profile_admit(ciuki_profile_path("History.html"),1024*1024,2000));
    assert(ciuki_profile_admit(ciuki_profile_path("History.html"),1024*1024,1999)==-1 && errno==EFBIG);
    ciuki_profile_fini();assert(!ciuki_profile_init(argv[1]));assert(!ciuki_profile_history_save());
    f=fopen(ciuki_profile_path("History.html"),"r");assert(f);unsigned links=0;char line[1024];
    while(fgets(line,sizeof(line),f))if(strstr(line,"href=")) { links++;assert(!strstr(line,"/0.html"));assert(strstr(line,"&amp;b=2")); }
    fclose(f);assert(links==2000);
    assert(!unlink(ciuki_profile_path("Choices")));assert(!mkdir(ciuki_profile_path("Choices"),0777));
    assert(ciuki_profile_replace("Choices",writer,"new")==-1); /* failed rename keeps destination */
    assert(!rmdir(ciuki_profile_path("Choices")));
    for(unsigned i=0;i<100;i++) {
        char long_url[4097];memset(long_url,'&',4096);long_url[0]='A'+i%26;long_url[4096]=0;
        assert(!ciuki_profile_visit(long_url));
    }
    assert(!ciuki_profile_history_save());assert(!ciuki_profile_admit(ciuki_profile_path("History.html"),1024*1024,2000));
    ciuki_profile_fini();assert(!ciuki_profile_init(argv[1]));
    assert(!writer(ciuki_profile_path("History.html"),"<p><a href=\"broken\n"));
    ciuki_profile_fini();assert(ciuki_profile_init(argv[1])==-1 && errno==EINVAL);
    /* fx-browser2-ui: the Library reads the remembered pages and forgets one */
    ciuki_profile_fini();assert(!unlink(ciuki_profile_path("History.html")));assert(!ciuki_profile_init(argv[1]));
    assert(!ciuki_profile_visit("https://a.test/?x=1&y=2") && !ciuki_profile_visit("https://b.test/") && !ciuki_profile_visit("https://c.test/"));
    assert(ciuki_profile_history_count()==3);
    {
        uint64_t when=0;const char *url=ciuki_profile_history_at(2,&when);
        assert(url && !strcmp(url,"https://c.test/") && when>0);
        assert(!ciuki_profile_history_at(3,&when) && !ciuki_profile_history_at(1000,NULL));
    }
    assert(!ciuki_profile_history_forget("https://b.test/"));
    assert(ciuki_profile_history_count()==2 && !strcmp(ciuki_profile_history_at(0,NULL),"https://a.test/?x=1&y=2") && !strcmp(ciuki_profile_history_at(1,NULL),"https://c.test/"));
    {
        FILE *h=fopen(ciuki_profile_path("History.html"),"r");assert(h);char all[2048]={0};size_t n=fread(all,1,sizeof(all)-1,h);fclose(h);all[n]=0;
        assert(!strstr(all,"b.test") && strstr(all,"c.test") && strstr(all,"&amp;y=2"));
    }
    /* a visit not yet saved is forgotten too; an unknown address is not an error */
    assert(!ciuki_profile_visit("https://d.test/") && !ciuki_profile_history_forget("https://d.test/") && !ciuki_profile_history_forget("https://never.test/"));
    assert(ciuki_profile_history_count()==2);
    ciuki_profile_fini();assert(!ciuki_profile_init(argv[1]));assert(!ciuki_profile_history_reload());
    assert(ciuki_profile_history_count()==2 && !strcmp(ciuki_profile_history_at(1,NULL),"https://c.test/"));
    assert(ciuki_profile_history_forget(NULL)==-1);
    /* fx-browser2-ui: the download list is a small text file of the profile, replaced atomically
     * and bounded in size (64 KiB), the previous file kept when the new one is refused */
    {
        const char *path=ciuki_profile_path("Downloads.lst");
        assert(path && strstr(path,"Downloads.lst") && access(path,F_OK)==-1);
        assert(!ciuki_profile_replace("Downloads.lst",writer,"CiukiDownloads 1\n0\t1\t2\ta.txt\t/Documents/a.txt\n"));
        struct stat st;assert(!stat(path,&st) && st.st_size==strlen("CiukiDownloads 1\n0\t1\t2\ta.txt\t/Documents/a.txt\n"));
        char *big=malloc(64*1024+2);assert(big);memset(big,'x',64*1024+1);big[64*1024+1]=0;
        off_t before=st.st_size;
        assert(ciuki_profile_replace("Downloads.lst",writer,big)==-1 && errno==EFBIG);
        assert(!stat(path,&st) && st.st_size==before);
        big[64*1024]=0;assert(!ciuki_profile_replace("Downloads.lst",writer,big));
        assert(!stat(path,&st) && st.st_size==64*1024);
        free(big);
        /* no temporary file is left behind by a refusal */
        char command[700];snprintf(command,sizeof(command),"ls '%s' | grep -c 'Downloads.lst.' >/dev/null",argv[1]);
        assert(system(command)!=0);
    }
    ciuki_profile_fini();puts("NetSurf profile: retention, restart, escaping, corrupt input and atomic ENOSPC/rename failure passed");fflush(stdout);return 0;
}
