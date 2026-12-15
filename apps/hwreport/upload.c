/* SPDX-License-Identifier: MIT */
#include "upload.h"
#include "l10n.h"
#include "../../sdk/netsurf/port/http.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define EARLY_REPLY (-100)
#define STREAM_READ 16384u
#define STREAM_BUFFER (STREAM_READ + 64u)

int hr_upload_check(const struct hr_upload_wait *w, uint64_t now)
{
    if (w->tick) w->tick(w->ctx);
    if (w->cancel && *w->cancel) return -HR_UPLOAD_CANCELED;
    return now >= w->end_ms ? -HR_UPLOAD_TIMEOUT : 0;
}
/* UTF-8 scalar count; reject overlong forms, surrogates and control bytes
 * except line breaks/tab in the optional description. */
static int text_valid(const char *s, unsigned limit, int multiline)
{
    unsigned count=0;
    if (!s) return 0;
    const unsigned char *p=(const unsigned char *)s;
    while (*p) {
        unsigned c=*p++, n=0, min=0;
        if (c>=0xc2 && c<=0xdf) { c&=31; n=1; min=128; }
        else if (c>=0xe0 && c<=0xef) { c&=15; n=2; min=2048; }
        else if (c>=0xf0 && c<=0xf4) { c&=7; n=3; min=65536; }
        else if (c>=128) return 0;
        for (unsigned i=0;i<n;i++) { if ((*p&0xc0)!=0x80) return 0; c=(c<<6)|(*p++&63); }
        if (c<min || c>0x10ffff || (c>=0xd800 && c<=0xdfff) ||
            (c<32 && !(multiline && (c==9 || c==10 || c==13))) || c==127 || ++count>limit) return 0;
    }
    return 1;
}
static int send_all(const struct hr_upload_io *io, const struct hr_upload_wait *w, const void *buf, size_t n)
{
    const unsigned char *p=buf;
    while (n) {
        int e=hr_upload_check(w,io->now_ms(io->ctx)); if (e) return e;
        long k=io->send(io->ctx,p,n,w);
        if (k<0) return (int)k;
        if (!k) return EARLY_REPLY;
        if ((size_t)k>n) return -HR_UPLOAD_CONNECTION;
        p+=k; n-=(size_t)k;
    }
    return 0;
}
/* Check across read boundaries too. The ZIP is streamed, never copied into
 * a second archive-sized allocation. */
