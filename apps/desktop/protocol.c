/* SPDX-License-Identifier: MIT */
#include "protocol.h"
#include "settings_catalog.h"
#include "sounds.h"
#include "high_contrast.h"
#include "appearance_spi.h"   /* fx-xprocwin round 5 */
#include <errno.h>
#include <limits.h>
#include <string.h>
/* Bounded NUL check; the freestanding Win32 user32 build of this file has
 * no memchr (lead fix 2026-10-23 after the f2-101b kernel-suite run). */
static int has_nul(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) if (!s[i]) return 1;
    return 0;
}
uint32_t desk_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
void desk_put32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (i * 8));
}
void desk_message(struct ciuki_message *m, unsigned op, unsigned n)
{
    memset(m, 0, sizeof(*m));
    m->length = n;
    m->data[0] = DESK_VERSION;
    m->data[1] = (uint8_t)op;
}
/* LAUNCH request: name, and the argument only when it is not empty. The desktop
 * parser refuses a zero-length argument field (desk_parse, DESK_LAUNCH), so an
 * empty argument must be omitted, as Files and the Help launcher do. */
int desk_launch_message(struct ciuki_message *m, uint32_t serial, const char *name, const char *argument)
{
    /* No strlen: protocol.c is also built freestanding for the Win32 user32 layer. */
    size_t t = 0, a = 0;
    while (name && name[t] && t <= DESK_TITLE_MAX) t++;
    while (argument && argument[a] && a <= DESK_ARG_MAX) a++;
    if (!t || t > DESK_TITLE_MAX || a > DESK_ARG_MAX) return -EINVAL;
    desk_message(m, DESK_LAUNCH, (unsigned)(12 + t + (a ? 4 + a : 0)));
    desk_put32(m->data + 4, serial); desk_put32(m->data + 8, (uint32_t)t);
    memcpy(m->data + 12, name, t);
    if (a) { desk_put32(m->data + 12 + t, (uint32_t)a); memcpy(m->data + 16 + t, argument, a); }
    return 0;
}
void desk_event_message(struct ciuki_message *m, unsigned op,
                        const struct ciuki_input_event *e)
{
    desk_message(m, op, 44);
    desk_put32(m->data + 4, e->sequence);
    desk_put32(m->data + 8, e->source);
    desk_put32(m->data + 12, e->generation);
    desk_put32(m->data + 16, e->type);
    desk_put32(m->data + 20, (uint32_t)e->monotonic_ns);
    desk_put32(m->data + 24, (uint32_t)(e->monotonic_ns >> 32));
    desk_put32(m->data + 28, (uint32_t)e->code);
    desk_put32(m->data + 32, (uint32_t)e->value);
    desk_put32(m->data + 36, (uint32_t)e->value2);
    desk_put32(m->data + 40, e->lost_count);
}
int desk_surface_valid(const struct ciuki_surface_info *s)
{
    if (!s || s->size != sizeof(*s) || !s->width || !s->height ||
        s->width > CIUKI_SURFACE_DIMENSION_MAX ||
        s->height > CIUKI_SURFACE_DIMENSION_MAX ||
        s->format != CIUKI_SURFACE_XRGB8888 || s->stride != s->width * 4)
        return 0;
    uint32_t n = (s->stride * s->height + 4095u) & ~4095u;
    return n <= CIUKI_SURFACE_MAX && s->allocation_bytes == n;
}
static int valid_event(unsigned op, const struct ciuki_input_event *e)
{
    if (op == DESK_KEY) {
        if (e->type==CIUKI_INPUT_CONSUMER)
            return (unsigned)e->code>=CIUKI_CONSUMER_PLAY_PAUSE && (unsigned)e->code<=CIUKI_CONSUMER_PREVIOUS &&
                e->value>=0 && e->value<=1 && e->value2>=1 && (unsigned)e->value2<=CIUKI_HID_DEVICES &&
                e->lost_count==CIUKI_HID_VERSION;

        /* fx-gamekeys: an autorepeat's value2 counts the further autorepeats
         * folded into it (abi.h CIUKI_INPUT_KEY); zero on presses/releases. */
        if (e->type == CIUKI_INPUT_KEY)
            return e->code >= 0 && e->code <= 0x200 &&
                   e->value >= 0 && e->value <= 2 && !e->lost_count &&
                   (!e->value2 || (e->value == 2 && e->value2 > 0 && e->value2 <= 0xFFFE));
        if (e->type == CIUKI_INPUT_TEXT)
            return e->code >= 0 && e->code <= 0x10ffff &&
                   !(e->code >= 0xd800 && e->code <= 0xdfff) &&
                   !e->value && !e->value2 && !e->lost_count;
        if (e->type == CIUKI_INPUT_RESYNC)
            return !e->code && e->value >= 0 && e->value <= 7 && !e->value2;
        return 0;
    }
    if (op == DESK_MOTION)
        return (e->type == CIUKI_INPUT_MOTION || e->type == CIUKI_INPUT_WHEEL || e->type == CIUKI_INPUT_HWHEEL) &&
               !e->code && !e->lost_count;
    return op == DESK_BUTTON && e->type == CIUKI_INPUT_BUTTON &&
           e->code >= 1 && e->code <= 3 && e->value >= 0 &&
           e->value <= 1 && !e->value2 && !e->lost_count;
}
/* fx-aboutui: like desk_utf8_valid, but a line feed separates the lines of a program's About text. */
static int utf8_lines_valid(const uint8_t *s, unsigned n)
{
    for (unsigned from = 0, i = 0; i <= n; i++) {
        if (i < n && s[i] != '\n') continue;
        if (!desk_utf8_valid(s + from, i - from)) return 0;
        from = i + 1;
    }
    return 1;
}
int desk_utf8_valid(const uint8_t *s, unsigned n)
{
    for (unsigned i=0;i<n;) {
        uint32_t c=s[i++], minimum=0; unsigned extra=0;
        if (c<0x80) { if (c<32 || c==127) return 0; continue; }
        if (c>=0xc2 && c<=0xdf) { c&=31; extra=1; minimum=0x80; }
        else if (c>=0xe0 && c<=0xef) { c&=15; extra=2; minimum=0x800; }
        else if (c>=0xf0 && c<=0xf4) { c&=7; extra=3; minimum=0x10000; }
        else return 0;
        if (extra>n-i) return 0;
        while (extra--) { uint32_t b=s[i++]; if ((b&0xc0)!=0x80) return 0; c=(c<<6)|(b&63); }
        if (c<minimum || c>0x10ffff || (c>=0xd800 && c<=0xdfff) ||
            (c>=0x80 && c<0xa0)) return 0;
    }
    return 1;
}
void desk_v3_message(struct ciuki_message *m, unsigned op, unsigned payload,
                     uint32_t request, uint32_t id, uint32_t generation)
{
    desk_message(m,op,DESK_V3_HEADER+payload); m->data[0]=DESK_V3_VERSION;
    desk_put32(m->data+4,request); desk_put32(m->data+8,id); desk_put32(m->data+12,generation);
}
/* G5 clipboard payload (after the 4- or 16-byte header). Every field an
 * operation does not take is zero; fds are exact. */
static int clip_parse(const uint8_t *b, unsigned n, int client, unsigned fds, struct desk_clip_wire *w)
{
    memset(w,0,sizeof(*w));
    if (client) {
        if (n<28) return 0;
        w->serial=desk_get32(b); w->op=desk_get32(b+4); w->format=desk_get32(b+8); w->flags=desk_get32(b+12);
        w->bytes=desk_get32(b+16); w->token=desk_get32(b+20); w->count=desk_get32(b+24);
        if (!w->serial || w->op<DESK_CLIP_QUERY || w->op>DESK_CLIP_DISPLAY_REPLY || w->count>DESK_CLIP_NAME_MAX || n!=28+w->count) return 0;
        unsigned want_fd=0;
        switch (w->op) {
        case DESK_CLIP_DISPLAY: case DESK_CLIP_DISPLAY_REPLY:
            if (w->count || w->bytes>DESK_CLIP_ITEM_MAX || w->format<0x309 || w->format>0x30e || w->format==0x30d) return 0;
            if (w->op==DESK_CLIP_DISPLAY && (w->flags || w->bytes!=((w->format==0x309 || w->format==0x30b) ? 24u : 8u))) return 0;
            if (w->op==DESK_CLIP_DISPLAY_REPLY && (!w->token || !w->flags)) return 0;
            want_fd=!!w->bytes; break;
        case DESK_CLIP_PUT:
            /* at most one of DELAYED, RENDERED, RENDERING (fx-explorerperf round 4); DELAYED and RENDERING carry no bytes */
            if (!w->format || w->token || w->count || (w->flags&~7u) || (w->flags&(w->flags-1)) ||
                w->bytes>DESK_CLIP_ITEM_MAX || ((w->flags&(DESK_CLIP_DELAYED|DESK_CLIP_RENDERING)) && w->bytes)) return 0;
            want_fd=w->bytes ? 1 : 0; break;
        case DESK_CLIP_GET: case DESK_CLIP_NAME:
            if (!w->format || w->flags || w->bytes || w->token || w->count) return 0;
            break;
        case DESK_CLIP_EMPTY: case DESK_CLIP_OPEN: case DESK_CLIP_RELEASE:
            if (w->format || w->flags || w->bytes || w->count) return 0;
            break;
        case DESK_CLIP_WATCH:
            if (w->format || w->flags>1 || w->bytes || w->token || w->count) return 0;
            break;
        case DESK_CLIP_REGISTER:
            if (w->format || w->flags || w->bytes || w->token || !w->count || !desk_utf8_valid(b+28,w->count) ||
                has_nul((const char *)b+28,w->count)) return 0;
            memcpy(w->name,b+28,w->count); break;
        default: /* QUERY, CLOSE */
            if (w->format || w->flags || w->bytes || w->token || w->count) return 0;
            break;
        }
        return fds==want_fd;
    }
    if (n<36) return 0;
    w->serial=desk_get32(b); w->kind=desk_get32(b+4); w->op=desk_get32(b+8); w->result=(int32_t)desk_get32(b+12);
    w->format=desk_get32(b+16); w->bytes=desk_get32(b+20); w->sequence=desk_get32(b+24); w->token=desk_get32(b+28);
    w->count=desk_get32(b+32);
    if (w->kind<DESK_CLIP_REPLY || w->kind>DESK_CLIP_WAIT || w->result>0 || w->result < -4095) return 0;
    if (w->kind==DESK_CLIP_WAIT)   /* fx-explorerperf round 4: the waiting GET's serial and format */
        return w->serial && w->op==DESK_CLIP_GET && w->format && !w->result && !w->bytes && !w->count && n==36 && !fds;
    if (w->kind==DESK_CLIP_DISPLAY_EVENT) {
        return w->serial && w->token && w->op==DESK_CLIP_DISPLAY && !w->result && !w->count && n==36 &&
            w->format>=0x309 && w->format<=0x30e && w->format!=0x30d && w->bytes<=DESK_CLIP_ITEM_MAX && fds==!!w->bytes;
    }
    if (w->kind!=DESK_CLIP_REPLY) {
        if (w->serial || w->op || w->result || w->count || n!=36 || fds) return 0;
        if (w->kind==DESK_CLIP_RENDER ? !w->format || w->bytes : w->format || w->bytes) return 0;
        return 1;
    }
    if (!w->serial || w->op<DESK_CLIP_QUERY || w->op>DESK_CLIP_DISPLAY_REPLY) return 0;
    if (w->op==DESK_CLIP_NAME) {
        if (w->count>DESK_CLIP_NAME_MAX || n!=36+w->count || !desk_utf8_valid(b+36,w->count) ||
            has_nul((const char *)b+36,w->count)) return 0;
        memcpy(w->name,b+36,w->count);
    } else {
        if (w->count>DESK_CLIP_LIST_MAX || n!=36+4*w->count || (w->count && w->op!=DESK_CLIP_QUERY)) return 0;
        for (unsigned i=0;i<w->count;i++) w->formats[i]=desk_get32(b+36+4*i);
    }
    if (w->bytes>DESK_CLIP_ITEM_MAX && w->op!=DESK_CLIP_QUERY) return 0;
    return fds==((w->op==DESK_CLIP_GET || w->op==DESK_CLIP_DISPLAY) && !w->result && w->bytes ? 1u : 0u);
}
int desk_clip_message(struct ciuki_message *m, unsigned version, int client,
                      const struct desk_clip_wire *w, int fd)
{
    uint8_t b[240]; unsigned n;
    memset(b,0,sizeof(b));
    if (client) {
        unsigned names=w->op==DESK_CLIP_REGISTER ? w->count : 0;
        if (names>DESK_CLIP_NAME_MAX) return -EINVAL;
        desk_put32(b,w->serial); desk_put32(b+4,w->op); desk_put32(b+8,w->format); desk_put32(b+12,w->flags);
        desk_put32(b+16,w->bytes); desk_put32(b+20,w->token); desk_put32(b+24,names);
        memcpy(b+28,w->name,names); n=28+names;
    } else {
        unsigned count=w->kind==DESK_CLIP_REPLY ? w->count : 0;
        unsigned extra=w->op==DESK_CLIP_NAME ? count : 4*count;
        if (count>(w->op==DESK_CLIP_NAME ? DESK_CLIP_NAME_MAX : DESK_CLIP_LIST_MAX)) return -EINVAL;
        desk_put32(b,w->serial); desk_put32(b+4,w->kind); desk_put32(b+8,w->op); desk_put32(b+12,(uint32_t)w->result);
        desk_put32(b+16,w->format); desk_put32(b+20,w->bytes); desk_put32(b+24,w->sequence); desk_put32(b+28,w->token);
        desk_put32(b+32,count);
        if (w->op==DESK_CLIP_NAME) memcpy(b+36,w->name,count);
        else for (unsigned i=0;i<count;i++) desk_put32(b+36+4*i,w->formats[i]);
        n=36+extra;
    }
    if (version==DESK_V3_VERSION) {
        if (n>240) return -EINVAL;
        desk_v3_message(m,client ? DESK_V3_CLIPBOARD : DESK_V3_CLIPBOARD_EVENT,n,client ? w->serial : 0,0,0);
        memcpy(m->data+16,b,n);
    } else {
        if (n>252) return -EINVAL;
        desk_message(m,client ? DESK_CLIPBOARD : DESK_CLIPBOARD_EVENT,4+n); m->data[0]=DESK_SHELL_VERSION;
        memcpy(m->data+4,b,n);
    }
    if (fd>=0) { m->fd_count=1; m->fds[0]=fd; }
    struct desk_packet p;
    struct ciuki_message check=*m;
    if (version!=DESK_V3_VERSION) check.data[2]=0;
    return desk_parse(&check,client,NULL,&p) ? 0 : -EINVAL;
}
void desk_clip_dims(uint32_t n, uint32_t *width, uint32_t *height)
{
    uint32_t pixels=n ? (n+3)/4 : 1;
    uint32_t w=pixels<2048 ? pixels : 2048;
    *width=w; *height=(pixels+w-1)/w;
}
/* f7-14: the lease payloads are shared by DESK_V3_LEASE/LEASE_EVENT and the
 * v2 DESK_LEASE/LEASE_EVENT of native clients. */
