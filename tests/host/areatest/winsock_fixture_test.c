/* Exercise the production fixture's verdicts and handle cleanup over a deterministic
 * Winsock transport. No host network sockets. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define W32API
#define RTFM_MODE 8
typedef void *HANDLE;
typedef int BOOL;
static const char *mode_name;
static unsigned failed;
static void report(unsigned bit,unsigned step) { if (step) failed|=1u<<bit; }
static int same(const void *a,const void *b,size_t n) { return !memcmp(a,b,n); }
#include "../../../src/probes/win32_rtfm/cxrtstnw.inc"
struct endpoint { int used,listener,pending,peer; struct address addr; char data[16]; int bytes; };
static struct endpoint ends[32];
static int next_socket,loaded_modules,freed_modules,started,cleaned,closed;
static const char *inject;
static int broken(const char *name) { return inject && !strcmp(inject,name); }
static int startup(uint16_t version,void *data) { if (broken("startup")) return 1; *(uint16_t *)data=version; started++; return 0; }
static int cleanup(void) { cleaned++; return 0; }
static SOCKET sock(int family,int type,int protocol)
{
    assert(family==2 && (type==1 || type==2) && !protocol);
    if (broken("socket")) return INVALID_SOCKET;
    assert(next_socket<32); int fd=next_socket++;
    ends[fd]=(struct endpoint){.used=1,.peer=-1,.addr={.family=2,.ip=0x0100007f,.port=(uint16_t)(200+fd)}};
    return (SOCKET)fd;
}
static int binding(SOCKET fd,const struct address *addr,int n)
{ assert(ends[fd].used && n==16 && addr->ip==0x0100007f && !addr->port); return broken("bind") ? -1 : 0; }
static int sockname(SOCKET fd,struct address *addr,int *n)
{ assert(*n==16); *addr=ends[fd].addr; return broken("getsockname") ? -1 : 0; }
static int ioctl(SOCKET fd,int32_t op,uint32_t *value)
{ assert(ends[fd].used && (uint32_t)op==0x8004667e && *value==1); return broken("ioctlsocket") ? -1 : 0; }
static int put(SOCKET fd,const char *data,int n)
{ assert(ends[fd].used && n>0 && n+ends[fd].bytes<=16); memcpy(ends[fd].data+ends[fd].bytes,data,(size_t)n); ends[fd].bytes+=n; return n; }
static int send_to(SOCKET fd,const char *data,int n,int flags,const struct address *addr,int bytes)
{
    assert(ends[fd].used && !flags && bytes==16);
    if (broken("sendto")) return -1;
    for (int i=0;i<next_socket;i++) if (ends[i].used && ends[i].addr.port==addr->port) { ends[i].peer=(int)fd; return put((SOCKET)i,data,n); }
    return -1;
}
static int take(SOCKET fd,char *data,int n)
{
    assert(ends[fd].used && ends[fd].bytes>0);
    int bytes=n<ends[fd].bytes ? n : ends[fd].bytes;
    memcpy(data,ends[fd].data,(size_t)bytes); ends[fd].bytes-=bytes;
    memmove(ends[fd].data,ends[fd].data+bytes,(size_t)ends[fd].bytes);
    if (broken("payload")) data[0]^=1;
    return bytes;
}
static int recv_from(SOCKET fd,char *data,int n,int flags,struct address *addr,int *bytes)
{ assert(!flags); if (broken("recvfrom")) return -1; if (addr) { assert(*bytes==16); *addr=ends[ends[fd].peer].addr; } return take(fd,data,n); }
static int selecting(int nfds,struct socket_set *read,struct socket_set *write,struct socket_set *except,const struct socket_time *timeout)
{
    assert(!nfds && !except && timeout && timeout->sec==2 && !timeout->usec && (!!read!=!!write));
    if (broken("select")) return 0;
    struct socket_set *set=read ? read : write;
    assert(set->count==1 && ends[set->sockets[0]].used);
    struct endpoint *e=&ends[set->sockets[0]];
    assert(write || e->bytes || (e->listener && e->pending)); return 1;
}
static int listening(SOCKET fd,int n) { assert(n==1); ends[fd].listener=1; return broken("listen") ? -1 : 0; }
static int connecting(SOCKET fd,const struct address *addr,int bytes)
{
    assert(bytes==16);
    for (int i=0;i<next_socket;i++) if (ends[i].used && ends[i].addr.port==addr->port && ends[i].listener) { ends[i].pending=(int)fd+1; return -1; }
    assert(0); return -1;
}
static SOCKET accepting(SOCKET fd,struct address *addr,int *bytes)
{
    assert(!addr && !bytes && ends[fd].pending);
    if (broken("accept")) return INVALID_SOCKET;
    SOCKET newfd=sock(2,1,0); assert(newfd!=INVALID_SOCKET);
    ends[newfd].peer=ends[fd].pending-1; ends[ends[newfd].peer].peer=(int)newfd; return newfd;
}
static int get_option(SOCKET fd,int level,int opt,char *data,int *bytes)
{ assert(ends[fd].used && level==0xffff && opt==0x1007 && *bytes==4); *(int *)data=broken("connect_error") ? 1 : 0; return 0; }
static int sending(SOCKET fd,const char *data,int n,int flags)
{ assert(!flags && ends[fd].peer>=0); if (broken("partial") && n>2) n=2; return broken("send") ? -1 : put((SOCKET)ends[fd].peer,data,n); }
static int receiving(SOCKET fd,char *data,int n,int flags)
{ assert(!flags); if (broken("partial") && n>2) n=2; return broken("recv") ? -1 : take(fd,data,n); }
static int closing(SOCKET fd) { assert(ends[fd].used); ends[fd].used=0; closed++; return 0; }
HANDLE LoadLibraryA(const char *name) { assert(!strcmp(name,"wsock32.dll") || !strcmp(name,"ws2_32.dll")); loaded_modules++; return (HANDLE)(uintptr_t)loaded_modules; }
BOOL FreeLibrary(HANDLE module) { assert(module); freed_modules++; return 1; }
void *GetProcAddress(HANDLE module,const char *name)
{
    assert(module);
    if (broken("missing_export")) return 0;
#define API(public,local) if (!strcmp(name,#public)) return (void *)local;
    API(WSAStartup,startup) API(WSACleanup,cleanup) API(socket,sock) API(bind,binding) API(getsockname,sockname)
    API(ioctlsocket,ioctl) API(sendto,send_to) API(recvfrom,recv_from) API(select,selecting) API(listen,listening)
    API(connect,connecting) API(accept,accepting) API(getsockopt,get_option) API(send,sending) API(recv,receiving) API(closesocket,closing)
#undef API
    assert(0); return 0;
}
int main(void)
{
    const char *cases[]={0,"partial","startup","missing_export","socket","bind","getsockname","ioctlsocket","sendto","recvfrom","select","listen","accept","connect_error","send","recv","payload"};
    for (unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        memset(ends,0,sizeof(ends)); next_socket=loaded_modules=freed_modules=started=cleaned=closed=0; failed=0; inject=cases[i];
        run(); assert(mode_name && !strcmp(mode_name,"winsock"));
        assert(i>1 ? failed!=0 : failed==0); /* short TCP transfers pass; injected defects defeat PASS */
        assert(loaded_modules==2 && freed_modules==2 && started==cleaned && next_socket==closed);
    }
    puts("PASS areatest Winsock fixture verdicts and cleanup");
}
