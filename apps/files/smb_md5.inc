/* RFC 1321 / RFC 2104 algorithms for the SMB1 wire format.
 * Original project implementation. SPDX-License-Identifier: MIT */
struct smb_md5_state { uint32_t h[4]; uint64_t bytes; unsigned used; unsigned char block[64]; };
static void smb_md5_block(struct smb_md5_state *s)
{
    static const uint32_t constants[64]={
        0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
        0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
        0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
        0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
        0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
        0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
        0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
        0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
    static const unsigned shifts[4][4]={{7,12,17,22},{5,9,14,20},{4,11,16,23},{6,10,15,21}};
    uint32_t a=s->h[0],b=s->h[1],c=s->h[2],d=s->h[3];
    for(unsigned i=0;i<64;i++) {
        unsigned round=i/16,k=round==0?i:round==1?(5*i+1)%16:round==2?(3*i+5)%16:(7*i)%16;
        uint32_t f=round==0?((b&c)|(~b&d)):round==1?((d&b)|(~d&c)):round==2?(b^c^d):(c^(b|~d));
        uint32_t next=b+rol32(a+f+constants[i]+get32(s->block+4*k),shifts[round][i%4]);
        a=d;d=c;c=b;b=next;
    }
    s->h[0]+=a;s->h[1]+=b;s->h[2]+=c;s->h[3]+=d;
}
static void smb_md5_init(struct smb_md5_state *s)
{ memset(s,0,sizeof(*s));s->h[0]=0x67452301;s->h[1]=0xefcdab89;s->h[2]=0x98badcfe;s->h[3]=0x10325476; }
static void smb_md5_update(struct smb_md5_state *s,const void *data,size_t bytes)
{
    const unsigned char *p=data;s->bytes+=bytes;
    while(bytes) {
        size_t n=64-s->used;if(n>bytes)n=bytes;
        memcpy(s->block+s->used,p,n);s->used+=(unsigned)n;p+=n;bytes-=n;
        if(s->used==64) { smb_md5_block(s);s->used=0; }
    }
}
static void smb_md5_final(struct smb_md5_state *s,unsigned char out[16])
{
    uint64_t bits=s->bytes*8;unsigned char pad[64]={128};
    unsigned count=s->used<56?56-s->used:120-s->used;
    smb_md5_update(s,pad,count);put64(pad,bits);smb_md5_update(s,pad,8);
    for(unsigned i=0;i<4;i++)put32(out+i*4,s->h[i]);
    smb_wipe(pad,sizeof(pad));smb_wipe(s,sizeof(*s));
}
static void smb_hmac(const unsigned char key[16],const void *a,size_t an,const void *b,size_t bn,unsigned char out[16])
{
    struct smb_md5_state s;unsigned char pad[64],inner[16];
    memset(pad,0x36,sizeof(pad));for(unsigned i=0;i<16;i++)pad[i]^=key[i];
    smb_md5_init(&s);smb_md5_update(&s,pad,64);smb_md5_update(&s,a,an);smb_md5_update(&s,b,bn);smb_md5_final(&s,inner);
    memset(pad,0x5c,sizeof(pad));for(unsigned i=0;i<16;i++)pad[i]^=key[i];
    smb_md5_init(&s);smb_md5_update(&s,pad,64);smb_md5_update(&s,inner,16);smb_md5_final(&s,out);
    smb_wipe(pad,sizeof(pad));smb_wipe(inner,sizeof(inner));
}
