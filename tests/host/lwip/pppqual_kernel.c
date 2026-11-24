/* fx-pppqual: user-space stand-in for the Linux kernel half of pppd, loaded
 * into the host distribution's unmodified pppd with LD_PRELOAD.
 *
 * pppd (ppp-project 2.5.4) runs every PPP protocol itself: LCP, PAP, CHAP,
 * MS-CHAP, MS-CHAPv2, CCP, MPPE key derivation and IPCP. On Linux it hands
 * the byte-level work to the kernel: the N_PPP line discipline (async HDLC
 * framing, RFC 1662), the /dev/ppp channel and unit (ppp_generic), the
 * MPPE data path (ppp_mppe, RFC 3078/3079) and the pppN interface. /dev/ppp
 * is root-only (mode 0600) on the host and CAP_NET_ADMIN in a user namespace
 * does not open it, so this file provides those pieces in user space:
 *
 *  - open("/dev/ppp") returns one end of a SOCK_SEQPACKET pair; the
 *    PPPIOC* ioctls of linux/ppp-ioctl.h are answered on it;
 *  - TIOCSETD(N_PPP) on the serial device starts a thread that frames and
 *    deframes RFC 1662 async HDLC (FCS-16, ACCM, ACFC/PFC, LCP codes 1..7
 *    sent with the default ACCM and full header, as ppp_async_encode);
 *  - PPPIOCNEWUNIT creates a TUN interface named pppN in the private
 *    network namespace; IPv4 passes between it and the link only while
 *    pppd sets NPMODE_PASS (ppp_generic);
 *  - PPPIOCSCOMPRESS with CI_MPPE stores the keys pppd derived; the CCP
 *    ConfAck peek starts the RC4 (OpenSSL) compressor/decompressor with the
 *    rekeying of ppp_mppe.c (stateless and stateful, 40/128-bit). Deflate and
 *    BSD-Compress are accepted as allocatable (they are modules in the host
 *    kernel), so pppd offers them as on a real Linux server; a peer that
 *    accepted one would be reported (no data path for them here);
 *  - PPPIOCSMAXCID allocates Van Jacobson TCP/IP header compression state
 *    (fx-pppqual round 2): an RFC 1144 compressor and decompressor written
 *    from RFC 1144 (sections 3.2, 4.2 and appendix A) and the Linux slhc.c
 *    behaviour, used as ppp_generic uses slhc: on transmit VJ runs before
 *    MPPE while SC_COMP_TCP is set (SC_NO_TCP_CCID forbids connection-number
 *    compression); on receive VJ runs after MPPE; a bad FCS or an MPPE
 *    error tosses the decompressor until a frame carries the C bit (RFC 1144
 *    section 4.2, slhc_toss).
 *
 * The protocol peer under test remains pppd's own code; this file is the
 * transport underneath it. Primary sources: RFC 1144, RFC 1661, RFC 1662,
 * RFC 3078, RFC 3079; Linux drivers/net/ppp/ppp_async.c, ppp_generic.c, ppp_mppe.c and
 * drivers/net/slip/slhc.c and include/uapi/linux/ppp-ioctl.h. Log: $PPPQUAL_SHIM_LOG.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#define OPENSSL_SUPPRESS_DEPRECATED
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <net/if.h>
#include <linux/if_tun.h>
#include <linux/ppp-ioctl.h>
#include <linux/ppp-comp.h>
#include <linux/ppp_defs.h>
#include <openssl/rc4.h>
#include <openssl/sha.h>

#ifndef N_PPP
#define N_PPP 3
#endif
#define MAXFD 1024
#define FRAME 4096

#include "pppqual_vj.h"
struct mppe {
    int alloc,run,keylen,stateful,discard;
    unsigned ccount;
    uint8_t bits,master[16],session[16];
    RC4_KEY rc4;
};
static struct {
    pthread_mutex_t lock;
    pthread_t thread;
    int started;
    int kfd[MAXFD];             /* user end -> shim end of a /dev/ppp pair */
    int tty,chan,chan_k,unit,unit_k,tun,unit_no,connected;
    uint32_t flags,raccm,xaccm[8];
    int mru,ip_pass;
    struct mppe x,r;
    struct vj vj;
    int deflate_alloc[2];
    uint8_t in[FRAME];
    int in_len,escaped,toss;
    unsigned long counts[16];
} k={.lock=PTHREAD_MUTEX_INITIALIZER,.tty=-1,.chan=-1,.chan_k=-1,.unit=-1,.unit_k=-1,.tun=-1};
enum { RX_LCP,TX_LCP,RX_IP,TX_IP,RX_MPPE,TX_MPPE,RX_BAD_FCS,RX_NCP,TX_NCP,DROP_IP,RX_VJ,COMP_OTHER,
       RX_VJC,RX_VJU,TX_VJC,TX_VJU,VJ_ERR,VJ_TOSSED };
