/* Private opt-in CQ3F0001 recorder. No retail data is built into the image.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SAVAGE_CAPTURE_H
#define CIUKI_SAVAGE_CAPTURE_H
#include "../../../fs/vfs_table_pages.h"
#include "../../../fs/sysvc.h"
#pragma weak sysvc_system_edit
_Static_assert(sizeof(struct mesa_drm_config)==64,"CQ3F0001 config layout");
#define SAVAGE_CAPTURE_BYTES (8u*1024u*1024u)
#define SAVAGE_CAPTURE_PATH "C:/CiukiOS/Logs/SAVAGE.CQ3F"
/* Consume under the settings writer's deny-write handle before allocation or
 * recording. A crash, failed allocation or failed capture never rearms it. */
static size_t capture_consume(void *ctx,const char *current,size_t n,bool readable,char *out,size_t cap)
{
    unsigned *frames=ctx;
    struct system_display3d settings;
    if (!readable || !system_display3d_parse(current,n,&settings)) return 0;
    size_t used=0;
    for (size_t at=0;at<n;) {
        size_t first=at; while (at<n && current[at]!='\n') at++;
        size_t end=at; if (at<n) at++;
        const char *p=current+first; size_t len=end-first;
        while (len && (*p==' ' || *p=='\t')) { p++;len--; }
        while (len && (p[len-1]=='\r' || p[len-1]==' ' || p[len-1]=='\t')) len--;
        if (len>=8 && !memcmp(p,"capture=",8)) {
            if (!system_capture_value(p+8,len-8,frames)) return 0;
        } else {
            size_t bytes=at-first;
            if (bytes>=cap-used) return 0;
            memcpy(out+used,current+first,bytes); used+=bytes;
        }
    }
    if (!*frames || used+11>=cap) return 0;
    if (used && out[used-1]!='\n') out[used++]='\n';
    memcpy(out+used,"capture=0\n",10); used+=10; out[used]=0;
    return used;
}
/* NORMAL pages, as kpages_alloc, without an unbounded 8 MiB zero-fill:
 * every byte up to capture_used is initialized before it can reach disk. */
static uint8_t *capture_alloc(void)
{
#if __STDC_HOSTED__
    return kpages_alloc(SAVAGE_CAPTURE_BYTES);
#else
    uint32_t phys=pmm_alloc_normal_run(SAVAGE_CAPTURE_BYTES/PAGE_SIZE);
    if (!phys) return NULL;
    mm_claim(phys,SAVAGE_CAPTURE_BYTES/PAGE_SIZE,MM_KERNEL);
    return P2V(phys);
#endif
}
static void capture_free(uint8_t *p)
{
#if __STDC_HOSTED__
    kpages_free(p,SAVAGE_CAPTURE_BYTES);
#else
    uint32_t phys=V2P(p);
    for (unsigned i=0;i<SAVAGE_CAPTURE_BYTES/PAGE_SIZE;i++) {
        mm_free(phys+i*PAGE_SIZE,MM_KERNEL);
        if (!(i%16u)) kpreempt_point();
    }
#endif
}
static void capture_copy(void *dst,const void *src,size_t bytes)
{
    uint8_t *d=dst;const uint8_t *p=src;
    while (bytes) {
        size_t part=bytes>16384u ? 16384u : bytes;
        memcpy(d,p,part);d+=part;p+=part;bytes-=part;
        kpreempt_point();
    }
}
static void capture_discard(struct savage_mesa_client *m)
{
    if (m->capture_data) capture_free(m->capture_data);
    m->capture_data=NULL;
    if (m->drm) mesa_drm_set_capture(m->drm,NULL,NULL);
}
/* The buffer is bounded to 8 MiB, independent of the requested frame count.
 * No disk I/O or allocation occurs while the verifier walks a command. */
