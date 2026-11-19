/* Real core, Duktape and frontend; only the desktop transport is a fixture.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../sdk/netsurf/port/chrome.c"
#include <assert.h>
#include "content/fetch.h"
#include "content/handlers/html/private.h"
#include "content/handlers/html/interaction.h"
#include "content/handlers/html/box.h"
#include "content/handlers/html/box_construct.h"
#include "content/handlers/html/box_inspect.h"
#include "content/handlers/html/form_internal.h"
#include "sdk/netsurf/port/multipart.h"
#include "sdk/netsurf/port/net.h"
static unsigned sent;
static char sent_address[DESK_ARG_MAX+1];
uint32_t __wrap_du3_request(struct du3_connection *c,unsigned opcode,uint32_t w,uint32_t generation,
                          const void *payload,unsigned bytes,int fd)
{
    (void)c;(void)w;(void)generation;(void)fd;
    if(opcode!=DESK_LAUNCH)return 1;
    assert(bytes>=4 && desk_get32(payload)==bytes-4 && bytes-4<sizeof(sent_address));
    memcpy(sent_address,(const char *)payload+4,bytes-4);sent_address[bytes-4]=0;return ++sent;
}
static void launch_done(int result)
{
    struct desk_packet answer={.request=launch_request,.index=DESK_LAUNCH,.result=result};
    ciuki_chrome_launch_result(&answer);assert(!launch_request);
}
static void check_record(const char *url,const char *post)
{
    assert(!strncmp(sent_address,"about:ciuki-window/",19));
    struct ciuki_navigation n;
    assert(!ciuki_navigation_read(profile_path,sent_address+19,&n));
    assert(!strcmp(nsurl_access(n.url),url));
    assert(post?n.post && !strcmp(n.post,post):!n.post);
    ciuki_navigation_free(&n);
    assert(ciuki_navigation_read(profile_path,sent_address+19,&n)==-1);
    launch_done(0);
}
static bool checked;
bool __wrap_nsfb_event(nsfb_t *fb,nsfb_event_t *e,int timeout)
{
    (void)timeout;
    struct hlcache_handle *page=window_list?browser_window_get_content(window_list->bw):NULL;
    if(page && content_get_status(page)==CONTENT_STATUS_DONE && !checked) {
        checked=true;
        /* The page called window.open while parsing: it is blocked and retained. */
        assert(blocked_window.url && !sent);
        assert(!strcmp(nsurl_access(blocked_window.url),"https://popup.example/onload"));
        static struct ciuki_browser_surface fake;uint8_t *pixels;int stride;
        assert(!nsfb_get_buffer(fb,&pixels,&stride));
        fake.current.back=(uint32_t *)pixels;fake.current.info.width=640;fake.current.info.height=480;
        fake.ready=true;ciuki_chrome_init(&fake);
        assert(!du_get(&ui,POPUP_ALLOW)->hidden);
        action(POPUP_ALLOW);assert(sent==1 && !blocked_window.url && du_get(&ui,POPUP_ALLOW)->hidden);
        assert(!ciuki_chrome_new_window(browser_window_access_url(window_list->bw)) && sent==1);
        check_record("https://popup.example/onload",NULL);
        nsurl *url=NULL;assert(nsurl_create("https://target.example/submit",&url)==NSERROR_OK);
        struct browser_window *bw=window_list->bw;
        struct hlcache_handle *opener=browser_window_get_content(bw);
        /* Real target routing, preserving POST and referrer, never replacing opener. */
        ciuki_chrome_activation(true);
        assert(browser_window_find_target(bw,"_blank",BROWSER_MOUSE_CLICK_1)==bw);
        html_content *html=(html_content *)hlcache_handle_get_content(page);
        assert(html->forms);
        assert(form_submit(url,bw,html->forms,NULL)==NSERROR_OK);
        ciuki_chrome_activation(false);
        /* fx-browser2-ui round 3: a form targeting _blank opens a tab of this window, not a browser window of its own */
        assert(sent==1 && browser_window_get_content(bw)==opener && tabs.count==2 && tabs.tab[1].handle && tabs.tab[1].handle!=bw);
        tab_close(1);assert(tabs.count==1 && window_list->bw==bw && browser_window_get_content(bw)==opener);
        /* the browser-window handoff (pop-up windows, New window): a record carrying the POST body */
        {
            struct ciuki_navigation hand;
            assert(ciuki_navigation_copy(&hand,url,NULL,"dog=Ciuki&value=one+two",NULL) && launch_navigation(&hand));
            ciuki_navigation_free(&hand);
        }
        assert(sent==2);check_record("https://target.example/submit","dog=Ciuki&value=one+two");
        /* Multipart form handoff and binary upload use the same bounded path. */
        char upload_path[600];snprintf(upload_path,sizeof(upload_path),"%s/upload.bin",profile_path);
        FILE *upload=fopen(upload_path,"wb");assert(upload && fwrite("a\0b",1,3,upload)==3 && !fclose(upload));
        struct fetch_multipart_data file={.name="file",.value="upload.bin",.rawfile=upload_path,.file=true};
        struct fetch_multipart_data field={.name="dog",.value="Ciuki\r\nwoof",.next=&file};
        {
            struct ciuki_navigation hand;
            assert(ciuki_navigation_copy(&hand,url,url,NULL,&field) && launch_navigation(&hand));ciuki_navigation_free(&hand);
        }
        struct ciuki_navigation form;
        assert(!ciuki_navigation_read(profile_path,sent_address+19,&form) && form.multipart && form.multipart->next);
        assert(!strcmp(form.multipart->value,field.value) && form.multipart->next->file);
        char *body=NULL,type[101];size_t bytes;
        assert(!ciuki_multipart(form.multipart,&body,&bytes,type));
        assert(strstr(type,"multipart/form-data; boundary=Ciuki-") && memmem(body,bytes,"a\0b",3));
        struct ciuki_request req={.host="fixture.example",.port=80,.target="/form",.post=body,.post_bytes=bytes,.post_type=type};
        struct ciuki_job *job=ciuki_net_job(&req,NULL,NULL);assert(job && !job->error && job->pending.post_bytes==bytes);
        assert(!memcmp(job->pending.post,body,bytes) && !strcmp(job->pending.post_type,type));
        ciuki_net_job_free(job);free(body);ciuki_navigation_free(&form);launch_done(0);unlink(upload_path);
        char *too_big=malloc(128*1024+1);assert(too_big);memset(too_big,'x',128*1024);too_big[128*1024]=0;
        field.value=too_big;assert(!ciuki_navigation_copy(&form,url,NULL,NULL,&field));free(too_big);
        unsigned before_click=sent;
        /* JavaScript click activation uses the same route, timers do not inherit it. */
        dom_string *id=NULL;dom_element *button=NULL;
        assert(dom_string_create((const uint8_t *)"open-window",11,&id)==DOM_NO_ERR);
        assert(dom_document_get_element_by_id(html->document,id,&button)==DOM_NO_ERR && button);
        struct box *button_box=box_for_node((dom_node *)button);assert(button_box);
        int click_x,click_y;box_coords(button_box,&click_x,&click_y);
        dom_node_unref(button);dom_string_unref(id);
        assert(html_mouse_action(hlcache_handle_get_content(page),bw,BROWSER_MOUSE_CLICK_1,click_x+10,click_y+10)==NSERROR_OK);
        assert(!user_activation);
        assert(sent==before_click+1);check_record("https://target.example/clicked",NULL);
        {
            char popup_handle[17];
            assert(ciuki_chrome_script_open_features(url,"/timer","","width=400,height=300",popup_handle)==0 && sent==before_click+1 && blocked_window.url && !blocked_window.tab);
        }
        /* the same request without pop-up features is held as a tab, and "Allow pop-up" opens it as one */
        ciuki_navigation_free(&blocked_window);
        assert(ciuki_chrome_script_open(url,"/timer") && sent==before_click+1 && blocked_window.url && blocked_window.tab);
        ciuki_navigation_free(&blocked_window);
        {
            char popup_handle[17];
            assert(ciuki_chrome_script_open_features(url,"/timer","","width=400,height=300",popup_handle)==0 && blocked_window.url);
        }
        /* A busy launcher leaves the blocked request available for retry. */
        launch_request=999;action(POPUP_ALLOW);
        assert(blocked_window.url && !du_get(&ui,POPUP_ALLOW)->hidden && sent==before_click+1);
        launch_request=0;
        /* A failed desktop launch consumes its staging record. */
        action(POPUP_ALLOW);char failed_token[32];strcpy(failed_token,window_token);launch_done(-ENOMEM);
        struct ciuki_navigation n;assert(ciuki_navigation_read(profile_path,failed_token,&n)==-1);
        /* Invalid and replayed handoffs return an error without navigating. */
        nsurl *bad=NULL;assert(nsurl_create("about:ciuki-window/../Choices",&bad)==NSERROR_OK);
        assert(ciuki_chrome_handoff(bw,bad)==NSERROR_BAD_PARAMETER);nsurl_unref(bad);
        struct ciuki_navigation saved;assert(ciuki_navigation_copy(&saved,url,NULL,NULL,NULL));
        char token[32];assert(!ciuki_navigation_write(profile_path,&saved,token));ciuki_navigation_free(&saved);
        char address[64];snprintf(address,sizeof(address),"about:ciuki-window/%s",token);
        assert(nsurl_create(address,&bad)==NSERROR_OK);
        ciuki_navigation_remove(profile_path,token);
        assert(ciuki_chrome_handoff(bw,bad)==NSERROR_BAD_PARAMETER);nsurl_unref(bad);nsurl_unref(url);
        /* 407 queues a dialog; credentials are validated and saved privately. */
        strcpy(browser_internet.proxy,"proxy.example");browser_internet.port=3128;
        ciuki_chrome_proxy_prompt("different.example",3128);assert(!proxy_prompt_pending);
        ciuki_chrome_proxy_prompt("proxy.example",3128);proxy_dialog();assert(ui.dialog.id==PROXY_USER);
        /* Toolkit completion clears dialog storage and delivers event.text. */
        du_dialog_finish(&ui,0,"Aladdin");assert(ui.dialog.id==PROXY_PASSWORD);
        du_dialog_finish(&ui,0,"open sesame");
        assert(!ui.dialog.kind && !strcmp(browser_internet.proxy_user,"Aladdin") && !strcmp(browser_internet.proxy_password,"open sesame"));
        char private_path[600];snprintf(private_path,sizeof(private_path),"%s/Proxy.cfg",profile_path);
        struct stat st;assert(!stat(private_path,&st) && !(st.st_mode&077));
        struct cp_internet_options stored;assert(!internet_load(private_path,&stored) && !strcmp(stored.proxy_password,"open sesame"));
        memset(&stored,0,sizeof(stored));
        nsurl *store_url=NULL;
        assert(netsurf_path_to_nsurl(ciuki_profile_path("History.html"),&store_url)==NSERROR_OK && profile_page(store_url));
        nsurl_unref(store_url);
        puts("PASS fx-netsurf2 real browser: Duktape load popup blocked/Allow, _blank POST, click/timer policy, single-use records, failure cleanup and 407 private prompt");
        active=false; /* RAM frontend continues on its own surface. */
    }
    memset(e,0,sizeof(*e));return false;
}
int __real_main(int,char **);
int __wrap_main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IOLBF,0);int result=__real_main(argc,argv);assert(checked);return result;
}