static int lease_request_fields(const uint8_t *b, struct desk_packet *p, int allow_carrier)
{
    p->flags=desk_get32(b); p->width=desk_get32(b+4); p->height=desk_get32(b+8); p->bpp=desk_get32(b+12);
    if (allow_carrier && p->flags==DESK_V3_LEASE_RESTORE)
        return !p->width && !p->height && !p->bpp;
    /* fx-alttab: a v3 request may carry DESK_V3_LEASE_KEEP_WINDOW; a release never does. */
    uint32_t action=allow_carrier && (p->flags&DESK_V3_LEASE_ACTION) ?
        p->flags&~(DESK_V3_LEASE_KEEP_WINDOW|DESK_V3_LEASE_CDS) : p->flags;
    if (action>(allow_carrier ? DESK_V3_LEASE_BORROW : 1u) ||
        (action==DESK_V3_LEASE_BORROW && p->flags!=DESK_V3_LEASE_BORROW) ||
        ((p->flags&DESK_V3_LEASE_CDS) && action!=1u) ||
        (!p->flags && (p->width || p->height || p->bpp)) ||
        (p->flags && (!p->width || !p->height || p->width>2048 || p->height>2048 ||
            (p->bpp!=8 && p->bpp!=16 && p->bpp!=32)))) return 0;
    return 1;
}
/* fx-ddraw8: an 8-bpp native mode is a valid grant. Windows 98 sets the
 * palettised mode itself for SetDisplayMode(640,480,8) (DirectX 6 SDK,
 * IDirectDraw::SetDisplayMode; the primary's DDPIXELFORMAT is
 * DDPF_PALETTEINDEXED8), and the desktop's mode choice (present_abi.h)
 * returns an exact 8-bpp mode first. Refusing it here dropped the program's
 * whole connection: Worms Armageddon on T23 upd12f, mode 101h 640x480x8,
 * "[user32] display phase=lease ... result=-1 error=1062" after
 * "warning check=desktop-connection-lost". */
static int lease_event_fields(const uint8_t *b, unsigned n, struct desk_packet *p)
{
    if (n!=20 && n!=72) return 0;
    p->flags=desk_get32(b); p->serial=desk_get32(b+4); p->width=desk_get32(b+8); p->height=desk_get32(b+12); p->bpp=desk_get32(b+16);
    if (p->flags>3 || !p->serial || !p->width || !p->height || p->width>2048 || p->height>2048 ||
        (p->bpp!=8 && p->bpp!=16 && p->bpp!=32)) return 0;
    if (n==72) {
        p->lease=(struct desk_lease_tuple){.token=desk_get32(b+20),.generation=desk_get32(b+24),
            .mode=desk_get32(b+28),.scale=desk_get32(b+32),
            .surface={desk_get32(b+36),desk_get32(b+40),desk_get32(b+44),desk_get32(b+48),desk_get32(b+52)},
            .native_width=desk_get32(b+56),.native_height=desk_get32(b+60),.native_bpp=desk_get32(b+64)};
        p->result=(int32_t)desk_get32(b+68);
        if (p->result>0 || p->result < -4095) return 0;
        if (p->flags==1 && (!p->lease.token || !p->lease.generation ||
            !p->lease.scale || p->lease.scale>3 || p->lease.mode>65535 ||
            p->lease.surface.width!=p->width || p->lease.surface.height!=p->height ||
            p->lease.surface.format<1 || p->lease.surface.format>4 ||
            p->lease.native_width<p->width*p->lease.scale ||
            p->lease.native_height<p->height*p->lease.scale ||
            (p->lease.native_bpp!=8 && p->lease.native_bpp!=16 && p->lease.native_bpp!=32) ||
            p->result)) return 0;
    }
    return 1;
}
/* fx-notify: n bytes of printable UTF-8 (line breaks only where allowed),
 * copied with a terminator into out (sized for the field maxima). */
static int notify_text(const uint8_t *b, unsigned n, char *out, int lines)
{
    if (n && !desk_utf8_valid(b,n)) return 0;
    for (unsigned i=0;i<n;i++) {
        if ((b[i]<32 && !(lines && b[i]==10)) || b[i]==127) return 0;
        out[i]=(char)b[i];
    }
    out[n]=0;
    return 1;
}
static int notify_parse(const uint8_t *b, unsigned len, int client, struct desk_packet *p)
{
    if (client != (p->opcode==DESK_NOTIFY) || len<8) return 0;
        p->serial=desk_get32(b); p->flags=desk_get32(b+4);
        if (!p->serial) return 0;
        if (p->opcode==DESK_NOTIFY_EVENT) {
            if (len<16) return 0;
            p->values[0]=desk_get32(b+8); p->count=desk_get32(b+12);
            if ((p->flags!=DESK_NOTIFY_ACTION_INVOKED && p->flags!=DESK_NOTIFY_CLOSED) || p->count>DESK_NOTIFY_KEY_MAX ||
                len!=16+p->count || !notify_text(b+16,p->count,p->title,0)) return 0;
            if (p->flags==DESK_NOTIFY_CLOSED ? p->values[0]<1 || p->values[0]>4 || p->count :
                p->values[0]!=255 && p->values[0]>1) return 0;
            return 1;
        }
        switch (p->flags) {
        case DESK_NOTIFY_HEAD: {
            if (len<32) return 0;
            p->values[0]=desk_get32(b+8); p->x=(int32_t)desk_get32(b+12); p->values[1]=desk_get32(b+16);
            p->values[2]=desk_get32(b+20);
            unsigned app=desk_get32(b+24), icon=desk_get32(b+28), category=len>=36 ? desk_get32(b+32) : 0;
            if (len<36 || p->values[0]>2 || p->x< -1 || p->x>DESK_NOTIFY_TIMEOUT_MAX || (p->values[2]&~DESK_NOTIFY_FLAGS) ||
                app>DESK_NOTIFY_APP_MAX || icon>DESK_NOTIFY_ICON_MAX || category>DESK_NOTIFY_CATEGORY_MAX ||
                len!=36+app+icon+category) return 0;
            if (!notify_text(b+36,app,p->title,0) || !notify_text(b+36+app,icon,p->argument,0) ||
                !notify_text(b+36+app+icon,category,p->tooltip,0)) return 0;
            for (unsigned i=0;i<icon;i++) {   /* a Tango icon name: no paths */
                char ch=p->argument[i];
                if (!((ch>='a' && ch<='z') || (ch>='0' && ch<='9') || ch=='-' || ch=='_' || ch=='.')) return 0;
            }
            break;
        }
        case DESK_NOTIFY_SUMMARY:
            if (len<12) return 0;
            p->count=desk_get32(b+8);
            if (!p->count || p->count>DESK_NOTIFY_SUMMARY_MAX || len!=12+p->count || !notify_text(b+12,p->count,p->title,0)) return 0;
            break;
        case DESK_NOTIFY_BODY: {
            if (len<20) return 0;
            p->index=desk_get32(b+8); p->count=desk_get32(b+12); unsigned bytes=desk_get32(b+16);
            if (!p->count || p->count>DESK_NOTIFY_BODY_MAX || !bytes || bytes>DESK_NOTIFY_CHUNK || p->index>=p->count ||
                bytes>p->count-p->index || len!=20+bytes || !notify_text(b+20,bytes,p->argument,1)) return 0;
            p->width=bytes;
            break;
        }
        case DESK_NOTIFY_ACTION: {
            if (len<20) return 0;
            p->index=desk_get32(b+8); unsigned key=desk_get32(b+12), label=desk_get32(b+16);
            if (p->index>1 || !key || key>DESK_NOTIFY_KEY_MAX || !label || label>DESK_NOTIFY_LABEL_MAX || len!=20+key+label ||
                !notify_text(b+20,key,p->title,0) || !notify_text(b+20+key,label,p->tooltip,0)) return 0;
            break;
        }
        case DESK_NOTIFY_SHOW: case DESK_NOTIFY_CLOSE:
            if (len!=8) return 0;
            break;
        default: return 0;
        }
        return 1;
}
/* fx-deskaccel SCROLL: rectangle and translation, both inside the surface. */
static int scroll_parse(const uint8_t *b, const struct ciuki_surface_info *s, struct desk_packet *p)
{
    if (!desk_surface_valid(s)) return 0;
    p->x=(int32_t)desk_get32(b); p->y=(int32_t)desk_get32(b+4);
    p->width=desk_get32(b+8); p->height=desk_get32(b+12);
    p->scroll_dx=(int32_t)desk_get32(b+16); p->scroll_dy=(int32_t)desk_get32(b+20);
    int32_t dx=p->scroll_dx, dy=p->scroll_dy;
    if (p->x<0 || p->y<0 || !p->width || !p->height || p->width>s->width || p->height>s->height ||
        (uint32_t)p->x>s->width-p->width || (uint32_t)p->y>s->height-p->height ||
        dx<-DESK_SCROLL_MAX || dx>DESK_SCROLL_MAX || dy<-DESK_SCROLL_MAX || dy>DESK_SCROLL_MAX || (!dx && !dy)) return 0;
    /* The source rectangle (x - dx, y - dy, w, h) lies inside the surface. */
    int64_t sx=(int64_t)p->x-dx, sy=(int64_t)p->y-dy;
    return sx>=0 && sy>=0 && sx+p->width<=s->width && sy+p->height<=s->height;
}
/* fx-glwindow GPU_WINDOW / GPU_WINDOW_EVENT payloads (protocol.h), the same
 * after the v2 serial and after the v3 header. */
