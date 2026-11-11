/* Winsock 2 SDK wire layouts. These private records contain no pointers. */
struct ws_protocol {
    uint32_t service1,service2,service3,service4,provider_flags;
    uint8_t provider[16];
    uint32_t catalog;
    int32_t chain_length;
    uint32_t chain[7];
    int32_t version,family,max_address,min_address,type,protocol,max_offset,byte_order,security;
    uint32_t message_size,reserved;
};
struct ws_protocol_a { struct ws_protocol info;char name[256]; };
struct ws_protocol_w { struct ws_protocol info;WCHAR name[256]; };
_Static_assert(sizeof(struct ws_protocol)==116,"WSAPROTOCOL_INFO prefix");
_Static_assert(sizeof(struct ws_protocol_a)==372,"WSAPROTOCOL_INFOA");
_Static_assert(sizeof(struct ws_protocol_w)==628,"WSAPROTOCOL_INFOW");
/* Base providers for the transports present, after Wine ws2_32's
 * supported_protocols[] (socket.c): XP1_EXPEDITED_DATA (0x40) on TCP since
 * fx-bc-nw6 (urgent data), and the raw ICMP provider PFL_HIDDEN (4), so
 * WSAEnumProtocols omits it and only the WSCEnumProtocols SPI lists it.
 * pflags: PFL_MULTIPLE_PROTO_ENTRIES 1, PFL_RECOMMENDED_PROTO_ENTRY 2,
 * PFL_HIDDEN 4, PFL_MATCHES_PROTOCOL_ZERO 8. */
#define WS_CATALOG 6u
static const struct {
    uint8_t family,type,offset,pflags;
    uint16_t protocol,flags,bytes;
    const char *name;
} ws_catalog[WS_CATALOG]={
    {AF_INET,SOCK_STREAM,0,8,IPPROTO_TCP,0x66,0,"CiukiOS TCP/IP"},
    {AF_INET,SOCK_DGRAM,0,8,IPPROTO_UDP,0x209,CIUKI_UDP_MAX,"CiukiOS UDP/IP"},
    {AF_IPX,SOCK_DGRAM,255,8,NSPROTO_IPX,0x209,1462,"CiukiOS IPX"},
    {AF_IPX,SOCK_STREAM,0,11,NSPROTO_SPX,0x26,0,"CiukiOS SPX stream"},
    {AF_IPX,SOCK_SEQPACKET,0,9,NSPROTO_SPX,0x2e,534,"CiukiOS SPX sequenced packets"},
    {AF_INET,SOCK_RAW,0,4,IPPROTO_ICMP,0x209,CIUKI_UDP_MAX,"CiukiOS RAW/IP"}
};
static void protocol_record(unsigned i,struct ws_protocol *p)
{
    static const uint8_t id[16]={0x43,0x69,0x75,0x6b,0x69,0x4f,0x53,0x32,0x90,0x11,0x11,0x26,0x98,0x00,0x00,0x01};
    w32_fill(p,0,sizeof(*p));w32_copy(p->provider,id,sizeof(id));
    p->catalog=0x43490001+i;p->chain_length=1;p->chain[0]=p->catalog;p->version=2;
    p->provider_flags=ws_catalog[i].pflags;
    p->family=ws_catalog[i].family;p->type=ws_catalog[i].type;p->protocol=ws_catalog[i].protocol;
    p->max_offset=ws_catalog[i].offset;p->service1=ws_catalog[i].flags;p->message_size=ws_catalog[i].bytes;
    p->max_address=p->min_address=p->family==AF_IPX?14:16;
}
/* spi: WSCEnumProtocols, which needs no WSAStartup and lists hidden
 * entries. Returns the count or a negated Winsock error. */
