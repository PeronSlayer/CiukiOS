/* Cross-process WindowProxy for window.open() (fx-bc-nw5). SPDX-License-Identifier: GPL-2.0-only
 * Each browser window is its own process, so the object window.open()
 * returns for another window cannot be that window's global object. It
 * implements the members HTML exposes on a cross-origin WindowProxy that do
 * not need the other document (HTML "CrossOriginProperties": location
 * (set, assign/replace via href), close, closed, focus, blur, opener's
 * name/length are not exposed). Every member acts through the window
 * registry (window_names.h): navigation records and close/focus commands.
 * Same-process document access, postMessage and frames are not available
 * across processes; reading them yields undefined. */
#include <string.h>
#include "utils/nsurl.h"
#include "content/handlers/javascript/duktape/duktape.h"
#include "navigation.h"
#include "window_names.h"

#define HANDLE DUK_HIDDEN_SYMBOL("ciuki_handle")
#define BASE DUK_HIDDEN_SYMBOL("ciuki_base")
static bool own(duk_context *ctx,char handle[CIUKI_WINDOW_HANDLE],nsurl **base)
{
    duk_push_this(ctx);
    duk_get_prop_string(ctx,-1,HANDLE);
    const char *h=duk_get_string(ctx,-1);
    bool ok=h && ciuki_window_handle_valid(h);
    if(ok)strcpy(handle,h);
    duk_pop(ctx);
    if(base) {
        duk_get_prop_string(ctx,-1,BASE);
        const char *b=duk_get_string(ctx,-1);
        *base=NULL;if(!b || nsurl_create(b,base)!=NSERROR_OK)ok=false;
        duk_pop(ctx);
    }
    duk_pop(ctx);
    return ok;
}
static duk_ret_t proxy_closed(duk_context *ctx)
{ char h[CIUKI_WINDOW_HANDLE];duk_push_boolean(ctx,!own(ctx,h,NULL) || ciuki_chrome_window_closed(h));return 1; }
static duk_ret_t proxy_name(duk_context *ctx)
{ char h[CIUKI_WINDOW_HANDLE],name[CIUKI_WINDOW_NAME]="";if(own(ctx,h,NULL))(void)ciuki_chrome_window_name(h,name);duk_push_string(ctx,name);return 1; }
static duk_ret_t proxy_close(duk_context *ctx)
{ char h[CIUKI_WINDOW_HANDLE];if(own(ctx,h,NULL))(void)ciuki_chrome_window_command(h,"close");return 0; }
static duk_ret_t proxy_focus(duk_context *ctx)
{ char h[CIUKI_WINDOW_HANDLE];if(own(ctx,h,NULL))(void)ciuki_chrome_window_command(h,"focus");return 0; }
static duk_ret_t proxy_blur(duk_context *ctx) { (void)ctx;return 0; }
static duk_ret_t navigate(duk_context *ctx,duk_idx_t argument)
{
    char h[CIUKI_WINDOW_HANDLE];nsurl *base=NULL;
    const char *url=duk_safe_to_string(ctx,argument);
    if(own(ctx,h,&base))(void)ciuki_chrome_window_navigate(h,base,url);
    if(base)nsurl_unref(base);
    return 0;
}
/* w.location = url and w.location.href = url navigate; the Location object
 * shares the proxy's hidden handle so assign()/replace() work too. */
static duk_ret_t location_set(duk_context *ctx) { return navigate(ctx,0); }
static duk_ret_t location_assign(duk_context *ctx) { return navigate(ctx,0); }
static duk_ret_t location_get(duk_context *ctx)
{
    duk_push_object(ctx);
    duk_push_this(ctx);
    duk_get_prop_string(ctx,-1,HANDLE);duk_put_prop_string(ctx,-3,HANDLE);
    duk_get_prop_string(ctx,-1,BASE);duk_put_prop_string(ctx,-3,BASE);
    duk_pop(ctx);
    duk_push_string(ctx,"href");duk_push_c_function(ctx,location_set,1);
    duk_def_prop(ctx,-3,DUK_DEFPROP_HAVE_SETTER|DUK_DEFPROP_HAVE_ENUMERABLE|DUK_DEFPROP_ENUMERABLE);
    duk_push_c_function(ctx,location_assign,1);duk_put_prop_string(ctx,-2,"assign");
    duk_push_c_function(ctx,location_assign,1);duk_put_prop_string(ctx,-2,"replace");
    return 1;
}
static void accessor(duk_context *ctx,const char *name,duk_c_function get,duk_c_function set)
{
    duk_push_string(ctx,name);
    duk_uint_t flags=DUK_DEFPROP_HAVE_ENUMERABLE|DUK_DEFPROP_ENUMERABLE;
    if(get) { duk_push_c_function(ctx,get,0);flags|=DUK_DEFPROP_HAVE_GETTER; }
    if(set) { duk_push_c_function(ctx,set,1);flags|=DUK_DEFPROP_HAVE_SETTER; }
    duk_def_prop(ctx,-2-(get?1:0)-(set?1:0),flags);
}
void ciuki_window_proxy_push(duk_context *ctx,const char *handle,struct nsurl *base)
{
    duk_push_object(ctx);
    duk_push_string(ctx,handle);duk_put_prop_string(ctx,-2,HANDLE);
    duk_push_string(ctx,base?nsurl_access(base):"about:blank");duk_put_prop_string(ctx,-2,BASE);
    accessor(ctx,"closed",proxy_closed,NULL);
    accessor(ctx,"name",proxy_name,NULL);
    accessor(ctx,"location",location_get,location_set);
    duk_push_c_function(ctx,proxy_close,0);duk_put_prop_string(ctx,-2,"close");
    duk_push_c_function(ctx,proxy_focus,0);duk_put_prop_string(ctx,-2,"focus");
    duk_push_c_function(ctx,proxy_blur,0);duk_put_prop_string(ctx,-2,"blur");
}