static const char *count_name[]={"rx_ctl","tx_ctl","rx_ip","tx_ip","rx_mppe","tx_mppe","rx_bad_fcs","rx_ncp","tx_ncp","drop_ip","rx_vj","comp_other",
                                 "rx_vjc","rx_vju","tx_vjc","tx_vju","vj_err","vj_tossed"};

static int (*real_open)(const char *,int,...);
static int (*real_close)(int);
static int (*real_ioctl)(int,unsigned long,...);
static ssize_t (*real_write)(int,const void *,size_t);
static void init_real(void)
{
    if(real_open)return;
    real_open=dlsym(RTLD_NEXT,"open");real_close=dlsym(RTLD_NEXT,"close");real_ioctl=dlsym(RTLD_NEXT,"ioctl");
    real_write=dlsym(RTLD_NEXT,"write");
}
static void logf_(const char *fmt,...)
{
    const char *path=getenv("PPPQUAL_SHIM_LOG");if(!path)return;
    init_real();int fd=real_open(path,O_WRONLY|O_APPEND|O_CREAT|O_CLOEXEC,0644);if(fd<0)return;
    char line[512];va_list a;va_start(a,fmt);int n=vsnprintf(line,sizeof(line)-1,fmt,a);va_end(a);
    if(n<0)n=0;if(n>(int)sizeof(line)-2)n=sizeof(line)-2;line[n++]='\n';
    if(write(fd,line,(size_t)n)<0) {}
    real_close(fd);
}
static void count(int i)
{
    k.counts[i]++;
    /* The summary line is rewritten as counters change; the last one wins. */
    char s[600];int at=0;
    for(unsigned j=0;j<sizeof(count_name)/sizeof(*count_name);j++)at+=snprintf(s+at,sizeof(s)-(size_t)at,"%s=%lu ",count_name[j],k.counts[j]);
    logf_("COUNTS %s",s);
}

/* ---- RFC 1662 async HDLC ---------------------------------------------- */
static uint16_t fcs16(uint16_t fcs,uint8_t c)
{
    fcs^=c;for(int b=0;b<8;b++)fcs=(fcs&1) ? (uint16_t)((fcs>>1)^0x8408) : (uint16_t)(fcs>>1);
    return fcs;
}
static int write_all(int fd,const uint8_t *p,size_t n)
{
    while(n) {
        ssize_t w=write(fd,p,n);
        if(w<0 && (errno==EAGAIN || errno==EINTR)) {struct pollfd q={.fd=fd,.events=POLLOUT};poll(&q,1,100);continue;}
        if(w<=0)return -1;
        p+=w;n-=(size_t)w;
    }
    return 0;
}
/* frame: protocol (2 bytes) + information, as pppd writes it. */
static void hdlc_send(const uint8_t *frame,int n)
{
    if(k.tty<0 || n<2)return;
    unsigned proto=(unsigned)frame[0]<<8|frame[1];
    int islcp=proto==PPP_LCP && n>=3 && frame[2]>=1 && frame[2]<=7;
    uint8_t out[2*FRAME+16];int o=0;uint16_t fcs=PPP_INITFCS;
    out[o++]=PPP_FLAG;
#define PUT(c) do { uint8_t c_=(uint8_t)(c); \
        if(c_==PPP_FLAG || c_==PPP_ESCAPE || (islcp && c_<0x20) || (k.xaccm[c_>>5]>>(c_&31)&1)) {out[o++]=PPP_ESCAPE;out[o++]=c_^PPP_TRANS;} \
        else out[o++]=c_; } while(0)
    if(!(k.flags&SC_COMP_AC) || islcp) {PUT(0xff);fcs=fcs16(fcs,0xff);PUT(0x03);fcs=fcs16(fcs,0x03);}
    for(int i=0;i<n;i++) {
        if(i==0 && frame[0]==0 && (k.flags&SC_COMP_PROT) && !islcp)continue;
        fcs=fcs16(fcs,frame[i]);PUT(frame[i]);
    }
    fcs^=0xffff;PUT(fcs&0xff);PUT(fcs>>8);
