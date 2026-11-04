/* SPDX-License-Identifier: MIT. Real Win32 SetClipboardData -> native playback,
 * WordPad picture adapter/RTF retention and native CLP save/reload. */
#include "../../desktop/metafile_fixture.h"
#include "../../../../apps/libdeskui/metafile.h"
#include "../../../../apps/libdeskui/clipboard.h"
#include "../../../../apps/libdeskui/clipfile.h"
#include "../../../../apps/wordpad/rich.h"
static int metaview_transport(void *ctx,struct desk_clip_wire *q,const void *data,struct desk_clip_wire *r,void **out)
{ return clip_request(ctx,0x123456,q,data,r,out); }
static void test_metaview_bridge(void)
{
    DWORD (*create_wmf)(DWORD,const void *)=host_gdi_proc("SetMetaFileBitsEx");
    DWORD (*create_emf)(DWORD,const void *)=host_gdi_proc("SetEnhMetaFileBits");
    for (unsigned format=3;format<=14;format+=11) {
        struct mf_fixture source=format==3?mf_wmf():mf_emf();
        HANDLE h;
        if (format==3) {
            struct { LONG mode,x,y; HANDLE metafile; } pic={8,846,635,(HANDLE)(uintptr_t)create_wmf(source.n,source.b)};
            CHECK(pic.metafile);h=GlobalAlloc(2,sizeof(pic));CHECK(h);memcpy(GlobalLock(h),&pic,sizeof(pic));GlobalUnlock(h);
        } else h=(HANDLE)(uintptr_t)create_emf(source.n,source.b);
        CHECK(h && OpenClipboard(windows[0]) && EmptyClipboard());
        CHECK(SetClipboardData(format,h)==h && CloseClipboard());
        du_clip_bind(metaview_transport,&fixture_clip_store);
        void *data=NULL;uint32_t n=0;CHECK(!du_clip_open() && !du_clip_get(format,&data,&n) && !du_clip_close());
        uint32_t *px;unsigned w,hgt;
        CHECK(!du_metafile_render(format,data,n,0,0,0,&px,&w,&hgt));mf_check(px,w,hgt);free(px);
        struct wp_pic *picture=wp_pic_from_metafile(format,data,n);CHECK(picture);
        struct wp_doc doc,copy;CHECK(!wp_init(&doc) && !wp_init(&copy) && !wp_insert_pic(&doc,0,picture,NULL));
        char *rtf=NULL;size_t size=0;CHECK(!wp_rtf_write(&doc,&rtf,&size) && !wp_rtf_read(&copy,rtf,size,NULL));free(rtf);
        struct wp_pic *restored=wp_pic_at(&copy,0);
        CHECK(restored && restored->len==source.n && !memcmp(restored->data,source.b,source.n));
        wp_free(&doc);wp_free(&copy);
        void *clp=NULL;uint32_t clp_n=0;CHECK(!du_clip_export(&clp,&clp_n));
        CHECK(!du_clip_import(clp,clp_n));free(clp);
        void *loaded=NULL;uint32_t loaded_n=0;CHECK(!du_clip_open() && !du_clip_get(format,&loaded,&loaded_n) && !du_clip_close());
        CHECK(loaded_n==n && !memcmp(loaded,data,n));free(loaded);free(data);du_clip_bind(NULL,NULL);
        CHECK(OpenClipboard(windows[0]) && EmptyClipboard() && CloseClipboard());
    }
    puts("TRACE fx-os-metaview Win32 WMF/EMF publish, native expected pixels, WordPad adapter/RTF and CLP byte retention");
}
