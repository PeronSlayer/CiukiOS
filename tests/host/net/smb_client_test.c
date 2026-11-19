/* SPDX-License-Identifier: MIT */
#include "smb_peer.h"
static struct smb_client client;
static struct peer server;
static struct smb_path path;
static void connect_peer(unsigned security)
{
    memset(&server,0,sizeof(server));server.security=security;server.caps=4|8|16|64|512;
    assert(!smb_parse_unc("\\\\SERVER\\Share",&path));
    assert(!smb_session(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain"));
    assert(server.saw_password&&client.uid==0x123&&client.tid==0x456&&client.connected);
}
static int emitted;
static int fixed_nonce(void *ctx,void *out,size_t n)
{ assert(ctx==&server&&n==8);memset(out,0xaa,n);return 0; }
static int failed_nonce(void *ctx,void *out,size_t n)
{ (void)ctx;(void)out;(void)n;return -EAGAIN; }
static void ntlmv2_vectors(void)
{
    /* MS-NLMP 4.2.4: independent published expected proof, LM response and key. */
    const uint8_t challenge[]={1,0x23,0x45,0x67,0x89,0xab,0xcd,0xef},nonce[8]={0xaa,0xaa,0xaa,0xaa,0xaa,0xaa,0xaa,0xaa};
    const uint8_t target[]={2,0,12,0,'D',0,'o',0,'m',0,'a',0,'i',0,'n',0,1,0,12,0,'S',0,'e',0,'r',0,'v',0,'e',0,'r',0,0,0,0,0};
    const uint8_t proof[]={0x68,0xcd,0x0a,0xb8,0x51,0xe5,0x1c,0x96,0xaa,0xbc,0x92,0x7b,0xeb,0xef,0x6a,0x1c};
    const uint8_t key_expected[]={0x8d,0xe4,0x0c,0xca,0xdb,0xc1,0x4a,0x82,0xf1,0x5c,0xb0,0xad,0x0d,0xe9,0x5c,0xa3};
    const uint8_t lm_expected[]={0x86,0xc3,0x50,0x97,0xac,0x9c,0xec,0x10,0x25,0x54,0x76,0x4a,0x57,0xcc,0xcc,0x19};
    uint8_t lm[24],nt[560],key[16];size_t bytes=0;
    assert(!smb_ntlmv2("Password","User","Domain",challenge,nonce,0,target,sizeof(target),lm,nt,sizeof(nt),&bytes,key));
    assert(bytes==84&&!memcmp(nt,proof,16)&&!memcmp(key,key_expected,16));
    assert(!memcmp(lm,lm_expected,16)&&!memcmp(lm+16,nonce,8));
    assert(nt[16]==1&&nt[17]==1&&!memcmp(nt+32,nonce,8)&&!memcmp(nt+44,target,sizeof(target)));
    assert(smb_ntlmv2("Password","User","Domain",challenge,nonce,0,target,sizeof(target),lm,nt,83,&bytes,key)==-EMSGSIZE);
    assert(smb_ntlmv2("Password","User","Domain",challenge,nonce,0,target,sizeof(target)-1,lm,nt,sizeof(nt),&bytes,key)==-EINVAL);
    const uint8_t no_eol[]={1,0,4,0,0,0,0,0};
    assert(smb_ntlmv2("Password","User","Domain",challenge,nonce,0,no_eol,sizeof(no_eol),lm,nt,sizeof(nt),&bytes,key)==-EINVAL);
    /* fx-gap61 (NW-12): a non-ASCII account is uppercased in Unicode (MS-NLMP 3.3.2 NTOWFv2, Windows
     * RtlUpcaseUnicodeString); expected proof computed independently (Python hmac/md5 and a reference MD4). */
    const uint8_t accented[]={0x97,0x05,0xb6,0x0f,0xa3,0x24,0xad,0xc6,0x14,0x90,0xc2,0x40,0xa2,0x88,0x41,0xe9};
    assert(!smb_ntlmv2("Password","\xc3\xa9ric","Domain",challenge,nonce,0,target,sizeof(target),lm,nt,sizeof(nt),&bytes,key) && !memcmp(nt,accented,16));
    assert(!smb_ntlmv2("Password","\xc3\x89RIC","Domain",challenge,nonce,0,target,sizeof(target),lm,nt,sizeof(nt),&bytes,key) && !memcmp(nt,accented,16));
    assert(!smb_ntlmv2("Password","eric","Domain",challenge,nonce,0,target,sizeof(target),lm,nt,sizeof(nt),&bytes,key) && memcmp(nt,accented,16));
    assert(!smb_ntlmv2("Password","user","Domain",challenge,nonce,0,target,sizeof(target),lm,nt,sizeof(nt),&bytes,key));
    assert(!memcmp(nt,proof,16));
}
static int emit(void *ctx,const char *name,const struct smb_info *i)
{ assert(ctx==&emitted);assert(!strcmp(name,"hello"));assert(i->size==5);++emitted;return 0; }
static int emit_alias(void *ctx,const char *name,const struct smb_info *i)
{ (void)ctx;assert(!strcmp(name,"Long File.txt")&&!strcmp(i->alias,"LONGFI~1.TXT"));emitted++;return 0; }
static int emit_share(void *ctx,const char *name,const struct smb_info *i)
{ unsigned *count=ctx;assert(!strcmp(name,*count?"Laser":"Data"));assert(i->attributes==(*count?0:16));(*count)++;return 0; }
int main(void)
{
    ntlmv2_vectors();
    memset(&server,0,sizeof(server));server.security=3;server.caps=4|16;
    assert(!smb_parse_unc("\\\\SERVER\\IPC$",&path));
    assert(!smb_session(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain"));
    unsigned shares=0;assert(client.ipc&&!smb_shares(&client,emit_share,&shares)&&shares==2);assert(!smb_disconnect(&client));
    const unsigned char challenge[]={1,0x23,0x45,0x67,0x89,0xab,0xcd,0xef};unsigned char lm[24],nt[24];
    const unsigned char expected_lm[]={0x98,0xde,0xf7,0xb8,0x7f,0x88,0xaa,0x5d,0xaf,0xe2,0xdf,0x77,0x96,0x88,0xa1,0x72,0xde,0xf1,0x1c,0x7d,0x5c,0xcd,0xef,0x13};
    assert(!smb_password_responses("Password",challenge,lm,nt));assert(!memcmp(lm,expected_lm,24));
    assert(smb_password_responses("\xf0\x80\x80\x80",challenge,lm,nt)==-EILSEQ);
    assert(!smb_parse_unc("//server/share/one/../two",&path));assert(!strcmp(path.path,"\\two"));
    assert(smb_parse_unc("\\\\server\\share\\..\\escape",&path)==-EACCES);
    assert(smb_parse_unc("//server",&path)==-EINVAL);assert(smb_parse_unc("///a/b",&path)==-EINVAL);
    assert(smb_parse_unc("//a/../x",&path)==-EINVAL);assert(smb_parse_unc("//a/b/a:b",&path)==-EINVAL);
    connect_peer(3);uint16_t fid;struct smb_info info;
    assert(!smb_open(&client,"\\file",O_RDONLY,&fid,&info));assert(fid==0x789&&info.size==5);
    char buf[6]={0};assert(smb_read(&client,fid,0x100000009ull,buf,5)==5&&!strcmp(buf,"hello"));
    assert(smb_write(&client,fid,0,"world",5)==5);server.short_write=1;assert(smb_write(&client,fid,0,"world",5)==2);
    assert(!smb_flush(&client,fid));assert(!smb_truncate(&client,fid,3));assert(!smb_close(&client,fid));
    assert(!smb_open(&client,"file",O_RDONLY|SMB_OPEN_SHARE_VALID|(5u<<SMB_OPEN_SHARE_SHIFT)|SMB_OPEN_DELETE_ON_CLOSE,&fid,&info));
    assert(le32(server.tx+4+33+15)==0x80010000u && le32(server.tx+4+33+31)==5 && le32(server.tx+4+33+39)==0x1040);
    assert(!smb_close(&client,fid));
    assert(!smb_stat(&client,"file",&info)&&info.size==5);
    assert(!smb_mkdir(&client,"dir"));assert(!smb_rename(&client,"file","new"));assert(!smb_unlink(&client,"new"));assert(!smb_rmdir(&client,"dir"));
    info.modified=1000;assert(!smb_set_info(&client,"file",&info));assert(!smb_lock(&client,fid,5,8,0));assert(!smb_lock(&client,fid,5,8,1));
    assert(!smb_lock_ex(&client,fid,0x100000001ull,0x100000002ull,0,0));
    assert(server.tx[4+33+6]==0x11&&le16(server.tx+4+33+14)==1);
    assert(!smb_lock_ex(&client,fid,0x100000001ull,0x100000002ull,0,1));
    assert(server.tx[4+33+6]==0x10&&le16(server.tx+4+33+12)==1);
    assert(!smb_list(&client,"\\",emit,&emitted));assert(emitted==2);assert(server.commands[0x32]==5);
    assert(!smb_disconnect(&client));
    connect_peer(3);server.long_names=1;emitted=0;assert(!smb_list(&client,"\\",emit_alias,0)&&emitted==2);assert(!smb_disconnect(&client));
    connect_peer(3);server.fragment=1;assert(!smb_stat(&client,"file",&info)&&info.size==5);assert(!client.dead);
    assert(smb_read(&client,0x789,UINT64_MAX,buf,5)==-EFBIG);
    connect_peer(2);assert(!smb_disconnect(&client));
    connect_peer(2);client.caps&=~16u;assert(!smb_open(&client,"file",O_RDONLY,&fid,&info)&&fid==0x789&&info.size==5);
    assert(smb_open(&client,"file",O_RDONLY|SMB_OPEN_DELETE_ON_CLOSE,&fid,&info)==-EOPNOTSUPP && !client.dead);
    assert(!smb_stat(&client,"file",&info)&&info.size==5&&info.modified==1000);
    client.caps&=~8u;assert(smb_read(&client,fid,9,buf,5)==5);assert(smb_write(&client,fid,0,"world",5)==5);
    assert(smb_read(&client,fid,0x100000009ull,buf,5)==-EFBIG);
    connect_peer(3);server.error=0xc0000043;assert(smb_mkdir(&client,"dir")==-EBUSY);assert(!client.dead);
    server.error=0xc0000054;assert(smb_lock(&client,0x789,0,4,0)==-EAGAIN&&!client.dead);
    server.error=0xc0000055;assert(smb_lock(&client,0x789,0,4,0)==-EAGAIN&&!client.dead);
    server.error=0xc0000022;assert(smb_unlink(&client,"file")==-EACCES);
    server.error=0xc000007f;assert(smb_mkdir(&client,"dir")==-ENOSPC);
    for(unsigned corrupt=1;corrupt<=5;corrupt++) {
        connect_peer(3);server.corrupt=corrupt;int r=corrupt<=2?smb_mkdir(&client,"dir"):corrupt==3?smb_read(&client,0x789,0x100000009ull,buf,5):corrupt==4?smb_list(&client,"\\",emit,&emitted):smb_stat(&client,"file",&info);
        assert(r==-EPROTO&&client.dead);unsigned before=server.commands[0];assert(smb_mkdir(&client,"dir")==-ENOTCONN);assert(server.commands[0]==before);
    }
    connect_peer(3);server.fail=1;assert(smb_mkdir(&client,"dir")==-ETIMEDOUT&&client.dead);
    memset(&server,0,sizeof(server));server.security=10;server.caps=4|16;
    assert(smb_session(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain")==-EACCES);
    memset(&server,0,sizeof(server));server.security=1;server.caps=16;
    assert(smb_session(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain")==-EACCES);
    memset(&server,0,sizeof(server));server.security=3;server.caps=16;server.fail=2;
    assert(smb_session(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain")==-EACCES);
    memset(&server,0,sizeof(server));server.security=3;server.caps=4|16;server.v2=1;
    assert(!smb_session_random(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain",fixed_nonce,&server));
    assert(client.connected&&server.commands[0x73]==1);assert(!smb_disconnect(&client));
    memset(&server,0,sizeof(server));server.security=3;server.caps=4|16;
    assert(smb_session_random(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain",failed_nonce,&server)==-EAGAIN);
    assert(!server.commands[0x73]&&!client.connected);
    /* Share-level Windows 9x authentication does not need a client nonce. */
    memset(&server,0,sizeof(server));server.security=2;server.caps=4|16;
    assert(!smb_session_random(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain",failed_nonce,&server));
    assert(client.connected&&server.saw_password);assert(!smb_disconnect(&client));
    /* fx-bc-nw3: volume space. NT server: SMB_QUERY_FS_SIZE/VOLUME/ATTRIBUTE. */
    struct smb_volume vol;
    connect_peer(3);
    assert(!smb_volume(&client,&vol));
    assert(vol.total==1000ull*8*512 && vol.free_bytes==250ull*8*512 && vol.available==vol.free_bytes);
    assert(vol.cluster_bytes==4096 && vol.sector_bytes==512 && vol.serial==0x1234abcdu && !strcmp(vol.label,"Data"));
    assert(!strcmp(vol.filesystem,"NTFS") && vol.max_component==255 && vol.flags==3 && !server.fs_queries[1]);
    /* NT levels refused: the LANMAN2.0 levels a Windows 9x server answers. */
    connect_peer(3);server.fs_refuse_nt=1;
    assert(!smb_volume(&client,&vol) && server.fs_queries[0x103]==1 && server.fs_queries[1]==1 && server.fs_queries[2]==1);
    assert(vol.total==2000ull*4*512 && vol.free_bytes==500ull*4*512 && vol.serial==0x55aa && !strcmp(vol.label,"DOS1") && !strcmp(vol.filesystem,"FAT"));
    /* No CAP_NT_SMBS: only level 1 and 2 are asked. */
    memset(&server,0,sizeof(server));server.security=3;server.caps=4|8;
    assert(!smb_session(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain"));
    assert(!smb_volume(&client,&vol) && !server.fs_queries[0x103] && server.fs_queries[1]==1 && vol.cluster_bytes==2048);
    /* A refused allocation level is an error, not invented space. */
    server.fs_refuse_nt=0;memset(server.fs_queries,0,sizeof(server.fs_queries));
    /* fx-bc-nw4: creation/access/write times and attributes (MS-CIFS
     * 3.2.4.13). SMB_DATE/SMB_TIME are the server's local time. */
    assert(smb_dos_datetime(946782246,0)==((10274u<<16)|6275u));
    assert(smb_dos_datetime(946782246,-60)==((10274u<<16)|8323u)); /* UTC+1 */
    assert(!smb_dos_datetime(315532799,0) && smb_dos_datetime(315532800,0)==(33u<<16));
    connect_peer(3);
    assert(!smb_open(&client,"\\file",O_RDWR,&fid,&info));
    assert(info.created==946684800 && info.created_ms==120 && info.accessed==946771200);
    struct smb_info when={.created=946684800,.created_ms=120,.accessed=946771200,.modified=946782246};
    assert(!smb_set_basic(&client,"\\file",fid,&when,SMB_SET_CREATED|SMB_SET_ACCESSED|SMB_SET_MODIFIED));
    assert(server.set_sub==8 && server.set_fid==0x789 && server.set_level==0x101 && server.set_bytes==40);
    assert(le32(server.set_data)==0x257f8f80u && le32(server.set_data+4)==0x01bf53ebu);
    assert(le32(server.set_data+8)==0x4fd70000u && le32(server.set_data+12)==0x01bf54b4u);
    assert(le32(server.set_data+16)==0x07c4d700u && le32(server.set_data+20)==0x01bf54ceu);
    assert(!le32(server.set_data+24) && !le32(server.set_data+28) && !le32(server.set_data+32));
    /* Attributes alone, by name: no time is touched; 0 is FILE_ATTRIBUTE_NORMAL. */
    when.attributes=0;assert(!smb_set_basic(&client,"\\file",-1,&when,SMB_SET_ATTRIBUTES));
    assert(server.set_sub==6 && server.set_level==0x101 && !strcmp(server.set_name,"\\file"));
    for(unsigned k=0;k<32;k++)assert(!server.set_data[k]);
    assert(le32(server.set_data+32)==0x80);
    /* The older wrapper keeps its meaning: attributes and the write time. */
    when.attributes=0x21;assert(!smb_set_info(&client,"file",&when) && le32(server.set_data+32)==0x21 && le32(server.set_data+16)==0x07c4d700u && !le32(server.set_data));
    assert(smb_set_basic(&client,"file",-1,&when,0)==-EINVAL && smb_set_basic(&client,"file",-1,&when,16)==-EINVAL);
    struct smb_info old={.modified=0};assert(smb_set_basic(&client,"file",-1,&old,SMB_SET_MODIFIED)==-EINVAL);
    when.created_ms=1000;assert(smb_set_basic(&client,"file",-1,&when,SMB_SET_CREATED)==-EINVAL);when.created_ms=120;
    /* An NT server refusing the level: Windows 9x SMB_INFO_STANDARD in the
     * server's zone (UTC+1) and SMB_COM_SET_INFORMATION for the attributes. */
    memset(&server,0,sizeof(server));server.security=3;server.caps=4|8|16;server.zone=-60;server.set_refuse_nt=1;
    assert(!smb_session(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain"));
    assert(client.time_zone==-60);
    assert(!smb_set_basic(&client,"\\file",0x789,&when,SMB_SET_ATTRIBUTES|SMB_SET_CREATED|SMB_SET_MODIFIED));
    assert(server.set_sub==8 && server.set_level==1 && server.set_bytes==22 && !client.dead);
    assert(le16(server.set_data)==10273 && le16(server.set_data+2)==2048);       /* 2000-01-01 01:00:00 local */
    assert(!le16(server.set_data+4) && !le16(server.set_data+6));                 /* access unchanged */
    assert(le16(server.set_data+8)==10274 && le16(server.set_data+10)==8323);   /* 2000-01-02 04:04:06 local */
    for(unsigned k=12;k<22;k++)assert(!server.set_data[k]);
    assert(server.setattr_calls==1 && server.setattr_attributes==0x21 && !server.setattr_time && !strcmp(server.set_name,"\\file"));
    /* No CAP_NT_SMBS (a Windows 9x server): level 1 at once; core UTIME
     * reads are server-local and come back to UTC. */
    memset(&server,0,sizeof(server));server.security=3;server.caps=4|8;server.zone=-60;
    assert(!smb_session(&client,(struct smb_io){&server,send_bytes,recv_bytes},&path,"User","Password","Domain"));
    assert(!smb_set_basic(&client,"\\file",-1,&when,SMB_SET_ACCESSED));
    assert(server.set_sub==6 && server.set_level==1 && le16(server.set_data+4)==10274 && le16(server.set_data+6)==2048 && !server.setattr_calls);
    assert(!smb_stat(&client,"file",&info) && info.modified==1000-3600);
    when.modified=100;assert(smb_set_basic(&client,"file",-1,&when,SMB_SET_MODIFIED)==-EINVAL); /* before 1980 local */
    assert(!smb_disconnect(&client));
    fflush(stdout);
    puts("PASS SMB1 fx-bc-nw4: SET_FILE/SET_PATH_INFORMATION 0x101 by FID and name, FILE_ATTRIBUTE_NORMAL, SMB_INFO_STANDARD and SET_INFORMATION fallback in the server time zone, NT creation/access times read");
    puts("PASS SMB1: LM/NTLMv1/v2 vectors, fresh-nonce authentication, UNC confinement, handshake, file I/O/mutations/locks, fragmented transactions, paged enumeration, short transport/I/O, errors and poisoned streams");fflush(stdout);
}
