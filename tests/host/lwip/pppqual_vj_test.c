/* fx-pppqual round 2: unit test of the RFC 1144 codec (pppqual_vj.h) that
 * the user-space kernel half gives the peer pppd. Every compressed or
 * uncompressed frame is decompressed by a separate receiver state and must
 * give back the original datagram byte for byte (RFC 1144 3.2: the scheme
 * is lossless; the decompressor recomputes the IP header checksum and
 * passes the TCP checksum through). Checks the encodings of RFC 1144
 * appendix A: SPECIAL_D (unidirectional data), SPECIAL_I (echoed
 * interactive data), window/ack/sequence/urgent/IP ID deltas including
 * zero and 16-bit values, the push bit, the retransmission rule, the
 * plain-IP cases (SYN/FIN/RST, fragments), changed TCP options, slot reuse
 * (LRU) with more connections than slots, connection-number compression on
 * and off, and the error recovery of section 4.2 (toss until the C bit or an
 * uncompressed frame). Run by test_pppqual.py before the peer matrix.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "pppqual_vj.h"

static int checks;
#define CHECK(c) do {if(!(c)) {fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#c);exit(1);}checks++;} while(0)

struct flow { uint32_t src,dst,seq,ack; unsigned sport,dport,id,win,opts; };
/* One IPv4 + TCP datagram with a valid IP header checksum. */
static int packet(uint8_t *p,const struct flow *f,unsigned flags,unsigned urg,int data,uint8_t fill)
{
    int thl=20+(f->opts ? 12 : 0),n=20+thl+data;
    memset(p,0,(size_t)n);
    p[0]=0x45;p[1]=0;p16(p+2,(unsigned)n);p16(p+4,f->id);p16(p+6,0x4000);p[8]=64;p[9]=6;
    p32(p+12,f->src);p32(p+16,f->dst);p16(p+10,ip_sum(p,20));
    uint8_t *t=p+20;p16(t,f->sport);p16(t+2,f->dport);p32(t+4,f->seq);p32(t+8,f->ack);
    t[12]=(uint8_t)((thl/4)<<4);t[13]=(uint8_t)flags;p16(t+14,f->win);p16(t+16,(f->seq*7+f->ack+(unsigned)data)&0xffff);p16(t+18,urg);
    if(f->opts) {t[20]=1;t[21]=1;t[22]=8;t[23]=10;p32(t+24,f->opts);p32(t+28,f->opts-3);}
    for(int i=0;i<data;i++)p[20+thl+i]=(uint8_t)(fill+i*13);
    return n;
}
static struct vj tx,rx;
static uint8_t wire[4096],back[4096+VJ_HEADER];
static int last_len;
/* Compress, decompress on the receiver, compare. Returns the PPP protocol. */
static unsigned roundtrip(const uint8_t *p,int n,int cid_ok)
{
    unsigned proto;int m=vj_compress(&tx,p,n,wire,&proto,cid_ok);
    last_len=m;
    if(!m) {CHECK(proto==PPP_IP);return PPP_IP;}
    int got;
    if(proto==PPP_VJC_UNCOMP) {
        CHECK(m==n && wire[9]<tx.tslots && !memcmp(wire,p,9) && !memcmp(wire+10,p+10,(size_t)n-10));
        got=vj_remember(&rx,wire,m);CHECK(got==n);memcpy(back,wire,(size_t)n);
    } else {
        CHECK(proto==PPP_VJC_COMP);
        got=vj_uncompress(&rx,wire,m,back,(int)sizeof(back));
    }
    if(got!=n || memcmp(back,p,(size_t)n)) {fprintf(stderr,"roundtrip mismatch: proto %#x len %d/%d\n",proto,got,n);exit(1);}
    checks++;return proto;
}
static uint32_t rng=0x1144;
static uint32_t rnd(void) {rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}

