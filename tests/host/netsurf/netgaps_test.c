/* Real PAC engine and durable TIF storage, authored fixtures. SPDX-License-Identifier: MIT */
#include "sdk/netsurf/port/pac.h"
#include "sdk/netsurf/port/offline_cache.h"
#include "apps/control/internet_options.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
static int dns(void *ctx,const char *host,char ip[16])
{ (void)ctx;if(strcmp(host,"intranet"))return -1;strcpy(ip,"10.0.0.8");return 0; }
static void pac(void)
{
    struct ciuki_pac_routes r;
    const char *script="function FindProxyForURL(url,host){if(typeof document!=='undefined'||typeof std!=='undefined'||typeof os!=='undefined')throw 1;if(isPlainHostName(host)&&isInNet(host,'10.0.0.0','255.0.0.0'))return 'DIRECT';if(shExpMatch(url,'http://*.example/private*'))return 'PROXY one.example:8080; PROXY two.example:3128; DIRECT';return 'PROXY only.example:80';}";
    assert(!ciuki_pac_evaluate(script,strlen(script),"http://intranet/a","intranet",dns,NULL,&r) && r.count==1 && !r.route[0].port);
    assert(!ciuki_pac_evaluate(script,strlen(script),"http://a.example/private?q=1","a.example",dns,NULL,&r) && r.count==3);
    assert(!strcmp(r.route[0].host,"one.example") && r.route[0].port==8080 && r.route[1].port==3128 && !r.route[2].port);
    assert(!ciuki_pac_evaluate(script,strlen(script),"https://a.example/","a.example",dns,NULL,&r) && r.count==1 && r.route[0].port==80);
    assert(ciuki_pac_evaluate(script,strlen(script),"http://user:password@a.example/","a.example",dns,NULL,&r));
    assert(ciuki_pac_evaluate(script,CIUKI_PAC_SCRIPT_MAX+1,"http://a.example/","a.example",dns,NULL,&r));
    const char nul_script[]="function FindProxyForURL(){return 'DIRECT';}\0ignored";
    assert(ciuki_pac_evaluate(nul_script,sizeof(nul_script)-1,"http://a.example/","a.example",dns,NULL,&r));
    const char *bad[]={"syntax !", "function FindProxyForURL(){throw 1;}","function FindProxyForURL(){while(true){}}", "function FindProxyForURL(){return 4;}","function FindProxyForURL(){return 'PROXY x:70000';}","while(true){}"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(ciuki_pac_evaluate(bad[i],strlen(bad[i]),"http://a.example/","a.example",dns,NULL,&r));
    const char *routes[]={"", "SOCKS x:1080", "PROXY user:pw@host:80", "PROXY bad:0", "PROXY x:80\r\nInjected: yes", "PROXY :80"};
    for(unsigned i=0;i<sizeof(routes)/sizeof(*routes);i++)assert(ciuki_pac_parse(routes[i],&r));
    struct cp_internet_options *o=malloc(sizeof(*o));assert(o);internet_defaults(o);assert(internet_valid(o));
    strcpy(o->pac_url,"https://config.example/proxy.pac");assert(internet_valid(o));
    strcpy(o->pac_url,"https://user:password@config.example/proxy.pac");assert(!internet_valid(o));
    o->pac_url[0]=0;o->auto_dial=1;assert(!internet_valid(o));strcpy(o->dial_entry,"ISP");assert(internet_valid(o));free(o);
}
static void store(const char *profile,const char *url,const char *policy,const char *body,int complete,size_t quota)
{
    struct ciuki_offline_cache c;assert(!ciuki_offline_begin(&c,profile,url,quota));
    ciuki_offline_header(&c,"HTTP/1.1 200 OK\r\n",17);
    const char *header="Content-Type: text/html\r\n";ciuki_offline_header(&c,header,strlen(header));
    if(policy)ciuki_offline_header(&c,policy,strlen(policy));
    ciuki_offline_data(&c,"\r\n",2);ciuki_offline_data(&c,body,strlen(body));ciuki_offline_finish(&c,complete);
}
static void cache(const char *profile)
{
    const char *url="http://offline.example/page";const char *body="<html><body>Offline document</body></html>";
    store(profile,url,"Cache-Control: max-age=0\r\n",body,1,8192);
    FILE *aged=ciuki_offline_open(profile,url,8192);assert(aged && !ciuki_offline_fresh(aged));fclose(aged);
    store(profile,"http://fresh.example/", "Cache-Control: max-age=600\r\n",body,1,8192);
    aged=ciuki_offline_open(profile,"http://fresh.example/",8192);assert(aged && ciuki_offline_fresh(aged));fclose(aged);
    store(profile,"http://old.example/", "Date: Sun, 06 Nov 1994 08:49:37 GMT\r\n",body,1,8192);
    aged=ciuki_offline_open(profile,"http://old.example/",8192);assert(aged && !ciuki_offline_fresh(aged));fclose(aged);
    /* A new process opens the on-disk record with no in-memory cache state. */
    pid_t child=fork();assert(child>=0);
    if(!child) {FILE *f=ciuki_offline_open(profile,url,8192);assert(f);char data[512]={0};size_t n=fread(data,1,sizeof(data)-1,f);assert(n && strstr(data,body));fclose(f);_exit(0);}
    int status;assert(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
    assert(!ciuki_offline_open(profile,"http://offline.example/missing",8192));
    store(profile,"http://offline.example/partial",NULL,body,0,8192);assert(!ciuki_offline_open(profile,"http://offline.example/partial",8192));
    const char *denied[]={"Cache-Control: no-store\r\n","Cache-Control: private\r\n","Set-Cookie: secret=value\r\n","Vary: Accept-Language\r\n","Cache-Control: must-revalidate\r\n","Cache-Control: no-cache\r\n"};
    for(unsigned i=0;i<sizeof(denied)/sizeof(*denied);i++){store(profile,"http://offline.example/private",denied[i],body,1,8192);assert(!ciuki_offline_open(profile,"http://offline.example/private",8192));}
    store(profile,url,"Cache-Control: no-store\r\n",body,1,8192);assert(!ciuki_offline_open(profile,url,8192));
    store(profile,url,NULL,body,1,8192);
    char dir[640],path[720];snprintf(dir,sizeof(dir),"%s",profile);DIR *d=opendir(dir);assert(d);struct dirent *e;
    while((e=readdir(d)))if(strlen(e->d_name)==68){snprintf(path,sizeof(path),"%s/%s",dir,e->d_name);FILE *f=fopen(path,"r+b");assert(f);assert(!fseek(f,-1,SEEK_END));fputc('!',f);fclose(f);}
    closedir(d);assert(!ciuki_offline_open(profile,url,8192));
    for(unsigned i=0;i<8;i++){char key[64];snprintf(key,sizeof(key),"http://quota.example/%u",i);store(profile,key,NULL,body,1,1024);}
    d=opendir(dir);assert(d);size_t total=0;while((e=readdir(d)))if(strlen(e->d_name)==68){snprintf(path,sizeof(path),"%s/%s",dir,e->d_name);struct stat st;assert(!stat(path,&st));total+=(size_t)st.st_size;}closedir(d);assert(total<=1024);
}
int main(int argc,char **argv)
{ assert(argc==2);pac();cache(argv[1]);puts("PASS PAC routing/helpers/isolation/syntax/timeout/invalid endpoints; TIF restart/offline/miss/incomplete/private/no-store/corruption/quota; Internet Options validation");return 0; }
