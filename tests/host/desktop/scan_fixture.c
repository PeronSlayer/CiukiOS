/* A protocol peer authored from the eSCL exchange, independent of the client.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/accessories/viewer.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char capabilities[]=
 "<s:ScannerCapabilities xmlns:s=\"http://schemas.hp.com/imaging/escl/2011/05/03\">"
 "<s:Platen><s:PlatenInputCaps><s:MinWidth>1</s:MinWidth><s:MaxWidth>2550</s:MaxWidth>"
 "<s:MaxHeight>3300</s:MaxHeight><s:SettingProfiles><s:SettingProfile>"
 "<s:ColorModes><s:ColorMode>RGB24</s:ColorMode></s:ColorModes>"
 "<s:DocumentFormats><p:DocumentFormat>image/jpeg</p:DocumentFormat></s:DocumentFormats>"
 "<s:SupportedResolutions><s:DiscreteResolutions><s:DiscreteResolution>"
 "<s:XResolution>300</s:XResolution><s:YResolution>300</s:YResolution>"
 "</s:DiscreteResolution></s:DiscreteResolutions></s:SupportedResolutions>"
 "</s:SettingProfile></s:SettingProfiles></s:PlatenInputCaps></s:Platen></s:ScannerCapabilities>";
struct peer {
    char request[8192],headers[1024];size_t request_n,header_n,read_at;
    const void *body;size_t body_n;
    const uint8_t *image;size_t image_n;
    unsigned turn,closed;int active,cleanup,fault,cancel;
    struct viewer_app *app;
};
enum { GOOD, TRUNCATE, NO_LOCATION, CROSS_ORIGIN, CANCEL, BUSY, BAD_LENGTH, BAD_IMAGE, BAD_CAPS, WRITE_FAIL };
static int open_peer(void *ctx,const char *host,unsigned port,int cleanup)
{
    struct peer *p=ctx;assert(!p->active&&!strcmp(host,"scanner.test")&&port==8080);
    p->active=1;p->cleanup=cleanup;p->request_n=p->read_at=0;
    p->turn++;return 0;
}
static ssize_t write_peer(void *ctx,const void *data,size_t n)
{
    struct peer *p=ctx;if(p->fault==WRITE_FAIL)return -EIO;
    if(n>5)n=5;assert(p->request_n+n<sizeof(p->request));memcpy(p->request+p->request_n,data,n);
    p->request_n+=n;p->request[p->request_n]=0;return (ssize_t)n;
}
static ssize_t read_peer(void *ctx,void *data,size_t cap)
{
    struct peer *p=ctx;
    if(!p->read_at) {
        assert(strstr(p->request,"HTTP/1.0\r\nHost: scanner.test:8080\r\n"));
        unsigned status=200;const char *extra="";
        if(strstr(p->request,"GET /eSCL/ScannerCapabilities ")) {
            p->body=p->fault==BAD_CAPS?"<!DOCTYPE bad><s:ScannerCapabilities/>":capabilities;p->body_n=strlen(p->body);
        } else if(strstr(p->request,"POST /eSCL/ScanJobs ")) {
            assert(strstr(p->request,"<pwg:InputSource>Platen</pwg:InputSource>"));
            assert(strstr(p->request,"<scan:XResolution>300</scan:XResolution>"));
            assert(strstr(p->request,"<pwg:DocumentFormat>image/jpeg</pwg:DocumentFormat>"));
            assert(strstr(p->request,"<pwg:Width>2550</pwg:Width>"));
            p->body="";p->body_n=0;status=p->fault==BUSY?503:201;
            extra=p->fault==NO_LOCATION?"":p->fault==CROSS_ORIGIN?"Location: http://evil.test/eSCL/ScanJobs/42\r\n":"Location: http://scanner.test:8080/eSCL/ScanJobs/42\r\n";
        } else if(strstr(p->request,"GET /eSCL/ScanJobs/42/NextDocument ")) {
            p->body=p->fault==BAD_IMAGE?(const uint8_t *)"garbage":p->image;p->body_n=p->fault==BAD_IMAGE?7:p->image_n;
        } else {
            assert(p->cleanup&&strstr(p->request,"DELETE /eSCL/ScanJobs/42 "));
            p->body="";p->body_n=0;status=204;
        }
        int h=snprintf(p->headers,sizeof(p->headers),"HTTP/1.1 %u Test\r\n%sContent-Length: %zu\r\n\r\n",status,extra,p->body_n);
        assert(h>0&&(size_t)h<sizeof(p->headers));p->header_n=(size_t)h;
        if(p->fault==BAD_LENGTH&&strstr(p->request,"NextDocument")) {
            strcpy(p->headers,"HTTP/1.1 200 Test\r\nContent-Length: 9999999999\r\n\r\n");p->header_n=strlen(p->headers);
        }
    }
    size_t at=p->read_at,n=at<p->header_n?p->header_n-at:p->body_n-(at-p->header_n);
    if(p->fault==TRUNCATE&&strstr(p->request,"NextDocument")&&at>=p->header_n+2)return 0;
    if(n>cap)n=cap;if(n>7)n=7;
    memcpy(data,at<p->header_n?(const uint8_t *)p->headers+at:(const uint8_t *)p->body+at-p->header_n,n);
    p->read_at+=n;return (ssize_t)n;
}
static void close_peer(void *ctx)
{ struct peer *p=ctx;assert(p->active);p->active=0;p->closed++; }
static int checkpoint_peer(void *ctx)
{
    struct peer *p=ctx;
    if(p->fault==CANCEL&&strstr(p->request,"NextDocument")&&p->read_at>=p->header_n+2) {
        p->cancel=1;
        if(p->app) {
            viewer_event(p->app->ui,&(struct du_event){.type=DU_EV_KEY,.key=1},p->app);
            assert(p->app->scan_cancel);
            viewer_event(p->app->ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=V_M_RIGHT},p->app);
            assert(!p->app->rotation);
        }
        return -ECANCELED;
    }
    return 0;
}
static struct viewer_app *twain_app;static const uint8_t *twain_image;static size_t twain_size;static int twain_fault;
static int select_twain(void *ctx){(void)ctx;assert(twain_app->scanning);return twain_fault?-EIO:0;}
static int acquire_twain(void *ctx,uint8_t **out,size_t *bytes)
{
    (void)ctx;assert(twain_app->scanning);if(twain_fault==1)return -EIO;
    *out=malloc(twain_size);assert(*out);memcpy(*out,twain_image,twain_size);*bytes=twain_size;
    if(twain_fault==2)assert(!viewer_close(twain_app));return 0;
}
void imaging_source_test(struct viewer_app *a,const uint8_t *png,size_t bytes)
{
    struct peer p={.image=png,.image_n=bytes,.app=a};
    a->scan_io=(struct scan_io){&p,open_peer,read_peer,write_peer,close_peer,checkpoint_peer,NULL};
    assert(viewer_acquire(a)==-ENODEV);
    assert(viewer_select_source(a,"http://scanner.test:8080/eSCL\r\nBad")==-EINVAL&&!p.turn);
    assert(viewer_select_source(a,"http://scanner.test:0/eSCL")==-EINVAL&&!p.turn);
    viewer_event(a->ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=V_M_SOURCE},a);
    assert(du_dialog_id(a->ui)==V_D_SOURCE);du_dialog_close(a->ui);
    assert(!viewer_select_source(a,"http://scanner.test:8080/eSCL"));
    assert(a->scanner.selected&&a->scanner.dpi==300&&!strcmp(a->scanner.input,"Platen"));
    struct scan_source saved=a->scanner;p.fault=BAD_CAPS;
    assert(viewer_select_source(a,"http://scanner.test:8080/eSCL")==-EPROTO&&!memcmp(&saved,&a->scanner,sizeof(saved)));
    memset(a->edited,0,sizeof(a->edited));p.fault=GOOD;
    assert(!viewer_acquire(a)&&a->loaded&&a->edited[0]&&!strcmp(a->path,"Untitled Scan"));
    assert(!a->scanner.cleanup_error&&!p.active&&p.closed==p.turn);
    struct viewer_image expected={0};assert(!viewer_decode(png,bytes,"page.png",&expected));
    assert(a->image.width==expected.width&&a->image.height==expected.height);
    assert(!memcmp(a->image.pixels,expected.pixels,(size_t)expected.width*expected.height*4));
    assert(viewer_acquire(a)==-EBUSY);memset(a->edited,0,sizeof(a->edited));
    for(int fault=TRUNCATE;fault<=WRITE_FAIL;fault++) {
        if(fault==BAD_CAPS)continue;p.fault=fault;
        uint32_t *original=a->image.pixels;unsigned before=p.turn;
        int result=viewer_acquire(a);assert(result<0&&a->image.pixels==original&&!a->scanning);
        assert(!memcmp(a->image.pixels,expected.pixels,(size_t)expected.width*expected.height*4));
        assert(!p.active&&p.closed==p.turn&&p.turn>before);
        if(fault==TRUNCATE||fault==CANCEL||fault==BAD_LENGTH||fault==BAD_IMAGE)assert(strstr(p.request,"DELETE /eSCL/ScanJobs/42 "));
        if(fault==CANCEL)assert(result==-ECANCELED&&p.cancel);
    }
    a->twain_select=select_twain;a->twain_acquire=acquire_twain;twain_app=a;twain_image=png;twain_size=bytes;
    twain_fault=1;assert(viewer_select_source(a,"twain:")==-EIO&&strcmp(a->source_url,"twain:"));
    twain_fault=0;assert(!viewer_select_source(a,"twain:")&&!strcmp(a->source_url,"twain:"));
    for(twain_fault=1;twain_fault<=2;twain_fault++) {
        uint32_t *old=a->image.pixels;assert(viewer_acquire(a)==(twain_fault==1?-EIO:-ECANCELED)&&a->image.pixels==old&&!a->scanning);
    }
    twain_fault=0;assert(!viewer_acquire(a)&&a->loaded&&a->edited[0]&&!strcmp(a->path,"Untitled Scan"));
    viewer_free(&expected);memset(&a->scan_io,0,sizeof(a->scan_io));
    puts("PASS Imaging source: capability negotiation, device job, fragmented transfer, cancellation, cleanup, immutable failures, toolkit");
}