int main(void)
{
    uint8_t p[2048];int n;
    vj_init(&tx,16,16);vj_init(&rx,16,16);
    struct flow a={0x0a420002,0x0a420001,1000,5000,40000,7777,100,8000,0};
    /* SYN goes as plain IP; the first ACK opens slot state uncompressed. */
    n=packet(p,&a,TH_SYN,0,0,0);CHECK(roundtrip(p,n,1)==PPP_IP);
    a.seq++;a.id++;n=packet(p,&a,TH_ACK,0,0,0);CHECK(roundtrip(p,n,1)==PPP_VJC_UNCOMP);
    /* Data after a pure ACK: compressed with nothing but the length changed. */
    a.id++;n=packet(p,&a,TH_ACK|TH_PUSH,0,512,1);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);
    CHECK(!(wire[0]&NEW_C) && (wire[0]&TCP_PUSH) && !(wire[0]&SPECIALS_MASK) && last_len==1+2+512);  /* slot just sent: no C */
    /* Unidirectional data: SPECIAL_D, 3 octets of header without C. */
    for(int i=0;i<20;i++) {
        a.seq+=512;a.id++;n=packet(p,&a,TH_ACK,0,512,(uint8_t)i);
        CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);CHECK((wire[0]&SPECIALS_MASK)==SPECIAL_D && !(wire[0]&NEW_C));
        CHECK(last_len==3+512);
    }
    /* Echoed interactive data: seq and ack both advance by the last data. */
    a.seq+=512;a.ack+=512;a.id++;n=packet(p,&a,TH_ACK,0,512,9);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);
    CHECK((wire[0]&SPECIALS_MASK)==SPECIAL_I);
    /* Window up and down (negative 16-bit delta), ack only. */
    a.seq+=512;a.win=12000;a.ack+=100;a.id++;n=packet(p,&a,TH_ACK,0,0,0);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);
    CHECK((wire[0]&SPECIALS_MASK)==(NEW_W|NEW_A|NEW_S));
    a.win=300;a.ack+=2000;a.id++;n=packet(p,&a,TH_ACK,0,10,3);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);
    /* IP ID: unchanged (delta 0, ENCODEZ) and a jump > 255. */
    a.seq+=10;n=packet(p,&a,TH_ACK,0,10,4);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);CHECK(wire[0]&NEW_I);
    a.seq+=10;a.id+=4000;n=packet(p,&a,TH_ACK,0,10,5);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);CHECK(wire[0]&NEW_I);
    /* Urgent data, then urgent off with an unchanged pointer. */
    a.seq+=10;a.id++;n=packet(p,&a,TH_ACK|TH_URG,7,10,6);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);CHECK(wire[0]&NEW_U);
    /* RFC 1144 appendix A (and Linux slhc_uncompress) clear URG only in the
     * default branch: a SPECIAL_D/SPECIAL_I frame right after an urgent
     * segment would leave URG set at the receiver. This step takes the
     * default branch (window change), as real urgent traffic does. */
    a.seq+=10;a.id++;a.win++;n=packet(p,&a,TH_ACK,7,10,7);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);CHECK(!(wire[0]&NEW_U));
    /* Urgent pointer changed without URG: uncompressed (appendix A). */
    a.seq+=10;a.id++;n=packet(p,&a,TH_ACK,0,10,8);CHECK(roundtrip(p,n,1)==PPP_VJC_UNCOMP);
    /* Retransmission (nothing changed): uncompressed. */
    a.id++;n=packet(p,&a,TH_ACK,0,10,8);CHECK(roundtrip(p,n,1)==PPP_VJC_UNCOMP);
    /* Sequence or ack delta above 0xffff: uncompressed; 16-bit delta: compressed. */
    a.seq+=70000;a.id++;n=packet(p,&a,TH_ACK,0,10,1);CHECK(roundtrip(p,n,1)==PPP_VJC_UNCOMP);
    a.seq+=40000;a.id++;n=packet(p,&a,TH_ACK,0,10,1);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);
    a.ack-=5;a.id++;n=packet(p,&a,TH_ACK,0,10,1);CHECK(roundtrip(p,n,1)==PPP_VJC_UNCOMP);   /* negative ack delta */
    /* TCP options (timestamps): constant -> compressed, changed -> uncompressed. */
    a.opts=1000;a.seq+=10;a.id++;n=packet(p,&a,TH_ACK,0,100,2);CHECK(roundtrip(p,n,1)==PPP_VJC_UNCOMP);
    a.seq+=100;a.id++;n=packet(p,&a,TH_ACK,0,100,2);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);
    a.opts++;a.seq+=100;a.id++;n=packet(p,&a,TH_ACK,0,100,2);CHECK(roundtrip(p,n,1)==PPP_VJC_UNCOMP);
    /* FIN, RST and fragments: plain IP. */
    a.seq+=100;a.id++;n=packet(p,&a,TH_ACK|TH_FIN,0,0,0);CHECK(roundtrip(p,n,1)==PPP_IP);
    n=packet(p,&a,TH_RST,0,0,0);CHECK(roundtrip(p,n,1)==PPP_IP);
    n=packet(p,&a,TH_ACK,0,40,0);p16(p+6,0x2000);p16(p+10,0);p16(p+10,ip_sum(p,20));CHECK(roundtrip(p,n,1)==PPP_IP);

    /* Error recovery (section 4.2): a lost compressed frame makes the next
     * frame without C fail; the receiver tosses until a C bit or an
     * uncompressed frame (the TCP retransmission). */
    a.opts=0;a.seq+=500;a.id++;n=packet(p,&a,TH_ACK,0,100,1);CHECK(roundtrip(p,n,1)==PPP_VJC_UNCOMP);
    a.seq+=100;a.id++;n=packet(p,&a,TH_ACK,0,100,2);
    {unsigned proto;int m=vj_compress(&tx,p,n,wire,&proto,1);CHECK(m>0 && proto==PPP_VJC_COMP);}  /* lost */
    rx.toss=1;                                                     /* the bad FCS of the lost frame */
    a.seq+=100;a.id++;n=packet(p,&a,TH_ACK,0,100,3);
    {unsigned proto;int m=vj_compress(&tx,p,n,wire,&proto,1);CHECK(m>0 && proto==PPP_VJC_COMP && !(wire[0]&NEW_C));
     CHECK(vj_uncompress(&rx,wire,m,back,(int)sizeof(back))==-2);}
    a.seq-=100;n=packet(p,&a,TH_ACK,0,100,2);                      /* retransmission of the lost segment */
    {unsigned proto;int m=vj_compress(&tx,p,n,wire,&proto,1);CHECK(proto==PPP_VJC_UNCOMP);CHECK(vj_remember(&rx,wire,m)==n);}
    a.seq+=100;a.id++;n=packet(p,&a,TH_ACK,0,100,3);CHECK(roundtrip(p,n,1)==PPP_VJC_COMP);
    /* Malformed frames: truncated, slot beyond the receive slots, bad IP checksum. */
    {uint8_t bad[3]={NEW_C|NEW_S,1,0};CHECK(vj_uncompress(&rx,bad,3,back,(int)sizeof(back))==-1 && rx.toss);}
    {uint8_t bad[8]={NEW_C,200,0,0};CHECK(vj_uncompress(&rx,bad,8,back,(int)sizeof(back))==-1);}
    a.seq+=100;a.id++;n=packet(p,&a,TH_ACK,0,100,4);p[9]=3;p[11]^=1;CHECK(vj_remember(&rx,p,n)==-1);

    /* Random traffic: 24 connections over 16 transmit/receive slots (LRU
     * reuse), both connection-number settings. */
    for(int cid=0;cid<2;cid++) {
        vj_init(&tx,16,16);vj_init(&rx,16,16);
        struct flow f[24];
        for(int i=0;i<24;i++)f[i]=(struct flow){0x0a420002,0x0a420001+(uint32_t)(i%3),rnd(),rnd(),1024+(unsigned)i,7777,rnd()&0xffff,
                                                 4096+(rnd()&4095),(i%4)==0 ? 77 : 0};
        int last[24]={0};unsigned counts[3]={0};
        for(int step=0;step<6000;step++) {
            int i=(int)(rnd()%(step<3000 ? 5 : 24));struct flow *x=&f[i];unsigned r=rnd();
            int data=(int)(r%5==0 ? 0 : (r>>3)%1400);unsigned flags=TH_ACK|((r>>12)&1 ? TH_PUSH : 0);
            switch((r>>13)%8) {
            case 0: x->ack+=(rnd()%3000);break;
            case 1: x->win=(x->win+(rnd()%600)-300)&0xffff;break;
            case 2: x->id+=rnd()%400;break;
            case 3: x->ack+=(uint32_t)last[i];break;                 /* echo */
            default: break;
            }
            x->seq+=(uint32_t)last[i];x->id++;if(x->opts && (r>>20)%50==0)x->opts++;
            unsigned urg=0;if((r>>24)%97==0) {flags|=TH_URG;urg=(unsigned)data;}
            n=packet(p,x,flags,urg,data,(uint8_t)r);
            unsigned proto=roundtrip(p,n,cid);
            counts[proto==PPP_IP ? 0 : proto==PPP_VJC_UNCOMP ? 1 : 2]++;
            if(!cid && proto==PPP_VJC_COMP)CHECK(wire[0]&NEW_C);
            last[i]=data;
        }
        CHECK(counts[2]>counts[1] && counts[1]>24);
        printf("random traffic, connection-number compression %s: %u compressed, %u uncompressed, %u plain\n",
               cid ? "on" : "off",counts[2],counts[1],counts[0]);
    }
    printf("PASS RFC 1144 codec: %d checks\n",checks);
    return 0;
}
