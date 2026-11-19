/* SPDX-License-Identifier: MIT
 * fx-nsresponsive: the page context menu's actions (context_menu.h chooses
 * the items). Included by chrome.c after action(): it uses the chrome's
 * window, toolkit and popup state. The popup's objects live until the menu
 * closes: the image in wallpaper_picture (the picture menu of fx-wallbrowse),
 * the link in context_link; wallpaper_release drops both. */
#include "context_menu.h"
#include "netsurf/keypress.h"
#include "netsurf/bitmap.h"
#include "desktop/gui_internal.h"
#include "apps/libdeskui/clipboard.h"
#include "apps/libdeskui/clipstore.h"

static struct du_menu_item context_items[CIUKI_CONTEXT_ITEMS_MAX];

/* Fetches \a url as a download: NetSurf's download window (the Save dialog
 * of chrome.c) asks where to save it, as IE's "Save Target As". */
static void context_download(struct browser_window *bw,struct nsurl *url)
{
    if(!bw || !url)return;
    struct nsurl *referrer=browser_window_access_url(bw);
    if(browser_window_navigate(bw,url,referrer,BW_NAVIGATE_DOWNLOAD,NULL,NULL,NULL)!=NSERROR_OK)
        ciuki_chrome_status(_("The download could not be started."));
}
static void context_copy_text(const char *text)
{
    if(!text || du_clipboard_set_n(text,strlen(text)))ciuki_chrome_status(_("The clipboard is not available."));
}
/* Copy Image: a CF_DIB of the decoded picture, composed over white, as
 * Internet Explorer's Copy puts a bitmap on the clipboard. */
static void context_copy_image(struct hlcache_handle *picture)
{
    struct bitmap *bitmap=picture?content_get_bitmap(picture):NULL;
    const unsigned char *pixels=bitmap?guit->bitmap->get_buffer(bitmap):NULL;
    int w=bitmap?guit->bitmap->get_width(bitmap):0,h=bitmap?guit->bitmap->get_height(bitmap):0;
    size_t stride=bitmap?guit->bitmap->get_rowstride(bitmap):0;
    void *dib=NULL;uint32_t bytes=0;
    uint32_t *rgb=pixels && w>0 && h>0 && w<=2048 && h<=2048 ? malloc((size_t)w*(size_t)h*4u) : NULL;
    if(rgb) {
        /* The framebuffer bitmap is ABGR8888 (red in the low byte). */
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
            const unsigned char *p=pixels+(size_t)y*stride+(size_t)x*4u;
            unsigned a=p[3],r=(p[0]*a+255u*(255u-a))/255u,g=(p[1]*a+255u*(255u-a))/255u,b=(p[2]*a+255u*(255u-a))/255u;
            rgb[(size_t)y*(size_t)w+(size_t)x]=(r<<16)|(g<<8)|b;
        }
    }
    bool ok=rgb && !clip_dib_encode(rgb,(unsigned)w,(unsigned)w,(unsigned)h,&dib,&bytes);
    free(rgb);
    if(ok)ok=!du_clip_open() && !du_clip_empty() && !du_clip_put(DESK_CF_DIB,dib,bytes);
    if(ok)ok=!du_clip_close(); else (void)du_clip_close();
    free(dib);
    if(!ok)ciuki_chrome_status(_("The picture could not be copied."));
}
/* View Page Source: the page's source bytes, saved in the profile as plain
 * text and shown in a new tab (IE6 opens Notepad; Firefox a source tab). */
static void context_view_source(struct browser_window *bw)
{
    struct hlcache_handle *page=bw?browser_window_get_content(bw):NULL;
    size_t length=0;
    const uint8_t *bytes=page?content_get_source_data(page,&length):NULL;
    const char *path=profile_ready?ciuki_profile_path("Page source.txt"):NULL;
    struct nsurl *url=NULL;
    FILE *f=bytes && path?fopen(path,"wb"):NULL;
    bool ok=f && fwrite(bytes,1,length,f)==length;
    if(f && fclose(f))ok=false;
    if(ok && netsurf_path_to_nsurl(path,&url)==NSERROR_OK) { tab_new(nsurl_access(url));nsurl_unref(url); }
    else ciuki_chrome_status(_("The page source could not be shown."));
}
static void context_key(struct browser_window *bw,uint32_t key)
{
    if(bw)(void)browser_window_key_press(bw,key);
}
static void context_activate(int id)
{
    struct browser_window *bw=browser();
    struct nsurl *image=wallpaper_picture?hlcache_handle_get_url(wallpaper_picture):NULL;
    switch(id) {
    case CTX_BACK: action(BACK);break;
    case CTX_FORWARD: action(FORWARD);break;
    case CTX_RELOAD: action(RELOAD);break;
    case CTX_STOP: action(STOP);break;
    case CTX_SAVE_PAGE: context_download(bw,bw?browser_window_access_url(bw):NULL);break;
    case CTX_PRINT: if(surface && surface->ready)ciuki_print_document(&printing,&ui,bw);break;
    case CTX_VIEW_SOURCE: context_view_source(bw);break;
    case CTX_SELECT_ALL: case CTX_EDIT_SELECT_ALL: context_key(bw,NS_KEY_SELECT_ALL);break;
    case CTX_COPY: case CTX_EDIT_COPY: context_key(bw,NS_KEY_COPY_SELECTION);break;
    case CTX_EDIT_UNDO: context_key(bw,NS_KEY_UNDO);break;
    case CTX_EDIT_CUT: context_key(bw,NS_KEY_CUT_SELECTION);break;
    case CTX_EDIT_PASTE: context_key(bw,NS_KEY_PASTE);break;
    case CTX_EDIT_DELETE: context_key(bw,NS_KEY_DELETE_RIGHT);break;
    case CTX_LINK_TAB: if(context_link)tab_new(nsurl_access(context_link));break;
    case CTX_LINK_WINDOW: if(context_link)ciuki_chrome_new_window(context_link);break;
    case CTX_LINK_COPY: if(context_link)context_copy_text(nsurl_access(context_link));break;
    case CTX_LINK_SAVE: context_download(bw,context_link);break;
    case CTX_IMAGE_VIEW: if(image)navigate(nsurl_access(image));break;
    case CTX_IMAGE_COPY: context_copy_image(wallpaper_picture);break;
    case CTX_IMAGE_COPY_ADDRESS: if(image)context_copy_text(nsurl_access(image));break;
    case CTX_IMAGE_SAVE: context_download(bw,image);break;
    case CTX_IMAGE_WALLPAPER: wallpaper_activate();break;
    }
}
/* Opens the menu for the hit at page point (\a cx, \a cy), window pixel
 * (\a sx, \a sy); features NULL: the keyboard's menu of the focus. The canvas
 * under it is kept to restore on close (the browser chrome draws popups
 * into its own surface). */
