/* SPDX-License-Identifier: MIT
 * Wire formats: Forsberg X/YMODEM and ZMODEM references; Columbia Kermit
 * Protocol Manual, negotiated bounded packets and 6/12-bit checksum or CRC-16/KERMIT.
 * The caller chooses the local file: remote names are metadata only. */
#include "transfer.h"
#include "l10n.h"
#include "xmodem.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void fail(struct transfer *t,const char *why)
{ t->state=-1;snprintf(t->message,sizeof(t->message),"%s",why); }
static void put(struct transfer *t,uint8_t c)
{ if(t->out_length<sizeof(t->out))t->out[t->out_length++]=c;else fail(t,_("Output overflow")); }
static void emit(struct transfer *t,const uint8_t *p,size_t n)
{ for(size_t i=0;i<n;i++)put(t,p[i]); }
static void remember(struct transfer *t,size_t start)
{
    size_t n=t->out_length-start;
    if(n>sizeof(t->last)) { fail(t,_("Packet too large"));return; }
    memcpy(t->last,t->out+start,n);t->last_length=n;t->quiet=0;
}
static void repeat(struct transfer *t)
{
    if(++t->retries>10) { fail(t,_("Retry limit exceeded"));return; }
    emit(t,t->last,t->last_length);t->quiet=0;
}
static void ypump(struct transfer *t);
size_t transfer_take(struct transfer *t,uint8_t *out,size_t cap)
{
    ypump(t);
    size_t n=t->out_length<cap ? t->out_length : cap;
    memcpy(out,t->out,n);memmove(t->out,t->out+n,t->out_length-n);t->out_length-=n;return n;
}
static int write_data(struct transfer *t,const uint8_t *p,size_t n)
{
    if(t->position>UINT32_MAX-n || (t->known_size && n>t->size-t->position)) { fail(t,_("Invalid file length"));return 0; }
    if(n && t->io.write(t->io.ctx,p,n)) { fail(t,_("File write failed"));return 0; }
    t->position+=(uint32_t)n;return 1;
}
static void info(struct transfer *t,uint8_t *out,size_t cap)
{
    memset(out,0,cap);size_t n=strlen(t->name);
    memcpy(out,t->name,n+1);
    if(t->crash && t->mtime)snprintf((char *)out+n+1,cap-n-1,"%u %o 0",t->size,t->mtime);   /* length, modification date and mode (octal) */
    else snprintf((char *)out+n+1,cap-n-1,"%u",t->size);
}
static int read_info(struct transfer *t,const uint8_t *p,size_t n)
{
    const uint8_t *zero=memchr(p,0,n);
    if(!zero || zero==p) { fail(t,_("Missing remote filename"));return 0; }
    size_t at=(size_t)(zero-p)+1;t->known_size=0;t->mtime=0;
    if (at>sizeof(t->name) || memchr(p,'/',at) || memchr(p,'\\',at) || memchr(p,':',at) || p[0]=='.') { fail(t,_("Invalid remote filename"));return 0; }
    memcpy(t->name,p,at);
    if(at<n && p[at]>='0' && p[at]<='9') {
        uint32_t size=0;
        while(at<n && p[at]>='0' && p[at]<='9') {
            unsigned digit=p[at++]-'0';if(size>(UINT32_MAX-digit)/10) { fail(t,_("File too large"));return 0; }
            size=size*10+digit;
        }
        if(at==n || (p[at] && p[at]!=' ')) { fail(t,_("Invalid file size"));return 0; }
        t->size=size;t->known_size=1;
        if(at<n && p[at]==' ') {   /* ZFILE/YMODEM information: the modification date follows the length, in octal */
            uint32_t when=0;at++;
            while(at<n && p[at]>='0' && p[at]<='7' && when<=UINT32_MAX/8)when=when*8+(uint32_t)(p[at++]-'0');
            t->mtime=when;
        }
    }
    return 1;
}
void transfer_set_batch(struct transfer *t,const struct transfer_batch_io *io) { if (io)t->batch=*io; }
static int begin_file(struct transfer *t)
{
    t->position=0;
    if (t->batch.begin && t->batch.begin(t->batch.ctx,t->name,t->size,t->known_size)<0) { fail(t,_("Cannot open received file"));return 0; }
    return 1;
}
/* ZCRESUM: the session decides where the partial file ends; the receiver asks the sender to continue from there. */
static int resume_file(struct transfer *t)
{
    uint32_t offset=0;t->position=0;
    if(t->batch.resume(t->batch.ctx,t->name,t->size,t->mtime,&offset)<0 || (t->known_size && offset>t->size)) { fail(t,_("Cannot open received file"));return 0; }
    t->position=offset;return 1;
}
static int finish_file(struct transfer *t)
{
    if (t->batch.finish && t->batch.finish(t->batch.ctx)<0) { fail(t,_("Cannot save received file"));return 0; }
    t->files++;return 1;
}
static int next_file(struct transfer *t)
{
    t->files++;
    if (!t->batch.next) return 0;
    int n=t->batch.next(t->batch.ctx,t->name,sizeof(t->name),&t->size);
    if (n<0) { fail(t,_("Cannot open next file"));return -1; }
    if (n) {
        if (!*t->name || strlen(t->name)>100 || strpbrk(t->name,"/\\:")) { fail(t,_("Invalid batch filename"));return -1; }
        t->position=0;t->known_size=1;t->retries=0;
    }
    return n;
}
/* ---------------- YMODEM and YMODEM-G ---------------- */
/* YMODEM-G (Forsberg, "YMODEM.TXT", section on YMODEM-G): the receiver's polling character is 'G' instead of 'C', the
 * sender streams the blocks without waiting for an ACK, a bad block cancels the transfer (CAN) as there is no
 * retransmission, and a single EOT ends the file. Figure 6 specifies G alone after the filename header, ACK then G
 * after EOT, and no reply to the null batch header. Only ordinary YMODEM acknowledges its header blocks. */