static int boundary(const struct hr_upload_request *r, const struct hr_upload_io *io, char out[64], unsigned char *buf)
{
    for (unsigned candidate=0;candidate<32;candidate++) {
        snprintf(out,64,"CiukiOSLogBoundary%032u",candidate);
        if (strstr(r->description,out) || strstr(r->version,out)) continue;
        size_t at=0, carry=0, len=strlen(out); int found=0;
        while (at<r->source.bytes) {
            int e=hr_upload_check(&r->wait,io->now_ms(io->ctx)); if (e) return e;
            size_t want=r->source.bytes-at; if (want>STREAM_READ) want=STREAM_READ;
            long n=r->source.read(r->source.ctx,at,buf+carry,want);
            if (n<=0 || (size_t)n>want) return -HR_UPLOAD_FILE;
            size_t total=carry+(size_t)n;
            for (size_t i=0;i+len<=total;i++) if (!memcmp(buf+i,out,len)) { found=1; break; }
            if (found) break;
            carry=total<len-1 ? total : len-1; memmove(buf,buf+total-carry,carry); at+=(size_t)n;
        }
        if (!found) return 0;
    }
    return -HR_UPLOAD_INPUT;
}
struct response { char text[65]; size_t used; };
static bool reply(void *ctx, enum ciuki_http_event event, const void *data, size_t n)
{
    struct response *r=ctx;
    if (event!=CIUKI_HTTP_DATA) return true;
    if (n>sizeof(r->text)-1-r->used || memchr(data,0,n)) return false;
    memcpy(r->text+r->used,data,n); r->used+=n; r->text[r->used]=0; return true;
}
static enum hr_upload_status verdict(unsigned status, struct response *r, char code[9])
{
    /* Exactly one ASCII line, optional LF or CRLF terminator. */
    size_t n=r->used;
    if (n && r->text[n-1]=='\n') { r->text[--n]=0; if (n && r->text[n-1]=='\r') r->text[--n]=0; }
    if (status==200 && n==11 && !memcmp(r->text,"OK ",3)) {
        for (unsigned i=3;i<11;i++) if (!((r->text[i]>='0' && r->text[i]<='9') || (r->text[i]>='A' && r->text[i]<='F'))) return HR_UPLOAD_PROTOCOL;
        memcpy(code,r->text+3,8); code[8]=0; return HR_UPLOAD_OK;
    }
    static const struct { unsigned http; const char *reason; enum hr_upload_status result; } errors[]={
        {400,"no_file",HR_UPLOAD_NO_FILE}, {400,"not_zip",HR_UPLOAD_NOT_ZIP},
        {400,"not_ciukilog",HR_UPLOAD_NOT_CIUKILOG}, {400,"bad_email",HR_UPLOAD_BAD_EMAIL},
        {413,"too_big",HR_UPLOAD_TOO_BIG}, {429,"rate_limit",HR_UPLOAD_RATE_LIMIT}, {500,"server",HR_UPLOAD_SERVER}
    };
    if (n>4 && !memcmp(r->text,"ERR ",4)) for (unsigned i=0;i<sizeof(errors)/sizeof(errors[0]);i++)
        if (status==errors[i].http && !strcmp(r->text+4,errors[i].reason)) return errors[i].result;
    return status>=400 ? HR_UPLOAD_REFUSED : HR_UPLOAD_PROTOCOL;
}
static int attempt(const struct hr_upload_request *r, const struct hr_upload_io *io,
                   const char *prefix, size_t prefix_n, const char *tail, const char *headers,
                   struct hr_upload_result *out, unsigned char *data)
{
    int e=io->open(io->ctx,&r->wait);
    if (e) return e;
    e=send_all(io,&r->wait,headers,strlen(headers));
    if (!e) e=send_all(io,&r->wait,prefix,prefix_n);
    size_t at=0;
    while (!e && at<r->source.bytes) {
        e=hr_upload_check(&r->wait,io->now_ms(io->ctx)); if (e) break;
        size_t want=r->source.bytes-at; if (want>STREAM_READ) want=STREAM_READ;
        long n=r->source.read(r->source.ctx,at,data,want);
        if (n<=0 || (size_t)n>want) { e=-HR_UPLOAD_FILE; break; }
        e=send_all(io,&r->wait,data,(size_t)n); at+=(size_t)n;
    }
    if (!e) e=send_all(io,&r->wait,tail,strlen(tail));
    if (e==EARLY_REPLY) e=0;
    struct ciuki_http *http=calloc(1,sizeof(*http)); struct response response={0};
    if (!http) e=-HR_UPLOAD_FILE;
    if (http) {
        ciuki_http_init(http,false,reply,&response); http->body_limit=64;
        while (!e && !http->done) {
            e=hr_upload_check(&r->wait,io->now_ms(io->ctx)); if (e) break;
            if (ciuki_http_pending(http)) { if (!ciuki_http_drain(http)) e=-HR_UPLOAD_PROTOCOL; continue; }
            long n=io->recv(io->ctx,data,STREAM_READ,&r->wait);
            if (n<0) e=(int)n;
            else if ((size_t)n>STREAM_READ) e=-HR_UPLOAD_PROTOCOL;
            else if (!n) { if (!ciuki_http_eof(http)) e=-HR_UPLOAD_CONNECTION; }
            else if (!ciuki_http_feed(http,data,(size_t)n)) e=-HR_UPLOAD_PROTOCOL;
        }
        if (!e) out->status=verdict(http->status,&response,out->code);
        /* Never retry 4xx, including a truncated refusal. A broken transport
         * during any other response still gets the mandated single retry. */
        else if (http->status>=400 && http->status<500 &&
                 (e==-HR_UPLOAD_CONNECTION || e==-HR_UPLOAD_TLS)) e=-HR_UPLOAD_PROTOCOL;
        ciuki_http_destroy(http); free(http);
    }
    io->close(io->ctx);
    return e;
}
void hr_upload(const struct hr_upload_request *request, const struct hr_upload_io *io, struct hr_upload_result *out)
{
    *out=(struct hr_upload_result){.status=HR_UPLOAD_SKIPPED};
    if (!request || !request->window_open || !request->checked) return;
    struct hr_upload_request r=*request;
    if (!r.description) r.description="";
    out->status=HR_UPLOAD_INPUT;
    if (!io || !io->now_ms || !io->online || !io->open || !io->send || !io->recv || !io->close || !r.source.read ||
        !text_valid(r.version,100,0) || !text_valid(r.description,4000,1) || !r.lang || (strcmp(r.lang,"it") && strcmp(r.lang,"en"))) return;
    if (!r.source.bytes) { out->status=HR_UPLOAD_NO_FILE; return; }
    if (r.source.bytes>HR_UPLOAD_MAX) { out->status=HR_UPLOAD_TOO_BIG; return; }
    r.wait.end_ms=io->now_ms(io->ctx)+HR_UPLOAD_MS;
    int e=hr_upload_check(&r.wait,io->now_ms(io->ctx));
    if (e) { out->status=(enum hr_upload_status)-e; return; }
    if (!io->online(io->ctx)) { out->status=HR_UPLOAD_OFFLINE; return; }
    /* One bounded buffer for the scan (including boundary carry), transfer
     * and response, reused across retries without consuming the task stack. */
    unsigned char *data=malloc(STREAM_BUFFER);
    if (!data) { out->status=HR_UPLOAD_UNAVAILABLE; return; }
    char *prefix=NULL;
    char b[64]; e=boundary(&r,io,b,data); if (e) { out->status=(enum hr_upload_status)-e; goto done; }
    prefix=malloc(18000); if (!prefix) { out->status=HR_UPLOAD_FILE; goto done; }
    int n=snprintf(prefix,18000,
        "--%s\r\nContent-Disposition: form-data; name=\"client\"\r\n\r\nciukios\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"version\"\r\nContent-Type: text/plain; charset=UTF-8\r\n\r\n%s\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"lang\"\r\n\r\n%s\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"description\"\r\nContent-Type: text/plain; charset=UTF-8\r\n\r\n%s\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"log\"; filename=\"CIUKILOG.ZIP\"\r\nContent-Type: application/zip\r\n\r\n",
        b,b,r.version,b,r.lang,b,r.description,b);
    char tail[80], headers[512]; snprintf(tail,sizeof(tail),"\r\n--%s--\r\n",b);
    if (n<0 || n>=18000) goto done;
    size_t bytes=(size_t)n+r.source.bytes+strlen(tail);
    snprintf(headers,sizeof(headers),"POST /report/upload.php?client=ciukios&lang=%s HTTP/1.1\r\nHost: ciukios.com\r\n" /* l10n-ignore: HTTP wire protocol */
        "Content-Type: multipart/form-data; boundary=%s\r\nContent-Length: %zu\r\nAccept: text/plain\r\nConnection: close\r\n\r\n",r.lang,b,bytes); /* l10n-ignore: HTTP wire protocol */
    for (unsigned i=0;i<2;i++) {
        e=hr_upload_check(&r.wait,io->now_ms(io->ctx)); if (e) break;
        out->attempts++;
        e=attempt(&r,io,prefix,(size_t)n,tail,headers,out,data);
        /* open() must also clean up a failed partial connection. */
        if (e!=-HR_UPLOAD_CONNECTION && e!=-HR_UPLOAD_TLS) break;
    }
    if (e) out->status=(enum hr_upload_status)-e;
done:
    free(prefix);
    free(data);
}
const char *hr_upload_message(enum hr_upload_status s)
{
    switch (s) {
    case HR_UPLOAD_OK: return _("Sent to ciukios.com. Report code:");
    case HR_UPLOAD_SKIPPED: return _("Upload disabled. The ZIP is saved.");
    case HR_UPLOAD_OFFLINE: return _("Offline: no Internet route. The ZIP is saved.");
    case HR_UPLOAD_TIMEOUT: return _("Upload timed out. The ZIP is saved.");
    case HR_UPLOAD_TLS: return _("TLS or certificate verification failed. Check the system clock. The ZIP is saved.");
    case HR_UPLOAD_CONNECTION: return _("Connection failed. The ZIP is saved.");
    case HR_UPLOAD_CANCELED: return _("Upload canceled. The ZIP is saved.");
    case HR_UPLOAD_FILE: return _("The saved ZIP could not be read for upload.");
    case HR_UPLOAD_TOO_BIG: return _("The upload exceeds the 32 MiB limit. The ZIP is saved.");
    case HR_UPLOAD_NO_FILE: return _("The server received no file. The ZIP is saved.");
    case HR_UPLOAD_NOT_ZIP: return _("The server refused the ZIP format. The ZIP is saved.");
    case HR_UPLOAD_NOT_CIUKILOG: return _("The server could not find MANIFEST.TXT. The ZIP is saved.");
    case HR_UPLOAD_BAD_EMAIL: return _("The server refused the contact field. The ZIP is saved.");
    case HR_UPLOAD_RATE_LIMIT: return _("Server upload limit reached. Try the report page later. The ZIP is saved.");
    case HR_UPLOAD_SERVER: return _("The report server failed. The ZIP is saved.");
    case HR_UPLOAD_REFUSED: return _("The server refused the upload. The ZIP is saved.");
    case HR_UPLOAD_INPUT: return _("Invalid upload description or build version. The ZIP is saved.");
    case HR_UPLOAD_UNAVAILABLE: return _("Unable to start the upload. The ZIP is saved.");
    default: return _("Invalid reply from the report server. The ZIP is saved.");
    }
}