static bool context_open(struct browser_window *bw,const struct browser_window_features *features,int cx,int cy,int sx,int sy)
{
    wallpaper_menu_end();du_menu_close(&ui);wallpaper_release();
    if(!bw)return false;
    /* A right click in a text field first puts the caret there, as in a
     * Windows edit control, so Paste and the other commands act on it. */
    if(features && features->form_features==CTX_FORM_TEXT && !(browser_window_get_editor_flags(bw)&BW_EDITOR_CAN_PASTE)) {
        browser_window_mouse_click(bw,BROWSER_MOUSE_PRESS_1,cx,cy);
        browser_window_mouse_click(bw,BROWSER_MOUSE_CLICK_1,cx,cy);
    }
    struct ciuki_context_hit hit={0};
    struct hlcache_handle *picture=features && features->object?features->object:features?features->main:NULL;
    if(picture && content_get_type(picture)==CONTENT_IMAGE && hlcache_handle_clone(picture,&wallpaper_picture)==NSERROR_OK) {
        hit.what|=CIUKI_CTX_IMAGE;hit.wallpaper=content_get_status(picture)==CONTENT_STATUS_DONE;
    }
    if(features && features->link) { context_link=nsurl_ref(features->link);hit.what|=CIUKI_CTX_LINK; }
    browser_editor_flags flags=browser_window_get_editor_flags(bw);
    /* A text field (or, from the keyboard, the field with the caret). */
    if((features && features->form_features==CTX_FORM_TEXT) || (!features && (flags&BW_EDITOR_CAN_PASTE))) {
        hit.what|=CIUKI_CTX_TEXT;
        hit.edit=(flags&BW_EDITOR_CAN_COPY?CIUKI_CTX_CAN_COPY:0u)|(flags&BW_EDITOR_CAN_CUT?CIUKI_CTX_CAN_CUT:0u)|
            (flags&BW_EDITOR_CAN_PASTE?CIUKI_CTX_CAN_PASTE:0u);
    } else if(flags&BW_EDITOR_CAN_COPY)hit.what|=CIUKI_CTX_SELECTION;
    hit.back=browser_window_back_available(bw);hit.forward=browser_window_forward_available(bw);
    hit.loading=loading;hit.printable=surface && surface->ready;
    size_t length=0;struct hlcache_handle *page=browser_window_get_content(bw);
    hit.saveable=page && content_get_source_data(page,&length) && length;
    unsigned n=ciuki_context_menu_build(&hit,context_items);
    if(!n) { wallpaper_release();return false; }
    du_popup(&ui,context_items,n,sx,sy,-1);
    ui.menu_opened=0; /* browser chrome has no toolkit animation timer */
    struct du_rect box=du_menu_box(&ui,context_items,n,sx,sy);
    box.x-=3;box.y-=2;box.w+=8;box.h+=8;
    wallpaper_box=du_intersection(box,(struct du_rect){0,0,ui.canvas.width,ui.canvas.height});
    if(wallpaper_box.w<=0 || wallpaper_box.h<=0 ||
       !(wallpaper_underlay=malloc((size_t)wallpaper_box.w*wallpaper_box.h*4))) {
        du_menu_close(&ui);wallpaper_release();return false;
    }
    for(int row=0;row<wallpaper_box.h;row++)
        memcpy(wallpaper_underlay+row*wallpaper_box.w,
            ui.canvas.pixels+(wallpaper_box.y+row)*ui.canvas.width+wallpaper_box.x,(size_t)wallpaper_box.w*4);
    fbtk_request_redraw(fbtk);
    return true;
}
/* Shift+F10 or the Menu key: the menu of the focus (the text field with
 * the caret, the selection, else the page) at the pointer when it is over
 * the page, else at the page's top left corner (Windows: the shortcut menu
 * of the selected item). */
static bool context_keyboard(void)
{
    int x=ui.mouse_x,y=ui.mouse_y;
    int bottom=surface?(int)surface->current.info.height-CIUKI_BROWSER_STATUS:0;
    if(y<CIUKI_BROWSER_TOP || y>=bottom || x<0 || x>=ui.canvas.width) { x=8;y=CIUKI_BROWSER_TOP+8; }
    return context_open(browser(),NULL,0,0,x,y);
}