static void capture_record(void *ctx,const uint32_t h[4],const void *cmd,const void *vb,const void *boxes,bool frame)
{
    struct savage_mesa_client *m=ctx;
    uint32_t wire=16u+h[0]+h[1]+h[3]*8u;
    if (!m->capture_data) return;
    if (m->capture_records==65536u || wire>SAVAGE_CAPTURE_BYTES-16u ||
        wire+16u>SAVAGE_CAPTURE_BYTES-m->capture_used) {
        klog("[3d] capture result=aborted reason=capacity frames=%u",m->capture_frames);
        capture_discard(m); return;
    }
    uint8_t *p=m->capture_data+m->capture_used;
    const uint32_t record[]={1,0,wire,frame ? 1u : 0u};
    memcpy(p,record,16);p+=16;memcpy(p,h,16);p+=16;
    if (h[0]) { capture_copy(p,cmd,h[0]);p+=h[0]; }
    if (h[1]) { capture_copy(p,vb,h[1]);p+=h[1]; }
    if (h[3]) capture_copy(p,boxes,h[3]*8u);
    m->capture_used+=16u+wire; m->capture_records++;
    if (frame) m->capture_frames++;
    if (m->capture_frames!=m->capture_target) return;
    memcpy(m->capture_data+72,&m->capture_records,4);
    /* The verified submit has parked or returned its drawing claim. File
     * writes are outside presenter ownership and bounded by a VFS request. */
    struct vfs_request request={.arg=m->device->engine,
        .deadline=agp_marker_now(m->device->engine)+SAVAGE_AGP_MARKER_US,
        .now=agp_marker_now,.pause=agp_marker_pause,.operation="savage-capture",.site="native",.background=true};
    struct fs_request_scope scope;fs_request_enter(&scope,&request);
    struct vfs_table *table=NULL;
    int e=vfs_table_open(marker_vfs,&table,2);
    if (!e) {
        /* The requested diagnostic folder is outside System/Logs and may
         * not exist yet. Use ordinary VFS creation under the same deadline. */
        e=vfs_mkdir(table,"C:/CiukiOS",0);
        if (e==-FS_EEXIST) e=0;
        if (!e) {
            e=vfs_mkdir(table,"C:/CiukiOS/Logs",0);
            if (e==-FS_EEXIST) e=0;
        }
        int fd=e ? -1 : vfs_open(table,SAVAGE_CAPTURE_PATH,VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
        if (!e) e=fd<0 ? fd : vfs_truncate(table,fd,0);
        for (size_t at=0;!e && at<m->capture_used;) {
            size_t bytes=m->capture_used-at,done=0;
            if (bytes>65536u) bytes=65536u;
            e=vfs_write(table,fd,m->capture_data+at,bytes,&done);
            if (!e && done!=bytes) e=-EIO;
            at+=done;
        }
        if (!e) e=vfs_commit(table,fd);
        if (fd>=0) { int closed=vfs_close(table,fd);if (!e) e=closed; }
        vfs_table_close(&table);
    }
    fs_request_leave(&scope);
    klog("[3d] capture result=%s frames=%u records=%u bytes=%u error=%d path=" SAVAGE_CAPTURE_PATH,
        e ? "failed" : "saved",m->capture_frames,m->capture_records,m->capture_used,e);
    capture_discard(m);
}
static bool capture_consumed;
static void capture_begin(struct savage_mesa_client *m)
{
    char path[96],out[128]; unsigned frames=0;
    if (capture_consumed || !system_capture_frames || !system_capture_frames() || !sysvc_system_edit || !marker_vfs || savage_settings_path(path,sizeof(path),false,SYSTEM_DISPLAY3D_FILE)) return;
    struct vfs_request request={.arg=m->device->engine,
        .deadline=agp_marker_now(m->device->engine)+SAVAGE_AGP_MARKER_US,
        .now=agp_marker_now,.pause=agp_marker_pause,.operation="capture-arm",.site="native",.background=true};
    struct fs_request_scope scope;fs_request_enter(&scope,&request);
    int e=sysvc_system_edit(path,1023,capture_consume,&frames,out,sizeof(out));
    fs_request_leave(&scope);
    if (e || !frames) return;
    capture_consumed=true;
    m->capture_data=capture_alloc();
    if (!m->capture_data) { klog("[3d] capture result=aborted reason=memory");return; }
    memcpy(m->capture_data,"CQ3F0001",8);
    memcpy(m->capture_data+8,&m->config,64);
    m->capture_target=frames; m->capture_used=76;
    mesa_drm_set_capture(m->drm,capture_record,m);
    klog("[3d] capture result=armed frames=%u one_shot=1",frames);
}
#endif
