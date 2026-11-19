/* MPPC (RFC 2118) port check: the RFC's own examples, the FreeBSD codec in
 * src/kernel/net/lwip/mppc.c against the independent reference codec of
 * mppc_ref.h in both directions (history, restart and flush included), and a
 * hostile-input run under ASan/UBSan. SPDX-License-Identifier: GPL-2.0-only */
#include "mppc.h"
#include "mppc_ref.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned seed=12345;
static unsigned rnd(void) {seed=seed*1103515245u+12345u;return seed>>8;}

/* Bit string of the RFC ("1111 000011") to bytes, zero padded. */
static unsigned bits(const char *s,uint8_t *out)
{
    unsigned n=0;memset(out,0,64);
    for(;*s;s++) {if(*s==' ')continue;assert(*s=='0'||*s=='1');if(*s=='1')out[n>>3]|=(uint8_t)(0x80>>(n&7));n++;}
    return n;
}
static void check_writer(const char *expect,void (*emit)(struct mwrite *,unsigned,unsigned),unsigned a,unsigned b)
{
    uint8_t want[64],got[64];unsigned n=bits(expect,want);struct mwrite w={got,0};emit(&w,a,b);
    assert(w.at==n && !memcmp(want,got,(n+7)/8));
}
static void e_lit(struct mwrite *w,unsigned a,unsigned b) {(void)b;mw_literal(w,(uint8_t)a);}
static void e_off(struct mwrite *w,unsigned a,unsigned b) {(void)b;mw_offset(w,a);}
static void e_len(struct mwrite *w,unsigned a,unsigned b) {(void)b;mw_length(w,a);}

static unsigned pdecode(const uint8_t *in,unsigned n,char *hist,int flags,uint8_t *out,int *rtn)
{
    uint8_t padded[9000+MPPC_INPUT_PAD];assert(n<=9000);memcpy(padded,in,n);memset(padded+n,0,MPPC_INPUT_PAD);
    unsigned char *src=padded,*dst=out;unsigned long sc=n,dc=8193;
    *rtn=MPPC_Decompress(&src,&dst,&sc,&dc,hist,flags);
    return (unsigned)(8193-dc);
}

