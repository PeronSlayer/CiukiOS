/* SPDX-License-Identifier: MIT
 * MS-NLMP LMOWFv1/DESL for the Windows 98 share-level security exchange.
 * DES is the existing MIT-licensed BearSSL constant-time implementation. */
#include "share.h"
#include "../../third_party/bearssl/inc/bearssl_block.h"
#include <errno.h>
#include <string.h>
static void des(const uint8_t in[7],const uint8_t value[8],uint8_t out[8])
{
    uint8_t key[8],iv[8]={0};
    for (unsigned i=0;i<8;i++) {
        unsigned bit=i*7,k=bit/8,shift=bit%8;
        key[i]=(uint8_t)((((unsigned)in[k]<<8 | (k<6 ? in[k+1] : 0))>>(8-shift))&0xfe);
    }
    br_des_ct_cbcenc_keys ctx;br_des_ct_cbcenc_init(&ctx,key,8);memcpy(out,value,8);br_des_ct_cbcenc_run(&ctx,iv,out,8);
    memset(&ctx,0,sizeof(ctx));memset(key,0,sizeof(key));
}
int ns_lm_hash(const char *password,uint8_t out[16])
{
    uint8_t p[14]={0};size_t n=strlen(password);
    if (n>14) { errno=EINVAL;return -1; }
    for (size_t i=0;i<n;i++) { unsigned c=(unsigned char)password[i];if (c<32 || c>126) { errno=EINVAL;return -1; }p[i]=(uint8_t)(c>='a' && c<='z' ? c-32 : c); }
    des(p,(const uint8_t *)"KGS!@#$%",out);des(p+7,(const uint8_t *)"KGS!@#$%",out+8);memset(p,0,sizeof(p));return 0; /* l10n-ignore: SMB/RAP protocol data or stored defaults */
}
void ns_lm_response(const uint8_t hash[16],const uint8_t challenge[8],uint8_t out[24])
{ uint8_t key[21]={0};memcpy(key,hash,16);for (int i=0;i<3;i++) des(key+i*7,challenge,out+i*8);memset(key,0,sizeof(key)); }
int ns_password(const uint8_t hash[16],const uint8_t challenge[8],const uint8_t *reply,size_t n)
{
    if (n!=24) return 0;uint8_t expected[24];ns_lm_response(hash,challenge,expected);
    unsigned diff=0;for (int i=0;i<24;i++) diff|=expected[i]^reply[i];memset(expected,0,sizeof(expected));return !diff;
}