static int gpu_window_fields(const uint8_t *b, unsigned n, int client,
                             const struct ciuki_surface_info *s, struct desk_packet *p)
{
    if (client) {
        if (n!=20) return 0;
        p->flags=desk_get32(b); p->x=(int32_t)desk_get32(b+4); p->y=(int32_t)desk_get32(b+8);
        p->width=desk_get32(b+12); p->height=desk_get32(b+16);
        if (p->flags>2) return 0;
        if (p->flags!=1) return !p->x && !p->y && !p->width && !p->height;
        return desk_surface_valid(s) && p->x>=0 && p->y>=0 && p->width && p->height &&
            p->width<=4096 && p->height<=4096 && (uint32_t)p->x<=s->width && (uint32_t)p->y<=s->height &&
            p->width<=s->width-(uint32_t)p->x && p->height<=s->height-(uint32_t)p->y;
    }
    if (n!=24) return 0;
    p->flags=desk_get32(b); p->index=desk_get32(b+4); p->values[0]=desk_get32(b+8);
    p->width=desk_get32(b+12); p->height=desk_get32(b+16); p->result=(int32_t)desk_get32(b+20);
    if (p->flags>1 || p->result>0 || p->result<-4095) return 0;
    if (p->flags) return p->index && p->values[0] && p->width && p->height && !p->result;
    return !p->index && !p->values[0] && !p->width && !p->height;
}
static int v3_parse(const struct ciuki_message *m, int client,
                    const struct ciuki_surface_info *s, struct desk_packet *p)
{
    if (m->length<16 || m->length>256 || m->data[3] || m->fd_count>1) return 0;
    if (m->data[2] && !(client && m->data[1]==DESK_HELLO && m->data[2]==DESK_V3_SESSION_MINOR)) return 0;
    for (unsigned k=m->length;k<256;k++) if (m->data[k]) return 0;
    for (unsigned k=m->fd_count;k<4;k++) if (m->fds[k]) return 0;
    if (m->fd_count && m->fds[0]<0) return 0;
    memset(p,0,sizeof(*p)); p->opcode=m->data[1];
    p->request=desk_get32(m->data+4); p->window_id=desk_get32(m->data+8); p->generation=desk_get32(m->data+12);
    const uint8_t *b=m->data+16; unsigned n=m->length-16, expected=0, fd=0;
    if (p->opcode==DESK_HELLO) return client && !n && !m->fd_count && !p->window_id && !p->generation && !p->request;
    if (p->opcode==DESK_V3_SHELL_READY)
        return !client && !n && !m->fd_count && !p->window_id && !p->generation && !p->request;
    if (p->opcode==DESK_V3_CLIPBOARD || p->opcode==DESK_V3_CLIPBOARD_EVENT) {
        if (p->window_id || p->generation || client!=(p->opcode==DESK_V3_CLIPBOARD) ||
            !clip_parse(b,n,client,m->fd_count,&p->clip)) return 0;
        return client ? p->request==p->clip.serial : !p->request;
    }
    if(p->opcode==DESK_V3_CONTRAST) {
        if(client || n!=8 || m->fd_count || p->window_id || p->generation || p->request) return 0;
        p->flags=desk_get32(b); p->index=desk_get32(b+4);
        return p->flags<=0x7f && p->index<HC_COUNT;
    }
    if(p->opcode==DESK_V3_ABOUT_CLOSED)   /* fx-aboutui round 4: server to client, the token of the request it closes */
        return !client && !n && !m->fd_count && !p->window_id && !p->generation && p->request;
    if ((!p->window_id || !p->generation) && !((p->opcode==DESK_ACCESS_SUBSCRIBE || p->opcode==DESK_ACCESS_PUBLISH || p->opcode==DESK_ACCESS_EVENT || p->opcode==DESK_ACCESS_LISTENERS || p->opcode==DESK_INPUT_SETTINGS || p->opcode==DESK_INPUT_STATE || p->opcode==DESK_REGIONAL || p->opcode==DESK_REGIONAL_CHANGED || p->opcode==DESK_SETTING_CHANGED || p->opcode==DESK_SYSCOLORS || p->opcode==DESK_HOTKEY || p->opcode==DESK_HOTKEY_PRESSED || p->opcode==DESK_V3_RESULT || p->opcode==DESK_V3_THREAD_INPUT || p->opcode==DESK_V3_THREAD_EVENT || p->opcode==DESK_V3_FOREGROUND || p->opcode==DESK_V3_WINDOW_AT || p->opcode==DESK_APPEARANCE_SPI || (client && p->opcode==DESK_LAUNCH)) && !p->window_id && !p->generation)) return 0;
    switch (p->opcode) {
    case DESK_LAUNCH:
        /* v3 launch: byte count followed by one argument. G15B: Win32's
         * existing v3 transport requests the native Help viewer with a Help
         * argument. G26: a URL (http://, https://, file:/// or about:) asks the
         * desktop to open NetSurf; the desktop fixes the program, the sender
         * must be NetSurf. */
        {
        int about = n>4+11 && !strncmp((const char *)(b+4),"ciukiabout:",11);
        if (!client || n<4 || n>4+DESK_ARG_MAX || desk_get32(b)!=n-4 || !(about ? utf8_lines_valid(b+4,n-4) : desk_utf8_valid(b+4,n-4))) return 0;
        }
        memcpy(p->argument,b+4,n-4);
        /* fx-aboutui: ShellAbout from a Win32 program, "ciukiabout:<name>[\n<text>]" (not "about:", which is NetSurf's). */
        if (n>4+11 && !strncmp(p->argument,"ciukiabout:",11)) {
            p->count=n-4; memcpy(p->title,"about",6);
            /* round 4: a ShellAbout with hWnd NULL carries its hIcon (one 32 x 32 surface) in the request itself. */
            if (m->fd_count) { if (!desk_surface_valid(s) || s->width!=32 || s->height!=32) return 0; fd=1; }
        }
        else if (n>4 && (!strncmp(p->argument,"http://",7) || !strncmp(p->argument,"https://",8) ||
                    !strncmp(p->argument,"file:///",8) || !strncmp(p->argument,"about:",6))) {
            p->count=n-4; memcpy(p->title,"netsurf",8);
        } else memcpy(p->title,"help",5);
        expected=n; break;
    case DESK_ACCESS_SUBSCRIBE:
        if (!client || n!=4 || m->fd_count || p->window_id || p->generation || desk_get32(b)>1) return 0;
        p->flags=desk_get32(b); expected=4; break;
    case DESK_ACCESS_PUBLISH: case DESK_ACCESS_EVENT:
        if (n!=28 || m->fd_count || p->window_id || p->generation || (!client && p->request) ||
            client!=(p->opcode==DESK_ACCESS_PUBLISH) || !desk_get32(b)) return 0;
        for (unsigned k=0;k<7;k++) p->access_event[k]=desk_get32(b+4*k);
        expected=28; break;
    case DESK_V3_WINDOW_AT:   /* fx-xprocwin round 2 (protocol.h) */
        if ((client ? n!=8u && n!=12u : n!=12u) || m->fd_count || p->window_id || p->generation || !p->request) return 0;
        /* fx-wormsmouse round 7: an optional third word, the window the answer lies below (protocol.h) */
        if (client) { p->x=(int32_t)desk_get32(b); p->y=(int32_t)desk_get32(b+4); p->values[0]=n==12u ? desk_get32(b+8) : 0; }
        else { p->values[0]=desk_get32(b); p->values[1]=desk_get32(b+4); if (desk_get32(b+8)) return 0; }
        expected=n; break;
    case DESK_V3_FOREGROUND:   /* fx-xprocwin round 2 (protocol.h) */
        if (n!=(client ? 16u : 12u) || m->fd_count || p->window_id || p->generation) return 0;
        p->index=desk_get32(b); p->values[0]=desk_get32(b+4); p->flags=desk_get32(b+8); p->values[1]=client ? desk_get32(b+12) : 0;
        /* A one-way menu-mode notice has no reply; queries and every
         * other foreground operation still require a request token. */
        if (!p->request && (!client || p->index!=DESK_FG_MENU)) return 0;
        if (client ? (!p->index || p->index>DESK_FG_MAY || (p->index!=DESK_FG_SET_TIMEOUT && p->index!=DESK_FG_SET_FLASH && p->flags) ||
                      (p->flags&~1u) || (p->index!=DESK_FG_FOR && p->index!=DESK_FG_MENU && p->index!=DESK_FG_MAY && p->values[1]) ||
                      (p->index==DESK_FG_MAY && (p->values[0] || !p->values[1])) ||   /* fx-hlreturn round 3: hwnd only */
                      (p->index==DESK_FG_MENU && p->values[0]>1))
                   : p->flags>1) return 0;
        expected=n; break;
    case DESK_APPEARANCE_SPI: {   /* fx-xprocwin round 5 (protocol.h, appearance_spi.h) */
        _Static_assert(DESK_APPEARANCE_SPI_BYTES==AP_SPI_BYTES,"appearance write extent");
        _Static_assert(AP_SPI_BYTES<=sizeof(p->appearance),"appearance write storage");
        struct ap_spi write;
        if (!client || m->fd_count || p->window_id || p->generation || !p->request || !ap_spi_decode(&write,b,n)) return 0;
        p->flags=write.flags; p->index=write.action; memcpy(p->appearance,b,AP_SPI_BYTES);
        expected=n; break;
    }
    case DESK_ACCESS_LISTENERS:   /* fx-t23logs X1: server to client, listening 0/1 */
        if (client || n!=4 || m->fd_count || p->window_id || p->generation || p->request || desk_get32(b)>1) return 0;
        p->flags=desk_get32(b); expected=4; break;
    case DESK_INPUT_SETTINGS:
        if (!client || n<12 || n>28 || (n&3) || m->fd_count) return 0;
        p->index=desk_get32(b);p->values[0]=desk_get32(b+4);p->flags=desk_get32(b+8);
        p->count=1+(n-12)/4;
        if (p->count>1 && !((p->index==DESK_INPUT_FILTER && p->count==5) ||
            (p->index==DESK_INPUT_MOUSE_KEYS && p->count==4) || (p->index==DESK_INPUT_TIMEOUT && p->count==2) ||
            (p->index==DESK_INPUT_MOUSE_THRESHOLD1 && p->count==3))) return 0;
        p->input_settings[0]=p->values[0];
        for (unsigned k=1;k<p->count;k++) p->input_settings[k]=desk_get32(b+8+k*4);
        if(p->index>DESK_INPUT_VALUES || (p->flags&~(3u|DESK_INPUT_APPEARANCE|DESK_INPUT_ACCESS|DESK_INPUT_MOUSE|DESK_INPUT_THREAD_LAYOUT)) ||
            ((p->flags&DESK_INPUT_THREAD_LAYOUT) && (p->index!=DESK_INPUT_LAYOUT || p->count!=1 ||
                !p->window_id || p->flags!=DESK_INPUT_THREAD_LAYOUT)) ||
            ((p->flags&(DESK_INPUT_APPEARANCE|DESK_INPUT_ACCESS|DESK_INPUT_MOUSE)) && (p->index || p->values[0]))) return 0;
        expected=n;break;
    case DESK_REGIONAL:
        /* fx-gap61 w32r3: field index and a 48-byte NUL-padded printable ASCII value (REG_VALUE). */
        if (!client || n!=52 || m->fd_count || !p->request) return 0;
        p->index=desk_get32(b);
        if (p->index>=DESK_REGIONAL_FIELDS) return 0;
        {   /* printable ASCII, a NUL inside the 48 bytes, zero padding after it */
            unsigned k=0;
            while (k<48 && b[4+k]) { if (b[4+k]<32 || b[4+k]>126) return 0; k++; }
            if (k==48) return 0;
            for (; k<48; k++) if (b[4+k]) return 0;
        }
        memcpy(p->title,b+4,48); p->title[48]=0;
        expected=52; break;
    case DESK_HOTKEY:
        /* fx-gap61 w32r4: op, window, id, modifiers, virtual key, thread (protocol.h). */
        if (!client || n!=24 || m->fd_count || !p->request) return 0;
        p->flags=desk_get32(b); p->index=desk_get32(b+4); p->values[0]=desk_get32(b+8);
        p->values[1]=desk_get32(b+12); p->values[2]=desk_get32(b+16); p->count=desk_get32(b+20);
        if (p->flags>1 || (p->values[1]&~0x400fu) || !p->count || (p->flags && (!p->values[2] || p->values[2]>254)))
            return 0;
        expected=24; break;
    case DESK_GPU_WINDOW:
        if (!client || m->fd_count || !p->request || !gpu_window_fields(b,n,1,s,p)) return 0;
        expected=20; break;
    case DESK_GPU_WINDOW_EVENT:
        if (client || m->fd_count || !gpu_window_fields(b,n,0,s,p)) return 0;
        expected=24; break;
    case DESK_HOTKEY_PRESSED:
        if (client || n!=16 || m->fd_count || p->request) return 0;
        p->index=desk_get32(b); p->values[0]=desk_get32(b+4); p->values[1]=desk_get32(b+8); p->count=desk_get32(b+12);
        if (!p->count || (p->values[1]&0xfff0u) || !(p->values[1]>>16) || (p->values[1]>>16)>254) return 0;
        expected=16; break;
    case DESK_REGIONAL_CHANGED:
        if (client || n!=4 || m->fd_count || p->request) return 0;
        p->index=desk_get32(b); if (p->index>=DESK_REGIONAL_FIELDS) return 0;
        expected=4; break;
    case DESK_SETTING_CHANGED:   /* fx-sshchk round 5: section, flags (v3: changes only), value */
        /* fx-sshchk round 6: also program to desktop, a request (a Win32 program broadcast
         * WM_SETTINGCHANGE for the section): no value, the desktop reads the store itself. */
        if (n!=12 || m->fd_count || (client ? !p->request : p->request) || p->window_id || p->generation) return 0;
        p->index=desk_get32(b); p->flags=desk_get32(b+4); p->values[0]=desk_get32(b+8);
        if (p->index<1 || p->index>DESK_SETTING_LAST || p->flags!=DESK_SETTING_NOTIFY || !desk_setting_value_valid(p->index,p->values[0])) return 0;
        if (client && p->index==DESK_SETTING_SHELLSTATE && p->values[0]) return 0;   /* the desktop reads the store itself */
        expected=12; break;
    case DESK_SYSCOLORS: {   /* fx-sshchk round 8: SetSysColors, session overlay (protocol.h) */
        _Static_assert(DESK_SYSCOLORS_COUNT<=DESK_INPUT_VALUES,"overlay values fit input_settings");
        if (n!=DESK_SYSCOLORS_BYTES || m->fd_count || (client ? !p->request : p->request) || p->window_id || p->generation) return 0;
        p->flags=desk_get32(b); p->index=desk_get32(b+4);
        if ((p->flags|p->index)&~DESK_SYSCOLORS_MASK || (p->flags&p->index) || (!client && p->index)) return 0;
        for (unsigned k=0;k<DESK_SYSCOLORS_COUNT;k++) {
            uint32_t value=desk_get32(b+8+4*k);
            if (value>0xffffffu || (value && !(p->flags&(1u<<k)))) return 0;
            p->input_settings[k]=value;
        }
        expected=DESK_SYSCOLORS_BYTES; break;
    }
    case DESK_INPUT_STATE: {
        if(client || m->fd_count)return 0;
        unsigned values=(n==DESK_INPUT_LEGACY_VALUES*4+8 || n==DESK_INPUT_LEGACY_VALUES*4+16+DESK_APPEARANCE_PART_BYTES) ? DESK_INPUT_LEGACY_VALUES :
            (n==DESK_INPUT_V2_VALUES*4+8 || n==DESK_INPUT_V2_VALUES*4+16+DESK_APPEARANCE_PART_BYTES) ? DESK_INPUT_V2_VALUES : DESK_INPUT_VALUES;
        if(n!=values*4+8 && n!=values*4+16+DESK_APPEARANCE_PART_BYTES)return 0;
        p->count=values;
        for(unsigned k=0;k<values;k++)p->input_settings[k]=desk_get32(b+4*k);
        p->index=desk_get32(b+values*4);p->flags=desk_get32(b+values*4+4);
        if(n!=values*4+8) {
            const uint8_t *appearance=b+values*4+8;
            p->appearance_serial=desk_get32(appearance);p->appearance_part=desk_get32(appearance+4);
            if(!p->appearance_serial || p->appearance_part>=DESK_APPEARANCE_PARTS)return 0;
            memcpy(p->appearance,appearance+8,DESK_APPEARANCE_PART_BYTES);
        }
        expected=n;break;
    }
    case DESK_V3_TRAY_ICON:
        if (!client || n<20) return 0;
        p->flags=desk_get32(b); p->index=desk_get32(b+4);
        p->style=desk_get32(b+8); p->serial=desk_get32(b+12); p->count=desk_get32(b+16);
        if (p->flags>2 || (p->style&~7u) || p->count>127 || n!=20+p->count ||
            !desk_utf8_valid(b+20,p->count) || (!(p->style&4u) && p->count) ||
            (!(p->style&1u) && p->serial) || (p->flags==2 && (p->style || p->serial || p->count))) return 0;
        memcpy(p->tooltip,b+20,p->count);
        fd=!!(p->style&2u);
        if (fd && (!desk_surface_valid(s) || s->width!=16 || s->height!=16)) return 0;
        expected=n; break;
    case DESK_NOTIFY: case DESK_NOTIFY_EVENT:   /* fx-notify: the v2 payload after the v3 header */
        if (m->fd_count || !notify_parse(b,n,client,p)) return 0;
        expected=n; break;
    case DESK_V3_TRAY_BALLOON:
        if (!client || n<16) return 0;
        p->index=desk_get32(b); p->count=desk_get32(b+4); p->flags=desk_get32(b+8);
        p->serial=desk_get32(b+12)&0xffffu; p->style=desk_get32(b+12)>>16;
        if (p->count>63 || p->flags>159 || n!=16+p->count+p->flags ||
            !desk_utf8_valid(b+16,p->count) || !desk_utf8_valid(b+16+p->count,p->flags) ||
            p->serial<10000 || p->serial>30000 || p->style>3) return 0;
        memcpy(p->title,b+16,p->count); memcpy(p->argument,b+16+p->count,p->flags);
        expected=n; break;
    case DESK_V3_SYSTEM_MENU:
        if (client || n!=8) return 0;
        p->x=(int32_t)desk_get32(b);p->y=(int32_t)desk_get32(b+4);
        expected=8;break;
    case DESK_V3_TRAY_EVENT:
        if (client || n!=20) return 0;
        p->index=desk_get32(b); p->serial=desk_get32(b+4); p->flags=desk_get32(b+8);
        p->x=(int32_t)desk_get32(b+12); p->y=(int32_t)desk_get32(b+16);
        if (!p->serial) return 0;
        expected=20; break;
    case DESK_V3_WINDOW_ICON:
        if (!client || n!=4) return 0;
        p->index=desk_get32(b);
        if (p->index!=0 && p->index!=16 && p->index!=32 && p->index!=(32u|DESK_V3_ICON_ABOUT)) return 0;
        fd=p->index!=0;
        if (fd && (!desk_surface_valid(s) || s->width!=(p->index&~DESK_V3_ICON_ABOUT) || s->height!=(p->index&~DESK_V3_ICON_ABOUT))) return 0;
        expected=4; break;
    case DESK_V3_FLASH:
        if (!client || (n!=4 && n!=8 && n!=12)) return 0;
        p->flags=desk_get32(b);
        if (n<=8) {
            if (p->flags>1 || (n==8 && desk_get32(b+4))) return 0;
            p->index=n==8 ? 2 : 0;
        }
        else {
            if ((p->flags&~DESK_FLASH_MASK) ||
                ((p->flags&8u) && !(p->flags&DESK_FLASH_TIMER))) return 0;
            p->index=1; p->count=desk_get32(b+4); p->values[0]=desk_get32(b+8);
        }
        expected=n; break;
    case DESK_ACCEPT_FILES:
        if (!client || n!=4 || (p->flags=desk_get32(b))>1) return 0;
        expected=4; break;
    case DESK_DROP_FILES:
        if (client || n!=12 || !(p->serial=desk_get32(b))) return 0;
        p->x=(int32_t)desk_get32(b+4); p->y=(int32_t)desk_get32(b+8);
        expected=12; fd=1; break;
    case DESK_POWER_EVENT:
        if (client || n!=12) return 0;
        p->serial=desk_get32(b);p->index=desk_get32(b+4);p->flags=desk_get32(b+8);
        if (!p->serial || p->index>18 || p->flags>1) return 0;
        expected=12;break;
    case DESK_POWER_REPLY:
        if (!client || n!=8) return 0;
        p->serial=desk_get32(b);p->flags=desk_get32(b+4);
        if (p->flags>2 || (!p->serial && p->flags!=1)) return 0;
        expected=8;break;
    case DESK_CREATE_WINDOW:
        if (!client || n<36) return 0;
        p->style=desk_get32(b); p->owner=desk_get32(b+4); p->owner_generation=desk_get32(b+8);
        p->x=(int32_t)desk_get32(b+12); p->y=(int32_t)desk_get32(b+16);
        p->width=desk_get32(b+20); p->height=desk_get32(b+24); p->scale=desk_get32(b+28);
        p->count=desk_get32(b+32);
        if (p->count>DESK_TITLE_MAX || (n!=36+p->count && n!=44+p->count) || !desk_utf8_valid(b+36,p->count) ||
            (p->style&~(DESK_V3_STYLES|DESK_OWNED_NOACTIVATE)) || (p->style&3)>DESK_V3_TOOL ||
            ((p->style&DESK_OWNED_NOACTIVATE) && (!p->owner || (p->style&3)!=DESK_V3_POPUP ||
                (p->style&(DESK_V3_MODAL|DESK_V3_DESKTOP)))) ||
            ((p->style&DESK_V3_DESKTOP) && ((p->style&3)!=DESK_V3_POPUP || (p->style&(DESK_V3_TOPMOST|DESK_V3_MODAL)))) ||
            ((p->style&DESK_V3_POPUP_BITS) && ((p->style&3)!=DESK_V3_POPUP || (p->style&DESK_V3_DESKTOP))) ||
            ((p->style&DESK_V3_TIP) && ((p->style&3)!=DESK_V3_POPUP || (p->style&(DESK_V3_DESKTOP|DESK_V3_MODAL)))) ||
            (!!p->owner != !!p->owner_generation) || ((p->style&DESK_V3_MODAL) && !p->owner)) return 0;
        if (n==44+p->count) {
            if (desk_get32(b+36+p->count)!=DESK_V3_CREATE_STATE_VERSION) return 0;
            p->flags=desk_get32(b+40+p->count);
            if (p->flags>3) return 0;
        }
        memcpy(p->title,b+36,p->count); fd=1; expected=n; break;
    case DESK_V3_SIZEMOVE:
        /* fx-w32resize: flags = phase; server: index = edge, style = flags;
         * client: serial = the applied CONFIGURE. Never a request. */
        if (p->request || m->fd_count) return 0;
        p->flags=desk_get32(b);
        if (client) {
            if (n!=8 || p->flags!=DESK_SIZEMOVE_ACK || !(p->serial=desk_get32(b+4))) return 0;
            expected=8; break;
        }
        if (n!=12 || (p->flags!=DESK_SIZEMOVE_BEGIN && p->flags!=DESK_SIZEMOVE_END)) return 0;
        p->index=desk_get32(b+4); p->style=desk_get32(b+8);
        if (p->index>8 || (p->style&~(DESK_SIZEMOVE_FULL|DESK_SIZEMOVE_KEYBOARD|DESK_SIZEMOVE_CANCELLED)) ||
            (p->flags==DESK_SIZEMOVE_BEGIN && (p->style&DESK_SIZEMOVE_CANCELLED))) return 0;
        expected=12; break;
    case DESK_V3_TRACK_OUTLINE:
        if (!client || n!=20) return 0;
        p->flags=desk_get32(b);p->x=(int32_t)desk_get32(b+4);p->y=(int32_t)desk_get32(b+8);
        p->width=desk_get32(b+12);p->height=desk_get32(b+16);
        if(p->flags>1 || p->x < -8192 || p->x>8192 || p->y < -8192 || p->y>8192 ||
           !p->width || p->width>8192 || !p->height || p->height>8192)return 0;
        expected=20;break;
    case DESK_V3_PLACE:
        if (!client || n!=28) return 0;
        p->x=(int32_t)desk_get32(b); p->y=(int32_t)desk_get32(b+4);
        p->width=desk_get32(b+8); p->height=desk_get32(b+12); p->scale=desk_get32(b+16);
        p->flags=desk_get32(b+20); p->style=desk_get32(b+24);
        if (((p->style&DESK_OWNED_NOACTIVATE) && ((p->style&3)!=DESK_V3_POPUP ||
                (p->style&(DESK_V3_MODAL|DESK_V3_DESKTOP)))) ||
            (p->flags>3 && p->flags!=DESK_V3_PLACE_MODE && p->flags!=(3u|DESK_V3_PLACE_MODE)) /* fx-hlreturn rounds 6-7: the mode bit on states 0 and 3 */ ||
            (p->style&~(DESK_V3_STYLES|DESK_OWNED_NOACTIVATE)) || (p->style&3)>DESK_V3_TOOL ||
            ((p->style&DESK_V3_DESKTOP) && ((p->style&3)!=DESK_V3_POPUP || (p->style&(DESK_V3_TOPMOST|DESK_V3_MODAL)))) ||
            ((p->style&DESK_V3_POPUP_BITS) && ((p->style&3)!=DESK_V3_POPUP || (p->style&DESK_V3_DESKTOP))) ||
            ((p->style&DESK_V3_TIP) && ((p->style&3)!=DESK_V3_POPUP || (p->style&(DESK_V3_DESKTOP|DESK_V3_MODAL))))) return 0;
        expected=28; break;
    case DESK_V3_LIMITS:
        if (!client || n!=16) return 0;
        p->min_width=desk_get32(b); p->min_height=desk_get32(b+4); p->max_width=desk_get32(b+8); p->max_height=desk_get32(b+12);
        if (p->min_width>2048 || p->min_height>2048 || p->max_width>2048 || p->max_height>2048 ||
            (p->max_width && p->min_width>p->max_width) || (p->max_height && p->min_height>p->max_height)) return 0;
        expected=16; break;
    case DESK_V3_LAUNCH: {
        if (!client || n<8) return 0;
        p->count=desk_get32(b);
        if (!p->count || p->count>DESK_TITLE_MAX || n<8+p->count || !desk_utf8_valid(b+4,p->count)) return 0;
        memcpy(p->title,b+4,p->count);
        unsigned arg_n=desk_get32(b+4+p->count);
        if (arg_n>DESK_ARG_MAX || n!=8+p->count+arg_n || !desk_utf8_valid(b+8+p->count,arg_n)) return 0;
        memcpy(p->argument,b+8+p->count,arg_n);
        expected=n; break;
    }
    case DESK_V3_WIN32_HWND:
        if(!client || (n!=4 && n!=8) || !(p->flags=desk_get32(b)))return 0;
        if(n==8 && !(p->index=desk_get32(b+4)))return 0;
        expected=n;break;
    case DESK_TEXT_CARET:
        if (!client || n!=16) return 0;
        p->x=(int32_t)desk_get32(b); p->y=(int32_t)desk_get32(b+4);
        p->width=desk_get32(b+8); p->height=desk_get32(b+12);
        if (p->x < -32768 || p->x > 32767 || p->y < -32768 || p->y > 32767 ||
            p->width>2048 || p->height>2048 || (!!p->width != !!p->height) ||
            (!p->width && (p->x || p->y))) return 0;
        expected=16; break;
    case DESK_V3_SOUND:
        if(!client || n!=4 || (p->flags=desk_get32(b))>=32)return 0;
        expected=4;break;
    case DESK_V3_WINDOW_ORDER:
        if (!client || n!=20) return 0;
        p->flags=desk_get32(b); p->index=desk_get32(b+4); p->serial=desk_get32(b+8);
        p->owner=desk_get32(b+12); p->owner_generation=desk_get32(b+16);
        if (!p->flags || (p->flags&~3u) ||
            (!(p->flags&DESK_V3_ORDER_Z) && (p->index || p->serial)) ||
            (!(p->flags&DESK_V3_ORDER_OWNER) && (p->owner || p->owner_generation)) ||
            (!!p->owner != !!p->owner_generation)) return 0;
        if (p->flags&DESK_V3_ORDER_Z) {
            if (!p->index || p->index>=DESK_V3_ORDER_NOTOPMOST) {
                if (p->serial) return 0;
            } else if (!p->serial) return 0;
        }
        expected=20; break;
    case DESK_V3_RESIZE:
        if (!client || n!=12) return 0;
        p->width=desk_get32(b); p->height=desk_get32(b+4); p->serial=desk_get32(b+8);
        if (!p->serial) return 0;
        expected=12; fd=1; break;
    case DESK_SCROLL:
        if (!client || n!=DESK_SCROLL_BYTES || !scroll_parse(b,s,p)) return 0;
        expected=DESK_SCROLL_BYTES; break;
    case DESK_DAMAGE: case DESK_V3_PRESENT:
        if (!client || n!=16 || !desk_surface_valid(s)) return 0;
        p->x=(int32_t)desk_get32(b); p->y=(int32_t)desk_get32(b+4);
        p->width=desk_get32(b+8); p->height=desk_get32(b+12);
        if (p->x<0 || p->y<0 || (unsigned)p->x>s->width || (unsigned)p->y>s->height ||
            p->width>s->width-(unsigned)p->x || p->height>s->height-(unsigned)p->y) return 0;
        expected=16; break;
    case DESK_SET_TITLE: case DESK_V3_CRASH: {
        unsigned offset=p->opcode==DESK_SET_TITLE ? 4 : 12;
        if (!client || n<offset) return 0;
        p->count=desk_get32(b+offset-4);
        if ((p->opcode==DESK_V3_CRASH && !p->count) || p->count>DESK_TITLE_MAX || n!=offset+p->count || !desk_utf8_valid(b+offset,p->count)) return 0;
        memcpy(p->title,b+offset,p->count);
        if (offset==12) { p->flags=desk_get32(b); p->values[0]=desk_get32(b+4); }
        expected=n; break;
    }
    case DESK_SET_CURSOR:
        if (!client || n!=12) return 0;
        p->flags=desk_get32(b); p->index=desk_get32(b+4); p->result=(int32_t)desk_get32(b+8);
        if (p->flags>=DESK_CURSOR_COUNT || p->index>4 || p->result < -32768 || p->result>32767) return 0;
        expected=12; break;
    case DESK_V3_CURSOR_FILE:
        if (!client || n!=12 || !desk_surface_valid(s) || s->width!=256 || s->stride!=1024) return 0;
        p->index=desk_get32(b); p->count=desk_get32(b+4); p->width=desk_get32(b+8);
        if (!p->index || p->index>4 || !p->count || p->count>(1u<<20) ||
            p->count>s->height*1024u || !p->width || p->width>64) return 0;
        expected=12; fd=1; break;
    case DESK_V3_CURSOR_BITMAP:
        if (!client || n!=12 || !desk_surface_valid(s) || s->width!=32 || s->height!=32) return 0;
        p->index=desk_get32(b); p->x=(int32_t)desk_get32(b+4); p->y=(int32_t)desk_get32(b+8);
        if (!p->index || p->index>4 || p->x<0 || p->x>31 || p->y<0 || p->y>31) return 0;
        expected=12; fd=1; break;
    case DESK_V3_POINTER:
        if (!client || n!=20) return 0;
        p->flags=desk_get32(b); p->x=(int32_t)desk_get32(b+4); p->y=(int32_t)desk_get32(b+8);
        p->width=desk_get32(b+12); p->height=desk_get32(b+16);
        if ((p->flags&~15u) || ((p->flags&DESK_V3_RELATIVE) && !(p->flags&(DESK_V3_CAPTURE|DESK_V3_CLIP))) ||
            ((p->flags&DESK_V3_CLIP) && (!p->width || !p->height || p->width>2048 || p->height>2048)) ||
            (!(p->flags&DESK_V3_CLIP) && (p->x || p->y || p->width || p->height))) return 0;
        if (p->x < -8192 || p->x>8192 || p->y < -8192 || p->y>8192) return 0;
        expected=20; break;
    case DESK_V3_WARP:
        if (!client || n!=8) return 0;
        p->x=(int32_t)desk_get32(b); p->y=(int32_t)desk_get32(b+4); expected=8; break;
    case DESK_V3_LEASE:
        if (!client || n!=16 || !lease_request_fields(b,p,1)) return 0;
        expected=16; break;
    case DESK_V3_THREAD_INPUT:
        if(n!=sizeof(p->thread_input) || p->window_id || p->generation || m->fd_count) return 0;
        memcpy(&p->thread_input,b,sizeof(p->thread_input));
        if(p->thread_input.version!=CIUKI_USER_INPUT_VERSION || p->thread_input.size!=sizeof(p->thread_input) ||
           !p->thread_input.tid || p->thread_input.action<1 || p->thread_input.action>CIUKI_USER_INPUT_CHECK ||
           (p->thread_input.mask&~(client ? 15u : 15u|CIUKI_USER_INPUT_PRIVATE)))return 0;   /* fx-q3fps30: the server's private-group flag */
        expected=n;break;
    case DESK_V3_THREAD_EVENT: {
        struct ciuki_user_input_event q;
        if(client || p->window_id || p->generation || p->request || n!=sizeof(q))return 0;
        memcpy(&q,b,sizeof(q));
        if(q.version!=1 || q.size!=sizeof(q) || !q.tid || !q.focus || !valid_event(DESK_KEY,&q.event))return 0;
        p->index=q.tid;p->values[0]=q.focus;p->event=q.event;expected=n;break;
    }
    case DESK_V3_POINTER_STATE:
        if (client || n!=4) return 0;
        p->flags=desk_get32(b); if (p->flags&~15u) return 0;
        expected=4; break;
    case DESK_V3_RESTART:
        if (!client || n!=4) return 0;
        p->flags=desk_get32(b); if (p->flags&~15u) return 0;
        expected=4; break;
    case DESK_CLOSE_ACK:
        if (!client || n!=4) return 0;
        p->flags=desk_get32(b); if (p->flags>1) return 0;
        expected=4; break;
    case DESK_CLOSE: if (!client) return 0; break;
    case DESK_V3_HELP: if (client) return 0; break;   /* G15: server to client, empty */
    case DESK_CLOSED: if (client) return 0; break;
    case DESK_CLOSE_REQUEST:
        if (client || (n && n!=8)) return 0;
        if (n) {
            p->index=desk_get32(b); p->flags=desk_get32(b+4);
            if (p->index>DESK_CLOSE_DOSMODE || p->flags!=(p->index==DESK_CLOSE_LOGOFF ? DESK_ENDSESSION_LOGOFF : 0)) return 0;
        }
        expected=n; break;
    case DESK_QUERY_END_SESSION: case DESK_SESSION_ANSWER:
        if (client!=(p->opcode==DESK_SESSION_ANSWER) || n!=8) return 0;
        p->serial=desk_get32(b); p->flags=desk_get32(b+4);
        if ((!p->serial && (p->opcode==DESK_QUERY_END_SESSION || p->flags!=DESK_SESSION_AGREE)) ||
            (p->opcode==DESK_QUERY_END_SESSION ? (p->flags&~DESK_ENDSESSION_FLAGS)!=0 : p->flags>=DESK_SESSION_ANSWERS)) return 0;
        expected=8; break;
    case DESK_END_SESSION:
        if (client || n!=12) return 0;
        p->serial=desk_get32(b); p->focused=desk_get32(b+4); p->flags=desk_get32(b+8);
        if (!p->serial || p->focused>1 || (p->flags&~DESK_ENDSESSION_FLAGS)) return 0;
        expected=12; break;
    case DESK_PING: case DESK_PONG:
        if (n!=4) return 0;
        p->serial=desk_get32(b); expected=4; break;
    case DESK_CONFIGURE:
        if (client || n!=32) return 0;
        p->width=desk_get32(b); p->height=desk_get32(b+4); p->scale=desk_get32(b+8); p->serial=desk_get32(b+12);
        p->x=(int32_t)desk_get32(b+16); p->y=(int32_t)desk_get32(b+20);
        p->flags=desk_get32(b+24); p->style=desk_get32(b+28);
        if (((p->style&DESK_OWNED_NOACTIVATE) && ((p->style&3)!=DESK_V3_POPUP ||
                (p->style&(DESK_V3_MODAL|DESK_V3_DESKTOP)))) || !p->serial || p->flags>3 || (p->style&~(DESK_V3_STYLES|DESK_OWNED_NOACTIVATE)) || (p->style&3)>DESK_V3_TOOL ||
            ((p->style&DESK_V3_DESKTOP) && ((p->style&3)!=DESK_V3_POPUP || (p->style&(DESK_V3_TOPMOST|DESK_V3_MODAL)))) ||
            ((p->style&DESK_V3_POPUP_BITS) && ((p->style&3)!=DESK_V3_POPUP || (p->style&DESK_V3_DESKTOP))) ||
            ((p->style&DESK_V3_TIP) && ((p->style&3)!=DESK_V3_POPUP || (p->style&(DESK_V3_DESKTOP|DESK_V3_MODAL))))) return 0;
        expected=32; break;
    case DESK_V3_RESULT:
        if (client || n!=8) return 0;
        p->index=desk_get32(b); p->result=(int32_t)desk_get32(b+4);
        if ((!p->window_id && p->index!=DESK_INPUT_SETTINGS && p->index!=DESK_REGIONAL && p->index!=DESK_HOTKEY && p->index!=DESK_LAUNCH && p->index!=DESK_ACCESS_SUBSCRIBE &&
             p->index!=DESK_SETTING_CHANGED && p->index!=DESK_SYSCOLORS && p->index!=DESK_V3_THREAD_INPUT && p->index!=DESK_V3_FOREGROUND &&
             p->index!=DESK_V3_WINDOW_AT && p->index!=DESK_APPEARANCE_SPI) || !p->request ||
            p->result>(p->index==DESK_V3_FLASH ? 1 : 0) || p->result < -4095) return 0;
        expected=8; break;
    case DESK_V3_ACTIVATE:
        if (n!=8 && (!client && n!=12)) return 0;
        if (client && n!=8) return 0;
        p->focused=desk_get32(b); p->flags=desk_get32(b+4);
        p->index=n==12 ? desk_get32(b+8) : 0; /* opposite Win32 UI thread */
        /* fx-xprocwin round 4: DESK_V3_ACTIVATE_QUIET only on a client's activation. */
        if (p->focused>1 || (p->flags&~(client && p->focused ? 1u|DESK_V3_ACTIVATE_QUIET : 1u)) ||
            (client && p->focused!=(p->flags&1u))) return 0;
        expected=n; break;
    case DESK_V3_LEASE_EVENT:
        if (client || !lease_event_fields(b,n,p)) return 0;
        expected=n; break;
    case DESK_KEY: case DESK_MOTION: case DESK_BUTTON: case DESK_V3_RELATIVE_EVENT: {
        if (client || n!=40) return 0;
        struct ciuki_input_event *e=&p->event;
        e->sequence=desk_get32(b); e->source=desk_get32(b+4); e->generation=desk_get32(b+8); e->type=desk_get32(b+12);
        e->monotonic_ns=(uint64_t)desk_get32(b+16)|(uint64_t)desk_get32(b+20)<<32;
        e->code=(int32_t)desk_get32(b+24); e->value=(int32_t)desk_get32(b+28); e->value2=(int32_t)desk_get32(b+32); e->lost_count=desk_get32(b+36);
        if (!valid_event(p->opcode==DESK_V3_RELATIVE_EVENT ? DESK_MOTION : p->opcode,e) ||
            (p->opcode==DESK_V3_RELATIVE_EVENT && e->type!=CIUKI_INPUT_MOTION)) return 0;
        expected=40; break;
    }
    default: return 0;
    }
    if ((p->opcode==DESK_CREATE_WINDOW || p->opcode==DESK_V3_PLACE || p->opcode==DESK_CONFIGURE || p->opcode==DESK_V3_RESIZE) &&
        (!p->width || !p->height || p->width>2048 || p->height>2048 ||
         (p->opcode!=DESK_V3_RESIZE && (!p->scale || p->scale>3)) ||
         p->x < -8192 || p->y < -8192 || p->x>8192 || p->y>8192)) return 0;
    if ((p->opcode==DESK_CREATE_WINDOW || p->opcode==DESK_V3_RESIZE) &&
        (!desk_surface_valid(s) || s->width!=p->width || s->height!=p->height)) return 0;
    if ((p->opcode==DESK_CREATE_WINDOW || p->opcode==DESK_V3_PLACE || p->opcode==DESK_CONFIGURE) &&
        (p->style&DESK_V3_SYSTEM_MODAL) && ((p->style&3u)==DESK_V3_TOOL ||
        (p->style&(DESK_V3_DESKTOP|DESK_V3_TIP|DESK_OWNED_NOACTIVATE)))) return 0;
    return n==expected && m->fd_count==fd;
}
/* fx-owned-dialogs: header byte 3 names an owned window of a v2 client
 * (protocol.h DESK_OWNED_WINDOW); only that window's own traffic may carry it. */
