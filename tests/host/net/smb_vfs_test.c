/* Production adapter and core over an independently encoded peer; no LAN.
 * SPDX-License-Identifier: MIT */
#define _DEFAULT_SOURCE 1
#include "smb_peer.h"
#include <sys/socket.h>
#include <poll.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <unistd.h>
#include "../../../apps/files/model.h"
static struct peer server;
static int network_closes,sockets,connects;
static int refuse_direct,nb_mode,interrupt_connect,async_connect,port_active,poll_pending,options;
static unsigned char nb_request[72];static size_t nb_sent,nb_received;
static int fake_socket(int domain,int type,int protocol)
{ assert(domain==AF_INET&&(type&SOCK_STREAM)&&protocol==IPPROTO_TCP);sockets++;return 900; }
static int fake_connect(int fd,const struct sockaddr *a,socklen_t n)
{ assert(fd==900&&n==sizeof(struct sockaddr_in));unsigned port=ntohs(((const struct sockaddr_in *)a)->sin_port);assert(port==445||port==139);connects++;port_active=(int)port;
  if(interrupt_connect) { errno=EINTR;return -1; }
  if(!async_connect&&port==445&&refuse_direct) { errno=ECONNREFUSED;return -1; }
  if(port==139) { nb_mode=1;nb_sent=nb_received=0; }
  if(async_connect) { poll_pending=3;errno=EINPROGRESS;return -1; }return 0; }
static ssize_t fake_send(int fd,const void *p,size_t n,int flags)
{ assert(fd==900&&(flags&MSG_DONTWAIT));if(nb_mode) { if(n>3)n=3;assert(nb_sent+n<=sizeof(nb_request));memcpy(nb_request+nb_sent,p,n);nb_sent+=n;return (ssize_t)n; }int r=send_bytes(&server,p,n);if(r<0) { errno=-r;return -1; }return r; }
static ssize_t fake_recv(int fd,void *p,size_t n,int flags)
{ assert(fd==900&&(flags&MSG_DONTWAIT));if(nb_mode) { assert(nb_sent==72);assert(nb_request[0]==0x81&&nb_request[3]==68&&nb_request[4]==32&&nb_request[38]==32);assert(nb_request[35]=='C'&&nb_request[36]=='A');unsigned char reply[4]={0x82,0,0,0};if(n>2)n=2;assert(nb_received+n<=4);memcpy(p,reply+nb_received,n);nb_received+=n;if(nb_received==4)nb_mode=0;return (ssize_t)n; }int r=recv_bytes(&server,p,n);if(r<0) { errno=-r;return -1; }return r; }
static int fake_poll(struct pollfd *p,nfds_t n,int timeout)
{ assert(n==1&&p->fd==900&&timeout>0&&timeout<=100);if(poll_pending) { poll_pending--;return 0; }p->revents=p->events;return 1; }
static int fake_option(int fd,int level,int name,void *value,socklen_t *bytes)
{ assert(fd==900&&level==SOL_SOCKET&&name==SO_ERROR&&*bytes==sizeof(int));options++;*(int *)value=port_active==445&&refuse_direct?ECONNREFUSED:0;return 0; }
static int fake_close(int fd)
{ if(fd==900) { network_closes++;return 0; }return close(fd); }
#define socket fake_socket
#define connect fake_connect
#define send fake_send
#define recv fake_recv
#define poll fake_poll
#define close fake_close
#define getsockopt fake_option
#include "../../../apps/files/vfs.c"
#undef socket
#undef connect
#undef send
#undef recv
#undef poll
#undef close
#undef getsockopt
/* Only path-join from the large Files model is needed by the local adapter. */
int fm_join(char *out,const char *parent,const char *name)
{ int n=snprintf(out,FM_PATH,"%s/%s",parent,name);return n<0||n>=FM_PATH?-ENAMETOOLONG:0; }
/* fx-sshchk round 2 made the adapter mark the system's internal folders
 * (vfs.c metadata_stat and list). Same rule as apps/files/model.c: the
 * shared header, with the model's parent/basename split. */
#include "../../../apps/desktop/system_folders.h"
int fm_hidden(const char *parent,const char *name) { return desk_system_folder(parent,name); }
uint32_t fm_internal_attributes(const char *path)
{ char parent[FM_PATH];const char *slash=path?strrchr(path,'/'):NULL;size_t n;
  if(!slash||path[0]!='/'||!path[1])return 0;n=slash==path?1:(size_t)(slash-path);if(n>=sizeof parent)return 0;
  memcpy(parent,path,n);parent[n]=0;return fm_hidden(parent,slash+1)?FM_ATTR_INTERNAL:0; }
