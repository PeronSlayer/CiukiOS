/* SPDX-License-Identifier: MIT
 * Production wire engines, binary round trips over fragmented lossy links. */
#include "../../../apps/serial/transfer.h"
#include "../../../apps/serial/xmodem.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct file { uint8_t data[12000];size_t n,at;int bad; };
static int get(void *ctx,uint8_t *p,size_t n)
{ struct file *f=ctx;if(f->bad)return -1;if(n>f->n-f->at)n=f->n-f->at;memcpy(p,f->data+f->at,n);f->at+=n;return (int)n; }
static int put(void *ctx,const uint8_t *p,size_t n)
{ struct file *f=ctx;if(f->bad || n>sizeof(f->data)-f->n)return -1;memcpy(f->data+f->n,p,n);f->n+=n;return 0; }
static int seek(void *ctx,uint32_t at)
{ struct file *f=ctx;if(at>f->n)return -1;f->at=at;return 0; }
static struct transfer sender,receiver;
static struct file source,dest;
static void run(int proto,size_t size,int damage)
{
    memset(&source,0,sizeof(source));memset(&dest,0,sizeof(dest));source.n=size;
    for(size_t i=0;i<size;i++)source.data[i]=(uint8_t)(i*73+(i/256)*19);
    if(size)source.data[size-1]=0x1a; /* a real binary tail, never padding */
    struct transfer_io a={get,put,seek,&source},b={get,put,seek,&dest};
    assert(!transfer_init(&sender,proto,1,&a,"binary.dat",(uint32_t)size));
    assert(!transfer_init(&receiver,proto,0,&b,"local.dat",0));
    int changed=0;
    for(unsigned loop=0;loop<200000 && (!sender.state || !receiver.state);loop++) {
        uint8_t bytes[2400];size_t n;
        /* Corrupt/drop one complete frame/response. Later iterations vary
         * fragmentation down to one byte, exercising parser state retention. */
        if((n=transfer_take(&sender,bytes,changed ? loop%31+1 : sizeof(bytes)))) {
            if(damage==1 && !changed && sender.phase && sender.position) { bytes[n/2]^=1;changed=1; }
            assert(transfer_input(&receiver,bytes,n)==n || receiver.state<0);
        }
        if((n=transfer_take(&receiver,bytes,changed ? loop%17+1 : sizeof(bytes)))) {
            if(damage==2 && !changed && receiver.position)changed=1;
            else assert(transfer_input(&sender,bytes,n)==n || sender.state<0);
        }
        if(sender.state<0 || receiver.state<0)break;
        transfer_tick(&sender,20);transfer_tick(&receiver,20);
    }
    if(sender.state!=1 || receiver.state!=1)fprintf(stderr,"protocol %d size %zu damage %d sender %d/%d %s receiver %d/%d %s at %u/%u\n",proto,size,damage,sender.state,sender.phase,sender.message,receiver.state,receiver.phase,receiver.message,sender.position,receiver.position);
    assert(sender.state==1 && receiver.state==1);
    assert(dest.n==size && !memcmp(source.data,dest.data,size));
    if(damage && size)assert(changed);
}
static void vectors(void)
{
    assert(xmodem_crc16((const uint8_t *)"123456789",9)==0x31c3);
    struct file f={0};struct transfer_io io={get,put,seek,&f};uint8_t bytes[2400];
    assert(!transfer_init(&sender,TRANSFER_YMODEM,1,&io,"a",0));
    assert(transfer_input(&sender,(const uint8_t *)"C",1)==1);
    size_t n=transfer_take(&sender,bytes,sizeof(bytes));
    assert(n==133 && bytes[0]==1 && bytes[1]==0 && bytes[2]==255 && bytes[3]=='a' && bytes[4]==0 && bytes[5]=='0');
    assert(!transfer_init(&sender,TRANSFER_ZMODEM,1,&io,"a",0));
    n=transfer_take(&sender,bytes,sizeof(bytes));
    assert(n==21 && !memcmp(bytes,"**\030B00000000000000\r\n\021",21));
    assert(!transfer_init(&sender,TRANSFER_KERMIT,1,&io,"a",0));
    n=transfer_take(&sender,bytes,sizeof(bytes));assert(n==15 && bytes[0]==1 && bytes[1]==44 && bytes[2]==32 && bytes[3]=='S');
    transfer_cancel(&sender);assert(sender.state==-2 && sender.out_length);
    assert(!transfer_init(&sender,TRANSFER_YMODEM,1,&io,"a",0));
    for(unsigned i=0;i<12;i++)transfer_tick(&sender,10000);
    assert(sender.state==-1);
    assert(!transfer_init(&receiver,TRANSFER_YMODEM,0,&io,"a",0));
    uint8_t cancel[]={24,24};transfer_input(&receiver,cancel,2);assert(receiver.state==-2);
}
struct batch { struct file files[3];unsigned at,finished;int incoming; };
static int batch_get(void *ctx,uint8_t *p,size_t n) { struct batch *b=ctx;return get(&b->files[b->at],p,n); }
static int batch_put(void *ctx,const uint8_t *p,size_t n) { struct batch *b=ctx;return put(&b->files[b->at],p,n); }
static int batch_seek(void *ctx,uint32_t at) { struct batch *b=ctx;return seek(&b->files[b->at],at); }
static int next(void *ctx,char *name,size_t cap,uint32_t *size)
{
    struct batch *b=ctx;if (++b->at==3)return 0;
    snprintf(name,cap,"file%u.bin",b->at);*size=(uint32_t)b->files[b->at].n;return 1;
}
static int begin(void *ctx,const char *name,uint32_t size,int known)
{
    struct batch *b=ctx;char expected[32];snprintf(expected,sizeof(expected),"file%u.bin",b->finished);
    assert(!strcmp(name,expected));assert(b->finished<3);b->at=b->finished;
    if (known)assert(size==(b->at==0 ? 0u : b->at==1 ? 17u : 320u));return 0;
}
static int finish(void *ctx) { struct batch *b=ctx;b->finished++;return 0; }
/* fx-gap61 G3 (AX-8): YMODEM-G, the streaming YMODEM of Windows 98 HyperTerminal (Forsberg, YMODEM.TXT). */
static void ymodem_g(void)
{
    struct file f={0};struct transfer_io io={get,put,seek,&f};uint8_t bytes[2400];
    /* the receiver polls with 'G'; the sender answers only to 'G' (a 'C' is not its polling character) */
    assert(!transfer_init(&receiver,TRANSFER_YMODEMG,0,&io,"a",0));
    assert(transfer_take(&receiver,bytes,sizeof(bytes))==1 && bytes[0]=='G');
    assert(!transfer_init(&sender,TRANSFER_YMODEMG,1,&io,"a",0));
    assert(transfer_input(&sender,(const uint8_t *)"C",1)==1 && !transfer_take(&sender,bytes,sizeof(bytes)));
    assert(transfer_input(&sender,(const uint8_t *)"G",1)==1);
    size_t n=transfer_take(&sender,bytes,sizeof(bytes));
    assert(n==133 && bytes[0]==1 && bytes[1]==0 && bytes[2]==255 && bytes[3]=='a');
    /* streaming: after ACK and 'G' every data block follows with no further acknowledgement */
    memset(&source,0,sizeof(source));source.n=5000;for(size_t i=0;i<source.n;i++)source.data[i]=(uint8_t)(i*31);
    struct transfer_io sio={get,put,seek,&source};
    assert(!transfer_init(&sender,TRANSFER_YMODEMG,1,&sio,"s.bin",5000));
    transfer_input(&sender,(const uint8_t *)"G",1);transfer_take(&sender,bytes,sizeof(bytes));
    transfer_input(&sender,(const uint8_t *)"\006G",2);
    size_t total=0;unsigned blocks=0;
    for(unsigned i=0;i<20 && !sender.state;i++) {
        while((n=transfer_take(&sender,bytes,sizeof(bytes)))) { total+=n;for(size_t at=0;at<n;at+=1029)blocks+=bytes[at]==2 || bytes[at]==1; }
        if(sender.phase==9)continue;       /* Y_STREAM */
        break;
    }
    assert(blocks>=5 && total>=5*1029);      /* five 1 KiB blocks of the 5000 bytes were queued without one ACK */
    /* a bad block cancels the receiver (CAN x8), as there is no retransmission */
    memset(&dest,0,sizeof(dest));struct transfer_io dio={get,put,seek,&dest};
    assert(!transfer_init(&receiver,TRANSFER_YMODEMG,0,&dio,"d.bin",0));transfer_take(&receiver,bytes,sizeof(bytes));
    assert(!transfer_init(&sender,TRANSFER_YMODEMG,1,&sio,"s.bin",5000));source.at=0;
    transfer_input(&sender,(const uint8_t *)"G",1);n=transfer_take(&sender,bytes,sizeof(bytes));assert(transfer_input(&receiver,bytes,n)==n);
    n=transfer_take(&receiver,bytes,sizeof(bytes));assert(n==2 && bytes[0]==6 && bytes[1]=='G');transfer_input(&sender,bytes,n);
    n=transfer_take(&sender,bytes,sizeof(bytes));assert(n>=1029);bytes[100]^=0x55;
    transfer_input(&receiver,bytes,1029);
    assert(receiver.state==-1);
    n=transfer_take(&receiver,bytes,sizeof(bytes));assert(n==8);for(size_t i=0;i<n;i++)assert(bytes[i]==24);
    transfer_input(&sender,bytes,n);assert(sender.state==-2);
}
static void batches(int protocol)
{
    struct batch *a=calloc(1,sizeof(*a)),*b=calloc(1,sizeof(*b));assert(a && b);
    a->files[1].n=17;a->files[2].n=320;
    for (unsigned i=0;i<3;i++)for (size_t j=0;j<a->files[i].n;j++)a->files[i].data[j]=(uint8_t)(i+j*71);
    struct transfer_io ai={batch_get,batch_put,batch_seek,a},bi={batch_get,batch_put,batch_seek,b};
    struct transfer_batch_io ab={.next=next,.ctx=a},bb={.begin=begin,.finish=finish,.ctx=b};
    assert(!transfer_init(&sender,protocol,1,&ai,"file0.bin",0));transfer_set_batch(&sender,&ab);
    assert(!transfer_init(&receiver,protocol,0,&bi,"local",0));transfer_set_batch(&receiver,&bb);
    for (unsigned loop=0;loop<100000 && (!sender.state || !receiver.state);loop++) {
        uint8_t bytes[23];size_t n=transfer_take(&sender,bytes,sizeof(bytes));if (n)assert(transfer_input(&receiver,bytes,n)==n);
        n=transfer_take(&receiver,bytes,loop%17+1);if (n)assert(transfer_input(&sender,bytes,n)==n);
        if (sender.state<0 || receiver.state<0)break;
        transfer_tick(&sender,20);transfer_tick(&receiver,20);
    }
    if(sender.state!=1 || receiver.state!=1)fprintf(stderr,"batch %d: sender %d/%d %s receiver %d/%d %s\n",protocol,sender.state,sender.phase,sender.message,receiver.state,receiver.phase,receiver.message);
    assert(sender.state==1 && receiver.state==1 && b->finished==3 && sender.files==3 && receiver.files==3);
    for (unsigned i=0;i<3;i++)assert(a->files[i].n==b->files[i].n && !memcmp(a->files[i].data,b->files[i].data,a->files[i].n));
    free(a);free(b);
}
static void kermit_packet(unsigned seq,unsigned type,const uint8_t *data,size_t n)
{
    uint8_t p[128]={1,(uint8_t)(n+35),(uint8_t)(seq+32),(uint8_t)type};
    memcpy(p+4,data,n);unsigned sum=0;for(size_t i=1;i<n+4;i++)sum+=p[i];
    p[n+4]=(uint8_t)(32+((sum+((sum&0xc0)>>6))&63));p[n+5]=13;
    assert(transfer_input(&receiver,p,n+6)==n+6);
    uint8_t reply[128];assert(transfer_take(&receiver,reply,sizeof(reply))>0);
}
static void kermit_prefix_vector(void)
{
    struct file f={0};struct transfer_io io={get,put,seek,&f};
    assert(!transfer_init(&receiver,TRANSFER_KERMIT,0,&io,"local",0));
    static const uint8_t parameters[]={126,37,32,64,45,'#','&','1','~'};
    kermit_packet(0,'S',parameters,sizeof(parameters));
    kermit_packet(1,'F',(const uint8_t *)"vector.bin",10);
    /* Kermit Protocol Manual section 6.1: repeat count, eighth-bit prefix,
     * control prefix and literal prefix quoting, checked without our sender. */
    kermit_packet(2,'D',(const uint8_t *)"~(&#A###&#~",11);
    assert(f.n==11);for(unsigned i=0;i<8;i++)assert(f.data[i]==0x81);
    assert(f.data[8]=='#' && f.data[9]=='&' && f.data[10]=='~');
}
static void kermit_block_checks(void)
{
    /* Independent vectors: type 2 sum and CRC-16/KERMIT (reflected 0x1021,
     * check value 0x2189 for "123456789"). They include LEN, SEQ and TYPE. */
    static const uint8_t sum[]={1,45,34,68,49,50,51,52,53,54,55,56,57,41,80,13};
    static const uint8_t crc[]={1,46,34,68,49,50,51,52,53,54,55,56,57,42,93,55,13};
    for(unsigned check=2;check<=3;check++) {
        struct file f={0};struct transfer_io io={get,put,seek,&f};
        assert(!transfer_init(&receiver,TRANSFER_KERMIT,0,&io,"local",0));
        uint8_t parameters[]={126,37,32,64,45,'#','&',(uint8_t)('0'+check),'~'};
        kermit_packet(0,'S',parameters,sizeof(parameters));
        /* A zero-length name packet is not needed for this independent
         * data vector: establish the already-tested open-file state. */
        receiver.phase='F';receiver.seq=2;
        const uint8_t *packet=check==2 ? sum : crc;size_t bytes=check==2 ? sizeof(sum) : sizeof(crc);
        uint8_t corrupt[32];memcpy(corrupt,packet,bytes);corrupt[4]^=1;
        assert(transfer_input(&receiver,corrupt,bytes)==bytes && !f.n && !receiver.state);
        uint8_t reply[128];assert(transfer_take(&receiver,reply,sizeof(reply))>0);
        assert(transfer_input(&receiver,packet,bytes)==bytes && f.n==9 && !memcmp(f.data,"123456789",9));
        assert(receiver.seq==3 && receiver.kcheck_type==check);
    }
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    vectors();
    kermit_prefix_vector();
    kermit_block_checks();
    for(int protocol=1;protocol<=3;protocol++) {
        batches(protocol);
        run(protocol,0,0);run(protocol,1,0);run(protocol,128,0);run(protocol,1024,0);
        for(int damage=0;damage<=2;damage++)run(protocol,11011,damage);
    }
    ymodem_g();batches(TRANSFER_YMODEMG);
    for(size_t size=0;size<=11011;size=size?size*3+1:1)run(TRANSFER_YMODEMG,size,0);run(TRANSFER_YMODEMG,1024,0);run(TRANSFER_YMODEMG,11011,0);
    puts("transfer: PASS (all byte values, exact lengths, empty files, fragmentation, CRC/checksum recovery, lost ACK, cancellation, timeout)");
}