enum { Y_HEADER,Y_HEADER_ACK,Y_DATA_C,Y_DATA,Y_EOT,Y_END_C,Y_END_ACK,Y_RECEIVE,Y_RECEIVE_END,Y_STREAM };
static int ygram(const struct transfer *t) { return t->protocol==TRANSFER_YMODEMG; }
static uint8_t ypoll(const struct transfer *t) { return ygram(t) ? 'G' : 'C'; }
static void yblock(struct transfer *t,const uint8_t *p,size_t size,unsigned number)
{
    size_t at=t->out_length;
    put(t,size==1024 ? 2 : 1);put(t,(uint8_t)number);put(t,(uint8_t)~number);
    emit(t,p,size);uint16_t crc=xmodem_crc16(p,size);put(t,(uint8_t)(crc>>8));put(t,(uint8_t)crc);remember(t,at);
}
static void ynext(struct transfer *t)
{
    uint8_t data[1024];int n=t->io.read(t->io.ctx,data,sizeof(data));
    if(n<0 || n>1024) { fail(t,_("File read failed"));return; }
    if(!n) { size_t at=t->out_length;put(t,4);remember(t,at);t->phase=Y_EOT;return; }
    size_t size=n>128 ? 1024 : 128;
    memset(data+n,0x1a,size-(size_t)n);t->position+=(unsigned)n;
    yblock(t,data,size,t->seq);t->phase=ygram(t) ? Y_STREAM : Y_DATA;
    if(ygram(t))t->seq=(t->seq+1)&255;
}
/* YMODEM-G sender: the next block follows without an acknowledgement while the output has room. */
static void ypump(struct transfer *t)
{
    if(!t->sending || !ygram(t) || t->phase!=Y_STREAM || t->state)return;
    while(t->phase==Y_STREAM && !t->state && t->out_length<1100 && sizeof(t->out)-t->out_length>=1100)ynext(t);
}
static void ybyte(struct transfer *t,uint8_t c)
{
    if(t->sending) {
        if(t->phase==Y_HEADER && c==ypoll(t)) {
            uint8_t data[128];info(t,data,sizeof(data));yblock(t,data,sizeof(data),0);t->phase=Y_HEADER_ACK;
        } else if(t->phase==Y_HEADER_ACK && c==6)t->phase=Y_DATA_C;
        else if(t->phase==Y_HEADER_ACK && ygram(t) && c=='G') { t->seq=1;ynext(t);ypump(t); }
        else if(t->phase==Y_DATA_C && c==ypoll(t)) { t->seq=1;ynext(t);ypump(t); }
        else if(t->phase==Y_DATA && c==6) { t->seq=(t->seq+1)&255;t->retries=0;ynext(t); }
        else if(t->phase==Y_EOT && c==6)t->phase=Y_END_C;
        else if(t->phase==Y_END_C && c==ypoll(t)) {
            int more=next_file(t);if (more<0)return;
            if (more) { uint8_t data[128];info(t,data,sizeof(data));yblock(t,data,sizeof(data),0);t->phase=Y_HEADER_ACK;return; }
            uint8_t empty[128]={0};yblock(t,empty,sizeof(empty),0);t->phase=Y_END_ACK;
            if(ygram(t))t->state=1;
        } else if(t->phase==Y_END_ACK && c==6)t->state=1;
        else if(c==0x15 && t->last_length && !ygram(t))repeat(t);
        return;
    }
    if(!t->used) {
        if(c==4) {
            if(t->phase==Y_RECEIVE_END) { put(t,6);put(t,ypoll(t));return; }
            if(t->phase!=Y_RECEIVE || (t->known_size && t->position!=t->size)) { fail(t,_("Premature end of file"));return; }
            /* Standard two-EOT handshake; YMODEM-G ends at the first EOT. */
            if(!t->end && !ygram(t)) { t->end=1;put(t,0x15);return; }
            if (!finish_file(t)) return;
            t->phase=Y_RECEIVE_END;put(t,6);put(t,ypoll(t));return;
        }
        if(c!=1 && c!=2)return;
        t->want=(c==1 ? 128 : 1024)+5;t->frame[t->used++]=c;return;
    }
    t->frame[t->used++]=c;if(t->used<t->want)return;
    t->used=0;size_t size=t->want-5;uint8_t *data=t->frame+3;
    uint16_t crc=xmodem_crc16(data,size);unsigned number=t->frame[1];
    if((uint8_t)(number+t->frame[2])!=255 || data[size]!=(uint8_t)(crc>>8) || data[size+1]!=(uint8_t)crc) {
        if(ygram(t)) { for(unsigned i=0;i<8;i++)put(t,24);fail(t,_("Corrupt block"));return; }   /* no retransmission in YMODEM-G */
        if(++t->retries>10)fail(t,_("Too many corrupt blocks"));else put(t,0x15);return;
    }
    if(t->phase==Y_HEADER || t->phase==Y_RECEIVE_END) {
        if(number) { if(ygram(t)) { for(unsigned i=0;i<8;i++)put(t,24);fail(t,_("Corrupt block"));return; } put(t,0x15);return; }
        if(!data[0]) { if(!ygram(t))put(t,6);t->state=1;return; }
        if(t->phase==Y_RECEIVE_END && !t->batch.begin) { fail(t,_("Select a new local destination for the next file"));return; }
        if(!read_info(t,data,size))return;
        if (!begin_file(t))return;
        t->phase=Y_RECEIVE;t->seq=1;t->end=0;if(!ygram(t))put(t,6);put(t,ypoll(t));return;
    }
    if(number==((t->seq-1)&255)) { if(!ygram(t)) { put(t,6);if(!t->position)put(t,'C'); }return; }
    if(number!=t->seq) { if(ygram(t)) { for(unsigned i=0;i<8;i++)put(t,24);fail(t,_("Block out of sequence"));return; } put(t,0x15);return; }
    size_t n=size;
    if(t->known_size && n>t->size-t->position)n=t->size-t->position;
    if(!write_data(t,data,n))return;
    t->seq=(t->seq+1)&255;t->retries=0;if(!ygram(t))put(t,6);
}
/* ---------------- Kermit ---------------- */
static const uint8_t kparams[]={94+32,5+32,32,64,13+32,'#','&','3','~'};
static uint8_t kcheck(const uint8_t *p,size_t n)
{ unsigned sum=0;while(n--)sum+=*p++;return (uint8_t)(32+((sum+((sum&0xc0)>>6))&63)); }
static unsigned kchecks(uint8_t *out,const uint8_t *p,size_t n,unsigned type)
{
    if(type==1) { out[0]=kcheck(p,n);return 1; }
    unsigned sum=0;
    if(type==2) {
        for(size_t i=0;i<n;i++)sum+=p[i];
        out[0]=(uint8_t)(32+((sum>>6)&63));out[1]=(uint8_t)(32+(sum&63));return 2;
    }
    /* CRC-16/KERMIT: reflected 0x1021, initial zero, no final xor. */
    for(size_t i=0;i<n;i++) {
        sum^=p[i];for(unsigned bit=0;bit<8;bit++)sum=(sum>>1)^((sum&1) ? 0x8408u : 0);
    }
    out[0]=(uint8_t)(32+((sum>>12)&15));out[1]=(uint8_t)(32+((sum>>6)&63));out[2]=(uint8_t)(32+(sum&63));return 3;
}
static void kpacket(struct transfer *t,unsigned seq,uint8_t type,const uint8_t *data,size_t n,int save)
{
    size_t at=t->out_length;uint8_t packet[100];
    unsigned check=type=='S' || (type=='Y' && t->phase=='S') ? 1 : t->kcheck_type;
    if(!check)check=1;
    if(n+2+check>94) { fail(t,_("Kermit packet too long"));return; }
    packet[0]=1;packet[1]=(uint8_t)(n+2+check+32);packet[2]=(uint8_t)(seq+32);packet[3]=type;
    if(n)memcpy(packet+4,data,n);
    if(type=='Y' && t->phase=='S' && n>7)packet[11]=(uint8_t)('0'+t->kcheck_type);
    kchecks(packet+4+n,packet+1,n+3,check);packet[4+n+check]=(uint8_t)t->keol;
    for(unsigned i=0;i<t->kpad;i++)put(t,(uint8_t)t->kpadchar);
    emit(t,packet,n+5+check);if(save)remember(t,at);
}
static void knegotiate(struct transfer *t,const uint8_t *p,size_t n)
{
    t->kcheck_type=n>7 && p[7]>='1' && p[7]<='3' ? p[7]-'0' : 1;
    t->kmax=n>0 && p[0]>=42 ? (unsigned)p[0]-32 : 80;
    if(t->kmax>94)t->kmax=94;
    t->kpad=n>2 && p[2]>=32 ? (unsigned)p[2]-32 : 0;
    t->kpadchar=n>3 ? p[3]^64u : 0;
    t->keol=n>4 && p[4]>=32 && p[4]<64 ? (unsigned)p[4]-32 : 13;
    t->kquote=n>5 && p[5]>32 && p[5]<127 ? p[5] : '#';
    t->k8=n>6 && p[6]>32 && p[6]<127 && p[6]!='N' && p[6]!='Y';t->kbin=t->k8 ? p[6] : '&';
    t->krx8=t->k8 || (n>6 && p[6]=='Y');
    t->krpt=n>8 && p[8]>32 && p[8]<127 && p[8]!=t->kquote && (!t->k8 || p[8]!=t->kbin) ? p[8] : 0;
    t->krxrpt=!!t->krpt;
}
static size_t kencode(struct transfer *t,const uint8_t *p,size_t n,uint8_t *out)
{
    size_t at=0;
    for(size_t i=0;i<n;i++) {
        uint8_t c=p[i];
        size_t repeat=1;
        while(t->krpt && i+repeat<n && repeat<94 && p[i+repeat]==c)repeat++;
        if(repeat>=3) { out[at++]=(uint8_t)t->krpt;out[at++]=(uint8_t)(repeat+32);i+=repeat-1; }
        if(t->k8 && c&128) { out[at++]=(uint8_t)t->kbin;c&=127; }
        if((c&127)<32 || (c&127)==127) { out[at++]=(uint8_t)t->kquote;c^=64; }
        else if(c==t->kquote || (t->k8 && c==t->kbin) || (t->krpt && c==t->krpt))out[at++]=(uint8_t)t->kquote;
        out[at++]=c;
    }
    return at;
}
static void knext(struct transfer *t)
{
    uint8_t data[304],raw[30];
    if(t->phase=='S') {
        t->phase='F';size_t n=strlen(t->name);
        size_t encoded=kencode(t,(const uint8_t *)t->name,n,data);
        if(encoded>t->kmax-2-t->kcheck_type) { fail(t,_("Filename exceeds negotiated packet size"));return; }
        kpacket(t,t->seq,'F',data,encoded,1);
    } else if(t->phase=='F' || t->phase=='D') {
        size_t want=(t->kmax-2-t->kcheck_type)/3;if(want>sizeof(raw))want=sizeof(raw);
        int n=t->io.read(t->io.ctx,raw,want);
        if(n<0 || (size_t)n>want) { fail(t,_("File read failed"));return; }
        if(!n) { t->phase='Z';kpacket(t,t->seq,'Z',NULL,0,1); }
        else { t->phase='D';t->position+=(unsigned)n;size_t encoded=kencode(t,raw,(size_t)n,data);kpacket(t,t->seq,'D',data,encoded,1); }
    } else if(t->phase=='Z') {
        int more=next_file(t);if(more<0)return;
        if(more) { t->phase='S';knext(t); }
        else { t->phase='B';kpacket(t,t->seq,'B',NULL,0,1); }
    }
    else if(t->phase=='B')t->state=1;
}
static void kframe(struct transfer *t)
{
    uint8_t *p=t->frame;size_t len=t->used; /* MARK LEN SEQ TYPE DATA CHECK */
    unsigned check=p[3]=='S' || (t->sending && t->phase=='S') ? 1 : t->kcheck_type;
    if(!check)check=1;
    uint8_t expected[3]={0};
    if(len>=4+check)kchecks(expected,p+1,len-1-check,check);
    if(len<4+check || p[2]<32 || p[2]>95 || memcmp(p+len-check,expected,check)) {
        if(++t->retries>10)fail(t,_("Too many corrupt packets"));
        else if(!t->sending)kpacket(t,t->seq,'N',NULL,0,0);return;
    }
    unsigned seq=p[2]-32,type=p[3];uint8_t *data=p+4;size_t n=len-4-check;
    if(type=='E') { fail(t,_("Remote Kermit error"));return; }
    if(t->sending) {
        if(type=='N' && (seq==t->seq || seq==((t->seq+1)&63))) { repeat(t);return; }
        if(type!='Y' || seq!=t->seq)return;
        if(t->phase=='S') {
            knegotiate(t,data,n);
        }
        t->seq=(t->seq+1)&63;t->retries=0;knext(t);return;
    }
    if(seq==((t->seq+63)&63)) { /* duplicate after lost ACK */
        int phase=t->phase;if(type=='S')t->phase='S';
        kpacket(t,seq,'Y',type=='S' ? kparams : NULL,type=='S' ? sizeof(kparams) : 0,0);t->phase=phase;return;
    }
    if(seq!=t->seq) { kpacket(t,t->seq,'N',NULL,0,0);return; }
    if(type=='S' && !t->phase) { knegotiate(t,data,n);t->phase='S'; }
    else if(type=='F' && (t->phase=='S' || (t->phase=='Z' && t->batch.begin))) {
        uint8_t name[128];size_t at=0;
        for(size_t i=0;i<n;i++) { uint8_t c=data[i];if(c=='#') { if(++i==n) { fail(t,_("Invalid Kermit filename"));return; }c=data[i];if(c>=63 && c<=95)c^=64; }if(at+1>=sizeof(name)) { fail(t,_("Kermit filename too long"));return; }name[at++]=c; }
        name[at++]=0;
        if(!read_info(t,name,at))return;
        if(!begin_file(t))return;t->phase='F';
    }
    else if(type=='D' && (t->phase=='F' || t->phase=='D')) {
        uint8_t decoded[94];
        for(size_t i=0;i<n;i++) {
            uint8_t c=data[i];unsigned repeat=1,high=0;
            if(t->krxrpt && c=='~') {
                if(++i==n || data[i]<33 || data[i]>126) { fail(t,_("Invalid Kermit repeat count"));return; }
                repeat=data[i]-32;if(++i==n) { fail(t,_("Missing Kermit repeated byte"));return; }c=data[i];
            }
            if(t->krx8 && c=='&') { high=128;if(++i==n) { fail(t,_("Missing Kermit eighth-bit byte"));return; }c=data[i]; }
            if(c=='#') {
                if(++i==n) { fail(t,_("Invalid Kermit quoting"));return; }
                c=data[i];if((c&127)>=63 && (c&127)<=95)c^=64;
            }
            c|=(uint8_t)high;
            if(repeat>sizeof(decoded)) { fail(t,_("Kermit repeat overflow"));return; }
            memset(decoded,c,repeat);if(!write_data(t,decoded,repeat))return;
        }
        t->phase='D';
    } else if(type=='Z' && (t->phase=='F' || t->phase=='D')) { if(!finish_file(t))return;t->phase='Z'; }
    else if(type=='B' && (t->phase=='Z' || t->phase=='S'))t->state=1;
    else { kpacket(t,t->seq,'N',NULL,0,0);return; }
    kpacket(t,seq,'Y',type=='S' ? kparams : NULL,type=='S' ? sizeof(kparams) : 0,0);
    t->seq=(t->seq+1)&63;t->retries=0;
}
static void kbyte(struct transfer *t,uint8_t c)
{
    if(!t->used) { if(c==1)t->frame[t->used++]=c;return; }
    if(t->used==1) {
        if(c<35 || c>126) { t->used=0;return; }
        t->want=(size_t)c-32+2;
    }
    if(t->used>=sizeof(t->frame)) { fail(t,_("Packet overflow"));return; }
    t->frame[t->used++]=c;
    if(t->used==t->want) { kframe(t);t->used=0; }
}
/* ---------------- ZMODEM (CRC16/CRC32, bounded ZCRCW sender) ---------------- */
/* Forsberg (1988), 7.3.2 and 7.4; lrzsz zm.c zsbh32/zsda32: reflected
 * IEEE CRC, initial all ones, complemented, least significant byte first. */