static int found;
struct share_list { unsigned count,disk,printer; };
static int emit_share(const char *name,const struct fm_meta *m,void *ctx)
{ struct share_list *l=ctx;l->count++;if(!strcmp(name,"Data")&&m->type==FM_DIR)l->disk++;if(!strcmp(name,"Laser")&&m->type==FM_OTHER)l->printer++;assert(strcmp(name,"IPC$"));return 0; }
static int emit_file(const char *name,const struct fm_meta *m,void *ctx)
{ assert(ctx==&found);assert(!strcmp(name,"hello")&&m->size==5);found++;return 0; }
int main(int argc,char **argv)
{
    assert(argc==2);setvbuf(stdout,NULL,_IONBF,0);
    assert(!setenv("CIUKI_PROFILE","1",1));assert(!setenv("HOME",argv[1],1));
    server.security=3;server.caps=4|8|16|64|512;server.directory=1;
    struct files_network_request q={.drive="Z:",.unc="\\\\127.0.0.1\\Share",.user="User",.password="Password",.domain="Domain",.remember=1};
    assert(!fm_network_action(&q));assert(!q.password[0]);assert(sockets==1&&connects==1);
    /* Production regression: a map of a subfolder must not let a caller
     * address its parent share through the letter's .. component. */
    strcpy(net_connections[0]->path.path,"\\folder");
    struct net_connection *resolved=NULL;char remote[SMB_PATH];
    assert(net_lookup("/mnt/z/../outside",&resolved,remote)==-EACCES);
    assert(net_lookup("/mnt/z/inside/../file",&resolved,remote)==1 && !strcmp(remote,"\\folder\\file"));
    strcpy(net_connections[0]->path.path,"\\");
    char config[FM_PATH];net_profile_path(config,sizeof(config));FILE *f=fopen(config,"r");assert(f);char line[2048];assert(fgets(line,sizeof(line),f));fclose(f);
    assert(strstr(line,"127.0.0.1")&&strstr(line,"User")&&!strstr(line,"Password"));
    struct fm_meta info;const struct fm_vfs *fs=fm_native_vfs();assert(!fs->stat_path(NULL,"/mnt/z",&info)&&info.type==FM_DIR);
    /* fx-isofollow: link preflight on redirected paths must stay with the
     * provider; these ordinary folders do not exist on the host disk. */
    char target[FM_PATH];
    assert(fs->link_target(NULL,"/mnt/z",target)==-EINVAL);
    assert(fs->link_target(NULL,"//127.0.0.1/Share",target)==-EINVAL);
    server.directory=0;assert(!fs->stat_path(NULL,"//127.0.0.1/Share/file",&info)&&info.size==5);
    int fd=fs->open(NULL,"/mnt/z/file",0);assert(fd>=NET_FD);
    q.disconnect=1;assert(fm_network_action(&q)==-EBUSY);
    /* The wire peer independently checks offset 0x1_00000009. */
    net_handles[fd-NET_FD].offset=0x100000009ull;char data[6]={0};assert(fs->read(NULL,fd,data,5)==5&&!strcmp(data,"hello"));
    assert(!fs->sync(NULL,fd));assert(!fs->close(NULL,fd));assert(fs->close(NULL,fd)==-EBADF);
    fd=fs->open(NULL,"/mnt/z/new",1);assert(fd>=NET_FD);assert(fs->write(NULL,fd,"world",5)==5);assert(!fs->close(NULL,fd));
    assert(!fs->mkdir(NULL,"/mnt/z/dir"));assert(!fs->rename(NULL,"/mnt/z/old","/mnt/z/new"));
    assert(fs->rename(NULL,"/mnt/z/new","/local")==-EXDEV);assert(fs->rename(NULL,"/local","/mnt/z/new")==-EXDEV);
    assert(!fs->unlink(NULL,"/mnt/z/new"));assert(!fs->rmdir(NULL,"/mnt/z/dir"));
    assert(!fs->list(NULL,"/mnt/z",FM_LIST_METADATA,emit_file,&found)&&found==2);
    fd=fs->open(NULL,"/mnt/z/file",0);assert(fd>=NET_FD);server.fail=1;
    assert(fs->sync(NULL,fd)==-ETIMEDOUT);assert(fs->close(NULL,fd)==-ENOTCONN);assert(!net_connections[0]->refs);
    server.fail=0;memset(&server,0,sizeof(server));server.security=3;server.caps=4|8|16|64|512;server.directory=1;
    assert(!fs->stat_path(NULL,"/mnt/z",&info));assert(sockets==2);
    assert(!fm_network_action(&q));assert(network_closes==2);
    f=fopen(config,"r");assert(f);assert(fgetc(f)==EOF);fclose(f);
    assert(fm_network_action(&q)==-ENOENT);
    /* Remembered mappings are lazy; merely loading/enumerating is offline. */
    f=fopen(config,"w");assert(f);fputs("Y\t\\\\127.0.0.1\\Share\t\t\n",f);fclose(f);
    fm_network_shutdown();net_loaded=0;net_load();assert(net_connections[0]&&net_connections[0]->letter=='Y'&&sockets==2);
    fm_network_shutdown();unlink(config);
    refuse_direct=1;memset(&server,0,sizeof(server));server.security=3;server.caps=4|8|16|64|512;server.directory=1;
    q=(struct files_network_request){.drive="W:",.unc="\\\\127.0.0.1\\Share",.user="User",.password="Password",.domain="Domain"};
    assert(!fm_network_action(&q));assert(nb_sent==72&&nb_received==4);q.disconnect=1;assert(!fm_network_action(&q));
    async_connect=1;memset(&server,0,sizeof(server));server.security=3;server.caps=4|8|16|64|512;server.directory=1;
    q=(struct files_network_request){.drive="W:",.unc="\\\\127.0.0.1\\Share",.user="User",.password="Password",.domain="Domain"};
    int old_connects=connects;assert(!fm_network_action(&q)&&connects==old_connects+2&&options==2);
    assert(nb_sent==72&&nb_received==4);q.disconnect=1;assert(!fm_network_action(&q));async_connect=0;
    interrupt_connect=1;unsigned before=(unsigned)connects;
    q=(struct files_network_request){.drive="W:",.unc="\\\\127.0.0.1\\Share",.user="User",.password="Password",.domain="Domain"};
    assert(fm_network_action(&q)==-EINTR&&(unsigned)connects==before+1); /* no fallback after cancellation */
    interrupt_connect=0;
    q=(struct files_network_request){.drive="C:",.password="secret"};assert(fm_network_action(&q)==-EINVAL&&!q.password[0]);
    /* fx-explorer: a server alone lists its shares (NetShareEnum over IPC$). */
    fm_network_shutdown();memset(&server,0,sizeof(server));server.security=3;server.caps=4|8|16|64|512;server.directory=1;
    q=(struct files_network_request){.drive="W:",.unc="\\\\127.0.0.1\\Share",.user="User",.password="Password",.domain="Domain"};
    assert(!fm_network_action(&q));
    struct share_list shares={0};assert(!fs->list(NULL,"//127.0.0.1",FM_LIST_NAMES_ONLY,emit_share,&shares));
    assert(shares.count==2&&shares.disk==1&&shares.printer==1);
    fm_network_shutdown();
    /* fx-explorer: the native adapter keeps a copy's modification time and
     * read-only attribute (CopyFile semantics), for files and folders. */
    char local[FM_PATH];snprintf(local,sizeof(local),"%s/copied.txt",argv[1]);
    f=fopen(local,"w");assert(f);fputs("x",f);fclose(f);
    struct fm_meta meta={.type=FM_FILE,.modified=1000000000,.attributes=1};
    assert(!fs->metadata(NULL,local,&meta));struct stat st;assert(!stat(local,&st)&&st.st_mtime==1000000000&&!(st.st_mode&0200));
    meta.attributes=0x20;assert(!fs->metadata(NULL,local,&meta)&&!stat(local,&st)&&(st.st_mode&0200));
    char folder[FM_PATH];snprintf(folder,sizeof(folder),"%s/copied-folder",argv[1]);assert(!mkdir(folder,0777));
    /* The host link adapter returns the final target, including relative
     * chains, and propagates unreachable/cyclic targets without fallback. */
    char first[FM_PATH],second[FM_PATH];
    snprintf(first,sizeof(first),"%s/first-link",argv[1]);
    snprintf(second,sizeof(second),"%s/second-link",argv[1]);
    assert(!symlink("copied-folder",first)&&!symlink("first-link",second));
    assert(!fs->link_target(NULL,second,target)&&!strcmp(target,folder));
    assert(fs->link_target(NULL,folder,target)==-EINVAL);
    assert(!unlink(first)&&fs->link_target(NULL,second,target)==-ENOENT);
    assert(!symlink("second-link",first)&&fs->link_target(NULL,second,target)==-ELOOP);
    assert(!unlink(first)&&!unlink(second));
    meta=(struct fm_meta){.type=FM_DIR,.modified=1,.attributes=0x11};time_t started=time(NULL);
    assert(!fs->metadata(NULL,folder,&meta)&&!stat(folder,&st)&&!(st.st_mode&0200)&&st.st_mtime>=started-5);
    meta.attributes=0x10;assert(!fs->metadata(NULL,folder,&meta));assert(!rmdir(folder)&&!unlink(local));
    puts("PASS SMB Files VFS: authenticated map, no saved password, UNC/letter routing, read/write/mutations, busy disconnect, uncertain I/O, lazy reconnect and cleanup");
}
