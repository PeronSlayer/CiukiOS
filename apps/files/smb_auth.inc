/* LM/NTLM primitives, from the algorithms in MS-NLMP and FIPS 46-3.
 * Original implementation, no vendored source. SPDX-License-Identifier: MIT */
static void smb_wipe(void *p,size_t n) { volatile unsigned char *v=p;while(n--)*v++=0; }
static uint32_t rol32(uint32_t x,unsigned n) { return (x<<n)|(x>>(32-n)); }
#include "smb_md5.inc"
#include "../../src/shared/unicode_upper.inc"
static void smb_md4(const unsigned char *p,size_t n,unsigned char out[16])
{
    uint32_t h[4]={0x67452301,0xefcdab89,0x98badcfe,0x10325476};
    size_t blocks=(n+72)/64;
    for(size_t b=0;b<blocks;b++) {
        unsigned char buf[64]={0};uint32_t x[16];
        for(unsigned i=0;i<64;i++) {
            size_t at=b*64+i;
            if(at<n)buf[i]=p[at];else if(at==n)buf[i]=128;
            if(b+1==blocks && i>=56)buf[i]=(unsigned char)((uint64_t)n*8>>((i-56)*8));
        }
        for(unsigned i=0;i<16;i++)x[i]=get32(buf+i*4);
        uint32_t a=h[0],c=h[2],d=h[3],v=h[1];
        for(unsigned round=0;round<3;round++)for(unsigned i=0;i<16;i++) {
            static const unsigned shifts[3][4]={{3,7,11,19},{3,5,9,13},{3,9,11,15}};
            static const unsigned order[16]={0,8,4,12,2,10,6,14,1,9,5,13,3,11,7,15};
            unsigned k=round==0?i:round==1?(i%4)*4+i/4:order[i];
            uint32_t f=round==0?(v&c)|(~v&d):round==1?(v&c)|(v&d)|(c&d):v^c^d;
            uint32_t next=rol32(a+f+x[k]+(round==0?0:round==1?0x5a827999:0x6ed9eba1),shifts[round][i%4]);
            a=d;d=c;c=v;v=next;
        }
        h[0]+=a;h[1]+=v;h[2]+=c;h[3]+=d;smb_wipe(x,sizeof(x));smb_wipe(buf,sizeof(buf));
    }
    for(unsigned i=0;i<4;i++)put32(out+i*4,h[i]);
    smb_wipe(h,sizeof(h));
}
static uint64_t permute(uint64_t v,unsigned bits,const unsigned char *p,unsigned n)
{ uint64_t r=0;for(unsigned i=0;i<n;i++)r=(r<<1)|((v>>(bits-p[i]))&1);return r; }
static void smb_des(const unsigned char key[7],const unsigned char input[8],unsigned char out[8])
{
    static const unsigned char pc1[]={57,49,41,33,25,17,9,1,58,50,42,34,26,18,10,2,59,51,43,35,27,19,11,3,60,52,44,36,63,55,47,39,31,23,15,7,62,54,46,38,30,22,14,6,61,53,45,37,29,21,13,5,28,20,12,4};
    static const unsigned char pc2[]={14,17,11,24,1,5,3,28,15,6,21,10,23,19,12,4,26,8,16,7,27,20,13,2,41,52,31,37,47,55,30,40,51,45,33,48,44,49,39,56,34,53,46,42,50,36,29,32};
    static const unsigned char ip[]={58,50,42,34,26,18,10,2,60,52,44,36,28,20,12,4,62,54,46,38,30,22,14,6,64,56,48,40,32,24,16,8,57,49,41,33,25,17,9,1,59,51,43,35,27,19,11,3,61,53,45,37,29,21,13,5,63,55,47,39,31,23,15,7};
    static const unsigned char fp[]={40,8,48,16,56,24,64,32,39,7,47,15,55,23,63,31,38,6,46,14,54,22,62,30,37,5,45,13,53,21,61,29,36,4,44,12,52,20,60,28,35,3,43,11,51,19,59,27,34,2,42,10,50,18,58,26,33,1,41,9,49,17,57,25};
    static const unsigned char ep[]={32,1,2,3,4,5,4,5,6,7,8,9,8,9,10,11,12,13,12,13,14,15,16,17,16,17,18,19,20,21,20,21,22,23,24,25,24,25,26,27,28,29,28,29,30,31,32,1};
    static const unsigned char pp[]={16,7,20,21,29,12,28,17,1,15,23,26,5,18,31,10,2,8,24,14,32,27,3,9,19,13,30,6,22,11,4,25};
    static const unsigned char s[8][64]={
      {14,4,13,1,2,15,11,8,3,10,6,12,5,9,0,7,0,15,7,4,14,2,13,1,10,6,12,11,9,5,3,8,4,1,14,8,13,6,2,11,15,12,9,7,3,10,5,0,15,12,8,2,4,9,1,7,5,11,3,14,10,0,6,13},
      {15,1,8,14,6,11,3,4,9,7,2,13,12,0,5,10,3,13,4,7,15,2,8,14,12,0,1,10,6,9,11,5,0,14,7,11,10,4,13,1,5,8,12,6,9,3,2,15,13,8,10,1,3,15,4,2,11,6,7,12,0,5,14,9},
      {10,0,9,14,6,3,15,5,1,13,12,7,11,4,2,8,13,7,0,9,3,4,6,10,2,8,5,14,12,11,15,1,13,6,4,9,8,15,3,0,11,1,2,12,5,10,14,7,1,10,13,0,6,9,8,7,4,15,14,3,11,5,2,12},
      {7,13,14,3,0,6,9,10,1,2,8,5,11,12,4,15,13,8,11,5,6,15,0,3,4,7,2,12,1,10,14,9,10,6,9,0,12,11,7,13,15,1,3,14,5,2,8,4,3,15,0,6,10,1,13,8,9,4,5,11,12,7,2,14},
      {2,12,4,1,7,10,11,6,8,5,3,15,13,0,14,9,14,11,2,12,4,7,13,1,5,0,15,10,3,9,8,6,4,2,1,11,10,13,7,8,15,9,12,5,6,3,0,14,11,8,12,7,1,14,2,13,6,15,0,9,10,4,5,3},
      {12,1,10,15,9,2,6,8,0,13,3,4,14,7,5,11,10,15,4,2,7,12,9,5,6,1,13,14,0,11,3,8,9,14,15,5,2,8,12,3,7,0,4,10,1,13,11,6,4,3,2,12,9,5,15,10,11,14,1,7,6,0,8,13},
      {4,11,2,14,15,0,8,13,3,12,9,7,5,10,6,1,13,0,11,7,4,9,1,10,14,3,5,12,2,15,8,6,1,4,11,13,12,3,7,14,10,15,6,8,0,5,9,2,6,11,13,8,1,4,10,7,9,5,0,15,14,2,3,12},
      {13,2,8,4,6,15,11,1,10,9,3,14,5,0,12,7,1,15,13,8,10,3,7,4,12,5,6,11,0,14,9,2,7,11,4,1,9,12,14,2,0,6,10,13,15,3,5,8,2,1,14,7,4,10,8,13,15,12,9,0,3,5,6,11}};
    uint64_t k=0,v=0;for(unsigned i=0;i<7;i++)k=(k<<8)|key[i];
    uint64_t expanded=0;for(unsigned i=0;i<8;i++)expanded=(expanded<<8)|(((k>>(49-7*i))&127)<<1);
    k=permute(expanded,64,pc1,56);uint32_t c=k>>28,d=k&0xfffffff;
    for(unsigned i=0;i<8;i++)v=(v<<8)|input[i];v=permute(v,64,ip,64);
    uint32_t l=v>>32,r=(uint32_t)v;
    for(unsigned round=0;round<16;round++) {
        unsigned shift=(round==0||round==1||round==8||round==15)?1:2;
        c=((c<<shift)|(c>>(28-shift)))&0xfffffff;d=((d<<shift)|(d>>(28-shift)))&0xfffffff;
        uint64_t sub=permute(((uint64_t)c<<28)|d,56,pc2,48),e=permute(r,32,ep,48)^sub;
        uint32_t f=0;for(unsigned i=0;i<8;i++) { unsigned six=(e>>(42-i*6))&63;unsigned row=((six&32)>>4)|(six&1);f=(f<<4)|s[i][row*16+((six>>1)&15)]; }
        uint32_t next=l^(uint32_t)permute(f,32,pp,32);l=r;r=next;
    }
    v=permute(((uint64_t)r<<32)|l,64,fp,64);for(unsigned i=0;i<8;i++)out[i]=(unsigned char)(v>>(56-8*i));
}
int smb_password_responses(const char *password,const uint8_t challenge[8],uint8_t lm[24],uint8_t nt[24])
{
    unsigned char unicode[512],upper[14]={0},hash[21]={0};size_t bytes;
    int r=utf16(password,unicode,sizeof(unicode),&bytes,0);if(r) { smb_wipe(unicode,sizeof(unicode));return r; }
    smb_md4(unicode,bytes,hash);for(unsigned i=0;i<3;i++)smb_des(hash+i*7,challenge,nt+i*8);
    size_t n=strlen(password);int oem=n<=14;
    for(size_t i=0;i<n && i<14;i++) { unsigned char c=(unsigned char)password[i];if(c>=128)oem=0;upper[i]=c>='a'&&c<='z'?c-32:c; }
    memset(lm,0,24);
    if(oem) {
        memset(hash,0,sizeof(hash));smb_des(upper,(const unsigned char *)"KGS!@#$%",hash);smb_des(upper+7,(const unsigned char *)"KGS!@#$%",hash+8);  /* l10n-ignore */
        for(unsigned i=0;i<3;i++)smb_des(hash+i*7,challenge,lm+i*8);
    }
    smb_wipe(unicode,sizeof(unicode));smb_wipe(hash,sizeof(hash));smb_wipe(upper,sizeof(upper));return 0;
}
int smb_ntlmv2(const char *password,const char *user,const char *domain,
               const uint8_t challenge[8],const uint8_t nonce[8],uint64_t time,
               const void *target,size_t target_bytes,uint8_t lm[24],uint8_t *nt,
               size_t capacity,size_t *nt_bytes,uint8_t key[16])
{
    /* Target includes the terminating MsvAvEOL; the trailing reserved DWORD
     * after AvPairs is separate. Bounded before any addition or output. */
    if(!password||!user||!domain||!challenge||!nonce||!target||target_bytes<4||
       target_bytes>512||!nt||!nt_bytes||!lm||!key) return -EINVAL;
    *nt_bytes=0;
    if(capacity<48+target_bytes) return -EMSGSIZE;
    const unsigned char *av=target;size_t at=0;int ended=0;
    while(at+4<=target_bytes) {
        unsigned id=get16(av+at),n=get16(av+at+2);at+=4;
        if(!id) { if(n||at!=target_bytes)return -EINVAL;ended=1;break; }
        if(n>target_bytes-at)return -EINVAL;at+=n;
    }
    if(!ended||at!=target_bytes)return -EINVAL;
    unsigned char unicode[512],identity[1024],hash[16],response[16];size_t bytes=0,un=0,dn=0;
    int r=utf16(password,unicode,sizeof(unicode),&bytes,0);
    if(!r)r=utf16(user,identity,sizeof(identity),&un,0);
    if(!r) {
        /* NTOWFv2 = HMAC-MD5(MD4(password), UPPERCASE(user) || domain) ([MS-NLMP]
         * 3.3.2): the user name is uppercased in Unicode, as Windows'
         * RtlUpcaseUnicodeString does (simple case mapping, BMP; fx-gap61 NW-12). */
        for(size_t i=0;i<un;i+=2) {
            unsigned c=get16(identity+i);
            if(c<0xd800 || c>0xdfff)put16(identity+i,cu_unicode_upper((uint16_t)c));
        }
    }
    if(!r)r=utf16(domain,identity+un,sizeof(identity)-un,&dn,0);
    if(!r) {
        smb_md4(unicode,bytes,hash);smb_hmac(hash,identity,un+dn,0,0,response);
        memset(nt,0,48+target_bytes);nt[16]=nt[17]=1;put64(nt+24,time);memcpy(nt+32,nonce,8);
        memcpy(nt+44,target,target_bytes);
        smb_hmac(response,challenge,8,nt+16,32+target_bytes,nt);
        smb_hmac(response,challenge,8,nonce,8,lm);memcpy(lm+16,nonce,8);
        smb_hmac(response,nt,16,0,0,key);*nt_bytes=48+target_bytes;
    }
    smb_wipe(unicode,sizeof(unicode));smb_wipe(identity,sizeof(identity));
    smb_wipe(hash,sizeof(hash));smb_wipe(response,sizeof(response));return r;
}