#undef PUT
    out[o++]=PPP_FLAG;
    if(write_all(k.tty,out,(size_t)o))logf_("tty write failed: %s",strerror(errno));
}

/* ---- MPPE (RFC 3078/3079, as Linux ppp_mppe.c) -------------------------- */
static const uint8_t pad1[40]={0};
static uint8_t pad2[40];
static void mppe_rekey(struct mppe *m,int initial)
{
    uint8_t digest[SHA_DIGEST_LENGTH];SHA_CTX c;
    SHA1_Init(&c);SHA1_Update(&c,m->master,(size_t)m->keylen);SHA1_Update(&c,pad1,40);
    SHA1_Update(&c,m->session,(size_t)m->keylen);SHA1_Update(&c,pad2,40);SHA1_Final(digest,&c);
    if(!initial) {RC4_KEY t;RC4_set_key(&t,m->keylen,digest);RC4(&t,(size_t)m->keylen,digest,m->session);}
    else memcpy(m->session,digest,(size_t)m->keylen);
    if(m->keylen==8) {m->session[0]=0xd1;m->session[1]=0x26;m->session[2]=0x9e;}
    RC4_set_key(&m->rc4,m->keylen,m->session);
}
/* CCP option 18 bytes 2..5: H (stateless) in byte 2 bit 0, S (128) 0x40,
 * L (40) 0x20 in byte 5 (RFC 3078 section 2.1). */
static int mppe_start(struct mppe *m,const uint8_t *opt,int len)
{
    if(!m->alloc || len<6 || opt[0]!=CI_MPPE || opt[1]!=6)return 0;
    if(opt[5]&0x40)m->keylen=16;else if(opt[5]&0x20)m->keylen=8;else return 0;
    m->stateful=!(opt[2]&0x01);
    memset(pad2,0xf2,sizeof(pad2));
    mppe_rekey(m,1);m->ccount=4095;m->bits=0x10;m->discard=0;m->run=1;
    logf_("MPPE %s start: %d-bit %s",m==&k.x ? "compressor" : "decompressor",m->keylen==16 ? 128 : 40,m->stateful ? "stateful" : "stateless");
    return 1;
}
/* in: protocol (2) + data; out: 0x00fd + count + RC4(protocol+data). */
static int mppe_encrypt(struct mppe *m,const uint8_t *in,int n,uint8_t *out)
{
    m->ccount=(m->ccount+1)%4096;
    out[0]=0x00;out[1]=0xfd;out[2]=(uint8_t)(m->ccount>>8);out[3]=(uint8_t)m->ccount;
    if(!m->stateful || (m->ccount&0xff)==0xff || (m->bits&0x80)) {mppe_rekey(m,0);m->bits|=0x80;}
    out[2]|=m->bits;m->bits&=(uint8_t)~0x80;
    RC4(&m->rc4,(size_t)n,in,out+4);
    return n+4;
}
/* in: count (2) + ciphertext; out: protocol (2) + data. */
static int mppe_decrypt(struct mppe *m,const uint8_t *in,int n,uint8_t *out)
{
    if(n<=3)return -1;
    unsigned count=((unsigned)(in[0]&0x0f)<<8)|in[1];int flushed=in[0]&0x80;
    if(!(in[0]&0x10))return -1;
    if(!m->stateful && !flushed)return -1;
    if(m->stateful && (count&0xff)==0xff && !flushed)return -1;
    if(!m->stateful) {
        if(((count-m->ccount)%4096)>2048)return -1;
        while(m->ccount!=count) {mppe_rekey(m,0);m->ccount=(m->ccount+1)%4096;}
    } else {
        if(!m->discard) {
            m->ccount=(m->ccount+1)%4096;
            if(count!=m->ccount) {m->discard=1;return -1;}
        } else {
            if(!flushed)return -1;
            while((count&~0xffu)!=(m->ccount&~0xffu)) {mppe_rekey(m,0);m->ccount=(m->ccount+256)%4096;}
            m->discard=0;m->ccount=count;
        }
        if(flushed)mppe_rekey(m,0);
    }
    uint8_t first;RC4(&m->rc4,1,in+2,&first);
    int o=0;if(first&1) {out[o++]=0;}
    out[o++]=first;RC4(&m->rc4,(size_t)(n-3),in+3,out+o);
    return o+n-3;
}

