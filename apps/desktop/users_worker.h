/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_USERS_WORKER_H
#define CIUKI_USERS_WORKER_H
#include "users.h"
#include "settings.h"
#if defined(__CIUKIOS__) && !defined(__linux__)
#include "desktop_icons_registry.h"
extern uint32_t desk_w32_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *) __attribute__((weak));
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../control/job.h"
extern int desk_w32_profile(const struct user_profile *) __attribute__((weak));
struct users_worker {
    struct cp_job job;
    const char *root; /* trusted store prefix; NULL on CiukiOS */
    struct users_request request;
    struct users_view view;
    int error, publish_profile; /* desktop logon boundary only; never an unlock */
    int settings_present, settings_rejected;
    struct ciuki_settings settings;
};
static inline int users_settings_load(struct users_worker *w,const struct user_profile *p)
{
    cfg_defaults(&w->settings);
    w->settings_present=w->settings_rejected=0;
    const char *files[]={CFG_FILE,p->settings[0] ? p->settings : CFG_FILE};
    for(unsigned k=0;k<2;k++) {
        if(k && !strcmp(files[0],files[1]))break;
        char path[512];snprintf(path,sizeof(path),"%s%s",w->root ? w->root : "",files[k]);
        FILE *f=fopen(path,"rb");
        if(!f) { if(errno!=ENOENT)return -errno;continue; }
        if(k || !strcmp(files[0],files[1]))w->settings_present=1;
        if(k) {
            /* Only keyboard policy inherits into an existing partial profile.
             * Keep the established defaults for its other preferences, and
             * never concatenate two copies of opaque extra records. */
            int active=w->settings.keyboard,preferred=w->settings.keyboard_default;
            int mask=w->settings.keyboard_mask,toggle=w->settings.layout_switch,indicator=w->settings.language_indicator;
            cfg_defaults(&w->settings);
            w->settings.keyboard=active;w->settings.keyboard_default=preferred;
            w->settings.keyboard_mask=mask;w->settings.layout_switch=toggle;w->settings.language_indicator=indicator;
        }
        char *text=malloc(CFG_TEXT_MAX+1);
        if(!text) { fclose(f);return -ENOMEM; }
        errno=0;
        size_t n=fread(text,1,CFG_TEXT_MAX+1,f);
        int error=ferror(f) ? -(errno ? errno : EIO) : n>=CFG_TEXT_MAX ? -EFBIG : 0;
        if(!error)w->settings_rejected+=cfg_parse(&w->settings,text,n);
        free(text);
        if(fclose(f) && !error)error=-(errno ? errno : EIO);
        if(error)return error;
    }
#if defined(__CIUKIOS__) && !defined(__linux__)
    const char *own=getenv("CIUKI_PROFILE_SETTINGS");
    if(!own || !*own) own=getenv("CIUKI_SETTINGS");
    if(own && !strcmp(own,p->settings) && desk_w32_exchange) {
        (void)cfg_icons_registry(w->settings.system_icon_hidden,desk_w32_exchange,0);
    }
#endif
    w->settings.keyboard=w->settings.keyboard_default;
    return 0;
}
static inline void users_work(void *ctx)
{
    struct users_worker *w=ctx;
    w->error=0;
    if (w->request.operation==USERS_DEFAULT) memset(&w->view,0,sizeof(w->view));
    else w->error=users_execute(w->root ? w->root : "",&w->request,&w->view);
    if (!w->error && (w->request.operation==USERS_AUTH || w->request.operation==USERS_DEFAULT)) {
        struct user_profile p; users_profile(&p,w->request.name,w->view.authenticated,w->view.flags);
        /* Use the stored spelling, even when logon matched case-insensitively. */
        for (unsigned i=0;i<w->view.count;i++) if (w->view.ids[i]==w->view.authenticated)
            snprintf(p.name,sizeof(p.name),"%s",w->view.names[i]);
        w->error=users_settings_load(w,&p);
        if (!w->error && w->publish_profile && desk_w32_profile) w->error=desk_w32_profile(&p);
    }
    users_erase(&w->request,sizeof(w->request));
}
static inline int users_begin(struct users_worker *w,const struct users_request *q,void (*notify)(void *),void *ctx)
{
    if (w->job.started) return -EBUSY;
    w->request=*q;
    int e=cp_job_start(&w->job,users_work,w,notify,ctx);
    if (e) users_erase(&w->request,sizeof(w->request));
    return e;
}
static inline int users_poll(struct users_worker *w,struct users_view *v,int *e)
{
    if (!cp_job_ready(&w->job)) return 0;
    cp_job_finish(&w->job); *v=w->view; *e=w->error; return 1;
}
#endif