static int owned_opcode(const struct ciuki_message *m, int client)
{
    if (m->data[0]!=DESK_SHELL_VERSION || m->data[3]>DESK_OWNED_MAX) return 0;
    switch (m->data[1]) {
    case DESK_OWNED_WINDOW: case DESK_CREATE_WINDOW: case DESK_DAMAGE: case DESK_MOVE: case DESK_SET_TITLE:
    case DESK_SET_CURSOR: case DESK_TEXT_CARET: case DESK_CLOSE: case DESK_PONG: case DESK_SCROLL:
        return client;
    case DESK_CONFIGURE: case DESK_FOCUS: case DESK_KEY: case DESK_MOTION: case DESK_BUTTON:
    case DESK_CLOSE_REQUEST: case DESK_CLOSED: case DESK_PING: case DESK_V3_HELP: case DESK_OWNED_CAPTION:
        return !client;
    default: return 0;
    }
}
int desk_parse(const struct ciuki_message *m, int client,
               const struct ciuki_surface_info *s, struct desk_packet *p)
{
    if (m->length && m->data[0]==DESK_V3_VERSION) return v3_parse(m,client,s,p);
    if (m->length < 4 || m->length > 256 || m->fd_count > 4 ||
        (m->data[0] != DESK_VERSION && m->data[0] != DESK_SHELL_VERSION) ||
        (m->data[3] && !owned_opcode(m, client)) || (m->data[2] &&
        (m->data[0] != DESK_SHELL_VERSION || (m->data[2] != DESK_RESIZE_MINOR && m->data[2] != DESK_PLACEMENT_MINOR)))) return 0;
    for (unsigned i = m->length; i < 256; i++) if (m->data[i]) return 0;
    for (unsigned i = m->fd_count; i < 4; i++) if (m->fds[i]) return 0;
    for (unsigned i = 0; i < m->fd_count; i++) if (m->fds[i] < 0) return 0;
    memset(p, 0, sizeof(*p));
    p->opcode = m->data[1];
    p->owned = m->data[3];
    int resize = m->data[2] >= DESK_RESIZE_MINOR;
    int placement = m->data[2] == DESK_PLACEMENT_MINOR;
    if (p->opcode==DESK_CLIPBOARD || p->opcode==DESK_CLIPBOARD_EVENT)
        return m->data[0]==DESK_SHELL_VERSION && client==(p->opcode==DESK_CLIPBOARD) &&
               clip_parse(m->data+4,m->length-4,client,m->fd_count,&p->clip);
    unsigned fds = client && p->opcode == DESK_CREATE_WINDOW ? 1u : client && p->opcode == DESK_DOS_PIPE ? 3u : 0u;
    /* fx-dosfromwin: DOS_RUN carries the three standard descriptors only with DESK_DOS_RUN_STDIO. */
    if (client && p->opcode == DESK_DOS_RUN && m->length >= 12 && (desk_get32(m->data + 8) & DESK_DOS_RUN_STDIO)) fds = 3;
    if (client && resize && p->opcode == DESK_DAMAGE && m->length == 24 && desk_get32(m->data + 20)) fds = 1;
    if (client && resize && p->opcode==DESK_GFX_FRAME && (m->length==68 || m->length==84) && desk_get32(m->data+64)) fds=1;
    if (m->fd_count != fds) return 0;
    unsigned n = 4;
    if (p->opcode==DESK_SETTING_CHANGED) {   /* fx-sshchk round 5: WM_SETTINGCHANGE, desktop to program */
        p->index=desk_get32(m->data+4); p->flags=desk_get32(m->data+8); p->values[0]=desk_get32(m->data+12);
        return !client && m->data[0]==DESK_SHELL_VERSION && m->length==16 && !m->fd_count &&
               p->index>=1 && p->index<=DESK_SETTING_LAST && p->flags<=DESK_SETTING_NOTIFY && desk_setting_value_valid(p->index,p->values[0]);
    }
    if (p->opcode==DESK_DOS_CLIPBOARD) {
        p->flags=desk_get32(m->data+4);
        return !client && m->data[0]==DESK_SHELL_VERSION && m->length==8 && !m->fd_count && p->flags>=1 && p->flags<=5;
    }
    if (p->opcode==DESK_DOS_FULLSCREEN)
        return !client && m->data[0]==DESK_SHELL_VERSION && m->length==4 && !m->fd_count && m->data[2]!=DESK_RESIZE_MINOR;
    if (p->opcode==DESK_AREATEST) {   /* fx-area-selftest */
        /* header byte 2 carries the channel's minor (libdeskui windows send and
         * the desktop queue stamps DESK_RESIZE_MINOR); the common header check
         * above already limits it */
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=24 || m->fd_count) return 0;
        p->serial=desk_get32(m->data+4); p->request=desk_get32(m->data+8);
        for (unsigned k=0;k<3;k++) p->values[k]=desk_get32(m->data+12+k*4);
        return p->serial && p->request>=DESK_AT_STATS && p->request<=DESK_AT_LAST;
    }
    if (p->opcode==DESK_AREATEST_RESULT) {
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length<20 || m->fd_count) return 0;
        p->serial=desk_get32(m->data+4); p->request=desk_get32(m->data+8);
        p->result=(int32_t)desk_get32(m->data+12); p->count=desk_get32(m->data+16);
        if (!p->serial || p->request<DESK_AT_STATS || p->request>DESK_AT_LAST || p->result>INT32_MAX/2 || p->result<-4095 ||
            p->count>DESK_AT_PAYLOAD_MAX || p->count!=m->length-20) return 0;
        memcpy(p->argument,m->data+20,p->count); p->argument[p->count]=0;
        return 1;
    }
    if (p->opcode==DESK_DOS_POLICY) {
        /* fx-pif: flags, keys the desktop keeps, shortcut key, Run. */
        p->flags=desk_get32(m->data+4); p->values[0]=desk_get32(m->data+8);
        p->values[1]=desk_get32(m->data+12); p->values[2]=desk_get32(m->data+16);
        uint32_t hotkey=p->values[1];
        return client && m->data[0]==DESK_SHELL_VERSION && m->length==20 && !m->fd_count && (!resize || placement) &&
               !(p->flags&~DESK_DOS_FLAGS) && !(p->values[0]&~CIUKI_DOSVM_KEYS) && p->values[2]<=2 &&
               (!hotkey || (!(hotkey&0xfffff000u) && (hotkey&255u) && (hotkey&0x600u)));
    }
    switch (p->opcode) {
    case DESK_SCROLL:
        if (!client || m->length!=4+DESK_SCROLL_BYTES || m->fd_count ||
            !scroll_parse(m->data+4,s,p)) return 0;
        n=4+DESK_SCROLL_BYTES; break;
    case DESK_TEXT_CARET:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=20 || m->fd_count) return 0;
        p->x=(int32_t)desk_get32(m->data+4);p->y=(int32_t)desk_get32(m->data+8);
        p->width=desk_get32(m->data+12);p->height=desk_get32(m->data+16);
        if (p->x < -32768 || p->x > 32767 || p->y < -32768 || p->y > 32767 ||
            p->width>2048 || p->height>2048 || (!!p->width != !!p->height) ||
            (!p->width && (p->x || p->y))) return 0;
        n=20;break;
    case DESK_INPUT_SETTINGS:
        if(!client || m->length!=16 || m->fd_count) return 0;
        p->index=desk_get32(m->data+4);p->values[0]=desk_get32(m->data+8);p->flags=desk_get32(m->data+12);
        if(p->index>DESK_INPUT_VALUES || p->flags>3) return 0;
        n=16;break;
    case DESK_INPUT_STATE: {
        unsigned values=m->length==12+DESK_INPUT_LEGACY_VALUES*4 ? DESK_INPUT_LEGACY_VALUES :
            m->length==12+DESK_INPUT_V2_VALUES*4 ? DESK_INPUT_V2_VALUES : DESK_INPUT_VALUES;
        if(client || m->length!=12+values*4 || m->fd_count)return 0;
        p->count=values;
        for(unsigned k=0;k<values;k++)p->input_settings[k]=desk_get32(m->data+4+k*4);
        p->index=desk_get32(m->data+4+values*4);p->flags=desk_get32(m->data+8+values*4);
        n=12+values*4;break;
    }

    case DESK_POWER_EVENT:
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length!=16) return 0;
        p->serial=desk_get32(m->data+4); p->index=desk_get32(m->data+8); p->flags=desk_get32(m->data+12);
        if (!p->serial || p->index>18 || p->flags>1) return 0;
        n=16; break;
    case DESK_POWER_REPLY:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=12) return 0;
        p->serial=desk_get32(m->data+4); p->flags=desk_get32(m->data+8);
        if (p->flags>2 || (!p->serial && p->flags!=1)) return 0;
        n=12; break;
    case DESK_CLOSE_ACK:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=8) return 0;
        p->flags=desk_get32(m->data+4); if (p->flags>DESK_CLOSE_DOS_ACTIVE) return 0;
        n=8; break;
    case DESK_QUERY_END_SESSION: case DESK_SESSION_ANSWER:
        /* G3: the query carries the WM_QUERYENDSESSION lParam, the answer one DESK_SESSION_* value. */
        if (client!=(p->opcode==DESK_SESSION_ANSWER) || m->data[0]!=DESK_SHELL_VERSION || m->length!=12) return 0;
        p->serial=desk_get32(m->data+4); p->flags=desk_get32(m->data+8);
        /* Serial 0 with AGREE is the registration (the window handles queries). */
        if ((!p->serial && (p->opcode==DESK_QUERY_END_SESSION || p->flags!=DESK_SESSION_AGREE)) ||
            (p->opcode==DESK_QUERY_END_SESSION ? (p->flags&~DESK_ENDSESSION_FLAGS)!=0 : p->flags>=DESK_SESSION_ANSWERS)) return 0;
        n=12; break;
    case DESK_END_SESSION:
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length!=16) return 0;
        p->serial=desk_get32(m->data+4); p->focused=desk_get32(m->data+8); p->flags=desk_get32(m->data+12);
        if (!p->serial || p->focused>1 || (p->flags&~DESK_ENDSESSION_FLAGS)) return 0;
        n=16; break;
    case DESK_GFX_FRAME:
        /* fx-doswin3: the 64-byte form needs no v2.1 attachment, so a v2.0
         * client (the DOS Box) may send it too. */
        if (!client || (!resize && m->length!=64) || (m->length!=64 && m->length!=68 && m->length!=84) || !desk_surface_valid(s)) return 0;
        if (m->length>=68) { p->resize_serial=desk_get32(m->data+64);if (m->length==68 && !p->resize_serial) return 0; }
        if (m->length==84) {
            p->timing_serial=desk_get32(m->data+68);p->render_us=desk_get32(m->data+72);
            p->submit_us=desk_get32(m->data+76);p->wait_us=desk_get32(m->data+80);
            if (!p->timing_serial && (p->render_us || p->submit_us || p->wait_us)) return 0;
        }
        p->serial=desk_get32(m->data+4);
        if (!p->serial) return 0;
        p->x=(int32_t)desk_get32(m->data+8); p->y=(int32_t)desk_get32(m->data+12);
        p->width=desk_get32(m->data+16); p->height=desk_get32(m->data+20);
        p->source_w=desk_get32(m->data+24); p->source_h=desk_get32(m->data+28);
        p->damage_x=desk_get32(m->data+32); p->damage_y=desk_get32(m->data+36);
        p->damage_w=desk_get32(m->data+40); p->damage_h=desk_get32(m->data+44);
        p->ui_x=desk_get32(m->data+48); p->ui_y=desk_get32(m->data+52);
        p->ui_w=desk_get32(m->data+56); p->ui_h=desk_get32(m->data+60);
        if (p->ui_x>s->width || p->ui_y>s->height || p->ui_w>s->width-p->ui_x || p->ui_h>s->height-p->ui_y) return 0;
        if (!p->width && !p->height) {
            for (unsigned k=8;k<48;k++) if (m->data[k]) return 0;
        } else if (p->x<0 || p->y<0 || !p->source_w || !p->source_h ||
            (uint32_t)p->x>s->width || (uint32_t)p->y>s->height ||
            p->width>s->width-(uint32_t)p->x || p->height>s->height-(uint32_t)p->y ||
            p->source_w>p->width || p->source_h>p->height ||
            p->damage_x>p->source_w || p->damage_y>p->source_h ||
            p->damage_w>p->source_w-p->damage_x || p->damage_h>p->source_h-p->damage_y) return 0;
        n=m->length; break;
    case DESK_LEASE:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=20 || m->fd_count ||
            !lease_request_fields(m->data+4,p,0)) return 0;
        n=20; break;
    case DESK_LEASE_EVENT:
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length!=76 || m->fd_count ||
            !lease_event_fields(m->data+4,72,p)) return 0;
        n=76; break;
    case DESK_GPU_WINDOW:
        if (!client || m->length!=28 || m->fd_count || !(p->serial=desk_get32(m->data+4)) ||
            !gpu_window_fields(m->data+8,20,1,s,p)) return 0;
        n=28; break;
    case DESK_GPU_WINDOW_EVENT:
        if (client || m->length!=32 || m->fd_count) return 0;
        p->serial=desk_get32(m->data+4);
        if (!gpu_window_fields(m->data+8,24,0,s,p)) return 0;
        n=32; break;
    case DESK_GFX_PRESENTED:
        if (client || (!resize && m->length!=32) || (m->length!=32 && m->length!=64) || desk_get32(m->data+28)) return 0;
        p->serial=desk_get32(m->data+4); p->result=(int32_t)desk_get32(m->data+8);
        p->completed_ns=(uint64_t)desk_get32(m->data+12)|(uint64_t)desk_get32(m->data+16)<<32;
        p->next_frame_ns=(uint64_t)desk_get32(m->data+20)|(uint64_t)desk_get32(m->data+24)<<32;
        if (!p->serial || p->result>0 || p->result < -4095 || p->next_frame_ns<p->completed_ns) return 0;
        if (m->length==64) {
            p->convert_ns=(uint64_t)desk_get32(m->data+32)|(uint64_t)desk_get32(m->data+36)<<32;
            p->copy_ns=(uint64_t)desk_get32(m->data+40)|(uint64_t)desk_get32(m->data+44)<<32;
            p->slot_ns=(uint64_t)desk_get32(m->data+48)|(uint64_t)desk_get32(m->data+52)<<32;
            p->refresh_ns=(uint64_t)desk_get32(m->data+56)|(uint64_t)desk_get32(m->data+60)<<32;
            if (!p->refresh_ns) return 0;
        }
        n=m->length; break;
    case DESK_GFX_QUERY: case DESK_GFX_BENCH:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=(p->opcode==DESK_GFX_QUERY ? 8u : 12u)) return 0;
        p->serial=desk_get32(m->data+4); n=m->length;
        if (p->opcode==DESK_GFX_BENCH) { p->index=desk_get32(m->data+8); if (p->index>=6) return 0; }
        break;
    case DESK_GFX_QUERY_ENGINE:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=12 ||
            desk_get32(m->data+8)!=CIUKI_DISPLAY_ENGINE_VERSION) return 0;
        p->serial=desk_get32(m->data+4); n=12; break;
    case DESK_GFX_INFO_ENGINE:
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length!=256) return 0;
        p->serial=desk_get32(m->data+4); p->result=(int32_t)desk_get32(m->data+8);
        p->width=desk_get32(m->data+12); p->height=desk_get32(m->data+16); p->bpp=desk_get32(m->data+20);
        /* Ciuki wire records use pack(4), little-endian scalars, no pointers.
         * Copy into aligned storage before inspecting the negotiated payload. */
        memcpy(&p->engine,m->data+24,sizeof(p->engine));
        if (p->result>0 || p->result < -4095 || p->engine.version!=CIUKI_DISPLAY_ENGINE_VERSION ||
            p->engine.size!=sizeof(p->engine) || p->engine.kind>CIUKI_ENGINE_NATIVE ||
            p->engine.capabilities>3 || p->engine.quarantined>1 || p->engine.ready>1 ||
            p->engine.native_used>1 || p->engine.cpu_ready>1 ||
            p->engine.software_operations!=CIUKI_ENGINE_SOFTWARE_OPERATIONS ||
            !has_nul(p->engine.driver_id,sizeof(p->engine.driver_id)) ||
            !has_nul(p->engine.display_name,sizeof(p->engine.display_name)) ||
            !has_nul(p->engine.reason,sizeof(p->engine.reason))) return 0;
        p->accelerator.driver=p->engine.kind==CIUKI_ENGINE_NATIVE ? CIUKI_ACCEL_DRIVER_LEGACY_NATIVE : CIUKI_ACCEL_DRIVER_NONE;
        p->accelerator.capabilities=p->engine.capabilities; p->accelerator.generation=p->engine.generation;
        p->accelerator.quarantined=p->engine.quarantined;
        for (unsigned k=0;k<CIUKI_ENGINE_OPERATIONS;k++) {
            p->accelerator.operations+=p->engine.native[k]; p->accelerator.fallbacks+=p->engine.software[k];
        }
        n=256; break;
    case DESK_GFX_INFO:
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length!=64) return 0;
        p->serial=desk_get32(m->data+4); p->result=(int32_t)desk_get32(m->data+8);
        p->width=desk_get32(m->data+12); p->height=desk_get32(m->data+16); p->bpp=desk_get32(m->data+20);
        p->accelerator.driver=desk_get32(m->data+24); p->accelerator.capabilities=desk_get32(m->data+28);
        p->accelerator.quarantined=desk_get32(m->data+32); p->accelerator.generation=desk_get32(m->data+36);
        p->accelerator.operations=(uint64_t)desk_get32(m->data+40)|(uint64_t)desk_get32(m->data+44)<<32;
        p->accelerator.idle_waits=(uint64_t)desk_get32(m->data+48)|(uint64_t)desk_get32(m->data+52)<<32;
        p->accelerator.fallbacks=(uint64_t)desk_get32(m->data+56)|(uint64_t)desk_get32(m->data+60)<<32;
        if (p->result>0 || p->result < -4095 || p->accelerator.driver>CIUKI_ACCEL_DRIVER_LEGACY_NATIVE ||
            p->accelerator.capabilities>3 || p->accelerator.quarantined>1) return 0;
        n=64; break;
    case DESK_GFX_RESULT:
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length!=40) return 0;
        p->serial=desk_get32(m->data+4); p->index=desk_get32(m->data+8); p->result=(int32_t)desk_get32(m->data+12);
        if (p->index>=6 || p->result>0 || p->result < -4095) return 0;
        for (unsigned k=0;k<3;k++) p->benchmark[k]=(uint64_t)desk_get32(m->data+16+k*8)|(uint64_t)desk_get32(m->data+20+k*8)<<32;
        n=40; break;
    case DESK_SYSTEM_QUERY:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=8) return 0;
        p->serial=desk_get32(m->data+4); n=8; break;
    case DESK_SYSTEM_INFO:
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length!=80) return 0;
        p->serial=desk_get32(m->data+4);
        for (unsigned i=0;i<9;i++) p->performance[i]=(uint64_t)desk_get32(m->data+8+i*8) |
            (uint64_t)desk_get32(m->data+12+i*8)<<32;
        n=80; break;
    case DESK_DRAG_BEGIN:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=12) return 0;
        p->flags=desk_get32(m->data+4); p->count=desk_get32(m->data+8);
        if ((p->flags!=1 && p->flags!=2) || !p->count || p->count>DESK_DRAG_ITEMS) return 0;
        n=12; break;
    case DESK_DRAG_OVER:
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length!=24) return 0;
        p->serial=desk_get32(m->data+4); p->flags=desk_get32(m->data+8);
        p->x=(int32_t)desk_get32(m->data+12); p->y=(int32_t)desk_get32(m->data+16); p->index=desk_get32(m->data+20);
        if (!p->serial || p->flags>1 || p->index>7 || p->x < -65535 || p->x > 65535 || p->y < -65535 || p->y > 65535) return 0;
        n=24; break;
    case DESK_DRAG_STATUS:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=16) return 0;
        p->serial=desk_get32(m->data+4); p->flags=desk_get32(m->data+8); p->values[0]=desk_get32(m->data+12);
        if (!p->serial || (p->flags!=0 && p->flags!=1 && p->flags!=2 && p->flags!=4) || p->values[0]>7 ||
            (p->flags && !(p->values[0]&p->flags))) return 0;
        n=16; break;
    case DESK_DRAG_DROP: case DESK_DROP_FILES: {
        unsigned size=p->opcode==DESK_DRAG_DROP ? 20u : 16u;
        if (client || m->data[0]!=DESK_SHELL_VERSION || m->length!=size) return 0;
        p->serial=desk_get32(m->data+4); p->x=(int32_t)desk_get32(m->data+8); p->y=(int32_t)desk_get32(m->data+12);
        if (size==20) p->flags=desk_get32(m->data+16);
        if (!p->serial || p->x < -65535 || p->x > 65535 || p->y < -65535 || p->y > 65535 ||
            (size==20 && p->flags!=1 && p->flags!=2 && p->flags!=4)) return 0;
        n=size; break;
    }
    case DESK_DRAG_END: case DESK_ACCEPT_FILES:
        if (client!=(p->opcode==DESK_ACCEPT_FILES) || m->data[0]!=DESK_SHELL_VERSION || m->length!=8) return 0;
        p->flags=desk_get32(m->data+4);
        if (p->opcode==DESK_ACCEPT_FILES ? p->flags>1 : p->flags>7) return 0;
        n=8; break;
    case DESK_FILE_DROP:
        if (m->data[0]!=DESK_SHELL_VERSION || m->length!=16) return 0;
        p->flags=desk_get32(m->data+4); p->x=(int32_t)desk_get32(m->data+8); p->y=(int32_t)desk_get32(m->data+12);
        if (p->flags>1 || p->x < -65535 || p->x > 65535 || p->y < -65535 || p->y > 65535) return 0;
        n=16; break;
    case DESK_HELLO: case DESK_CLOSE:
        if (!client) return 0;
        break;
    case DESK_V3_HELP:
        /* fx-owned-dialogs: the "?" caption button of an owned window
         * created with DESK_V3_CONTEXTHELP (empty, server to client). */
        if (client || !m->data[3]) return 0;
        break;
    case DESK_OWNED_CAPTION:
        /* fx-bc-ax8: an owned tool window's caption double-click (empty, server to client). */
        if (client || !m->data[3]) return 0;
        break;
    case DESK_OWNED_WINDOW:
        /* fx-owned-dialogs: reserve owned window byte 3 under its owner. */
        if (!client || !m->data[3] || (m->length!=12 && m->length!=20 && m->length!=28)) return 0;
        p->index=desk_get32(m->data+4); p->style=desk_get32(m->data+8);
        if (p->index>DESK_OWNED_MAX || p->index==m->data[3] || (p->style&~DESK_OWNED_STYLES) ||
            ((p->style&DESK_V3_POPUP) && (p->style&DESK_V3_CONTEXTHELP)) ||
            /* fx-owned-dialogs-2: a no-activate window is a pop-up (menu, list, tip) */
            ((p->style&DESK_OWNED_NOACTIVATE) && ((p->style&3)!=DESK_V3_POPUP || (p->style&DESK_V3_MODAL))) ||
            /* fx-followups1: a tooltip is a no-activate pop-up */
            ((p->style&DESK_V3_TIP) && !(p->style&DESK_OWNED_NOACTIVATE)) ||
            /* fx-bc-ax8: a tool window (floating control bar) is neither modal nor a pop-up */
            (p->style&3)==3 || ((p->style&3)==DESK_V3_TOOL && (p->style&(DESK_V3_MODAL|DESK_V3_CONTEXTHELP)))) return 0;
        if (m->length>=20) {
            p->x=(int32_t)desk_get32(m->data+12); p->y=(int32_t)desk_get32(m->data+16); p->flags=1;
            if (p->x<-32768 || p->x>32767 || p->y<-32768 || p->y>32767) return 0;
            /* the alternative place (alt-x, alt-y), the same as x, y when absent */
            p->ui_x=(uint32_t)p->x; p->ui_y=(uint32_t)p->y;
        }
        if (m->length==28) {
            int32_t ax=(int32_t)desk_get32(m->data+20), ay=(int32_t)desk_get32(m->data+24);
            if (ax<-32768 || ax>32767 || ay<-32768 || ay>32767 || !(p->style&DESK_V3_POPUP)) return 0;
            p->ui_x=(uint32_t)ax; p->ui_y=(uint32_t)ay;
        }
        n=m->length; break;
    case DESK_CLOSED:
        if (client) return 0;
        break;
    case DESK_CLOSE_REQUEST:
        if (client || m->data[0] != DESK_SHELL_VERSION) return 0;
        break;
    case DESK_PING: case DESK_PONG:
        n = 8;
        if (m->length != n) return 0;
        p->serial = desk_get32(m->data + 4);
        break;
    case DESK_CREATE_WINDOW: {
        if (!client || m->length < 17 || !desk_surface_valid(s)) return 0;
        p->width = desk_get32(m->data + 4);
        p->height = desk_get32(m->data + 8);
        unsigned t = desk_get32(m->data + 12);
        if (!t || t > DESK_TITLE_MAX || (m->length != 16 + t + (resize ? 28u : 0u) &&
             !(placement && m->length == 16+t+28+24)) ||
            p->width != s->width || p->height != s->height) return 0;
        /* Main and owned captions are translated UTF-8. Validate complete
         * sequences before accepting either; limits still count bytes. */
        if (!desk_utf8_valid(m->data + 16, t)) return 0;
        memcpy(p->title,m->data+16,t);
        n = 16 + t;
        if (resize) {
            p->flags = desk_get32(m->data + n);
            p->min_width = desk_get32(m->data + n + 4); p->min_height = desk_get32(m->data + n + 8);
            p->max_width = desk_get32(m->data + n + 12); p->max_height = desk_get32(m->data + n + 16);
            p->step_width = desk_get32(m->data + n + 20); p->step_height = desk_get32(m->data + n + 24);
            if (p->flags & ~(DESK_RESIZABLE | DESK_CREATE_FIRST_PAINT)) return 0;
            if (p->flags & DESK_RESIZABLE) {
                if (!p->min_width || !p->min_height || p->min_width > p->width || p->min_height > p->height ||
                    p->max_width < p->width || p->max_height < p->height ||
                    p->max_width > CIUKI_SURFACE_DIMENSION_MAX || p->max_height > CIUKI_SURFACE_DIMENSION_MAX ||
                    !p->step_width || !p->step_height || p->step_width > p->max_width || p->step_height > p->max_height ||
                    (p->width - p->min_width) % p->step_width || (p->height - p->min_height) % p->step_height) return 0;
            } else if (p->min_width || p->min_height || p->max_width || p->max_height || p->step_width || p->step_height) return 0;
            n += 28;
        }
        if (placement && m->length == n+24) {
            p->placement_version=desk_get32(m->data+n);
            p->placement.x=(int32_t)desk_get32(m->data+n+4);
            p->placement.y=(int32_t)desk_get32(m->data+n+8);
            p->placement.normal_x=(int32_t)desk_get32(m->data+n+12);
            p->placement.normal_y=(int32_t)desk_get32(m->data+n+16);
            p->placement.show=desk_get32(m->data+n+20);
            if (p->placement_version!=CIUKI_DESKTOP_PLACEMENT_VERSION ||
                p->placement.show>CIUKI_DESKTOP_SHOW_FLAGS ||
                p->placement.x< -8192 || p->placement.x>8192 || p->placement.y< -8192 || p->placement.y>8192 ||
                p->placement.normal_x< -8192 || p->placement.normal_x>8192 ||
                p->placement.normal_y< -8192 || p->placement.normal_y>8192) return 0;
            n+=24;
        }
        break;
    }
    case DESK_SET_WINDOW_FLAGS:
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length!=8) return 0;
        p->flags=desk_get32(m->data+4);
        if (p->flags & ~DESK_NATIVE_VALID) return 0;
        n=8; break;
    case DESK_URL_OPEN: {                                        /* fx-mail round 3 */
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length<17 || m->length>16+DESK_ARG_MAX) return 0;
        p->index=desk_get32(m->data+4); p->count=desk_get32(m->data+8); p->flags=desk_get32(m->data+12);
        unsigned bytes=m->length-16;
        if (!p->flags || !p->count || p->count>DESK_URL_OPEN_MAX || p->index>=p->count || bytes>p->count-p->index) return 0;
        for (unsigned j=0;j<bytes;j++) {
            unsigned char ch=m->data[16+j];
            if (ch<=32 || ch>=127) return 0;
            p->argument[j]=(char)ch;
        }
        n=m->length; break;
    }
    case DESK_FOLDER_PATH: case DESK_FOLDER_OPEN: case DESK_FOLDER_SELECT: {
        if (!client || m->data[0]!=DESK_SHELL_VERSION || m->length<16 || m->length>16+DESK_ARG_MAX) return 0;
        p->index=desk_get32(m->data+4); p->count=desk_get32(m->data+8); p->flags=desk_get32(m->data+12);
        unsigned bytes=m->length-16;
        if (p->index>p->count || bytes>p->count-p->index || (p->count && !bytes)) return 0;
        if (p->opcode==DESK_FOLDER_PATH ? p->flags>1 || (!p->flags && (p->index || p->count || bytes)) : !p->flags || !p->count) return 0;
        for (unsigned j=0;j<bytes;j++) {
            unsigned char ch=m->data[16+j];
            if (ch<32 || ch==127) return 0;
            p->argument[j]=(char)ch;
        }
        n=m->length; break;
    }
    case DESK_SET_CURSOR:
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length != 8) return 0;
        p->flags = desk_get32(m->data + 4);
        if (p->flags >= DESK_CURSOR_COUNT) return 0;
        n = 8; break;
    case DESK_SET_TITLE: {
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length < 9) return 0;
        unsigned t = desk_get32(m->data + 4);
        if (!t || t > DESK_TITLE_MAX || m->length != 8 + t) return 0;
        if (!desk_utf8_valid(m->data + 8, t)) return 0;
        memcpy(p->title,m->data+8,t);
        n = 8 + t;
        break;
    }
    case DESK_DAMAGE:
        if (!client || m->length != (resize ? 24u : 20u) || !desk_surface_valid(s)) return 0;
        p->x = (int32_t)desk_get32(m->data + 4);
        p->y = (int32_t)desk_get32(m->data + 8);
        p->width = desk_get32(m->data + 12);
        p->height = desk_get32(m->data + 16);
        if (p->x < 0 || p->y < 0 || (uint32_t)p->x > s->width ||
            (uint32_t)p->y > s->height || p->width > s->width - (uint32_t)p->x ||
            p->height > s->height - (uint32_t)p->y) return 0;
        p->serial = resize ? desk_get32(m->data + 20) : 0;
        if (p->serial && (p->x || p->y || p->width != s->width || p->height != s->height)) return 0;
        n = resize ? 24 : 20;
        break;
    case DESK_MOVE:
        if (!client || m->length != 12) return 0;
        p->x = (int32_t)desk_get32(m->data + 4);
        p->y = (int32_t)desk_get32(m->data + 8);
        if (p->x < -2048 || p->x > 2048 || p->y < -2048 || p->y > 2048) return 0;
        n = 12;
        break;
    case DESK_CONFIGURE:
        /* fx-owned-dialogs-2: an owned pop-up's CONFIGURE (28 bytes) adds
         * where the desktop placed it in its owner's client area. */
        if (client || (m->length != (placement ? 40u : resize ? 20u : 12u) &&
                       !(resize && !placement && m->data[3] && m->length == 28u))) return 0;
        if (m->length == 28u && !placement) {
            p->x = (int32_t)desk_get32(m->data + 20); p->y = (int32_t)desk_get32(m->data + 24); p->index = 1;
            if (p->x < -32768 || p->x > 32767 || p->y < -32768 || p->y > 32767) return 0;
        }
        p->width = desk_get32(m->data + 4);
        p->height = desk_get32(m->data + 8);
        if (!p->width || !p->height || p->width > 2048 || p->height > 2048) return 0;
        if (resize) {
            p->serial = desk_get32(m->data + 12); p->flags = desk_get32(m->data + 16);
            if ((p->flags & ~(DESK_CONFIGURE_COMMITTED | DESK_CONFIGURE_MAXIMIZED | DESK_CONFIGURE_FIRST_PAINT)) ||
                (p->flags & (DESK_CONFIGURE_COMMITTED | DESK_CONFIGURE_MAXIMIZED)) == (DESK_CONFIGURE_COMMITTED | DESK_CONFIGURE_MAXIMIZED) ||
                ((p->flags & DESK_CONFIGURE_FIRST_PAINT) &&
                 (p->serial || !(p->flags & DESK_CONFIGURE_COMMITTED))) ||
                (!p->serial && !p->flags)) return 0;
        }
        if (placement) {
            p->placement_version=CIUKI_DESKTOP_PLACEMENT_VERSION;
            p->placement.x=(int32_t)desk_get32(m->data+20);
            p->placement.y=(int32_t)desk_get32(m->data+24);
            p->placement.normal_x=(int32_t)desk_get32(m->data+28);
            p->placement.normal_y=(int32_t)desk_get32(m->data+32);
            p->placement.show=desk_get32(m->data+36);
            if (p->placement.show>CIUKI_DESKTOP_SHOW_FLAGS ||
                p->placement.x< -8192 || p->placement.x>8192 || p->placement.y< -8192 || p->placement.y>8192 ||
                p->placement.normal_x< -8192 || p->placement.normal_x>8192 ||
                p->placement.normal_y< -8192 || p->placement.normal_y>8192) return 0;
        }
        n = placement ? 40 : resize ? (m->length == 28u ? 28 : 20) : 12;
        break;
    case DESK_FOCUS:
        if (client || m->length != 8) return 0;
        p->focused = desk_get32(m->data + 4);
        if (p->focused > 1) return 0;
        n = 8;
        break;
    case DESK_WINDOWS_QUERY:
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length != 8) return 0;
        p->serial = desk_get32(m->data + 4);
        n = 8;
        break;
    case DESK_WINDOW_INFO: {
        if (client || m->data[0] != DESK_SHELL_VERSION || m->length < 32) return 0;
        p->serial = desk_get32(m->data + 4);
        p->index = desk_get32(m->data + 8);
        p->count = desk_get32(m->data + 12);
        p->window_id = desk_get32(m->data + 16);
        p->pid = desk_get32(m->data + 20);
        p->flags = desk_get32(m->data + 24);
        unsigned t = desk_get32(m->data + 28);
        if (p->count > DESK_CLIENT_SLOTS || t > DESK_TITLE_MAX || m->length < 32 + t ||
            (p->flags & ~DESK_WINDOW_FLAGS)) return 0;
        if (!p->count ? p->index || p->window_id || p->pid || p->flags || t :
            p->index >= p->count || !p->window_id) return 0;
        if(t && !desk_utf8_valid(m->data+32,t))return 0;
        memcpy(p->title,m->data+32,t);
        n = 32 + t;
        /* fx-progicon: optional length-prefixed native executable path,
         * carried in the already existing argument field. */
        if (m->length > n) {
            if (!p->count || m->length < n+4) return 0;
            unsigned a=desk_get32(m->data+n);
            if (!a || a>DESK_ARG_MAX || m->length!=n+4+a || m->data[n+4]!='/' ||
                !desk_utf8_valid(m->data+n+4,a)) return 0;
            memcpy(p->argument,m->data+n+4,a);
            n+=4+a;
        }
        break;
    }
    case DESK_END_TASK:
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length != 16) return 0;
        p->serial = desk_get32(m->data + 4);
        p->window_id = desk_get32(m->data + 8);
        p->pid = desk_get32(m->data + 12);
        if (!p->window_id && !p->pid) return 0;
        n = 16;
        break;
    case DESK_SWITCH_TO:
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length != 12) return 0;
        p->serial = desk_get32(m->data + 4);
        p->window_id = desk_get32(m->data + 8);
        if (!p->window_id) return 0;
        n = 12;
        break;
    case DESK_LAUNCH: {
        if (m->data[0] != DESK_SHELL_VERSION || m->length < 13) return 0;
        p->serial = desk_get32(m->data + 4);
        unsigned t = desk_get32(m->data + 8);
        if (!t || t > DESK_TITLE_MAX || m->length < 12 + t) return 0;
        for (unsigned i = 0; i < t; i++) {
            if (m->data[12+i] < 33 || m->data[12+i] > 126) return 0;
            p->title[i] = (char)m->data[12+i];
        }
        n = 12 + t;
        if (m->length != n) {   /* optional argument: u32 length, then that many bytes (no control characters) */
            if (m->length < n + 5) return 0;
            unsigned a = desk_get32(m->data + n);
            if (!a || a > DESK_ARG_MAX || m->length != n + 4 + a) return 0;
            for (unsigned i = 0; i < a; i++) {
                unsigned char ch = m->data[n+4+i];
                /* fx-aboutui: a program's About text has line breaks; desk_about_argument_valid refuses the rest. */
                if ((ch < 32 || ch == 127) && strcmp(p->title,"about")) return 0;
                p->argument[i] = (char)ch;
            }
            n += 4 + a;
        }
        if (!client && strcmp(p->title,"help")) return 0;
        break;
    }
    case DESK_DOS_MODE: {
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length < 16) return 0;
        p->serial = desk_get32(m->data + 4); p->flags = desk_get32(m->data + 8);
        unsigned a = desk_get32(m->data + 12);
        if ((p->flags & ~(DESK_DOS_MODE_WARN|DESK_DOS_MODE_GUEST)) || (!a && !placement) || a > 96 || (m->length != 16+a && !(placement && m->length>=20+a))) return 0;
        for (unsigned i = 0; i < a; i++) {
            if (m->data[16 + i] < 32 || m->data[16 + i] > 126) return 0;
            p->argument[i] = (char)m->data[16 + i];
        }
        if(m->length!=16+a){
            unsigned k=desk_get32(m->data+16+a);
            if(!k || k>96 || m->length<20+a+k)return 0;
            for(unsigned i=0;i<k;i++){
                unsigned char c=m->data[20+a+i];if(c<32 || c>126)return 0;
                p->profile_key[i]=(char)c;
            }
            unsigned at=20+a+k;
            if(m->length!=at){
                if(!a || m->length<at+4)return 0;
                unsigned d=desk_get32(m->data+at);
                if(!d || d>96 || m->length!=at+4+d)return 0;
                for(unsigned i=0;i<d;i++){
                    unsigned char c=m->data[at+4+i];if(c<32 || c>126)return 0;
                    p->startup_directory[i]=(char)c;
                }
            }
        }
        n = m->length; break;
    }
    case DESK_DOS_PIPE: {
        /* fx-bc-dospipe: three descriptors (fd count checked above). */
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length < 24) return 0;
        p->serial = desk_get32(m->data + 4); p->flags = desk_get32(m->data + 8);
        unsigned a = desk_get32(m->data + 12), b = desk_get32(m->data + 16), c = desk_get32(m->data + 20);
        if (!p->serial || p->flags || !a || a > DESK_ARG_MAX || b > DESK_DOS_PIPE_ARGS || c > DESK_DOS_PIPE_DIRECTORY ||
            m->length != 24 + a + b + c) return 0;
        const uint8_t *t = m->data + 24;
        for (unsigned i = 0; i < a + b + c; i++) if (t[i] < 32 || t[i] > 126) return 0;
        for (unsigned i = 0; i < b; i++) {   /* no redirection or separators (no libc: also built freestanding) */
            uint8_t ch = t[a+i];
            if (ch == '<' || ch == '>' || ch == '|' || ch == '&' || ch == '%' || ch == '"') return 0;
        }
        if (t[0] != '/' || (c && t[a+b] != '/')) return 0;
        memcpy(p->argument, t, a); memcpy(p->tooltip, t + a, b); memcpy(p->startup_directory, t + a + b, c);
        n = m->length; break;
    }
    case DESK_DOS_RUN: {
        /* fx-dosfromwin: flags, show, then program, arguments and directory
         * (printable ASCII); the program is absolute ("X:\" or "/"). The
         * interpreter's command line keeps its redirection and separators;
         * a program's arguments refuse CR/LF, as DOS_PIPE's typed line does. */
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length < 28) return 0;
        p->serial = desk_get32(m->data + 4); p->flags = desk_get32(m->data + 8); p->values[0] = desk_get32(m->data + 12);
        unsigned a = desk_get32(m->data + 16), b = desk_get32(m->data + 20), c = desk_get32(m->data + 24);
        if (!p->serial || (p->flags & ~DESK_DOS_RUN_FLAGS) || p->values[0] > 11 || !a || a > DESK_ARG_MAX ||
            b > DESK_DOS_PIPE_ARGS || c > DESK_DOS_PIPE_DIRECTORY || m->length != 28 + a + b + c) return 0;
        const uint8_t *t = m->data + 28;
        for (unsigned i = 0; i < a + b + c; i++) if (t[i] < 32 || t[i] > 126) return 0;
        int drive = a >= 3 && ((t[0] >= 'A' && t[0] <= 'Z') || (t[0] >= 'a' && t[0] <= 'z')) && t[1] == ':' && t[2] == '\\';
        if (!drive && t[0] != '/') return 0;
        if (c) {
            const uint8_t *d = t + a + b;
            int dd = c >= 3 && ((d[0] >= 'A' && d[0] <= 'Z') || (d[0] >= 'a' && d[0] <= 'z')) && d[1] == ':' && d[2] == '\\';
            if (!dd && d[0] != '/') return 0;
        }
        memcpy(p->argument, t, a); memcpy(p->tooltip, t + a, b); memcpy(p->startup_directory, t + a + b, c);
        n = m->length; break;
    }
    case DESK_DOS_PIPE_EXIT:
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length != 8) return 0;
        p->result = (int32_t)desk_get32(m->data + 4);
        if (p->result < -4095 || p->result > 0xffff) return 0;
        n = 8; break;
    case DESK_TERMINAL_POWER:
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length != 12) return 0;
        p->serial = desk_get32(m->data + 4); p->flags = desk_get32(m->data + 8);
        if (p->flags != CIUKI_POWER_REBOOT && p->flags != CIUKI_POWER_OFF) return 0;
        n = 12; break;
    case DESK_TASK_RESULT:
        if (client || m->data[0] != DESK_SHELL_VERSION || m->length != 16) return 0;
        p->serial = desk_get32(m->data + 4);
        p->request = desk_get32(m->data + 8);
        p->result = (int32_t)desk_get32(m->data + 12);
        if ((p->request != DESK_WINDOWS_QUERY && p->request != DESK_END_TASK &&
             p->request != DESK_SWITCH_TO && p->request != DESK_LAUNCH && p->request != DESK_SETTINGS && p->request != DESK_MIXER_SET &&
             p->request != DESK_SYSTEM_QUERY && p->request != DESK_TERMINAL_POWER && p->request != DESK_DOS_MODE &&
             p->request != DESK_GFX_QUERY && p->request != DESK_GFX_BENCH &&
             p->request != DESK_DOS_PIPE && p->request != DESK_DOS_PIPE_EXIT && p->request != DESK_DOS_RUN) ||
            p->result < -4095) return 0;
        n = 16;
        break;
    case DESK_SOUND:
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length != 8) return 0;
        p->flags = desk_get32(m->data+4);
        if (p->flags != SOUND_MENU_OPEN && p->flags != SOUND_MENU_SELECT &&
            p->flags != SOUND_ERROR && p->flags != SOUND_INFORMATION && p->flags != SOUND_QUESTION &&
            p->flags != SOUND_AUTOPLAY) return 0;
        n = 8; break;
    case DESK_TOUCHPAD_QUERY: case DESK_TOUCHPAD_RESULT: {
        int response=p->opcode==DESK_TOUCHPAD_RESULT;
        if (client==response || m->data[0]!=DESK_SHELL_VERSION || m->length!=(response ? 36u : 32u)) return 0;
        p->serial=desk_get32(m->data+4);
        memcpy(&p->touchpad,m->data+8,sizeof(p->touchpad));
        if (!p->serial || p->touchpad.version!=1 || p->touchpad.size!=sizeof(p->touchpad) ||
            p->touchpad.reserved || p->touchpad.tapping>1 || p->touchpad.scrolling>1 || p->touchpad.supported>1 ||
            (!response && (p->touchpad.tapping || p->touchpad.scrolling || p->touchpad.supported))) return 0;
        if (response) { p->result=(int32_t)desk_get32(m->data+32); if (p->result>0 || p->result < -4095) return 0; }
        n=m->length; break;
    }
    case DESK_JOYSTICK: case DESK_JOYSTICK_RESULT: {
        int response=p->opcode==DESK_JOYSTICK_RESULT;
        if (client==response || m->data[0]!=DESK_SHELL_VERSION || m->length!=(response ? 112u : 108u)) return 0;
        p->serial=desk_get32(m->data+4);
        memcpy(&p->joystick,m->data+8,sizeof(p->joystick));
        if (!p->serial || p->joystick.version!=CIUKI_JOYSTICK_VERSION || p->joystick.size!=sizeof(p->joystick) ||
            p->joystick.operation>CIUKI_JOY_GET_GAME || p->joystick.reserved) return 0;
        if (response) { p->result=(int32_t)desk_get32(m->data+108); if (p->result>0 || p->result < -4095) return 0; }
        n=m->length; break;
    }
    case DESK_SETTINGS:
        if (!client || m->data[0] != DESK_SHELL_VERSION || m->length != 24) return 0;
        p->serial = desk_get32(m->data + 4);
        p->request = desk_get32(m->data + 8);
        for (unsigned i = 0; i < 3; i++) p->values[i] = desk_get32(m->data + 12 + i * 4);
        if (p->request == DESK_SETTINGS_MASTER) {
            if (p->values[0] > 100 || p->values[1] > 100 || p->values[2] > 1) return 0;
        } else if (p->request == DESK_SETTINGS_DISPLAY || p->request == DESK_SETTINGS_DISPLAY_PREVIEW) {
            if (p->values[0] > UINT16_MAX || p->values[1]>300000 || p->values[2]) return 0;
        } else if (p->request==DESK_SETTINGS_SAVER_PREVIEW) {
            if (p->values[0]>2 || p->values[1] || p->values[2]) return 0;
        } else if (p->request == DESK_SETTINGS_FOLDER_CLICK) {
            if (p->values[0] > 1 || p->values[1] || p->values[2]) return 0;
        } else if (p->request == DESK_SETTINGS_SOUND_TEST) {
            if (p->values[0] >= SOUND_EVENTS || p->values[1] || p->values[2]) return 0;
        } else if ((p->request != DESK_SETTINGS_RELOAD && p->request != DESK_SETTINGS_SOUND_RELOAD &&
                    p->request != DESK_SETTINGS_AUDIO_TEST && p->request != DESK_SETTINGS_OPEN_POWER && p->request != DESK_SETTINGS_PROGRAMS &&
                    p->request != DESK_SETTINGS_PASSWORD_SET /* sec-user-04 */ &&
                    p->request != DESK_SETTINGS_SHELLSTATE /* fx-sshchk round 5 */ &&
                    p->request != DESK_SETTINGS_RESTART /* fx-ndis round 33 */) || p->values[0] || p->values[1] || p->values[2]) return 0;
        n = 24;
        break;
    case DESK_MIXER_SET:
        if (!client || m->data[0] != DESK_SHELL_VERSION || (m->length != 20 && m->length != 28)) return 0;
        p->serial = desk_get32(m->data + 4);
        p->width = desk_get32(m->data + 8);    /* left */
        p->height = desk_get32(m->data + 12);  /* right */
        p->flags = desk_get32(m->data + 16);   /* mute */
        if (p->width > 100 || p->height > 100 || p->flags > 1) return 0;
        if (m->length==28) {
            p->values[0]=desk_get32(m->data+20); p->values[1]=desk_get32(m->data+24);
            if (p->values[0]<CIUKI_MIXER_WAVE || p->values[0]>CIUKI_MIXER_TREBLE || p->values[1]>1 ||
                (p->values[1] && (p->values[0]==CIUKI_MIXER_MIDI || p->values[0]>=CIUKI_MIXER_MIC_BOOST))) return 0;
        }
        n = m->length;
        break;
    case DESK_NOTIFY: case DESK_NOTIFY_EVENT:
        /* fx-notify: native notifications (protocol.h). */
        if (m->data[0]!=DESK_SHELL_VERSION || m->length<12 || !notify_parse(m->data+4,m->length-4,client,p)) return 0;
        n=m->length; break;
    case DESK_KEY: case DESK_MOTION: case DESK_BUTTON:
        if (client || m->length != 44) return 0;
        p->event.sequence = desk_get32(m->data + 4);
        p->event.source = desk_get32(m->data + 8);
        p->event.generation = desk_get32(m->data + 12);
        p->event.type = desk_get32(m->data + 16);
        p->event.monotonic_ns = desk_get32(m->data + 20) |
                                 (uint64_t)desk_get32(m->data + 24) << 32;
        p->event.code = (int32_t)desk_get32(m->data + 28);
        p->event.value = (int32_t)desk_get32(m->data + 32);
        p->event.value2 = (int32_t)desk_get32(m->data + 36);
        p->event.lost_count = desk_get32(m->data + 40);
        if (!valid_event(p->opcode, &p->event)) return 0;
        n = 44;
        break;
    default: return 0;
    }
    return m->length == n;
}