static void rfc_vectors(void)
{
    check_writer("01010110",e_lit,0x56,0);check_writer("101100111",e_lit,0xe7,0);
    check_writer("1111 000011",e_off,3,0);check_writer("1110 01000000",e_off,128,0);check_writer("110 0001011000000",e_off,1024,0);
    check_writer("110 111",e_len,15,0);check_writer("111110 111000",e_len,120,0);check_writer("111111111110 000000000001",e_len,4097,0);
    /* the RFC's example string: for whom the bell tolls,<16,15> <40,4><19,3>e. */
    static const char text[]="for whom the bell tolls, the bell tolls for thee.";
    uint8_t enc[128];struct mwrite w={enc,0};
    for(unsigned i=0;i<24;i++)mw_literal(&w,(uint8_t)text[i]);
    mw_copy(&w,16,15);mw_literal(&w,' ');mw_copy(&w,40,4);mw_copy(&w,19,3);mw_literal(&w,'e');mw_literal(&w,'.');
    unsigned n=(w.at+7)/8;
    char *h=malloc(MPPC_SizeOfDecompressionHistory());MPPC_InitDecompressionHistory(h);
    uint8_t out[8200];int rtn;unsigned got=pdecode(enc,n,h,0,out,&rtn);
    assert((rtn&MPPC_OK)==MPPC_OK && got==sizeof(text)-1 && !memcmp(out,text,got));
    /* The same string through the reference decoder. */
    struct mref *m=malloc(sizeof(*m));mref_flush(m);uint8_t *d;assert(mref_decode(m,enc,n,&d)==(int)(sizeof(text)-1) && !memcmp(d,text,sizeof(text)-1));
    /* And the production compressor back through the reference decoder. */
    char *c=malloc(MPPC_SizeOfCompressionHistory());MPPC_InitCompressionHistory(c);
    uint8_t plain[sizeof(text)],comp[200];memcpy(plain,text,sizeof(text)-1);
    unsigned char *src=plain,*dst=comp;unsigned long sc=sizeof(text)-1,dc=sizeof(comp);
    rtn=MPPC_Compress(&src,&dst,&sc,&dc,c,MPPC_SAVE_HISTORY,0);assert((rtn&MPPC_OK)==MPPC_OK && !(rtn&MPPC_EXPANDED));
    mref_flush(m);assert(mref_decode(m,comp,(unsigned)(sizeof(comp)-dc),&d)==(int)(sizeof(text)-1) && !memcmp(d,text,sizeof(text)-1));
    /* PFC: a one-octet protocol field (0x21 = IP) comes back as 00 21. */
    {
        uint8_t pkt[]={0x21,0x45,0,0,0x1c,0,0,0,0,0x40,17,0,0,0,0,0,1,10,0,0,2},cc[64];
        MPPC_InitCompressionHistory(c);MPPC_InitDecompressionHistory(h);
        unsigned char *s2=pkt,*d2=cc;unsigned long sc2=sizeof(pkt),dc2=sizeof(cc);
        rtn=MPPC_Compress(&s2,&d2,&sc2,&dc2,c,MPPC_SAVE_HISTORY,0);assert((rtn&MPPC_OK)==MPPC_OK);
        got=pdecode(cc,(unsigned)(sizeof(cc)-dc2),h,0,out,&rtn);assert((rtn&MPPC_OK)==MPPC_OK && got==sizeof(pkt)+1 && out[0]==0 && !memcmp(out+1,pkt,sizeof(pkt)));
    }
    free(h);free(c);free(m);
}

/* Test data with repeats at near and far distances, and long runs. */
static unsigned make_packet(uint8_t *p,unsigned max,const uint8_t *pool)
{
    unsigned n=3+rnd()%max,i=0;
    /* The decompressor expands a protocol field sent in PFC form (odd first octet), as RFC 1661 3.2 says. */
    while(i<n) {
        unsigned kind=rnd()%5,len=1+rnd()%40;
        if(kind==0)for(unsigned j=0;j<len&&i<n;j++)p[i++]=(uint8_t)rnd();                   /* noise */
        else if(kind==1)for(unsigned j=0;j<len*8&&i<n;j++)p[i++]=0;                          /* run */
        else {unsigned at=rnd()%(65536-64);for(unsigned j=0;j<len&&i<n;j++)p[i++]=pool[at+j];} /* repeated text */
    }
    p[0]&=0xfe;
    return n;
}

