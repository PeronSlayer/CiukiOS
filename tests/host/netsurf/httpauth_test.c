/* fx-bc-nw5: HTTP authentication values against the published vectors.
 * RFC 1320 appendix A.5 (MD4), RFC 2617 section 3.5 and RFC 7616 section
 * 3.9.1 (Digest), MS-NLMP sections 4.2.2.1.2 and 4.2.4 (NT hash, NTLMv2).
 * SPDX-License-Identifier: MIT */
#include "httpauth.h"
#include <assert.h>
#include <bearssl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void unhex(const char *s,unsigned char *out)
{ for(size_t i=0;s[2*i];i++) { unsigned v;assert(sscanf(s+2*i,"%2x",&v)==1);out[i]=(unsigned char)v; } }
static void expect_hex(const unsigned char *data,size_t n,const char *hexs)
{
    unsigned char want[512];size_t bytes=strlen(hexs)/2;assert(bytes==n);unhex(hexs,want);
    if(memcmp(data,want,n)) { for(size_t i=0;i<n;i++)fprintf(stderr,"%02x",data[i]);fprintf(stderr,"\n%s\n",hexs);assert(0); }
}
static int decode(const char *s,unsigned char *out)
{
    static const char d[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int n=0;unsigned bits=0,count=0;
    for(;*s && *s!='=';s++) { bits=bits<<6|(unsigned)(strchr(d,*s)-d);if(++count==4) { out[n++]=(unsigned char)(bits>>16);out[n++]=(unsigned char)(bits>>8);out[n++]=(unsigned char)bits;bits=count=0; } }
    if(count==2)out[n++]=(unsigned char)(bits>>4);
    if(count==3) { out[n++]=(unsigned char)(bits>>10);out[n++]=(unsigned char)(bits>>2); }
    return n;
}
static const char *field(const char *header,const char *name,char *out)
{
    const char *p=strstr(header,name);assert(p);p+=strlen(name);
    size_t n=strcspn(p,"\",");memcpy(out,p,n);out[n]=0;return out;
}
static void md4(void)
{
    static const char *const cases[][2]={{"","31d6cfe0d16ae931b73c59d7e0c089c0"},{"a","bde52cb31de33e46245e05fbdbd6fb24"},
        {"abc","a448017aaf21d8525fc10ae87aa6729d"},{"message digest","d9130a8164549fe818874806e1c7014b"},
        {"abcdefghijklmnopqrstuvwxyz","d79e1c308aa5bbcdeea8ed63df412da9"},
        {"12345678901234567890123456789012345678901234567890123456789012345678901234567890","e33b4ddc9c38f2199c3e7b164fcc0536"}};
    for(unsigned i=0;i<6;i++) { unsigned char out[16];ciuki_auth_md4(cases[i][0],strlen(cases[i][0]),out);expect_hex(out,16,cases[i][1]); }
    /* MS-NLMP 4.2.2.1.2: NTOWFv1("Password") = MD4(UNICODE("Password")). */
    unsigned char pw[16]={'P',0,'a',0,'s',0,'s',0,'w',0,'o',0,'r',0,'d',0},out[16];
    ciuki_auth_md4(pw,16,out);expect_hex(out,16,"a4f49c406510bdcab6824ee7c30fd852");
    puts("PASS md4 RFC 1320 and NTOWFv1");
}
static void digest(void)
{
    struct ciuki_auth_challenge c={0};char header[CIUKI_AUTH_HEADER],value[80];
    /* RFC 2617 3.5. */
    const char *rfc2617="Digest realm=\"testrealm@host.com\", qop=\"auth,auth-int\", nonce=\"dcd98b7102dd2f0e8b11d0f600bfb0c093\", opaque=\"5ccc069c403ebaf9f0171e9517f40e41\"";
    assert(ciuki_auth_parse(rfc2617,strlen(rfc2617),&c)==1 && c.scheme==CIUKI_AUTH_DIGEST && c.qop_auth && !c.sha256);
    assert(!ciuki_auth_digest(header,sizeof(header),&c,"Mufasa","Circle Of Life","GET","/dir/index.html","0a4f113b",1));
    assert(!strcmp(field(header,"response=\"",value),"6629fae49393a05397450978507c4ef1"));
    assert(strstr(header,"username=\"Mufasa\"") && strstr(header,"nc=00000001") && strstr(header,"opaque=\"5ccc069c403ebaf9f0171e9517f40e41\""));
    /* RFC 7616 3.9.1: two challenges, SHA-256 first; the first supported is used. */
    const char *sha="Digest realm=\"http-auth@example.org\", qop=\"auth, auth-int\", algorithm=SHA-256, nonce=\"7ypf/xlj9XXwfDPEoM4URrv/xwf94BcCAzFZH4GiTo0v\", opaque=\"FQhe/qaU925kfnzjCev0ciny7QMkPqMAFRtzCUYo5tdS\"";
    const char *md5="Digest realm=\"http-auth@example.org\", qop=\"auth, auth-int\", algorithm=MD5, nonce=\"7ypf/xlj9XXwfDPEoM4URrv/xwf94BcCAzFZH4GiTo0v\", opaque=\"FQhe/qaU925kfnzjCev0ciny7QMkPqMAFRtzCUYo5tdS\"";
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(sha,strlen(sha),&c)==1 && ciuki_auth_parse(md5,strlen(md5),&c)==1 && c.sha256);
    assert(!ciuki_auth_digest(header,sizeof(header),&c,"Mufasa","Circle of Life","GET","/dir/index.html","f2/wE4q74E6zIJEtWaHKaf5wv/H5QzzpXusqGemxURZJ",1));
    assert(!strcmp(field(header,"response=\"",value),"753927fa0e85d155564e2e272a28d1802ca10daf4496794697cf8db5856cb6c1") && strstr(header,"algorithm=SHA-256"));
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(md5,strlen(md5),&c)==1 && !c.sha256);
    assert(!ciuki_auth_digest(header,sizeof(header),&c,"Mufasa","Circle of Life","GET","/dir/index.html","f2/wE4q74E6zIJEtWaHKaf5wv/H5QzzpXusqGemxURZJ",1));
    assert(!strcmp(field(header,"response=\"",value),"8ca523f5e9506fed4657c9700eebdbec") && strstr(header,"qop=auth,"));
    /* Unknown algorithms and auth-int-only challenges are skipped. */
    const char *mixed="Digest realm=\"r\", nonce=\"n\", algorithm=SHA-512-256, qop=\"auth\", Digest realm=\"r\", nonce=\"x\", qop=\"auth-int\", Basic realm=\"b\"";
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(mixed,strlen(mixed),&c)==1 && c.scheme==CIUKI_AUTH_BASIC && !strcmp(c.realm,"b"));
    /* stale, -sess and RFC 2069 (no qop) responses. */
    const char *legacy="Digest realm=\"old\", nonce=\"abc\", stale=TRUE, algorithm=MD5-sess";
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(legacy,strlen(legacy),&c)==1 && c.stale && c.sess && !c.qop_auth);
    assert(!ciuki_auth_digest(header,sizeof(header),&c,"u","p","POST","/x?y=1","cn",3) && !strstr(header,"nc=") && strstr(header,"algorithm=MD5-sess"));
    /* userhash (RFC 7616 3.4.4): username = H(user ":" realm), with the
     * challenge's algorithm, computed here directly with BearSSL. (The
     * RFC's 3.9.2 example uses SHA-512-256, which is not implemented.) */
    const char *hashed="Digest realm=\"http-auth@example.org\", qop=\"auth\", algorithm=SHA-256, nonce=\"7ypf/xlj9XXwfDPEoM4URrv/xwf94BcCAzFZH4GiTo0v\", charset=UTF-8, userhash=true";
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(hashed,strlen(hashed),&c)==1 && c.userhash && !c.has_opaque);
    assert(!ciuki_auth_digest(header,sizeof(header),&c,"Mufasa","Circle of Life","GET","/dir/index.html","f2/wE4q74E6zIJEtWaHKaf5wv/H5QzzpXusqGemxURZJ",1));
    br_sha256_context h;unsigned char raw[32];char hexed[65];br_sha256_init(&h);br_sha256_update(&h,"Mufasa:http-auth@example.org",28);br_sha256_out(&h,raw);
    for(unsigned i=0;i<32;i++)sprintf(hexed+2*i,"%02x",raw[i]);
    assert(!strcmp(field(header,"username=\"",value),hexed) && strstr(header,"userhash=true") && !strstr(header,"opaque"));
    /* The response itself is unchanged by userhash (3.9.1 SHA-256 value). */
    assert(!strcmp(field(header,"response=\"",value),"753927fa0e85d155564e2e272a28d1802ca10daf4496794697cf8db5856cb6c1"));
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(sha,strlen(sha),&c)==1);
    assert(!ciuki_auth_digest(header,sizeof(header),&c,"J\xc3\xa4s\xc3\xb8n","pw","GET","/","c",1) && strstr(header,"username*=UTF-8''J%C3%A4s%C3%B8n"));
    puts("PASS digest RFC 2617 3.5, RFC 7616 3.9.1, sess, stale, userhash, username*");
}
static void parser(void)
{
    struct ciuki_auth_challenge c={0};
    const char *list="Negotiate, NTLM";assert(ciuki_auth_parse(list,strlen(list),&c)==1 && c.scheme==CIUKI_AUTH_NTLM && !c.token_bytes);
    const char *basic="Basic realm=\"Ciuki \\\"intranet\\\"\", charset=\"UTF-8\"";
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(basic,strlen(basic),&c)==1 && !strcmp(c.realm,"Ciuki \"intranet\""));
    /* Digest is preferred over NTLM and Basic in any order. */
    const char *all="Basic realm=\"b\", NTLM, Digest realm=\"d\", nonce=\"n\"";
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(all,strlen(all),&c)==3 && c.scheme==CIUKI_AUTH_DIGEST && !strcmp(c.realm,"d"));
    const char *bad="Basic realm=\"unterminated";
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(bad,strlen(bad),&c)==-1 && c.scheme==CIUKI_AUTH_NONE);
    const char *token="NTLM TlRMTVNTUAACAAAADAAMADAAAAA=";
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(token,strlen(token),&c)==1 && c.token_bytes==20 && !memcmp(c.token,"NTLMSSP",8));
    char user[64],password[64];
    assert(!ciuki_auth_split("DOMAIN\\user:pa:ss",user,sizeof(user),password,sizeof(password)) && !strcmp(user,"DOMAIN\\user") && !strcmp(password,"pa:ss"));
    assert(ciuki_auth_split(":nouser",user,sizeof(user),password,sizeof(password)) && ciuki_auth_split("nocolon",user,sizeof(user),password,sizeof(password)));
    char header[256];assert(!ciuki_auth_basic(header,sizeof(header),"Aladdin","open sesame") && !strcmp(header,"Basic QWxhZGRpbjpvcGVuIHNlc2FtZQ=="));
    assert(ciuki_auth_basic(header,sizeof(header),"a:b","x"));
    puts("PASS challenge grammar, preference and credentials");
}
static void ntlm(void)
{
    /* MS-NLMP 4.2.4: User/Domain/Password, server challenge 0123456789abcdef,
     * client challenge aa*8, time 0, AV pairs Domain and Server. */
    unsigned char key[16];assert(!ciuki_auth_ntowfv2("User","Domain","Password",key));
    expect_hex(key,16,"0c868a403bfd7a93a3001ef22ef02e3f");
    unsigned char info[36],server[8],client[8],out[256],lm[24];
    static const char info_hex[]="02000c0044006f006d00610069006e00" "01000c00530065007200760065007200" "00000000";
    unhex(info_hex,info);
    unhex("0123456789abcdef",server);memset(client,0xaa,8);
    int n=ciuki_auth_ntlmv2_response(key,server,client,0,info,36,out,sizeof(out),lm);
    assert(n==16+28+36+4);
    expect_hex(out,16,"68cd0ab851e51c96aabc927bebef6a1c");
    /* MS-NLMP 4.2.4.1.3 temp. */
    expect_hex(out+16,(size_t)n-16,"0101000000000000" "0000000000000000" "aaaaaaaaaaaaaaaa" "00000000"
        "02000c0044006f006d00610069006e00" "01000c00530065007200760065007200" "00000000" "00000000");
    expect_hex(lm,24,"86c35097ac9cec102554764a57cccc19aaaaaaaaaaaaaaaa");
    /* NEGOTIATE then AUTHENTICATE answering an MS-NLMP 4.2.4 CHALLENGE. */
    char header[CIUKI_AUTH_HEADER];assert(!ciuki_auth_ntlm_negotiate(header,sizeof(header)) && !strncmp(header,"NTLM ",5));
    unsigned char m[64];assert(decode(header+5,m)==32 && !memcmp(m,"NTLMSSP",8) && m[8]==1);
    unsigned char challenge[48+36]={0};memcpy(challenge,"NTLMSSP",8);challenge[8]=2;
    challenge[12]=12;challenge[14]=12;challenge[16]=48+36;  /* TargetName unused, past the end is empty */
    challenge[12]=0;challenge[14]=0;
    unsigned char flags[4]={0x33,0x82,0x8a,0xe2};memcpy(challenge+20,flags,4);memcpy(challenge+24,server,8);
    challenge[40]=36;challenge[42]=36;challenge[44]=48;memcpy(challenge+48,info,36);
    char text[200];size_t t=ciuki_auth_base64(challenge,sizeof(challenge),text,sizeof(text));assert(t);
    char value[256];snprintf(value,sizeof(value),"NTLM %s",text);
    struct ciuki_auth_challenge c={0};assert(ciuki_auth_parse(value,strlen(value),&c)==1 && c.token_bytes==sizeof(challenge));
    assert(!ciuki_auth_ntlm_authenticate(header,sizeof(header),&c,"User","Domain","Password","COMPUTER",client,0));
    unsigned char a[1024];int bytes=decode(header+5,a);assert(bytes>88 && !memcmp(a,"NTLMSSP",8) && a[8]==3);
    unsigned nt_len=a[20]|a[21]<<8,nt_off=a[24]|a[25]<<8,lm_len=a[12],lm_off=a[16]|a[17]<<8;
    assert(nt_len==84 && lm_len==24);
    expect_hex(a+nt_off,16,"68cd0ab851e51c96aabc927bebef6a1c");
    expect_hex(a+lm_off,24,"86c35097ac9cec102554764a57cccc19aaaaaaaaaaaaaaaa");
    unsigned dl=a[28],doff=a[32]|a[33]<<8,ul=a[36],uoff=a[40]|a[41]<<8,wl=a[44],woff=a[48]|a[49]<<8;
    assert(dl==12 && !memcmp(a+doff,"D\0o\0m\0a\0i\0n\0",12) && ul==8 && !memcmp(a+uoff,"U\0s\0e\0r\0",8) && wl==16 && !memcmp(a+woff,"C\0O\0M\0P\0U\0T\0E\0R\0",16));
    /* A server MsvAvTimestamp is used and LmChallengeResponse becomes Z(24). */
    unsigned char stamped[48+48]={0};memcpy(stamped,challenge,48);stamped[40]=48;stamped[42]=48;
    unsigned char avs[48]={0};memcpy(avs,info,32);avs[32]=7;avs[34]=8;for(unsigned i=0;i<8;i++)avs[36+i]=(unsigned char)(0x11*(i+1));
    memcpy(stamped+48,avs,48);t=ciuki_auth_base64(stamped,sizeof(stamped),text,sizeof(text));snprintf(value,sizeof(value),"NTLM %s",text);
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(value,strlen(value),&c)==1);
    assert(!ciuki_auth_ntlm_authenticate(header,sizeof(header),&c,"User","Domain","Password","COMPUTER",client,123456789));
    bytes=decode(header+5,a);lm_off=a[16]|a[17]<<8;nt_off=a[24]|a[25]<<8;
    static const unsigned char zero[24];assert(!memcmp(a+lm_off,zero,24));
    for(unsigned i=0;i<8;i++)assert(a[nt_off+16+8+i]==0x11*(i+1));
    /* Malformed challenges are refused. */
    challenge[44]=200;t=ciuki_auth_base64(challenge,sizeof(challenge),text,sizeof(text));snprintf(value,sizeof(value),"NTLM %s",text);
    memset(&c,0,sizeof(c));assert(ciuki_auth_parse(value,strlen(value),&c)==1);
    assert(ciuki_auth_ntlm_authenticate(header,sizeof(header),&c,"User","Domain","Password","COMPUTER",client,0));
    puts("PASS ntlm MS-NLMP 4.2.4 NTOWFv2, NTProofStr, LMv2, messages, MsvAvTimestamp");
}
int main(void) { md4();digest();parser();ntlm();return 0; }
