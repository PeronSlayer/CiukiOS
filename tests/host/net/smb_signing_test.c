/* Independent RFC1321 oracle supplied by OpenSSL, not the production MD5.
 * Authored classic NT1 peer (MS-CIFS 3.1.5.1). SPDX-License-Identifier: MIT */
#include "smb_peer.h"
#include <openssl/evp.h>
static unsigned char mac_key[576];
static unsigned mac_bytes,sequence,tamper;
static void mac(const unsigned char *p,size_t n,unsigned seq,unsigned char out[16])
{
    EVP_MD_CTX *md=EVP_MD_CTX_new();assert(md);unsigned char number[8]={0};w32(number,seq);
    assert(EVP_DigestInit_ex(md,EVP_md5(),0));assert(EVP_DigestUpdate(md,mac_key,mac_bytes));
    assert(EVP_DigestUpdate(md,p,14));assert(EVP_DigestUpdate(md,number,8));
    assert(EVP_DigestUpdate(md,p+22,n-22));unsigned bytes=0;
    assert(EVP_DigestFinal_ex(md,out,&bytes)&&bytes==16);EVP_MD_CTX_free(md);
}
static void verify(struct peer *s,const unsigned char *p,size_t n)
{
    assert(!(le16(p+10)&0x10)); /* the client never requires signing */
    (void)s;if(p[4]==0x72) { assert(le16(p+10)&4);return; }
    assert(le16(p+10)&4);
    if(p[4]==0x73) { assert(!memcmp(p+14,"BSRSPYL ",8));sequence=0;return; }
    sequence+=2;unsigned char digest[16];mac(p,n,sequence,digest);assert(!memcmp(p+14,digest,8));
}
static void seal(struct peer *s,unsigned char *p,size_t n)
{
    (void)s;if(p[4]==0x72)return;
    unsigned char digest[16];mac(p,n,sequence+1+(tamper==2?2:0),digest);memcpy(p+14,digest,8);
    if(tamper==1)p[n-1]^=1;
    if(tamper==3)memset(p+14,0,8);
}
static int nonce(void *ctx,void *out,size_t bytes)
{ (void)ctx;memset(out,0xaa,bytes);return 0; }
int main(void)
{
    static struct peer peer;static struct smb_client c;struct smb_path path;
    assert(!smb_parse_unc("\\\\SERVER\\Share",&path));
    const unsigned char v1key[16]={0xd8,0x72,0x62,0xb0,0xcd,0xe4,0xb1,0xcb,0x74,0x99,0xbe,0xcc,0xcd,0xf1,0x07,0x84};
    for(unsigned v2=0;v2<2;v2++)for(unsigned required=0;required<2;required++) {
        memset(&peer,0,sizeof(peer));peer.security=7|(required?8:0);peer.caps=4|8|16|64|512;peer.v2=v2;
        peer.verify=verify;peer.seal=seal;tamper=0;
        /* NTLMv1 SessionBaseKey is MD4(NT hash), published MS-NLMP 4.2.2. */
        if(!v2) { memcpy(mac_key,v1key,16);
            const unsigned char response[24]={0x67,0xc4,0x30,0x11,0xf3,0x02,0x98,0xa2,0xad,0x35,0xec,0xe6,0x4f,0x16,0x33,0x1c,0x44,0xbd,0xbe,0xd9,0x27,0x84,0x1f,0x94};
            memcpy(mac_key+16,response,24);mac_bytes=40;
        } else {
            /* Independent Python hmac.new(ResponseKeyNT,proof,md5). */
            const unsigned char key[16]={0x04,0xc5,0x2a,0xca,0xf6,0x84,0x2a,0x41,0x82,0xdd,0xa9,0x40,0xd7,0xbe,0xbd,0x01};
            memcpy(mac_key,key,16);
            const unsigned char response[68]={0x0f,0x8a,0x6f,0xf0,0x1e,0xda,0x2b,0x36,0x77,0xd6,0x7d,0x01,0x76,0x2c,0x96,0xfa,
                1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0xaa,0xaa,0xaa,0xaa,0xaa,0xaa,0xaa,0xaa,
                0,0,0,0,2,0,12,0,'D',0,'o',0,'m',0,'a',0,'i',0,'n',0,0,0,0,0,0,0,0,0};
            memcpy(mac_key+16,response,68);mac_bytes=84;
        }
        assert(!smb_session_random(&c,(struct smb_io){&peer,send_bytes,recv_bytes},&path,"User","Password","Domain",v2?nonce:0,0));
        assert(c.signing_bytes==mac_bytes&&!memcmp(c.signing_key,mac_key,mac_bytes));
        struct smb_info info;peer.fragment=1;assert(!smb_stat(&c,"file",&info)&&info.size==5);
        peer.fragment=0;peer.error=0xc000007f;assert(smb_mkdir(&c,"dir")==-ENOSPC&&!c.dead);
        peer.error=0;assert(!smb_disconnect(&c)&&!c.signing_bytes);
        for(unsigned i=0;i<sizeof(c.signing_key);i++)assert(!c.signing_key[i]);
        for(tamper=1;tamper<=3;tamper++) {
            unsigned wanted=tamper;tamper=0;
            memset(&peer,0,sizeof(peer));peer.security=7|(required?8:0);peer.caps=4|16;peer.v2=v2;peer.verify=verify;peer.seal=seal;
            assert(!smb_session_random(&c,(struct smb_io){&peer,send_bytes,recv_bytes},&path,"User","Password","Domain",v2?nonce:0,0));
            tamper=wanted;assert(smb_mkdir(&c,"dir")==-EPROTO&&c.dead&&!c.signing_bytes);
            unsigned before=peer.commands[0];assert(smb_mkdir(&c,"dir")==-ENOTCONN&&peer.commands[0]==before);
        }
    }
    /* Stock-client policy never requires signing from an unsigned-only peer. */
    memset(&peer,0,sizeof(peer));peer.security=3;peer.caps=4|16;
    assert(!smb_session_random(&c,(struct smb_io){&peer,send_bytes,recv_bytes},&path,"User","Password","Domain",0,0));
    assert(!c.signing_bytes && !(c.flags2&4));assert(!smb_disconnect(&c));
    /* A server requirement cannot be bypassed through an anonymous session
     * or share-level security, which supplies no user session signing key. */
    for(unsigned mode=10;mode<=11;mode++) {
        memset(&peer,0,sizeof(peer));peer.security=mode;peer.caps=4|16;
        assert(smb_session_random(&c,(struct smb_io){&peer,send_bytes,recv_bytes},&path,mode==11?"":"User","Password","Domain",0,0)==-EACCES);
        assert(!peer.commands[0x73] && !c.signing_bytes);
    }
    puts("PASS CIFS signing: v1/v2 keys, optional/required/unsigned, required anonymous/share refusal, setup, sequences, fragments, signed errors, tampering, no replay and key erasure");
}