/* ---- ppp_generic: CCP peek and dispatch -------------------------------- */
static void ccp_peek(const uint8_t *f,int n,int inbound)
{
    if(n<6)return;
    unsigned code=f[2],len=(unsigned)f[4]<<8|f[5];
    switch(code) {
    case 1: if(inbound)k.x.run=0;else k.r.run=0;break;          /* Configure-Request */
    case 5: case 6: k.x.run=k.r.run=0;break;                    /* Terminate */
    case 2:                                                      /* Configure-Ack */
        if((k.flags&(SC_CCP_OPEN|SC_CCP_UP))!=SC_CCP_OPEN || len<4+2 || (int)len+2>n)break;
        if(inbound) {
            if(f[6]==CI_MPPE)mppe_start(&k.r,f+6,(int)len-4);
            else if(k.deflate_alloc[0]) {count(COMP_OTHER);logf_("peer acked non-MPPE compression %u (no data path)",f[6]);}
        } else {
            if(f[6]==CI_MPPE)mppe_start(&k.x,f+6,(int)len-4);
            else if(k.deflate_alloc[1]) {count(COMP_OTHER);logf_("acked non-MPPE compression %u (no data path)",f[6]);}
        }
        break;
    case 15: if(!inbound && k.x.run)k.x.bits|=0x80;break;    /* our Reset-Ack: mppe_comp_reset sets FLUSHED */
    }
}
static void to_pppd(int fd,const uint8_t *f,int n) {if(fd>=0 && send(fd,f,(size_t)n,MSG_DONTWAIT)<0)logf_("queue to pppd: %s",strerror(errno));}
static void to_tun(const uint8_t *ip,int n)
{
    if(!k.ip_pass || k.tun<0) {count(DROP_IP);return;}
    count(RX_IP);if(write(k.tun,ip,(size_t)n)<0)logf_("tun write: %s",strerror(errno));
}
/* Network-layer data after MPPE (ppp_receive_nonmp_frame): IPv4, or VJ
 * compressed / uncompressed TCP when the VJ state exists. */
