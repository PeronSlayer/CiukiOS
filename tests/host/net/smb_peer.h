#ifndef CIUKI_SMB_TEST_PEER_H
#define CIUKI_SMB_TEST_PEER_H
/* Independent byte-level peer: no production encoders or parsers.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/files/smb_client.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned le16(const unsigned char *p) { return p[0]+256u*p[1]; }
static unsigned le32(const unsigned char *p) { return le16(p)+65536u*le16(p+2); }
static void w16(unsigned char *p,unsigned v) { p[0]=v;p[1]=v>>8; }
static void w32(unsigned char *p,unsigned v) { w16(p,v);w16(p+2,v>>16); }
struct peer {
    unsigned char tx[SMB_WIRE+4],rx[SMB_WIRE+16];size_t sent,size,used,received;
    unsigned commands[256],security,caps,error,corrupt,page,fail,short_write,directory,fragment,v2;
    unsigned char pending[SMB_WIRE+16];size_t pending_size;
    unsigned rap_status,rap_changes,rap_bad_offset;
    unsigned applied_writes;unsigned char written[5];
    unsigned long_names;
    /* fx-peerqual: Samba's FIND reply keeps the aligned entry size in the last NextEntryOffset. */
    unsigned samba_next;
    unsigned fs_refuse_nt,fs_queries[0x106];
    /* fx-bc-nw4: ServerTimeZone, set-information requests and levels. */
    int zone;unsigned set_refuse_nt,set_sub,set_level,set_fid,set_bytes,setattr_calls,setattr_attributes,setattr_time;
    unsigned char set_data[64];char set_name[64];
    int saw_password;
    /* fx-gap61 NW-12 DFS: the tree is in DFS (tree-connect OptionalSupport 2), the Flags2 bits seen on requests,
     * the last TRANS2_GET_DFS_REFERRAL parameters and the response data the test wants returned. */
    unsigned dfs_tree,flags2_seen,dfs_request_len,dfs_response_len,dfs_calls;
    unsigned char dfs_request[2200],dfs_response[4096];
    char last_path[1100];
    /* fx-gap61 round 3: RAP NetWkstaUserLogon (opcode 132) answer: parameters and data the test authors. */
    unsigned logon_calls,logon_param_len,logon_data_len;unsigned char logon_param[8],logon_data[512];char logon_user[32],logon_station[32];
    void (*verify)(struct peer *,const unsigned char *,size_t);
    void (*seal)(struct peer *,unsigned char *,size_t);
};
static void reply(struct peer *s)
{
    const unsigned char *q=s->tx+4;unsigned cmd=q[4];s->commands[cmd]++;
    assert(!memcmp(q,"\xffSMB",4));assert(le16(q+26)==1);
    if(s->verify)s->verify(s,q,s->sent-4);
    s->flags2_seen|=le16(q+10);
    unsigned wc=0;size_t data=0;
    switch(cmd) { case 0x72:wc=17;break;case 0x73:case 0x75:wc=3;break;case 0xa2:wc=34;break;case 0x2d:wc=15;break;case 0x2e:wc=12;data=5;break;case 0x2f:wc=6;break;case 0x25:case 0x32:wc=10;break;case 8:wc=10;break; }
    unsigned char *p=s->rx+4;memset(s->rx,0,sizeof(s->rx));memcpy(p,q,32);p[9]|=0x80;p[32]=(unsigned char)wc;
    size_t at=35+2*wc;
    if(cmd==0x72) {
        assert(q[32]==0);assert(le16(q+33)==12);assert(!memcmp(q+35,"\2NT LM 0.12",12));
        w16(p+33,0);p[35]=(unsigned char)s->security;w16(p+36,1);w32(p+40,32768);w32(p+48,0x1234);w32(p+52,s->caps);p[66]=8;
        w16(p+64,(unsigned)(s->zone&0xffff)); /* ServerTimeZone, minutes */
        memcpy(p+at,"\x01\x23\x45\x67\x89\xab\xcd\xef",8);data=8;
    } else if(cmd==0x73) {
        assert(q[32]==13);assert(le32(q+43)==0x1234);w16(p+28,0x123);
        if(s->security&1) {
            assert(le16(q+47)==24&&le16(q+49)==(s->v2?68:24));s->saw_password=1;
            const unsigned char nt[]={0x67,0xc4,0x30,0x11,0xf3,0x02,0x98,0xa2,0xad,0x35,0xec,0xe6,0x4f,0x16,0x33,0x1c,0x44,0xbd,0xbe,0xd9,0x27,0x84,0x1f,0x94};
            if(s->v2) {
                /* Python stdlib hmac/hashlib with MS-NLMP's independent
                 * ResponseKeyNT, zero FILETIME and the domain-only AV list. */
                const unsigned char proof[]={0x0f,0x8a,0x6f,0xf0,0x1e,0xda,0x2b,0x36,0x77,0xd6,0x7d,0x01,0x76,0x2c,0x96,0xfa};
                assert(!memcmp(q+85,proof,16));assert(q[101]==1&&q[102]==1);
                for(unsigned i=0;i<8;i++)assert(q[117+i]==0xaa);
                assert(le16(q+129)==2&&le16(q+131)==12);
            } else assert(!memcmp(q+61+24,nt,24));
        } else assert(le16(q+47)==1&&le16(q+49)==0);
        if(s->fail==2)w16(p+37,1);
    } else if(cmd==0x75) {
        assert(le16(q+28)==0x123);w16(p+24,0x456);w16(p+37,s->dfs_tree?2:0);
        if(!(s->security&1)) { assert(le16(q+39)==24);s->saw_password=1; }
    } else if(cmd==0xa2) {
        assert(q[32]==24);assert(le32(q+68)==1||le32(q+68)==2);assert(le32(q+76)==2);
        w16(p+38,0x789);w32(p+76,0x20);w32(p+88,5);
        /* CreateTime 2000-01-01 00:00:00.120 UTC, LastAccessTime 2000-01-02. */
        w32(p+44,0x257f8f80u);w32(p+48,0x01bf53ebu);w32(p+52,0x4fd70000u);w32(p+56,0x01bf54b4u);
    } else if(cmd==0x2d) {
        assert(q[32]==15&&le16(q+39)==0x40);assert(le16(q+49)==1);
        w16(p+37,0x789);w16(p+39,0x20);w32(p+41,1000);w32(p+45,5);
    } else if(cmd==8) {
        w16(p+33,0x20);w32(p+35,1000);w32(p+39,5);
    } else if(cmd==9) {
        /* SMB_COM_SET_INFORMATION (MS-CIFS 2.2.4.10.1). */
        assert(q[32]==8&&q[51]==4);s->setattr_calls++;s->setattr_attributes=le16(q+33);s->setattr_time=le32(q+35);
        size_t n=0;
        if(le16(q+10)&0x8000) { while(n+1<sizeof(s->set_name)&&q[52+2*n])n++;for(size_t j=0;j<n;j++)s->set_name[j]=(char)q[52+2*j]; }
        else { while(n+1<sizeof(s->set_name)&&q[52+n])n++;memcpy(s->set_name,q+52,n); }
        s->set_name[n]=0;
    } else if(cmd==0x2e) {
        assert(le16(q+37)==0x789);assert(le32(q+39)==9);assert(q[32]==10||q[32]==12);if(q[32]==12)assert(le32(q+53)==1);
        w16(p+43,5);w16(p+45,(unsigned)at);memcpy(p+at,"hello",5);
        if(s->corrupt==3)w16(p+45,10);
    } else if(cmd==0x2f) {
        assert(q[32]==14||q[32]==12);unsigned offset=q[32]==14?64:60;assert(le16(q+55)==offset);unsigned bytes=le16(q+53);assert(bytes==5);assert(!memcmp(q+offset,"world",5));
        w16(p+37,s->short_write?2:5);
        if(!s->error) { s->applied_writes++;memcpy(s->written,q+offset,5); }
    } else if(cmd==0x25 && le16(q+53)+2<=s->sent-4 && le16(q+le16(q+53))==0x73) {
        /* MS-RAP NetUserPasswordSet2 (fx-bc-cp provider passwords). */
        assert(q[32]==14 && !memcmp(q+63,"\\PIPE\\LANMAN",13));
        unsigned count=le16(q+51),offset=le16(q+53);assert(count==54 && offset>=76 && offset+count<=s->sent-4);
        const unsigned char *rap=q+offset;assert(le16(rap)==0x73 && !memcmp(rap+2,"zb16b16WW\0\0",11));
        assert(!strcmp((const char *)rap+13,"User"));assert(!strcmp((const char *)rap+18,"Password"));assert(!strcmp((const char *)rap+34,"Next"));
        for(unsigned i=26;i<34;i++)assert(!rap[i]);for(unsigned i=38;i<50;i++)assert(!rap[i]);assert(le16(rap+50)==0 && le16(rap+52)==4);
        if(!s->rap_status)s->rap_changes++;
        w16(p+33,4);w16(p+39,4);w16(p+41,s->rap_bad_offset ? 65535 : (unsigned)at);w16(p+at,s->rap_status);data=4;
    } else if(cmd==0x25 && le16(q+53)+2<=s->sent-4 && le16(q+le16(q+53))==132) {
        /* RAP NetWkstaUserLogon: descriptors, level 1, user_logon_req_1 (54 bytes), two buffer sizes. */
        unsigned count=le16(q+51),offset=le16(q+53);assert(count==94 && offset+count<=s->sent-4);
        const unsigned char *rap=q+offset;assert(!memcmp(rap+2,"OOWb54WrLh\0WB21BWDWWDDDDDDDzzzD\0",32) && le16(rap+34)==1);
        memcpy(s->logon_user,rap+36,21);s->logon_user[21]=0;memcpy(s->logon_station,rap+74,16);s->logon_station[16]=0;
        for(unsigned i=57;i<74;i++)assert(!rap[i]);                                /* no password travels in the request */
        assert(le16(rap+90)>=78 && le16(rap+92)==le16(rap+90));s->logon_calls++;
        memcpy(p+at,s->logon_param,s->logon_param_len);memcpy(p+at+s->logon_param_len,s->logon_data,s->logon_data_len);
        w16(p+33,s->logon_param_len);w16(p+35,s->logon_data_len);w16(p+39,s->logon_param_len);w16(p+41,(unsigned)at);
        w16(p+45,s->logon_data_len);w16(p+47,(unsigned)at+s->logon_param_len);data=s->logon_param_len+s->logon_data_len;
    } else if(cmd==0x25) {
        assert(q[32]==14&&q[59]==0);unsigned po=le16(q+53);assert(po+19<=s->sent-4);
        assert(!memcmp(q+po,"\0\0WrLeh\0B13BWz\0\1\0",17));assert(le16(q+po+17)>8192);
        unsigned char *payload=p+at;w16(payload+4,3);w16(payload+6,3);
        memcpy(payload+8,"Data",5);w16(payload+8+14,0);
        memcpy(payload+28,"Laser",6);w16(payload+28+14,1);
        memcpy(payload+48,"IPC$",5);w16(payload+48+14,3);
        w16(p+33,8);w16(p+35,60);w16(p+39,8);w16(p+41,(unsigned)at);w16(p+45,60);w16(p+47,(unsigned)at+8);data=68;
    } else if(cmd==0x32) {
        assert(q[32]==15&&q[59]==1);unsigned sub=le16(q+61),pn=le16(q+51),po=le16(q+53),dn=le16(q+55),dof=le16(q+57);
        assert(po==68&&po+pn<=s->sent-4);if(dn)assert(!(dof%4)&&dof+dn<=s->sent-4);
        unsigned par=0,bytes=0;
        unsigned char *payload=p+at;
        int refused=0;
        if(sub==3) {
            /* fx-bc-nw3: TRANS2_QUERY_FS_INFORMATION, MS-CIFS 2.2.8.2. */
            unsigned level=le16(q+po);assert(pn==2&&!dn&&level<0x106);s->fs_queries[level]++;
            if(level>=0x100 && s->fs_refuse_nt) refused=1;
            else if(level==0x103) { bytes=24;w32(payload,1000);w32(payload+8,250);w32(payload+16,8);w32(payload+20,512); }
            else if(level==0x102) { bytes=26;w32(payload+8,0x1234abcdu);w32(payload+12,8);memcpy(payload+18,"D\0a\0t\0a\0",8); }
            else if(level==0x105) { bytes=20;w32(payload,3);w32(payload+4,255);w32(payload+8,8);memcpy(payload+12,"N\0T\0F\0S\0",8); }
            else if(level==1) { bytes=18;w32(payload+4,4);w32(payload+8,2000);w32(payload+12,500);w16(payload+16,512); }
            else if(level==2) { bytes=13;w32(payload,0x55aa);payload[4]=4;memcpy(payload+5,"D\0O\0S\0\x31\0",8); }
            else refused=1;
        }
        else if(sub==0x10) {
            /* TRANS2_GET_DFS_REFERRAL (MS-CIFS 2.2.6.16): MaxReferralLevel then the null-terminated Unicode path. */
            assert(pn>=4&&pn<=sizeof(s->dfs_request)&&!dn);s->dfs_calls++;s->dfs_request_len=pn;memcpy(s->dfs_request,q+po,pn);
            assert(le16(q+po)==3);bytes=s->dfs_response_len;memcpy(payload,s->dfs_response,bytes);
        }
        else if(sub==5) { assert(le16(q+po)==0x107);bytes=100;w32(payload+48,5);w32(payload+32,s->directory?16:0x20); }
        else if(sub==8 && le16(q+po+2)==0x104) { assert(pn==6&&dn==8);par=2; }
        else if(sub==6||sub==8) {
            /* fx-bc-nw4: TRANS2_SET_PATH/FILE_INFORMATION, MS-CIFS 2.2.6.7/2.2.6.9. */
            unsigned level=sub==8?le16(q+po+2):le16(q+po);assert(level==0x101||level==1);
            assert(dn==(level==0x101?40u:22u)&&dn<=sizeof(s->set_data));
            s->set_sub=sub;s->set_level=level;s->set_fid=sub==8?le16(q+po):0xffffu;s->set_bytes=dn;memcpy(s->set_data,q+dof,dn);
            if(sub==8)assert(pn==6);
            else if(le16(q+10)&0x8000) { size_t n=0;while(n+1<sizeof(s->set_name)&&q[po+6+2*n])n++;for(size_t j=0;j<n;j++)s->set_name[j]=(char)q[po+6+2*j];s->set_name[n]=0; }
            else { size_t n=0;while(n+1<sizeof(s->set_name)&&q[po+6+n])n++;memcpy(s->set_name,q+po+6,n);s->set_name[n]=0; }
            if(level==0x101&&s->set_refuse_nt)refused=1;
            par=2;
        }
        else if(sub==1||sub==2) {
            par=sub==1?10:8;w16(payload,sub==1?0xabc:1);w16(payload+2,sub==1?1:1);if(sub==1)w16(payload+4,0);
            unsigned char *e=payload+par;bytes=par+94+10;w32(e+40,5);w32(e+56,0x20);w32(e+60,10);memcpy(e+94,"h\0e\0l\0l\0o\0",10);
            if(s->long_names) {
                const char *name="Long File.txt",*alias="LONGFI~1.TXT";
                unsigned length=(unsigned)strlen(name);w32(e+60,2*length);bytes=par+94+2*length;
                for(unsigned j=0;j<length;j++)w16(e+94+2*j,(unsigned char)name[j]);
                e[68]=(unsigned char)(2*strlen(alias));for(unsigned j=0;alias[j];j++)w16(e+70+2*j,(unsigned char)alias[j]);
            }
            if(sub==2) { assert(le16(q+po)==0xabc);assert(le16(q+po+10)==10); }
            if(s->samba_next)w32(e,(94+le32(e+60)+3)&~3u);
            if(s->corrupt==4)w32(e,UINT32_MAX);
        }
        if(!bytes)bytes=par;
        w16(p+33,par);w16(p+35,bytes-par);w16(p+39,par);w16(p+41,(unsigned)at);w16(p+45,bytes-par);w16(p+47,(unsigned)at+par);data=bytes;
        if(s->corrupt==5)w16(p+49,65535);
        if(refused) { w32(p+5,0xc0000003u);p[32]=0;at=35;data=0; } /* STATUS_INVALID_INFO_CLASS */
    }
    if(s->error) { w32(p+5,s->error);p[32]=0;at=35;data=0; }
    w16(p+at-2,(unsigned)data);
    size_t n=at+data;
    if(s->corrupt==1)p[30]^=1;if(s->corrupt==2)w16(p+at-2,65535);
    s->rx[1]=(unsigned char)(n>>16);s->rx[2]=(unsigned char)(n>>8);s->rx[3]=(unsigned char)n;s->size=n+4;s->used=0;
    if(s->fragment && cmd==0x32 && le16(p+35)>=2) {
        unsigned full=le16(p+35),first=full/2;size_t original_at=le16(p+47);
        memcpy(s->pending,s->rx,s->size);unsigned char *second=s->pending+4;
        memmove(second+55,p+original_at+first,full-first);w16(second+45,full-first);w16(second+47,55);w16(second+49,first);
        w16(second+39,0);w16(second+41,0);w16(second+43,0);w16(second+53,full-first);
        size_t second_n=55+full-first;s->pending[2]=(unsigned char)(second_n>>8);s->pending[3]=(unsigned char)second_n;s->pending_size=second_n+4;
        w16(p+45,first);w16(p+at-2,first);n=at+first;s->rx[2]=(unsigned char)(n>>8);s->rx[3]=(unsigned char)n;s->size=n+4;
    }
    if(s->seal) {
        s->seal(s,p,n);
        if(s->pending_size)s->seal(s,s->pending+4,s->pending_size-4);
    }
}
static int send_bytes(void *ctx,const void *p,size_t n)
{
    struct peer *s=ctx;if(s->fail==1)return -ETIMEDOUT;
    if(s->received==s->sent && s->sent) { s->sent=0;s->received=0; }
    size_t take=n>3?3:n;assert(s->sent+take<=sizeof(s->tx));memcpy(s->tx+s->sent,p,take);s->sent+=take;
    if(s->sent>=4) { size_t total=4+((size_t)s->tx[1]<<16)+((size_t)s->tx[2]<<8)+s->tx[3];if(s->sent==total) { reply(s);s->received=s->sent; } }
    return (int)take;
}
static int recv_bytes(void *ctx,void *p,size_t n)
{ struct peer *s=ctx;if(s->fail==3)return 0;if(s->used==s->size&&s->pending_size) { memcpy(s->rx,s->pending,s->pending_size);s->size=s->pending_size;s->used=0;s->pending_size=0; }size_t left=s->size-s->used;if(n>left)n=left;if(n>2)n=2;memcpy(p,s->rx+s->used,n);s->used+=n;return (int)n; }

#endif