static void cross(unsigned packets,unsigned max,int stateless)
{
    uint8_t *pool=malloc(65536);for(unsigned i=0;i<65536;i++)pool[i]=(uint8_t)(((i*7+i/13)^(rnd()&0x1f))|0x20);
    char *comp=malloc(MPPC_SizeOfCompressionHistory()),*deco=malloc(MPPC_SizeOfDecompressionHistory());
    struct mref *rd=malloc(sizeof(*rd)),*re=malloc(sizeof(*re));
    MPPC_InitCompressionHistory(comp);MPPC_InitDecompressionHistory(deco);mref_flush(rd);mref_flush(re);
    int sender_flushed=0;unsigned compressed=0,expanded=0,restarts=0,maxgain=0;
    for(unsigned k=0;k<packets;k++) {
        uint8_t in[9000],out[9200],back[9200];unsigned n=make_packet(in,max,pool);int rtn;
        /* A: production compressor -> reference decoder */
        if(stateless||sender_flushed||(rnd()%97)==0) {MPPC_InitCompressionHistory(comp);mref_flush(rd);}
        unsigned char *src=in,*dst=out;unsigned long sc=n,dc=sizeof(out);
        rtn=MPPC_Compress(&src,&dst,&sc,&dc,comp,stateless?0:MPPC_SAVE_HISTORY,0);assert((rtn&MPPC_OK)==MPPC_OK);
        unsigned clen=(unsigned)(sizeof(out)-dc);sender_flushed=!!(rtn&MPPC_EXPANDED)||stateless;
        if(rtn&MPPC_EXPANDED) {expanded++;assert(clen>n);continue;}
        if(rtn&MPPC_RESTART_HISTORY) {mref_restart(rd);restarts++;}
        uint8_t *d;int dn=mref_decode(rd,out,clen,&d);assert(dn==(int)n && !memcmp(d,in,n));compressed++;if(n>clen&&n-clen>maxgain)maxgain=n-clen;
        /* B: reference encoder -> production decompressor */
        if(stateless||(rnd()%89)==0) {mref_flush(re);MPPC_InitDecompressionHistory(deco);}
        int restart;unsigned elen=mref_encode(re,in,n,out,&restart);
        unsigned got=pdecode(out,elen,deco,restart?MPPC_RESTART_HISTORY:0,back,&rtn);
        if(!((rtn&MPPC_OK)==MPPC_OK && !(rtn&MPPC_DEST_EXHAUSTED) && got==n && !memcmp(back,in,n)))
            fprintf(stderr,"packet %u n=%u elen=%u restart=%d wp=%u rtn=%d got=%u\n",k,n,elen,restart,re->wp,rtn,got);
        assert((rtn&MPPC_OK)==MPPC_OK && !(rtn&MPPC_DEST_EXHAUSTED) && got==n && !memcmp(back,in,n));
    }
    printf("mppc %s: %u packets compressed, %u expanded, %u history restarts, best saving %u bytes\n",stateless?"stateless":"stateful",compressed,expanded,restarts,maxgain);
    assert(compressed>packets/4 && maxgain && (stateless || (unsigned long)packets*max<40000 || restarts));
    free(pool);free(comp);free(deco);free(rd);free(re);
}

static void hostile(void)
{
    char *deco=malloc(MPPC_SizeOfDecompressionHistory());uint8_t out[8200];int rtn;
    /* Truncated codes at every length; random garbage; all-ones. */
    for(unsigned round=0;round<4000;round++) {
        uint8_t junk[64];unsigned n=1+rnd()%40;
        for(unsigned i=0;i<n;i++)junk[i]=round%7==0?0xff:(uint8_t)rnd();
        if(round%5==0&&n>3) {junk[0]=0xc0;junk[1]=0xff;}   /* 16-bit offset, then truncation */
        MPPC_InitDecompressionHistory(deco);(void)pdecode(junk,n,deco,(round&1)?MPPC_RESTART_HISTORY:0,out,&rtn);
    }
    /* A copy code whose offset reaches before the packet cannot read outside the window. */
    uint8_t w[8];struct mwrite wr={w,0};mw_copy(&wr,8191,3);MPPC_InitDecompressionHistory(deco);(void)pdecode(w,(wr.at+7)/8,deco,0,out,&rtn);
    /* A truncated 9-bit literal and a truncated tuple are refused, not decoded from the padding. */
    uint8_t one[1]={0x80};MPPC_InitDecompressionHistory(deco);(void)pdecode(one,1,deco,0,out,&rtn);assert((rtn&MPPC_OK)!=MPPC_OK);
    uint8_t two[1]={0xff};MPPC_InitDecompressionHistory(deco);(void)pdecode(two,1,deco,0,out,&rtn);assert((rtn&MPPC_OK)!=MPPC_OK);
    free(deco);
}

int main(void)
{
    rfc_vectors();
    cross(1500,700,0);cross(400,1400,0);cross(300,3000,0);cross(300,1400,1);
    hostile();
    puts("PASS MPPC: RFC 2118 vectors, FreeBSD codec both ways against the independent reference, flush/restart/expansion, hostile input");
    return 0;
}