static int deliver(unsigned proto,uint8_t *d,int n)
{
    if(proto==PPP_IP) {to_tun(d,n);return 1;}
    if(proto!=PPP_VJC_COMP && proto!=PPP_VJC_UNCOMP)return 0;
    if(!k.vj.on || (k.flags&SC_REJ_COMP_TCP)) {count(RX_VJ);logf_("VJ frame %04x without VJ state: dropped",proto);return 1;}
    if(proto==PPP_VJC_UNCOMP) {
        if(vj_remember(&k.vj,d,n)<0) {count(VJ_ERR);logf_("VJ uncompressed TCP rejected (%d bytes)",n);return 1;}
        count(RX_VJU);to_tun(d,n);return 1;
    }
    uint8_t ip[FRAME+VJ_HEADER];int m=vj_uncompress(&k.vj,d,n,ip,(int)sizeof(ip));
    if(m==-2) {count(VJ_TOSSED);return 1;}
    if(m<0) {count(VJ_ERR);logf_("VJ compressed TCP rejected (%d bytes)",n);return 1;}
    count(RX_VJC);to_tun(ip,m);return 1;
}
static void receive(const uint8_t *f,int n)
{
    unsigned proto=(unsigned)f[0]<<8|f[1];
    if(proto>=0xc000 || proto==0x80fb || !k.connected || k.unit_k<0) {count(RX_LCP);to_pppd(k.chan_k,f,n);return;}
    if(proto==PPP_COMP && k.r.run) {
        uint8_t plain[FRAME+2];int m=mppe_decrypt(&k.r,f+2,n-2,plain);
        if(m<0) {
            k.flags|=SC_DC_ERROR;k.vj.toss=1;      /* ppp_receive_error: slhc_toss */
            logf_("MPPE decrypt error (count %u)",k.r.ccount);to_pppd(k.unit_k,f,n);return;
        }
        count(RX_MPPE);
        unsigned inner=(unsigned)plain[0]<<8|plain[1];
        if(m<2 || !deliver(inner,plain+2,m-2)) {logf_("MPPE inner protocol %04x dropped",inner);count(DROP_IP);}
        return;
    }
    if(proto==PPP_IP || proto==PPP_VJC_COMP || proto==PPP_VJC_UNCOMP) {
        if(k.r.alloc && (k.flags&SC_CCP_UP)) {logf_("unencrypted %04x while MPPE is up: dropped",proto);count(DROP_IP);return;}
        uint8_t d[FRAME+2];memcpy(d,f+2,(size_t)(n-2));deliver(proto,d,n-2);
        return;
    }
    if(proto==PPP_CCP)ccp_peek(f,n,1);
    count(RX_NCP);to_pppd(k.unit_k,f,n);
}
static void deframe(const uint8_t *p,int n)
{
    for(int i=0;i<n;i++) {
        uint8_t c=p[i];
        if(c==PPP_FLAG) {
            if(!k.toss && k.in_len>=4) {
                uint16_t fcs=PPP_INITFCS;for(int j=0;j<k.in_len;j++)fcs=fcs16(fcs,k.in[j]);
                if(fcs!=PPP_GOODFCS) {
                    k.vj.toss=1;                         /* ppp_receive_error: slhc_toss */
                    char hex[100];int h=0;for(int j=0;j<k.in_len && j<32;j++)h+=snprintf(hex+h,sizeof(hex)-(size_t)h,"%02x",k.in[j]);
                    count(RX_BAD_FCS);logf_("bad FCS, %d bytes: %s",k.in_len,hex);
                }
                else {
                    uint8_t *f=k.in;int m=k.in_len-2;
                    if(m>=2 && f[0]==0xff) {if(f[1]!=0x03)goto next;f+=2;m-=2;}
                    uint8_t frame[FRAME+2];int o=0;
                    if(m<1)goto next;
                    if(f[0]&1)frame[o++]=0;
                    if(m+o>(int)sizeof(frame))goto next;
                    memcpy(frame+o,f,(size_t)m);o+=m;
                    if(o>=2)receive(frame,o);
                }
            }
next:       k.in_len=0;k.escaped=0;k.toss=0;continue;
        }
        if(c<0x20 && (k.raccm>>c&1))continue;          /* RFC 1662 7.1: discarded */
        if(c==PPP_ESCAPE) {k.escaped=1;continue;}
        if(k.escaped) {c^=PPP_TRANS;k.escaped=0;}
        if(k.in_len>=FRAME) {k.toss=1;continue;}
        k.in[k.in_len++]=c;
    }
}
static void send_ip(const uint8_t *ip,int n)
{
    if(!k.ip_pass || k.tty<0) {count(DROP_IP);return;}
    uint8_t frame[FRAME+8];if(n+2>FRAME)return;
    frame[0]=0x00;frame[1]=0x21;memcpy(frame+2,ip,(size_t)n);int len=n+2;unsigned proto=PPP_IP;
    /* ppp_send_frame: VJ first (SC_COMP_TCP), then the compressor (MPPE). */
    if(k.vj.on && (k.flags&SC_COMP_TCP)) {
        int m=vj_compress(&k.vj,ip,n,frame+2,&proto,!(k.flags&SC_NO_TCP_CCID));
        if(m>0) {len=m+2;p16(frame,proto);count(proto==PPP_VJC_COMP ? TX_VJC : TX_VJU);}
        else memcpy(frame+2,ip,(size_t)n);
    }
    if(k.x.run) {uint8_t enc[FRAME+16];int m=mppe_encrypt(&k.x,frame,len,enc);count(TX_MPPE);hdlc_send(enc,m);return;}
    if(k.x.alloc) {count(DROP_IP);return;}        /* MPPE negotiated, compressor not running yet */
    if(proto==PPP_IP)count(TX_IP);
    hdlc_send(frame,len);
}
static void *kernel_thread(void *unused)
{
    (void)unused;
    for(;;) {
        struct pollfd q[4];int which[4],nq=0;
        pthread_mutex_lock(&k.lock);
        if(k.tty>=0) {q[nq]=(struct pollfd){.fd=k.tty,.events=POLLIN};which[nq++]=0;}
        if(k.chan_k>=0) {q[nq]=(struct pollfd){.fd=k.chan_k,.events=POLLIN};which[nq++]=1;}
        if(k.unit_k>=0) {q[nq]=(struct pollfd){.fd=k.unit_k,.events=POLLIN};which[nq++]=2;}
        if(k.tun>=0) {q[nq]=(struct pollfd){.fd=k.tun,.events=POLLIN};which[nq++]=3;}
        pthread_mutex_unlock(&k.lock);
        if(poll(q,(nfds_t)nq,20)<=0)continue;
        pthread_mutex_lock(&k.lock);
        for(int i=0;i<nq;i++) {
            if(!(q[i].revents&(POLLIN|POLLHUP|POLLERR)))continue;
            uint8_t b[FRAME+8];ssize_t n;
            switch(which[i]) {
            case 0:
                if(k.tty!=q[i].fd)break;
                n=read(k.tty,b,sizeof(b));
                if(n>0)deframe(b,(int)n);
                else if(n==0 || (errno!=EAGAIN && errno!=EINTR)) {
                    /* Hang-up: pppd's read of the channel returns 0 ("Modem hangup"). */
                    logf_("tty hang-up");k.tty=-1;if(k.chan_k>=0)shutdown(k.chan_k,SHUT_WR);
                }
                break;
            case 1:
                if(k.chan_k!=q[i].fd)break;
                n=recv(k.chan_k,b,sizeof(b),MSG_DONTWAIT);
                if(n>=2) {count(TX_LCP);hdlc_send(b,(int)n);}
                break;
            case 2:
                if(k.unit_k!=q[i].fd)break;
                n=recv(k.unit_k,b,sizeof(b),MSG_DONTWAIT);
                if(n>=2) {
                    count(TX_NCP);hdlc_send(b,(int)n);  /* CCP was peeked in write() */
                }
                break;
            case 3:
                if(k.tun!=q[i].fd)break;
                n=read(k.tun,b,sizeof(b));
                if(n>0 && (b[0]>>4)==4)send_ip(b,(int)n);
                break;
            }
        }
        pthread_mutex_unlock(&k.lock);
    }
    return NULL;
}
static void start_thread(void)
{
    if(k.started)return;
    k.started=1;k.xaccm[0]=0xffffffffu;k.xaccm[3]=0x60000000u;k.raccm=0xffffffffu;k.mru=PPP_MRU;
    pthread_create(&k.thread,NULL,kernel_thread,NULL);
}

