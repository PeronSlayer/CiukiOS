/* fx-cxrtstnw: private pointer recipe grammar. SPDX-License-Identifier: MIT */
#ifndef CIUKI_AREATEST_POINTER_H
#define CIUKI_AREATEST_POINTER_H
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
enum at_pointer_action { ATP_MOVE=1, ATP_CLICK, ATP_DOUBLE, ATP_RIGHT, ATP_DRAG, ATP_RDRAG, ATP_HOVER };
enum at_pointer_target { ATP_CAPTION=1, ATP_N, ATP_NE, ATP_E, ATP_SE, ATP_S, ATP_SW, ATP_W, ATP_NW,
    ATP_TASK, ATP_NETWORK, ATP_TRAY, ATP_START, ATP_CLIENT, ATP_CLOCK, ATP_POWER, ATP_MEDIA, ATP_SELECTION, ATP_BAR, ATP_WIDGET, ATP_CLOSE, ATP_LISTBOTTOM };
struct at_pointer { unsigned action, target; int x, y, dx, dy; unsigned dwell; };
/* action,target[,x,y for client][,dx,dy for a drag | ,milliseconds for hover].
 * Coordinates are pixels in the current session's content, never a guessed
 * screen position. Targets are resolved again for every action. */
static inline int at_pointer_parse(const char *text, struct at_pointer *p)
{
    static const char *const actions[]={"", "move", "click", "double", "right", "drag", "rdrag", "hover"};
    static const char *const targets[]={"", "caption", "n", "ne", "e", "se", "s", "sw", "w", "nw",
        "task", "network", "tray", "start", "client", "clock", "power", "media", "selection", "bar", "widget", "close", "listbottom"};
    char copy[112], *v[7]; unsigned count=0;
    if (!text || strlen(text)>=sizeof(copy)) return -1;
    strcpy(copy,text); v[count++]=copy;
    for (char *s=copy; *s; s++) if (*s==',') { if(count==7) return -1; *s=0; v[count++]=s+1; }
    if(count<2) return -1;
    memset(p,0,sizeof(*p)); p->dwell=800;
    for(unsigned k=1;k<sizeof(actions)/sizeof(*actions);k++) if(!strcmp(v[0],actions[k])) p->action=k;
    for(unsigned k=1;k<sizeof(targets)/sizeof(*targets);k++) if(!strcmp(v[1],targets[k])) p->target=k;
    if(!p->action || !p->target) return -1;
    int numbers[5];
    for(unsigned k=2;k<count;k++) {
        char *end; const char *s=v[k];
        if(*s=='-') s++;
        if(!*s || strspn(s,"0123456789")!=strlen(s) || strlen(s)>5) return -1;
        long n=strtol(v[k],&end,10);
        if(*end || n < -8192 || n>10000) return -1;
        numbers[k-2]=(int)n;
    }
    unsigned at=2;
    if(p->target==ATP_CLIENT) {
        if(count<4 || numbers[0]<0 || numbers[1]<0 || numbers[0]>8192 || numbers[1]>8192) return -1;
        p->x=numbers[0]; p->y=numbers[1]; at+=2;
    }
    if(p->target==ATP_WIDGET) {
        if(count<3 || !numbers[0])return -1;
        p->x=numbers[0];at++;
    }
    if(p->action==ATP_DRAG || p->action==ATP_RDRAG) {
        if(count!=at+2) return -1;
        p->dx=numbers[at-2]; p->dy=numbers[at-1];
        if(p->dx < -2048 || p->dx>2048 || p->dy < -2048 || p->dy>2048 || (!p->dx && !p->dy)) return -1;
    } else if(p->action==ATP_HOVER) {
        if(count!=at+1 || numbers[at-2]<100) return -1;
        p->dwell=(unsigned)numbers[at-2];
    } else if(count!=at) return -1;
    return 0;
}
/* Callbacks deliberately use the same desktop operations as hardware input.
 * Always release a pressed button, including after failed motion/cancellation. */
struct at_pointer_io {
    void *context;
    int (*move)(void *,int,int);
    int (*button)(void *,unsigned,int);
    int (*wait)(void *,unsigned);
};
/* Leave the left button held only after a completely delivered drag path.
 * The caller releases it after observing feedback, or on every cleanup path. */
static inline int at_pointer_drag_hold(int x,int y,int tox,int toy,const struct at_pointer_io *io)
{
    int e=io->move(io->context,x,y);
    if(e)return e;
    e=io->button(io->context,1,1);
    if(!e)e=io->wait(io->context,40);
    for(int n=1;n<=12 && !e;n++) {
        e=io->move(io->context,x+(tox-x)*n/12,y+(toy-y)*n/12);
        if(!e)e=io->wait(io->context,30);
    }
    if(!e)e=io->wait(io->context,150);
    if(e)(void)io->button(io->context,1,0);
    return e;
}
static inline int at_pointer_run(const struct at_pointer *p,int x,int y,const struct at_pointer_io *io)
{
    int e=io->move(io->context,x,y);
    if(e || p->action==ATP_MOVE) return e;
    if(p->action==ATP_HOVER) return io->wait(io->context,p->dwell);
    unsigned button=p->action==ATP_RIGHT || p->action==ATP_RDRAG ? 2u:1u;
    unsigned clicks=p->action==ATP_DOUBLE ? 2u:1u;
    for(unsigned k=0;k<clicks;k++) {
        e=io->button(io->context,button,1);
        if(!e) e=io->wait(io->context,40);
        if(!e && (p->action==ATP_DRAG || p->action==ATP_RDRAG)) {
            for(int n=1;n<=12 && !e;n++) {
                e=io->move(io->context,x+p->dx*n/12,y+p->dy*n/12);
                if(!e) e=io->wait(io->context,30);
            }
        }
        int release=io->button(io->context,button,0);
        if(e || release) return e ? e:release;
        if(k+1<clicks && (e=io->wait(io->context,60))) return e;
    }
    return io->wait(io->context,150);
}
#endif