static uint32_t zcrc32(const uint8_t *p,size_t n)
{
    uint32_t crc=UINT32_MAX;
    while(n--) {
        crc^=*p++;
        for(unsigned bit=0;bit<8;bit++)crc=(crc>>1)^((crc&1) ? 0xedb88320u : 0);
    }
    return ~crc;
}
enum { Z_RX_FLAGS=0x20000000u, Z_RX_BUFFER=1024 }; /* CANFC32 in ZF0; bounded subpackets */
enum { ZCRESUM=3 };   /* ZF0 conversion option: resume an interrupted file transfer (zmodem.h) */
enum { ZRQINIT=0,ZRINIT=1,ZSINIT=2,ZACK=3,ZFILE=4,ZSKIP=5,ZNAK=6,ZABORT=7,ZFIN=8,ZRPOS=9,ZDATA=10,ZEOF=11,ZFERR=12 };
enum { Z_INIT,Z_FILE,Z_DATA,Z_EOF,Z_FIN,Z_COMPLETE };
static uint32_t position(const uint8_t *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void zquote(struct transfer *t,uint8_t c)
{
    if((c&127)<32 || c==127 || c==255) { put(t,24);put(t,c==127 ? 'l' : c==255 ? 'm' : c^64); }
    else put(t,c);
}
static void zheader(struct transfer *t,unsigned type,uint32_t pos,int binary)
{
    uint8_t h[9]={(uint8_t)type,(uint8_t)pos,(uint8_t)(pos>>8),(uint8_t)(pos>>16),(uint8_t)(pos>>24)};
    unsigned length=7;
    if(binary && t->ztx32) {
        uint32_t crc=zcrc32(h,5);length=9;
        for(unsigned i=0;i<4;i++)h[5+i]=(uint8_t)(crc>>(8*i));
    } else { uint16_t crc=xmodem_crc16(h,5);h[5]=(uint8_t)(crc>>8);h[6]=(uint8_t)crc; }
    put(t,'*');if(!binary)put(t,'*');put(t,24);put(t,binary ? (t->ztx32 ? 'C' : 'A') : 'B');
    static const char hex[]="0123456789abcdef";
    for(unsigned i=0;i<length;i++) {
        uint8_t c=h[i];
        if(binary)zquote(t,c);else { put(t,(uint8_t)hex[c>>4]);put(t,(uint8_t)hex[c&15]); }
    }
    if(!binary) { put(t,13);put(t,10);if(type!=ZFIN && type!=ZACK)put(t,17); }
}
static void zdata(struct transfer *t,const uint8_t *p,size_t n,uint8_t end)
{
    uint8_t crcdata[1025];memcpy(crcdata,p,n);crcdata[n]=end;
    for(size_t i=0;i<n;i++)zquote(t,p[i]);
    put(t,24);put(t,end);
    if(t->ztx32) {
        uint32_t crc=zcrc32(crcdata,n+1);
        for(unsigned i=0;i<4;i++)zquote(t,(uint8_t)(crc>>(8*i)));
    } else { uint16_t crc=xmodem_crc16(crcdata,n+1);zquote(t,(uint8_t)(crc>>8));zquote(t,(uint8_t)crc); }
}
static void zfile(struct transfer *t)
{
    uint8_t metadata[256];info(t,metadata,sizeof(metadata));size_t at=t->out_length;
    zheader(t,ZFILE,t->crash ? (uint32_t)ZCRESUM<<24 : 0,1);zdata(t,metadata,strlen(t->name)+1+strlen((char *)metadata+strlen(t->name)+1)+1,'k');
    remember(t,at);t->phase=Z_FILE;
}
static void znext(struct transfer *t)
{
    uint8_t data[1024];size_t want=t->kmax && t->kmax<1024 ? t->kmax : 1024;
    int n=t->io.read(t->io.ctx,data,want);size_t at=t->out_length;
    if(n<0 || n>1024) { fail(t,_("File read failed"));return; }
    if(!n) { zheader(t,ZEOF,t->position,0);t->phase=Z_EOF; }
    else { zheader(t,ZDATA,t->position,1);zdata(t,data,(size_t)n,'k');t->position+=(unsigned)n;t->phase=Z_DATA; }
    remember(t,at);
}
static void zresponse(struct transfer *t,unsigned type,uint32_t pos)
{ size_t at=t->out_length;zheader(t,type,pos,0);remember(t,at); }
static void zreceived_header(struct transfer *t)
{
    uint8_t *h=t->header;
    int valid=t->zrx32 ? zcrc32(h,5)==position(h+5) : xmodem_crc16(h,5)==((unsigned)h[5]<<8|h[6]);
    if(!valid) { if(++t->retries>10) { fail(t,_("Too many corrupt headers"));return; }zresponse(t,t->sending ? ZNAK : ZRPOS,t->position);return; }
    unsigned type=h[0];uint32_t pos=position(h+1);t->header_type=(int)type;
    if(type==ZABORT || type==ZFERR) { fail(t,_("Remote transfer failed"));return; }
    if(t->sending) {
        if(type==ZRINIT) {
            if(t->phase==Z_INIT || t->phase==Z_FILE) { t->kmax=pos&65535u;t->ztx32=!!(pos&Z_RX_FLAGS);zfile(t); }
            else if(t->phase==Z_EOF) { int more=next_file(t);if(more<0)return;if(more)zfile(t);else { zresponse(t,ZFIN,0);t->phase=Z_FIN; } }
        } else if(type==ZRPOS && t->phase!=Z_FIN) {
            if(pos>t->size || t->io.seek(t->io.ctx,pos)) { fail(t,_("Invalid restart offset"));return; }
            t->position=pos;t->retries=0;znext(t);
        } else if(type==ZACK && t->phase==Z_DATA && pos==t->position) { t->retries=0;znext(t); }
        else if(type==ZFIN && t->phase==Z_FIN) { put(t,'O');put(t,'O');t->state=1; }
        else if(type==ZSKIP) { fail(t,_("Receiver skipped the file")); }
        else if(type==ZNAK)repeat(t);
        return;
    }
    if(type==ZRQINIT)zresponse(t,ZRINIT,Z_RX_FLAGS|Z_RX_BUFFER);
    else if(type==ZFILE || type==ZSINIT) { if(type==ZFILE)t->zf0=pos>>24;t->parse=10;t->used=0;t->end=0;t->escape=0; }
    else if(type==ZDATA) {
        if(t->phase!=Z_DATA || pos!=t->position)zresponse(t,ZRPOS,t->position);
        else { t->parse=10;t->used=0;t->end=0;t->escape=0; }
    } else if(type==ZEOF) {
        if(t->phase==Z_DATA && pos==t->position && (!t->known_size || pos==t->size)) {
            if(!finish_file(t))return;
            t->phase=Z_EOF;zresponse(t,ZRINIT,Z_RX_FLAGS|Z_RX_BUFFER);
        } else if(t->phase==Z_EOF && pos==t->position)zresponse(t,ZRINIT,Z_RX_FLAGS|Z_RX_BUFFER);
        /* Forsberg 1988 revision 07-31-87: ignore a stale ZEOF after a
         * corrupt subpacket; its ZRPOS has already requested retransmission. */
    } else if(type==ZFIN && (t->phase==Z_EOF || t->phase==Z_COMPLETE)) { zresponse(t,ZFIN,0);t->phase=Z_COMPLETE;t->state=1; }
}
static void zreceived_data(struct transfer *t)
{
    size_t n=t->used-(t->zrx32 ? 4 : 2);
    uint32_t got=t->zrx32 ? position(t->frame+n) : (uint32_t)t->frame[n]<<8|t->frame[n+1];
    t->frame[n]=(uint8_t)t->end;
    if((t->zrx32 ? zcrc32(t->frame,n+1) : xmodem_crc16(t->frame,n+1))!=got) {
        t->parse=0;t->used=0;if(++t->retries>10) { fail(t,_("Too many corrupt subpackets"));return; }zresponse(t,ZRPOS,t->position);return;
    }
    if(t->header_type==ZFILE) {
        if(t->phase==Z_INIT || (t->phase==Z_EOF && t->batch.begin)) {
            if(!read_info(t,t->frame,n))return;
            if(t->crash && t->zf0==ZCRESUM && t->batch.resume) { if(!resume_file(t))return; }
            else if(!begin_file(t))return;
            t->phase=Z_DATA;
        }
        zresponse(t,ZRPOS,t->position);
    } else if(t->header_type==ZSINIT)zresponse(t,ZACK,1);
    else if(t->header_type==ZDATA) {
        if(!write_data(t,t->frame,n))return;
        if(t->end=='j' || t->end=='k')zresponse(t,ZACK,t->position);
    }
    t->retries=0;
    t->parse=t->end=='i' || t->end=='j' ? 10 : 0;t->used=0;t->end=0;t->escape=0;
}
static int unquote(uint8_t c)
{ return c=='l' ? 127 : c=='m' ? 255 : (c&0x60)==0x40 ? c^64 : -1; }
static int hexval(uint8_t c)
{ return c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : -1; }
static void zbyte(struct transfer *t,uint8_t c)
{
    /* Transport XON/XOFF never contributes to header/data CRC. */
    if(c==17 || c==19 || c==145 || c==147)return;
    if(t->hex_half<0) { if(c==13 || c==10 || c==138)return;t->hex_half=0; }
    if(t->parse==10) {
        if(t->escape) {
            t->escape=0;
            if(!t->end && c>='h' && c<='k') { t->end=c;t->crc_bytes=0;return; }
            int v=unquote(c);if(v<0) { t->parse=0;t->used=0;zresponse(t,ZRPOS,t->position);return; }
            c=(uint8_t)v;
        } else if(c==24) { t->escape=1;return; }
        if(t->used>=(size_t)(1024+(t->zrx32 ? 4 : 2))) { fail(t,_("ZMODEM data too long"));return; }
        t->frame[t->used++]=c;
        if(t->end && ++t->crc_bytes==(t->zrx32 ? 4 : 2))zreceived_data(t);
        return;
    }
    if(t->parse==3) { /* binary CRC16 or CRC32 header */
        if(t->escape) { int v=unquote(c);t->escape=0;if(v<0) { t->parse=0;return; }c=(uint8_t)v; }
        else if(c==24) { t->escape=1;return; }
        t->header[t->header_used++]=c;
        if(t->header_used==(t->zrx32 ? 9u : 7u)) { t->parse=0;zreceived_header(t); }
        return;
    }
    if(t->parse==4) {
        int v=hexval(c);if(v<0) { t->parse=0;return; }
        if(!t->hex_half) { t->header[t->header_used]=(uint8_t)(v<<4);t->hex_half=1; }
        else {
            t->header[t->header_used++]|=(uint8_t)v;t->hex_half=0;
            if(t->header_used==7) { t->parse=0;zreceived_header(t);t->hex_half=-1; }
        }
        return;
    }
    if(c=='*') { t->parse=1;return; }
    if(t->parse==1 && c==24) { t->parse=2;return; }
    if(t->parse==2 && (c=='A' || c=='B' || c=='C')) { t->parse=c=='B' ? 4 : 3;t->zrx32=c=='C';t->header_used=0;t->escape=0;t->hex_half=0;return; }
    t->parse=0;
}

int transfer_init(struct transfer *t,int protocol,int sending,const struct transfer_io *io,const char *name,uint32_t size)
{
    if(protocol<TRANSFER_YMODEM || protocol>TRANSFER_ZMODEM_CR || !io || !io->read || !io->write || !io->seek || !name || !*name || strlen(name)>100)return -EINVAL;
    int crash=protocol==TRANSFER_ZMODEM_CR;if(crash)protocol=TRANSFER_ZMODEM;
    memset(t,0,sizeof(*t));t->io=*io;t->protocol=protocol;t->crash=crash;t->sending=sending;t->size=size;t->known_size=sending;
    snprintf(t->name,sizeof(t->name),"%s",name);snprintf(t->message,sizeof(t->message),_("Waiting for peer"));
    t->kmax=80;t->kquote='#';t->keol=13;
    if(protocol==TRANSFER_KERMIT && sending) { t->phase='S';kpacket(t,0,'S',kparams,sizeof(kparams),1); }
    if(protocol==TRANSFER_ZMODEM) { if(sending)zresponse(t,ZRQINIT,0);else zresponse(t,ZRINIT,Z_RX_FLAGS|Z_RX_BUFFER); }
    if((protocol==TRANSFER_YMODEM || protocol==TRANSFER_YMODEMG) && !sending)put(t,protocol==TRANSFER_YMODEMG ? 'G' : 'C');
    return 0;
}
size_t transfer_input(struct transfer *t,const uint8_t *in,size_t n)
{
    size_t at=0;
    while(at<n && t->state>=0 && sizeof(t->out)-t->out_length>=2400) {
        uint8_t c=in[at++];t->quiet=0;
        if(t->protocol!=TRANSFER_KERMIT) {
            if(c==24 && (t->protocol==TRANSFER_ZMODEM || !t->used)) { if(++t->cans>=(t->protocol==TRANSFER_YMODEM || t->protocol==TRANSFER_YMODEMG ? 2u : 5u)) { t->state=-2;snprintf(t->message,sizeof(t->message),_("Canceled by peer"));break; } }
            else t->cans=0;
        }
        if(t->protocol==TRANSFER_YMODEM || t->protocol==TRANSFER_YMODEMG)ybyte(t,c);
        else if(t->protocol==TRANSFER_KERMIT)kbyte(t,c);
        else zbyte(t,c);
    }
    return at;
}
void transfer_tick(struct transfer *t,unsigned ms)
{
    if(t->state || t->out_length)return;
    if(ms>10000)ms=10000;
    t->quiet+=ms;
    unsigned timeout=t->sending ? 10000 : 20000;
    if(t->quiet<timeout)return;
    t->quiet=0;
    if(++t->retries>10) { fail(t,_("Peer timed out"));return; }
    if(t->sending) { if(t->last_length)emit(t,t->last,t->last_length); }
    else if(t->protocol==TRANSFER_YMODEM || t->protocol==TRANSFER_YMODEMG) {
        if(ygram(t) && t->phase!=Y_HEADER && t->phase!=Y_RECEIVE_END) { fail(t,_("Peer timed out"));return; }   /* nothing to ask again for */
        t->used=0;put(t,t->phase==Y_HEADER || t->phase==Y_RECEIVE_END ? ypoll(t) : 0x15);
    } else if(t->protocol==TRANSFER_KERMIT) { t->used=0;kpacket(t,t->seq,'N',NULL,0,0); }
    else { t->parse=t->used=t->escape=0;zresponse(t,t->phase==Z_INIT ? ZRINIT : ZRPOS,t->phase==Z_INIT ? Z_RX_FLAGS|Z_RX_BUFFER : t->position); }
}
void transfer_cancel(struct transfer *t)
{
    t->out_length=0;
    if(t->protocol==TRANSFER_KERMIT) {
        static const uint8_t text[]="Transfer cancelled";   /* l10n-ignore: Kermit wire text, unchanged by the US spelling pass (wire formats keep their bytes) */kpacket(t,t->seq,'E',text,sizeof(text)-1,0);
    } else for(unsigned i=0;i<8;i++)put(t,24);
    t->state=-2;snprintf(t->message,sizeof(t->message),_("Transfer canceled"));
}