/* ---- interposed libc calls ---------------------------------------------- */
/* ppp_generic peeks an outgoing CCP frame inside pppd's write() (ppp_write ->
 * ppp_xmit_process -> ppp_ccp_peek), before pppd goes on to set SC_CCP_UP:
 * the compressor must start from the Configure-Ack at that moment. */
ssize_t write(int fd,const void *buf,size_t n)
{
    init_real();
    if(fd>=0 && fd==k.unit && n>=6) {
        const uint8_t *f=buf;
        if(((unsigned)f[0]<<8|f[1])==PPP_CCP) {pthread_mutex_lock(&k.lock);if(fd==k.unit)ccp_peek(f,(int)n,0);pthread_mutex_unlock(&k.lock);}
    }
    return real_write(fd,buf,n);
}
int open(const char *path,int flags,...)
{
    init_real();
    mode_t mode=0;if(flags&(O_CREAT|O_TMPFILE)) {va_list a;va_start(a,flags);mode=(mode_t)va_arg(a,int);va_end(a);}
    if(strcmp(path,"/dev/ppp"))return real_open(path,flags,mode);
    int sv[2];if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,sv))return -1;
    fcntl(sv[1],F_SETFL,O_NONBLOCK);
    if(sv[0]>=MAXFD) {real_close(sv[0]);real_close(sv[1]);errno=EMFILE;return -1;}
    pthread_mutex_lock(&k.lock);start_thread();k.kfd[sv[0]]=sv[1]+1;pthread_mutex_unlock(&k.lock);
    return sv[0];
}
int close(int fd)
{
    init_real();
    if(fd>=0 && fd<MAXFD) {
        pthread_mutex_lock(&k.lock);
        if(k.kfd[fd]) {
            int kf=k.kfd[fd]-1;k.kfd[fd]=0;
            if(fd==k.chan) {k.chan=k.chan_k=-1;k.connected=0;}
            if(fd==k.unit) {
                k.unit=k.unit_k=-1;if(k.tun>=0)real_close(k.tun);k.tun=-1;k.ip_pass=0;
                memset(&k.x,0,sizeof(k.x));memset(&k.r,0,sizeof(k.r));memset(&k.vj,0,sizeof(k.vj));
            }
            real_close(kf);
        }
        if(fd==k.tty) {k.tty=-1;}
        pthread_mutex_unlock(&k.lock);
    }
    return real_close(fd);
}
static int fail(int e) {errno=e;return -1;}
static int make_tun(int *unit)
{
    for(int u=*unit<0 ? 0 : *unit;u<64;u++) {
        char name[IFNAMSIZ];snprintf(name,sizeof(name),"ppp%d",u);
        if(if_nametoindex(name))continue;
        int fd=real_open("/dev/net/tun",O_RDWR|O_CLOEXEC|O_NONBLOCK);if(fd<0)return -1;
        struct ifreq r;memset(&r,0,sizeof(r));r.ifr_flags=IFF_TUN|IFF_NO_PI;snprintf(r.ifr_name,sizeof(r.ifr_name),"%s",name);
        if(real_ioctl(fd,TUNSETIFF,&r)<0) {int e=errno;real_close(fd);errno=e;return -1;}
        *unit=u;logf_("unit %d: TUN %s",u,name);return fd;
    }
    errno=EEXIST;return -1;
}
int ioctl(int fd,unsigned long req,...)
{
    init_real();
    va_list a;va_start(a,req);void *arg=va_arg(a,void *);va_end(a);
    if(req==TIOCSETD && fd>=0) {
        int d=*(int *)arg;
        pthread_mutex_lock(&k.lock);
        if(d==N_PPP) {start_thread();k.tty=fd;k.in_len=k.escaped=k.toss=0;fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK);logf_("tty %d: N_PPP",fd);}
        else if(fd==k.tty) {k.tty=-1;logf_("tty %d: line discipline %d",fd,d);}
        pthread_mutex_unlock(&k.lock);
        if(d==N_PPP || d==0)return 0;
        return real_ioctl(fd,req,arg);
    }
    if(req==PPPIOCGCHAN && fd==k.tty) {*(int *)arg=1;return 0;}
    if(fd<0 || fd>=MAXFD || !k.kfd[fd])return real_ioctl(fd,req,arg);
    int r=0;
    pthread_mutex_lock(&k.lock);
    int kf=k.kfd[fd]-1;
    switch(req) {
    case PPPIOCATTCHAN: k.chan=fd;k.chan_k=kf;break;
    case PPPIOCCONNECT: if(fd==k.chan)k.connected=1;else r=fail(EINVAL);break;
    case PPPIOCDISCONN: if(fd==k.chan)k.connected=0;break;
    case PPPIOCNEWUNIT: {
        int u=*(int *)arg;int t=make_tun(&u);
        if(t<0) {r=-1;break;}
        k.unit=fd;k.unit_k=kf;k.tun=t;k.unit_no=u;*(int *)arg=u;break;
    }
    case PPPIOCATTACH: r=fail(ENXIO);break;
    case PPPIOCGUNIT: if(k.unit>=0)*(int *)arg=k.unit_no;else r=fail(ENOTTY);break;
    case PPPIOCGFLAGS: *(int *)arg=(int)(k.flags|SC_RCV_B7_0|SC_RCV_B7_1|SC_RCV_EVNP|SC_RCV_ODDP);break;
    case PPPIOCSFLAGS: {
        uint32_t v=(uint32_t)*(int *)arg;
        if((k.flags&SC_CCP_OPEN) && !(v&SC_CCP_OPEN) && fd==k.unit) {memset(&k.x,0,sizeof(k.x));memset(&k.r,0,sizeof(k.r));}
        if(fd==k.unit)k.flags=(k.flags&(SC_COMP_PROT|SC_COMP_AC))|(v&~(uint32_t)(SC_COMP_PROT|SC_COMP_AC));
        else k.flags=(k.flags&~(uint32_t)(SC_COMP_PROT|SC_COMP_AC))|(v&(SC_COMP_PROT|SC_COMP_AC));
        break;
    }
    case PPPIOCSASYNCMAP: k.xaccm[0]=*(uint32_t *)arg;break;
    case PPPIOCGASYNCMAP: *(uint32_t *)arg=k.xaccm[0];break;
    case PPPIOCSRASYNCMAP: k.raccm=*(uint32_t *)arg;break;
    case PPPIOCGRASYNCMAP: *(uint32_t *)arg=k.raccm;break;
    case PPPIOCSXASYNCMAP: memcpy(k.xaccm,arg,sizeof(k.xaccm));k.xaccm[2]&=~0x40000000u;k.xaccm[3]|=0x60000000u;break;
    case PPPIOCGXASYNCMAP: memcpy(arg,k.xaccm,sizeof(k.xaccm));break;
    case PPPIOCSMRU: k.mru=*(int *)arg;break;
    case PPPIOCGMRU: *(int *)arg=k.mru;break;
    case PPPIOCSDEBUG: case PPPIOCSPASS: case PPPIOCSACTIVE: break;
    case PPPIOCGDEBUG: *(int *)arg=0;break;
    case PPPIOCGIDLE: memset(arg,0,sizeof(struct ppp_idle));break;
    case PPPIOCSMAXCID: {
        /* ppp_generic: low 16 bits = transmit slots - 1, high 16 bits =
         * receive slots - 1 (0: 16 receive slots, the RFC 1144 default). */
        unsigned v=(unsigned)*(int *)arg,rx=15;
        if(v>>16) {rx=v>>16;v&=0xffff;}
        if(v>=VJ_SLOTS || rx>=VJ_SLOTS) {r=fail(EINVAL);break;}
        vj_init(&k.vj,(int)v+1,(int)rx+1);logf_("VJ: %u transmit slots, %u receive slots",v+1,rx+1);
        break;
    }
    case PPPIOCSMRRU: r=fail(EINVAL);break;
    case PPPIOCSNPMODE: {struct npioctl *p=arg;if(p->protocol==PPP_IP)k.ip_pass=p->mode==NPMODE_PASS;break;}
    case PPPIOCGNPMODE: {struct npioctl *p=arg;p->mode=p->protocol==PPP_IP && k.ip_pass ? NPMODE_PASS : NPMODE_DROP;break;}
    case PPPIOCSCOMPRESS: {
        struct ppp_option_data *o=arg;uint8_t opt[64];unsigned n=o->length<sizeof(opt) ? o->length : sizeof(opt);
        memcpy(opt,o->ptr,n);
        if(n>=2 && opt[0]==CI_MPPE && n>=6+16) {
            struct mppe *m=o->transmit ? &k.x : &k.r;memset(m,0,sizeof(*m));
            memcpy(m->master,opt+6,16);memcpy(m->session,opt+6,16);m->alloc=1;
            char hex[40];for(int j=0;j<16;j++)snprintf(hex+2*j,3,"%02x",opt[6+j]);
            logf_("MPPE %s master key %s (test credentials)",o->transmit ? "send" : "receive",hex);
        } else if(n>=2 && (opt[0]==CI_DEFLATE || opt[0]==CI_DEFLATE_DRAFT || opt[0]==CI_BSD_COMPRESS)) k.deflate_alloc[o->transmit ? 1 : 0]=1;
        else r=fail(EINVAL);
        break;
    }
    default: r=fail(ENOTTY);logf_("unhandled ioctl %#lx on /dev/ppp",req);break;
    }
    pthread_mutex_unlock(&k.lock);
    return r;
}
