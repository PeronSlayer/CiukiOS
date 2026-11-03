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
static const struct {
    int family,type,protocol,offset;
    unsigned flags,bytes;
    const char *name;
} ws_catalog[]={
    {AF_INET,SOCK_STREAM,IPPROTO_TCP,0,0x26,0,"CiukiOS TCP/IP"},
    {AF_INET,SOCK_DGRAM,IPPROTO_UDP,0,0x209,CIUKI_UDP_MAX,"CiukiOS UDP/IP"},
    {AF_IPX,SOCK_DGRAM,NSPROTO_IPX,255,0x209,1462,"CiukiOS IPX"},
    {AF_IPX,SOCK_STREAM,NSPROTO_SPX,0,0x26,0,"CiukiOS SPX stream"},
    {AF_IPX,SOCK_SEQPACKET,NSPROTO_SPX,0,0x2e,534,"CiukiOS SPX sequenced packets"}
};
static void protocol_record(unsigned i,struct ws_protocol *p)
{
    static const uint8_t id[16]={0x43,0x69,0x75,0x6b,0x69,0x4f,0x53,0x32,0x90,0x11,0x11,0x26,0x98,0x00,0x00,0x01};
    w32_fill(p,0,sizeof(*p));w32_copy(p->provider,id,sizeof(id));
    p->catalog=0x43490001+i;p->chain_length=1;p->chain[0]=p->catalog;p->version=2;
    p->provider_flags=8u|(i>=3?1u:0u)|(i==3?2u:0u);
    p->family=ws_catalog[i].family;p->type=ws_catalog[i].type;p->protocol=ws_catalog[i].protocol;
    p->max_offset=ws_catalog[i].offset;p->service1=ws_catalog[i].flags;p->message_size=ws_catalog[i].bytes;
    p->max_address=p->min_address=p->family==AF_IPX?14:16;
}
static int enum_protocols(const int *filter,void *buffer,ULONG *bytes,int wide)
{
    if(!initialized())return -1;if(!bytes)return fail(10014);
    unsigned mask=0;
    for(unsigned i=0;i<sizeof(ws_catalog)/sizeof(*ws_catalog);i++) {
        int include=!filter;
        if(filter)for(unsigned j=0;j<256;j++) {
            int n=filter[j];if(!n)break;
            if(n>=ws_catalog[i].protocol && n<=ws_catalog[i].protocol+ws_catalog[i].offset)include=1;
            if(j==255)return fail(10022);
        }
        if(include)mask|=1u<<i;
    }
    unsigned count=0;for(unsigned i=0;i<5;i++)count+=(mask>>i)&1;
    unsigned stride=wide?sizeof(struct ws_protocol_w):sizeof(struct ws_protocol_a),required=count*stride;
    unsigned capacity=*bytes;*bytes=required;
    if(capacity<required || (!buffer && required))return fail(10055);
    unsigned at=0;
    for(unsigned i=0;i<5;i++)if(mask&(1u<<i)) {
        struct ws_protocol_w record;w32_fill(&record,0,sizeof(record));protocol_record(i,&record.info);
        if(wide)for(unsigned j=0;ws_catalog[i].name[j];j++)record.name[j]=(unsigned char)ws_catalog[i].name[j];
        else w32_copy(record.name,ws_catalog[i].name,w32_strlen(ws_catalog[i].name)+1);
        w32_copy((char *)buffer+at*stride,&record,stride);at++;
    }
    return (int)count;
}
int W32API WSAEnumProtocolsA(const int *filter,void *buffer,ULONG *bytes)
{ return enum_protocols(filter,buffer,bytes,0); }
int W32API WSAEnumProtocolsW(const int *filter,void *buffer,ULONG *bytes)
{ return enum_protocols(filter,buffer,bytes,1); }
uintptr_t W32API WSASocketA(int family,int type,int protocol,void *info,unsigned group,unsigned flags)
{
    if(!initialized())return WS_INVALID;
    if(group || flags&~1u)return (uintptr_t)fail(10045);
    if(info) {
        struct ws_protocol supplied;w32_copy(&supplied,info,sizeof(supplied));
        unsigned i=supplied.catalog-0x43490001;
        if(i>=5)return (uintptr_t)fail(10022);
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
