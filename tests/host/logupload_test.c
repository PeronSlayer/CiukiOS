/* SPDX-License-Identifier: MIT
 * Authenticated-transport double plus the endpoint's real HTTP wire grammar.
 * No production URL, certificate or trust override is introduced. */
#include "../../apps/hwreport/upload.h"
#include <assert.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
/* Account for uploader allocations on every case, including injected OOM.
 * Leave the real allocator under ASan/LSan; no sanitizer policy is changed. */
static unsigned tracking, allocations, live_allocations, fail_allocation, stream_allocations;
void *__real_malloc(size_t);
void *__real_calloc(size_t,size_t);
void __real_free(void *);
void *__wrap_malloc(size_t n)
{
    if (tracking && ++allocations==fail_allocation) return NULL;
    void *p=__real_malloc(n);
    if (tracking && p) { live_allocations++; if (n==16448) stream_allocations++; }
    return p;
}
void *__wrap_calloc(size_t n,size_t size)
{
    if (tracking && ++allocations==fail_allocation) return NULL;
    void *p=__real_calloc(n,size);
    if (tracking && p) live_allocations++;
    return p;
}
void __wrap_free(void *p)
{
    if (tracking && p) { assert(live_allocations); live_allocations--; }
    __real_free(p);
}
static const unsigned char zip[]={
    0x50,0x4b,0x03,0x04,0x14,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x21,0x00,0x13,0x2e,
    0x9f,0x82,0x13,0x00,0x00,0x00,0x13,0x00,0x00,0x00,0x0c,0x00,0x00,0x00,0x4d,0x41,
    0x4e,0x49,0x46,0x45,0x53,0x54,0x2e,0x54,0x58,0x54,0x73,0x63,0x72,0x75,0x62,0x62,
    0x65,0x64,0x20,0x6c,0x6f,0x67,0x20,0x62,0x79,0x74,0x65,0x73,0x0a,0x50,0x4b,0x01,
    0x02,0x14,0x03,0x14,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x21,0x00,0x13,0x2e,0x9f,
    0x82,0x13,0x00,0x00,0x00,0x13,0x00,0x00,0x00,0x0c,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x80,0x01,0x00,0x00,0x00,0x00,0x4d,0x41,0x4e,0x49,0x46,
    0x45,0x53,0x54,0x2e,0x54,0x58,0x54,0x50,0x4b,0x05,0x06,0x00,0x00,0x00,0x00,0x01,
    0x00,0x01,0x00,0x3a,0x00,0x00,0x00,0x3d,0x00,0x00,0x00,0x00,0x00,
};
struct fake {
    char sent[24000], response[5000]; size_t used, received;
    unsigned opens, closes, reads, online_calls, ticks;
    int online, fail, first_fail, early, fd, port;
    unsigned cut_bytes;
    int cut_first, receive_fail;
    const unsigned char *source;
    size_t source_bytes, read_limit, largest_read;
    int read_failure;
    uint64_t now, advance;
    volatile int cancel;
};
static uint64_t now(void *ctx) { struct fake *f=ctx; f->now+=f->advance; return f->now; }
static void tick(void *ctx) { ((struct fake *)ctx)->ticks++; }
static int online(void *ctx) { struct fake *f=ctx; f->online_calls++; return f->online; }
static int open_peer(void *ctx,const struct hr_upload_wait *w)
{
    struct fake *f=ctx; assert(w->end_ms); f->opens++;
    f->received=0;
    if (f->fail && (!f->first_fail || f->opens==1)) return -f->fail;
    if (f->port) {
        f->fd=socket(AF_INET,SOCK_STREAM,0); assert(f->fd>=0);
        struct sockaddr_in p={.sin_family=AF_INET,.sin_port=htons((unsigned short)f->port),.sin_addr={.s_addr=htonl(0x7f000001)}};
        assert(!connect(f->fd,(void *)&p,sizeof(p)));
    }
    return 0;
}
static long send_peer(void *ctx,const void *p,size_t n,const struct hr_upload_wait *w)
{
    struct fake *f=ctx; (void)w;
    if (f->early) return 0;
    if (n>37) n=37; /* partial socket writes */
    if (f->port) return send(f->fd,p,n,0);
    assert(n<sizeof(f->sent)-f->used); memcpy(f->sent+f->used,p,n); f->used+=n; return (long)n;
}
static long recv_peer(void *ctx,void *p,size_t n,const struct hr_upload_wait *w)
{
    struct fake *f=ctx; (void)w;
    if (f->port) return recv(f->fd,p,n,0);
    if (n>3) n=3; /* headers, chunk lengths, code split at arbitrary bytes */
    size_t total=strlen(f->response);
    if (!f->cut_first || f->opens==1) total-=f->cut_bytes;
    size_t left=total-f->received;
    if (!left && (!f->cut_first || f->opens==1)) return -f->receive_fail;
    if(n>left)n=left;
    memcpy(p,f->response+f->received,n); f->received+=n; return (long)n;
}
static void close_peer(void *ctx) { struct fake *f=ctx; f->closes++; if(f->port)close(f->fd); }
static long read_zip(void *ctx,size_t offset,void *p,size_t n)
{
    struct fake *f=ctx; f->reads++;
    assert(n<=16384);
    if(n>f->largest_read)f->largest_read=n;
    if(f->read_failure && (f->read_failure==1 || f->opens))return -1;
    if(offset>=f->source_bytes)return 0;
    if(n>f->source_bytes-offset)n=f->source_bytes-offset;
    if(n>f->read_limit)n=f->read_limit;
    memcpy(p,f->source+offset,n); return (long)n;
}
static struct hr_upload_request request(struct fake *f)
{
    return (struct hr_upload_request){.window_open=1,.checked=1,.version="CiukiOS 1.0 Beta build-test",
        .lang="it",.description="A problem: perch\xc3\xa9?\r\nNext line.",.source={f,f->source_bytes,read_zip},
        .wait={.cancel=&f->cancel,.tick=tick,.ctx=f}};
}
static struct hr_upload_result run(struct fake *f,struct hr_upload_request *r)
{
    const struct hr_upload_io io={f,now,online,open_peer,send_peer,recv_peer,close_peer};
    allocations=live_allocations=stream_allocations=0;tracking=1;
    struct hr_upload_result out; hr_upload(r,&io,&out);
    tracking=0;
    assert(!live_allocations && stream_allocations<=1);
    return out;
}
static void response(struct fake *f,unsigned status,const char *body)
{
    memset(f,0,sizeof(*f)); f->online=1;
    f->source=zip;f->source_bytes=sizeof(zip);f->read_limit=7;
    snprintf(f->response,sizeof(f->response),"HTTP/1.1 %u Reply\r\nContent-Type: text/plain\r\nContent-Length: %zu\r\n\r\n%s",status,strlen(body),body);
}
static void wire(struct fake *f)
{
    /* A binary ZIP lives in sent, so use bounded byte searches after the
     * metadata and compare the payload and closing delimiter separately. */
    char *start=strstr(f->sent,"\r\n\r\n"); assert(start);
    const char *request_line="POST /report/upload.php?client=ciukios&lang=it HTTP/1.1\r\nHost: ciukios.com\r\n";
    assert(!strncmp(f->sent,request_line,strlen(request_line)));
    size_t length=0; assert(sscanf(strstr(f->sent,"Content-Length:"),"Content-Length: %zu",&length)==1);
    assert(f->used==(size_t)(start+4-f->sent)+length);
    assert(strstr(f->sent,"name=\"client\"\r\n\r\nciukios\r\n"));
    assert(strstr(f->sent,"name=\"version\"")); assert(strstr(f->sent,"CiukiOS 1.0 Beta build-test"));
    assert(strstr(f->sent,"name=\"lang\"\r\n\r\nit\r\n"));
    assert(strstr(f->sent,"name=\"description\"")); assert(strstr(f->sent,"perch\xc3\xa9?"));
    assert(!strstr(f->sent,"website"));
    char *payload=strstr(start+4,"name=\"log\"; filename=\"CIUKILOG.ZIP\"\r\nContent-Type: application/zip\r\n\r\n"); assert(payload);
    payload=strstr(payload,"\r\n\r\n")+4; assert(!memcmp(payload,zip,sizeof(zip)));
    assert(!memcmp(payload+sizeof(zip),"\r\n--CiukiOSLogBoundary",22));
}
int main(int argc,char **argv)
{
    struct fake f; struct hr_upload_request r; struct hr_upload_result out;
    if (argc==4 && !strcmp(argv[1],"--http")) {
        response(&f,200,"OK ABCD1234\n"); f.port=atoi(argv[2]); r=request(&f); out=run(&f,&r);
        assert(out.status==(enum hr_upload_status)atoi(argv[3]));
        if(out.status==HR_UPLOAD_OK)assert(!strcmp(out.code,"ABCD1234"));
        assert(out.attempts==1); return 0;
    }
    assert(argc==1);
    for (unsigned fail=1;fail<=3;fail++) {
        response(&f,200,"OK ABCD1234\n");r=request(&f);fail_allocation=fail;out=run(&f,&r);
        assert(out.status==(fail==1 ? HR_UPLOAD_UNAVAILABLE : HR_UPLOAD_FILE));
        assert(allocations==fail && out.attempts==(fail==3 ? 1u : 0u) && f.closes==out.attempts);
        if(fail==1)assert(!f.reads);
    }
    fail_allocation=0;
    for (int fail=1;fail<=2;fail++) {
        response(&f,200,"OK ABCD1234\n");r=request(&f);f.read_failure=fail;out=run(&f,&r);
        assert(out.status==HR_UPLOAD_FILE && out.attempts==(fail==1 ? 0u : 1u) && f.closes==out.attempts);
    }
    /* Candidate zero straddles the 16 KiB scan edge, including a full read
     * plus carry. The transfer must preserve every byte and select candidate one. */
    static unsigned char large[17000];memset(large,'z',sizeof(large));
    const char *collision="CiukiOSLogBoundary00000000000000000000000000000000";
    memcpy(large+16384-20,collision,strlen(collision));
    response(&f,200,"OK ABCD1234\n");f.source=large;f.source_bytes=sizeof(large);f.read_limit=16384;
    r=request(&f);out=run(&f,&r);
    assert(out.status==HR_UPLOAD_OK && stream_allocations==1 && f.largest_read==16384);
    assert(strstr(f.sent,"boundary=CiukiOSLogBoundary00000000000000000000000000000001"));
    const char *payload=strstr(f.sent,"Content-Type: application/zip\r\n\r\n");assert(payload);
    payload+=strlen("Content-Type: application/zip\r\n\r\n");assert(!memcmp(payload,large,sizeof(large)));
    response(&f,200,"OK ABCD1234\n"); r=request(&f); out=run(&f,&r);
    assert(out.status==HR_UPLOAD_OK && !strcmp(out.code,"ABCD1234") && out.attempts==1 && f.closes==1); wire(&f);
    const struct { unsigned status; const char *text; enum hr_upload_status expected; } cases[]={
        {400,"ERR no_file",HR_UPLOAD_NO_FILE},{400,"ERR not_zip\r\n",HR_UPLOAD_NOT_ZIP},
        {400,"ERR not_ciukilog\n",HR_UPLOAD_NOT_CIUKILOG},{400,"ERR bad_email",HR_UPLOAD_BAD_EMAIL},
        {413,"ERR too_big",HR_UPLOAD_TOO_BIG},{429,"ERR rate_limit",HR_UPLOAD_RATE_LIMIT},
        {500,"ERR server",HR_UPLOAD_SERVER},{403,"ERR unknown",HR_UPLOAD_REFUSED},
        {200,"OK abcd1234",HR_UPLOAD_PROTOCOL},{200,"OK ABCD1234\n\n",HR_UPLOAD_PROTOCOL},
        {200,"OK ABCD12345",HR_UPLOAD_PROTOCOL},{200,"ERR server",HR_UPLOAD_PROTOCOL},
        {301,"OK ABCD1234",HR_UPLOAD_PROTOCOL},{200,"OK ABCD1234\r",HR_UPLOAD_PROTOCOL},
    };
    for (unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        response(&f,cases[i].status,cases[i].text); r=request(&f); out=run(&f,&r);
        assert(out.status==cases[i].expected && out.attempts==1 && !out.code[0]);
    }
    response(&f,200,""); strcpy(f.response,"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nOK A\r\n8\r\nBCD1234\n\r\n0\r\n\r\n");
    r=request(&f); out=run(&f,&r); assert(out.status==HR_UPLOAD_OK);
    response(&f,200,""); strcpy(f.response,"HTTP/1.0 200 OK\r\n\r\nOK ABCD1234\n");
    r=request(&f); out=run(&f,&r); assert(out.status==HR_UPLOAD_OK);
    response(&f,413,"ERR too_big\n"); f.early=1; r=request(&f); out=run(&f,&r);
    assert(out.status==HR_UPLOAD_TOO_BIG && out.attempts==1 && !f.used);
    for(int i=0;i<2;i++) {
        response(&f,200,"OK ABCD1234"); r=request(&f); if(i)r.window_open=0;else r.checked=0;
        out=run(&f,&r); assert(out.status==HR_UPLOAD_SKIPPED && !out.attempts && !f.online_calls && !f.reads);
    }
    response(&f,200,""); f.online=0; r=request(&f); out=run(&f,&r);
    assert(out.status==HR_UPLOAD_OFFLINE && !out.attempts && !f.reads);
    response(&f,200,""); f.fail=HR_UPLOAD_TLS; r=request(&f); out=run(&f,&r);
    assert(out.status==HR_UPLOAD_TLS && out.attempts==2 && !f.used);
    response(&f,200,"OK ABCD1234"); f.fail=HR_UPLOAD_CONNECTION; f.first_fail=1;
    r=request(&f); out=run(&f,&r); assert(out.status==HR_UPLOAD_OK && out.attempts==2);
    response(&f,200,""); f.fail=HR_UPLOAD_CONNECTION; r=request(&f); out=run(&f,&r);
    assert(out.status==HR_UPLOAD_CONNECTION && out.attempts==2);
    response(&f,200,""); f.fail=HR_UPLOAD_TIMEOUT; r=request(&f); out=run(&f,&r);
    assert(out.status==HR_UPLOAD_TIMEOUT && out.attempts==1);
    response(&f,200,"OK ABCD1234"); f.advance=10000; r=request(&f); out=run(&f,&r);
    assert(out.status==HR_UPLOAD_TIMEOUT && out.attempts<=1 && f.now<=160000 && f.ticks);
    response(&f,200,""); f.cancel=1; r=request(&f); out=run(&f,&r);
    assert(out.status==HR_UPLOAD_CANCELED && !out.attempts);
    response(&f,200,""); r=request(&f); r.source.bytes=HR_UPLOAD_MAX+1; out=run(&f,&r);
    assert(out.status==HR_UPLOAD_TOO_BIG && !out.attempts && !f.reads);
    response(&f,200,""); r=request(&f); r.description="bad\xc0\xaf"; out=run(&f,&r); assert(out.status==HR_UPLOAD_INPUT && !out.attempts);
    char description[4002]; memset(description,'a',4001); description[4001]=0;
    response(&f,200,""); r=request(&f); r.description=description; out=run(&f,&r); assert(out.status==HR_UPLOAD_INPUT);
    response(&f,200,"OK ABCD1234"); r=request(&f); r.description="CiukiOSLogBoundary00000000000000000000000000000000";
    out=run(&f,&r); assert(out.status==HR_UPLOAD_OK && strstr(f.sent,"boundary=CiukiOSLogBoundary00000000000000000000000000000001"));
    response(&f,200,"OK ABCD1234"); r=request(&f); description[4000]=0;r.description=description;
    out=run(&f,&r);assert(out.status==HR_UPLOAD_OK);
    response(&f,200,"");r=request(&f);char version[102];memset(version,'v',101);version[101]=0;r.version=version;
    out=run(&f,&r);assert(out.status==HR_UPLOAD_INPUT && !out.attempts);
    response(&f,400,"ERR not_zip");strcpy(f.response,"HTTP/1.1 400 Bad\r\nContent-Length: 99\r\n\r\nERR not_zip");
    r=request(&f);out=run(&f,&r);assert(out.status==HR_UPLOAD_PROTOCOL && out.attempts==1);
    /* A parsed final status alone must not mask a broken transport. Test
     * EOF, TCP failure and TLS failure after a partial body, with recovery
     * and permanent failure. Only 4xx forbids the transport retry. */
    const unsigned statuses[]={200,302,400,413,429,500};
    const int failures[]={0,HR_UPLOAD_CONNECTION,HR_UPLOAD_TLS};
    for (unsigned s=0;s<sizeof(statuses)/sizeof(statuses[0]);s++)
        for (unsigned j=0;j<sizeof(failures)/sizeof(failures[0]);j++)
            for (int recover=0;recover<2;recover++) {
                unsigned status=statuses[s];
                response(&f,status,"OK ABCD1234\n");
                f.cut_bytes=5; f.cut_first=recover; f.receive_fail=failures[j];
                r=request(&f);out=run(&f,&r);
                int refusal=status>=400 && status<500;
                assert(out.attempts==(refusal ? 1u : 2u) && f.closes==out.attempts);
                enum hr_upload_status expected=refusal ? HR_UPLOAD_PROTOCOL : recover ?
                    (status==200 ? HR_UPLOAD_OK : status>=400 ? HR_UPLOAD_REFUSED : HR_UPLOAD_PROTOCOL) :
                    failures[j]==HR_UPLOAD_TLS ? HR_UPLOAD_TLS : HR_UPLOAD_CONNECTION;
                assert(out.status==expected);
                assert(!strcmp(out.code,expected==HR_UPLOAD_OK ? "ABCD1234" : ""));
            }
    puts("PASS logupload: exact multipart, all endpoint replies, framing, consent, offline, timeout, TLS/certificate failure, bounded retry, cancellation, limits and UTF-8");
    return 0;
}
