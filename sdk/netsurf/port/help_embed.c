/* SPDX-License-Identifier: GPL-2.0-only
 * Hosted NetSurf view: normal framebuffer rendering with a private parent
 * channel instead of a desktop top-level window. Navigation is deferred to
 * the next UI turn, never reentered from a long-layout keepalive pump. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/channel.h>
#include "help_embed.h"
#include "sdk/win32/help/help_bridge.h"
#include "utils/nsurl.h"
#include "netsurf/browser_window.h"
#include "netsurf/keypress.h"
#include "desktop/browser_history.h"
#include "framebuffer/gui.h"
#include "surface.h"

unsigned ciuki_help_width,ciuki_help_height;
int ciuki_help_store=-1;
static char pending[CIUKI_HELP_URL_MAX];
static size_t used;
static uint32_t token,expected;
static bool navigate_pending;
static unsigned action_pending;
static char *location;
static size_t location_offset;
static uint32_t location_token;
extern void ciuki_chrome_help_print(void);
void ciuki_help_location(struct nsurl *url)
{
    char *copy;
    if(!ciuki_browser_embedded() || !url || !(copy=strdup(nsurl_access(url))))return;
    free(location);location=copy;location_offset=0;if(!++location_token)++location_token;
}
int ciuki_help_arguments(const char *value)
{
    char *end;
    unsigned long w=strtoul(value,&end,10),h;
    if (end==value || *end++!=',') return -1;
    value=end; h=strtoul(value,&end,10);
    if (end==value || *end || !w || !h || w>CIUKI_HELP_VIEW_MAX || h>CIUKI_HELP_VIEW_MAX) return -1;   /* fx-resize round 2 */
    ciuki_help_width=w; ciuki_help_height=h; return 0;
}
int ciuki_help_next(int fd,struct ciuki_message *message,unsigned flags)
{
    int got=ciuki_channel_recv(fd,message,flags);
    if (got!=1 || !ciuki_help_valid(message)) return got;
    if (ciuki_wh_u32(message->data+4)==CIUKI_HELP_NAVIGATE) {
        int done=ciuki_help_fragment(message,CIUKI_HELP_NAVIGATE,&token,&expected,&used,pending);
        if (done<0) { errno=EPROTO; return -1; }
        if (done) { navigate_pending=true; if (ciuki_mail_view) ciuki_mail_reset(); }   /* fx-mail round 2: a new message */
    } else if (ciuki_wh_u32(message->data+4)==CIUKI_HELP_ACTION && message->length==24 && !message->fd_count) {
        action_pending=ciuki_wh_u32(message->data+20)+1;
    } else { errno=EPROTO;return -1; }
    errno=EAGAIN;return -1;
}
void ciuki_help_turn(void)
{
    struct gui_window *window=window_list;
    if (!window || !ciuki_browser_embedded()) return;
    while(location && ciuki_browser_active) {
        struct ciuki_message m;
        size_t total=strlen(location)+1,n=total-location_offset;
        if(n>236)n=236;
        ciuki_help_message(&m,CIUKI_HELP_LOCATION,location_token);
        ciuki_wh_put32(m.data+12,total);ciuki_wh_put32(m.data+16,location_offset);
        memcpy(m.data+20,location+location_offset,n);m.length+=n;
        if(ciuki_channel_send(ciuki_browser_active->connection.channel,&m,1))break;
        location_offset+=n;if(location_offset==total){free(location);location=NULL;}
    }
    if (navigate_pending) {
        nsurl *url=NULL;
        navigate_pending=false;
        if (nsurl_create(pending,&url)==NSERROR_OK) {
            browser_window_navigate(window->bw,url,NULL,BW_NAVIGATE_HISTORY,NULL,NULL,NULL);
            nsurl_unref(url);
        }
    }
    if (action_pending) {
        unsigned action=action_pending-1;action_pending=0;
        switch (action) {
        case 0: if (browser_window_history_back_available(window->bw)) browser_window_history_back(window->bw,false);break;
        case 1: if (browser_window_history_forward_available(window->bw)) browser_window_history_forward(window->bw,false);break;
        case 4: browser_window_reload(window->bw,true);break;
        case 5: browser_window_stop(window->bw);break;
        case 6: ciuki_chrome_help_print();break;
        case CIUKI_HELP_ACTION_SHOW_BLOCKED:                        /* fx-mail round 2: this message's remote content */
            if (ciuki_mail_view) { ciuki_mail_remote=true; browser_window_reload(window->bw,true); }
            break;
        /* fx-mail round 3: Edit > Copy and Select All of Mail and News; the copy reaches the
         * host's clipboard through the view's clipboard requests (gui_set_clipboard). */
        case CIUKI_HELP_ACTION_COPY: (void)browser_window_key_press(window->bw,NS_KEY_COPY_SELECTION);break;
        case CIUKI_HELP_ACTION_SELECT_ALL: (void)browser_window_key_press(window->bw,NS_KEY_SELECT_ALL);break;
        default: break;
        }
    }
}