/* fx-notify: encode one native notification (protocol.h DESK_NOTIFY). */
static unsigned notify_put(uint8_t *at, const char *text, unsigned n) { if (n) memcpy(at, text, n); return n; }
/* No strlen: protocol.c is also built freestanding for the Win32 user32 layer. */
static unsigned notify_len(const char *s) { unsigned n=0; while (s[n] && n<4096) n++; return n; }
int desk_notify_messages(const struct desk_notify_request *r, struct ciuki_message out[DESK_NOTIFY_MESSAGES])
{
    const char *app=r->app ? r->app : "", *icon=r->icon ? r->icon : "", *category=r->category ? r->category : "";
    const char *summary=r->summary ? r->summary : "", *body=r->body ? r->body : "";
    unsigned na=notify_len(app), ni=notify_len(icon), nc=notify_len(category);
    unsigned ns=notify_len(summary), nb=notify_len(body), count=0;
    if (!r->serial || r->urgency>2 || r->timeout_ms< -1 || r->timeout_ms>DESK_NOTIFY_TIMEOUT_MAX || (r->flags&~DESK_NOTIFY_FLAGS) ||
        na>DESK_NOTIFY_APP_MAX || ni>DESK_NOTIFY_ICON_MAX || nc>DESK_NOTIFY_CATEGORY_MAX || !ns || ns>DESK_NOTIFY_SUMMARY_MAX ||
        nb>DESK_NOTIFY_BODY_MAX || r->action_count>2) return -EINVAL;
    struct ciuki_message *m=&out[count++];
    desk_message(m,DESK_NOTIFY,40+na+ni+nc); m->data[0]=DESK_SHELL_VERSION;
    desk_put32(m->data+4,r->serial); desk_put32(m->data+8,DESK_NOTIFY_HEAD); desk_put32(m->data+12,r->urgency);
    desk_put32(m->data+16,(uint32_t)r->timeout_ms); desk_put32(m->data+20,r->replaces); desk_put32(m->data+24,r->flags);
    desk_put32(m->data+28,na); desk_put32(m->data+32,ni); desk_put32(m->data+36,nc);
    unsigned at=40; at+=notify_put(m->data+at,app,na); at+=notify_put(m->data+at,icon,ni); notify_put(m->data+at,category,nc);
    m=&out[count++];
    desk_message(m,DESK_NOTIFY,16+ns); m->data[0]=DESK_SHELL_VERSION;
    desk_put32(m->data+4,r->serial); desk_put32(m->data+8,DESK_NOTIFY_SUMMARY); desk_put32(m->data+12,ns); memcpy(m->data+16,summary,ns);
    for (unsigned off=0;off<nb;) {
        unsigned chunk=nb-off<DESK_NOTIFY_CHUNK ? nb-off : DESK_NOTIFY_CHUNK;
        while (chunk<nb-off && chunk && ((unsigned char)body[off+chunk]&0xc0u)==0x80u) chunk--;   /* whole UTF-8 sequences */
        m=&out[count++];
        desk_message(m,DESK_NOTIFY,24+chunk); m->data[0]=DESK_SHELL_VERSION;
        desk_put32(m->data+4,r->serial); desk_put32(m->data+8,DESK_NOTIFY_BODY); desk_put32(m->data+12,off);
        desk_put32(m->data+16,nb); desk_put32(m->data+20,chunk); memcpy(m->data+24,body+off,chunk);
        off+=chunk;
    }
    for (unsigned k=0;k<r->action_count;k++) {
        const char *key=r->action_key[k] ? r->action_key[k] : "", *label=r->action_label[k] ? r->action_label[k] : "";
        unsigned nk=notify_len(key), nl=notify_len(label);
        if (!nk || nk>DESK_NOTIFY_KEY_MAX || !nl || nl>DESK_NOTIFY_LABEL_MAX) return -EINVAL;
        m=&out[count++];
        desk_message(m,DESK_NOTIFY,24+nk+nl); m->data[0]=DESK_SHELL_VERSION;
        desk_put32(m->data+4,r->serial); desk_put32(m->data+8,DESK_NOTIFY_ACTION); desk_put32(m->data+12,k);
        desk_put32(m->data+16,nk); desk_put32(m->data+20,nl); memcpy(m->data+24,key,nk); memcpy(m->data+24+nk,label,nl);
    }
    m=&out[count++];
    desk_message(m,DESK_NOTIFY,12); m->data[0]=DESK_SHELL_VERSION;
    desk_put32(m->data+4,r->serial); desk_put32(m->data+8,DESK_NOTIFY_SHOW);
    return (int)count;
}