static __attribute__((noinline)) int enum_catalog(const int *filter,void *buffer,ULONG *bytes,int wide,int spi)
{
    if(!bytes)return -10014;
    unsigned mask=0;
    for(unsigned i=0;i<WS_CATALOG;i++) {
        if(!spi && ws_catalog[i].pflags&4)continue;
        int include=!filter;
        if(filter)for(unsigned j=0;j<256;j++) {
            int n=filter[j];if(!n)break;
            if(n>=(int)ws_catalog[i].protocol && n<=(int)ws_catalog[i].protocol+ws_catalog[i].offset)include=1;
            if(j==255)return -10022;
        }
        if(include)mask|=1u<<i;
    }
    unsigned count=0;for(unsigned i=0;i<WS_CATALOG;i++)count+=(mask>>i)&1;
    unsigned stride=wide?sizeof(struct ws_protocol_w):sizeof(struct ws_protocol_a),required=count*stride;
    unsigned capacity=*bytes;*bytes=required;
    if(capacity<required || (!buffer && required))return -10055;
    unsigned at=0;
    for(unsigned i=0;i<WS_CATALOG;i++)if(mask&(1u<<i)) {
        struct ws_protocol_w record;w32_fill(&record,0,sizeof(record));protocol_record(i,&record.info);
        if(wide)for(unsigned j=0;ws_catalog[i].name[j];j++)record.name[j]=(unsigned char)ws_catalog[i].name[j];
        else w32_copy(record.name,ws_catalog[i].name,w32_strlen(ws_catalog[i].name)+1);
        w32_copy((char *)buffer+at*stride,&record,stride);at++;
    }
    return (int)count;
}
static __attribute__((noinline)) int enum_protocols(const int *filter,void *buffer,ULONG *bytes,int wide)
{
    if(!initialized())return -1;int r=enum_catalog(filter,buffer,bytes,wide,0);
    return r<0?fail(-r):r;
}
int W32API WSAEnumProtocolsA(const int *filter,void *buffer,ULONG *bytes)
{ return enum_protocols(filter,buffer,bytes,0); }
int W32API WSAEnumProtocolsW(const int *filter,void *buffer,ULONG *bytes)
{ return enum_protocols(filter,buffer,bytes,1); }
/* Winsock 2 SPI, present in the Windows 98 ws2_32.dll: the whole catalogue
 * in WSAPROTOCOL_INFOW records (Wine protocol.c: WSAENOBUFS when short). */
int W32API WSCEnumProtocols(const int *filter,void *buffer,ULONG *bytes,int *error)
{
    int r=enum_catalog(filter,buffer,bytes,1,1);
    if(r<0 && error)*error=-r;
    return r<0?-1:r;
}
uintptr_t W32API WSASocketA(int family,int type,int protocol,void *info,unsigned group,unsigned flags)
{
    if(!initialized())return WS_INVALID;
    if(group || flags&~1u)return (uintptr_t)fail(10045);
    if(info) {
        struct ws_protocol supplied;w32_copy(&supplied,info,sizeof(supplied));
        unsigned i=supplied.catalog-0x43490001;
        if(i>=WS_CATALOG)return (uintptr_t)fail(10022);
        struct ws_protocol expected;protocol_record(i,&expected);
        const unsigned char *a=(void *)&supplied,*b=(void *)&expected;
        for(unsigned j=0;j<sizeof(expected);j++)if(a[j]!=b[j])return (uintptr_t)fail(10022);
        if(family==-1)family=expected.family;if(type==-1)type=expected.type;if(protocol==-1 || !protocol)protocol=expected.protocol;
        if(family!=expected.family || type!=expected.type || protocol<expected.protocol || protocol>expected.protocol+expected.max_offset)
            return (uintptr_t)fail(10022);
    }
    uintptr_t handle=socket(family,type,protocol);if(handle==WS_INVALID)return handle;
    int found=0;lock();for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==handle) {
        sockets[i].overlapped=(flags&1)!=0;found=1;break;
    }
    unlock();return found?handle:(uintptr_t)fail(10004);
}
uintptr_t W32API WSASocketW(int family,int type,int protocol,void *info,unsigned group,unsigned flags)
{ return WSASocketA(family,type,protocol,info,group,flags); }
