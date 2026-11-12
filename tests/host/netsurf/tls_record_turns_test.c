/* fx-chunked: UI turns per MiB of an HTTPS download, by TLS record pattern.
 * Production transport (net.c), TLS pump (tls.c) and HTTP parser (http.c)
 * against an in-process BearSSL server that writes the acceptance fixture's
 * record pattern (scripts/test/https_fixture.py _download): the chunked
 * route writes each 4096-byte block as three TLS records (size line, data,
 * CRLF), the Content-Length route as one record. The peer models a fast
 * server behind a 64 KiB receive window (lwIP TCP_WND) with a reader that is
 * the bottleneck, as on the slow guest. One ciuki_net_poll call is one
 * browser UI turn (fetch_fdset -> poll_fetch, gui.c).
 * argv: CA certificate DER, leaf certificate DER, leaf key DER.
 * SPDX-License-Identifier: MIT */
#include "sdk/netsurf/port/net.c"
#include <assert.h>

#define PEER_FD 77
#define WINDOW 65535u
#define BLOCK 4096u
static br_ssl_server_context server;
static unsigned char server_io[BR_SSL_BUFSIZE_BIDI];
static br_x509_certificate chain[1];
static br_skey_decoder_context key;
static unsigned char wire[WINDOW];static size_t wire_bytes;  /* server -> client */
static char request_text[4096];static size_t request_bytes;
static bool chunked,responding;
static size_t total,produced,stage; /* stage: 0 headers, then per block 0..2 */
static size_t recv_calls,delivered,turn_bytes,max_turn_bytes;
static uint32_t digest=2166136261u,expected=2166136261u;
bool ciuki_host_clock_rtc(void) { return true; }
static unsigned char body_byte(size_t at) { return (unsigned char)("Ciuki download fixture. "[at%24]); }
static void hash(uint32_t *h,const unsigned char *p,size_t n) { for(size_t i=0;i<n;i++){*h^=p[i];*h*=16777619u;} }
/* One TLS record per call: the plaintext of exactly one fixture write. */
static void next_record(void)
{
    size_t room;unsigned char *out=br_ssl_engine_sendapp_buf(&server.eng,&room);
    char text[128];size_t n=0;const unsigned char *data=(const unsigned char *)text;
    if(!stage && !produced) {
        n=(size_t)snprintf(text,sizeof(text),chunked?"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n":
            "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n",total);
        stage=1;
    } else if(produced==total) {
        n=(size_t)snprintf(text,sizeof(text),"0\r\n\r\n");responding=false;
    } else {
        size_t block=total-produced<BLOCK?total-produced:BLOCK;
        static unsigned char payload[BLOCK];
        if(!chunked || stage==2) {
            for(size_t i=0;i<block;i++)payload[i]=body_byte(produced+i);
            data=payload;n=block;hash(&expected,payload,block);
            if(!chunked){produced+=block;responding=produced<total;}
            else stage=3;
        } else if(stage==1) { n=(size_t)snprintf(text,sizeof(text),"%zx\r\n",block);stage=2; }
        else { n=2;memcpy(text,"\r\n",2);produced+=block;stage=1; }
    }
    assert(out && room>=n);memcpy(out,data,n);
    br_ssl_engine_sendapp_ack(&server.eng,n);br_ssl_engine_flush(&server.eng,0);
}
static void serve(void)
{
    for(;;) {
        unsigned state=br_ssl_engine_current_state(&server.eng);size_t n;
        assert(!(state&BR_SSL_CLOSED));
        if(state&BR_SSL_SENDREC) {
            unsigned char *p=br_ssl_engine_sendrec_buf(&server.eng,&n);
            if(n>WINDOW-wire_bytes)n=WINDOW-wire_bytes;
            if(!n)return;
            memcpy(wire+wire_bytes,p,n);wire_bytes+=n;br_ssl_engine_sendrec_ack(&server.eng,n);continue;
        }
        if(state&BR_SSL_RECVAPP) {
            unsigned char *p=br_ssl_engine_recvapp_buf(&server.eng,&n);
            assert(n<sizeof(request_text)-request_bytes);memcpy(request_text+request_bytes,p,n);request_bytes+=n;
            br_ssl_engine_recvapp_ack(&server.eng,n);request_text[request_bytes]=0;
            if(strstr(request_text,"\r\n\r\n")){assert(!strncmp(request_text,"GET /dl/",8));responding=true;}
            continue;
        }
        if((state&BR_SSL_SENDAPP) && responding){next_record();continue;}
        return;
    }
}
ssize_t __wrap_send(int fd,const void *s,size_t n,int flags)
{
    assert(fd==PEER_FD && flags==MSG_NOSIGNAL);
    const unsigned char *p=s;size_t left=n;
    while(left) {
        size_t room;unsigned char *in=br_ssl_engine_recvrec_buf(&server.eng,&room);
        assert(in && room);if(room>left)room=left;
        memcpy(in,p,room);br_ssl_engine_recvrec_ack(&server.eng,room);p+=room;left-=room;serve();
    }
    serve();return (ssize_t)n;
}
ssize_t __wrap_recv(int fd,void *s,size_t n,int flags)
{
    assert(fd==PEER_FD);
    if(flags){assert(flags==(MSG_PEEK|MSG_DONTWAIT));errno=EAGAIN;return -1;}
    recv_calls++;serve();
    if(!wire_bytes){errno=EAGAIN;return -1;}
    if(n>wire_bytes)n=wire_bytes;
    memcpy(s,wire,n);memmove(wire,wire+n,wire_bytes-n);wire_bytes-=n;return (ssize_t)n;
}
int __real_close(int);
int __wrap_close(int fd) { return fd==PEER_FD?0:__real_close(fd); }
static bool callback(void *ctx,enum ciuki_http_event event,const void *data,size_t bytes)
{
    (void)ctx;
    if(event==CIUKI_HTTP_DATA){hash(&digest,data,bytes);delivered+=bytes;turn_bytes+=bytes;}
    return true;
}
static unsigned char *load(const char *path,size_t *bytes)
{
    FILE *f=fopen(path,"rb");assert(f);static unsigned char buffers[3][8192];static unsigned used;
    assert(used<3);unsigned char *p=buffers[used++];*bytes=fread(p,1,sizeof(buffers[0]),f);assert(feof(f));fclose(f);return p;
}
static br_x509_trust_anchor anchor;
static unsigned char anchor_dn[1024];static size_t anchor_dn_bytes;
static void collect_dn(void *ctx,const void *data,size_t n)
{ (void)ctx;assert(anchor_dn_bytes+n<=sizeof(anchor_dn));memcpy(anchor_dn+anchor_dn_bytes,data,n);anchor_dn_bytes+=n; }
static void trust(const char *ca)
{
    size_t bytes;unsigned char *der=load(ca,&bytes);
    static br_x509_decoder_context decoder;br_x509_decoder_init(&decoder,collect_dn,NULL);
    br_x509_decoder_push(&decoder,der,bytes);br_x509_pkey *pkey=br_x509_decoder_get_pkey(&decoder);
    assert(pkey && pkey->key_type==BR_KEYTYPE_EC && br_x509_decoder_isCA(&decoder));
    static unsigned char q[133];assert(pkey->key.ec.qlen<=sizeof(q));memcpy(q,pkey->key.ec.q,pkey->key.ec.qlen);
    anchor=(br_x509_trust_anchor){{anchor_dn,anchor_dn_bytes},BR_X509_TA_CA,{BR_KEYTYPE_EC,{.ec={pkey->key.ec.curve,q,pkey->key.ec.qlen}}}};
}
struct result { size_t turns,recv_calls,max_turn_bytes;double cpu_ms; };
static struct result download(bool use_chunked,size_t bytes)
{
    chunked=use_chunked;total=bytes;produced=stage=0;responding=false;wire_bytes=request_bytes=0;
    recv_calls=delivered=max_turn_bytes=0;digest=expected=2166136261u;
    br_ssl_server_init_full_ec(&server,chain,1,BR_KEYTYPE_EC,br_skey_decoder_get_ec(&key));
    br_ssl_engine_set_versions(&server.eng,BR_TLS12,BR_TLS12);
    unsigned char seed[32];assert(!getentropy(seed,sizeof(seed)));br_ssl_engine_inject_entropy(&server.eng,seed,sizeof(seed));
    br_ssl_engine_set_buffer(&server.eng,server_io,sizeof(server_io),1);assert(br_ssl_server_reset(&server));
    struct ciuki_net net={0};
    for(unsigned i=0;i<CIUKI_NET_SLOTS;i++)net.connections[i].fd=-1;
    struct ciuki_request request={.host="fixture.example",.target=use_chunked?"/dl/chunked":"/dl/large",.port=443,.tls=true};
    struct ciuki_job *j=ciuki_net_job(&request,callback,NULL);assert(j && admit(j));
    j->http->body_limit=CIUKI_HTTP_DOWNLOAD;j->started=true;j->started_ms=now_ms();j->owner=&net;
    j->connection=&net.connections[0];
    enum ciuki_tls_error error;struct ciuki_tls *tls=ciuki_tls_create("fixture.example",&anchor,1,&error);
    assert(tls && error==CIUKI_TLS_OK);
    net.connections[0]=(struct ciuki_connection){.fd=PEER_FD,.state=TRANSFER,.job=j,.port=443,.origin_port=443,
        .host="fixture.example",.secure=true,.tls=tls};
    struct result r={0};struct timespec a,b;clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&a);
    while(!j->finished) {
        turn_bytes=0;ciuki_net_poll(&net);r.turns++;
        if(turn_bytes>max_turn_bytes)max_turn_bytes=turn_bytes;
        assert(!j->error && !j->cancelled && r.turns<4*bytes);
    }
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&b);
    assert(j->http->done && delivered==bytes && digest==expected);
    r.recv_calls=recv_calls;r.max_turn_bytes=max_turn_bytes;
    r.cpu_ms=(double)(b.tv_sec-a.tv_sec)*1000+(double)(b.tv_nsec-a.tv_nsec)/1e6;
    ciuki_net_job_free(j);close_connection(&net,&net.connections[0]);
    return r;
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);assert(argc==4);
    trust(argv[1]);
    size_t bytes;chain[0].data=load(argv[2],&chain[0].data_len);
    unsigned char *der=load(argv[3],&bytes);br_skey_decoder_init(&key);br_skey_decoder_push(&key,der,bytes);
    assert(!br_skey_decoder_last_error(&key) && br_skey_decoder_key_type(&key)==BR_KEYTYPE_EC);
    const size_t size=4u*1024*1024;const double mib=(double)size/(1024*1024);
    struct result length=download(false,size),chunks=download(true,size);
    printf("content-length records=1/4KiB turns=%zu turns_per_MiB=%.1f recv_per_MiB=%.1f max_turn_bytes=%zu cpu_ms_per_MiB=%.1f\n",
        length.turns,length.turns/mib,length.recv_calls/mib,length.max_turn_bytes,length.cpu_ms/mib);
    printf("chunked records=3/4KiB turns=%zu turns_per_MiB=%.1f recv_per_MiB=%.1f max_turn_bytes=%zu cpu_ms_per_MiB=%.1f\n",
        chunks.turns,chunks.turns/mib,chunks.recv_calls/mib,chunks.max_turn_bytes,chunks.cpu_ms/mib);
    /* A UI turn reads up to one 16 KiB wire slice whatever the record size:
     * the chunked framing (3 records per 4 KiB) needs at most 25 % more
     * turns than one record per 4 KiB, and both stay near 64 turns/MiB.
     * The old one-record-per-turn transport needed 768 (chunked) and 256. */
    assert(chunks.turns*4<=length.turns*5);
    assert(length.turns/mib<=96 && chunks.turns/mib<=96);
    /* Records are read straight into BearSSL's record window, two recv calls
     * per record (header, body) plus the EAGAIN probe of each turn: no
     * ciphertext is held outside the socket, whose POLLIN must wake the UI
     * loop (img41: a read-ahead drained it and downloads fell to ~74 KB/s). */
    assert(length.recv_calls/mib<=2*256+length.turns/mib+8 && chunks.recv_calls/mib<=2*768+chunks.turns/mib+8);
    /* Each turn still hands at most two 16 KiB slices of body to NetSurf. */
    assert(length.max_turn_bytes<=2*CIUKI_HTTP_SLICE && chunks.max_turn_bytes<=2*CIUKI_HTTP_SLICE);
    puts("PASS fx-chunked: HTTPS turns per MiB independent of the server's TLS record pattern");
    return 0;
}
