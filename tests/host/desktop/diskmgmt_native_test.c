/* The native service receives ui.user (the view), while close receives the
 * window's application context. Exercise both through a real toolkit tick.
 * SPDX-License-Identifier: MIT */
#include "replay_base.h"
#define main diskmgmt_native_main
#include "../../../apps/systools/diskmgmt_main.c"
#undef main
#include <assert.h>
#include <stdio.h>
static struct app *expected;
static int ready, polls, closed;
static int fake_begin(void *ctx,const struct dm_request *r)
{
    assert(ctx==expected && r->op==DM_REFRESH);return 0;
}
static int fake_poll(void *ctx,struct dm_snapshot *s,int *e,char *l,int *r)
{
    assert(ctx==expected);polls++;
    if(!ready)return 0;
    memset(s,0,sizeof(*s));*e=0;*l=0;*r=0;return 1;
}
void du_window_close(struct du_window *w)
{
    assert(w==&expected->window);closed++;
}
int main(void)
{
    expected=calloc(1,sizeof(*expected));assert(expected);
    uint32_t *pixels=calloc(DM_WIDTH*DM_HEIGHT,sizeof(*pixels));assert(pixels);
    struct app *a=expected;
    du_init(&a->ui,pixels,DM_WIDTH,DM_HEIGHT);
    a->window.user=a;a->window.close_request=closing;a->ui.service=service;
    struct dm_host host={.ctx=a,.administrator=1,.begin=fake_begin,.poll=fake_poll};
    dmv_init(&a->view,&a->ui,&host);
    assert(a->ui.user==&a->view && a->window.user==a && a->view.busy);
    assert(!a->window.close_request(&a->window,a->window.user));
    du_tick(&a->ui,1);
    assert(polls && a->view.busy && !closed);
    ready=1;du_tick(&a->ui,2);
    assert(!a->view.busy && closed==1);
    assert(a->window.close_request(&a->window,a->window.user));
    du_release(&a->ui);free(pixels);free(a);
    puts("PASS diskmgmt native service context and deferred close");return 0;
}
