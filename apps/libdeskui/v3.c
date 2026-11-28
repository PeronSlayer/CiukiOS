/* SPDX-License-Identifier: MIT */
#include "v3.h"
#include <errno.h>
#include <string.h>
int du3_connect(struct du3_connection *c, int channel, const struct du3_transport *t)
{
    if (!c || !t || !t->send || !t->recv || !t->info || !t->close || channel<0) { errno=EINVAL; return -1; }
    memset(c,0,sizeof(*c)); c->channel=channel; c->transport=*t;
    struct ciuki_message m; desk_v3_message(&m,DESK_HELLO,0,0,0,0);
    m.data[2]=DESK_V3_SESSION_MINOR;
    return t->send(channel,&m,DONTWAIT);
}
uint32_t du3_session_answer(struct du3_connection *c, uint32_t id,
    uint32_t generation, uint32_t serial, uint32_t answer)
{
    uint8_t b[8]; desk_put32(b,serial); desk_put32(b+4,answer);
    return du3_request(c,DESK_SESSION_ANSWER,id,generation,b,sizeof(b),-1);
}
static int send_packet(struct du3_connection *c, unsigned op, uint32_t id,
                       uint32_t generation, const void *payload, unsigned bytes, int fd, uint32_t token)
{
    if (!c || c->disconnected) { errno=EPIPE; return -1; }
    if (bytes>240 || (bytes && !payload)) { errno=EINVAL; return -1; }
    struct ciuki_message m; struct desk_packet p; struct ciuki_surface_info info={0};
    desk_v3_message(&m,op,bytes,token,id,generation);
    if (bytes) memcpy(m.data+16,payload,bytes);
    if (fd>=0) { m.fd_count=1; m.fds[0]=fd; if (c->transport.info(fd,&info)) return -1; }
    /* DAMAGE/PRESENT need the retained window's geometry at the server. Validate their
     * wire bounds locally with the maximum supported XRGB8888 allocation. */
    if (op==DESK_DAMAGE || op==DESK_V3_PRESENT || op==DESK_SCROLL) info=(struct ciuki_surface_info){.size=sizeof(info),.width=2048,.height=2048,
        .stride=8192,.format=CIUKI_SURFACE_XRGB8888,.allocation_bytes=16777216};
    if (!desk_parse(&m,1,&info,&p) || op==DESK_HELLO || op==DESK_PONG) { errno=EINVAL; return -1; }
    return c->transport.send(c->channel,&m,DONTWAIT)<0 ? -1 : 0;
}
uint32_t du3_request(struct du3_connection *c, unsigned op, uint32_t id,
                     uint32_t generation, const void *payload, unsigned bytes, int fd)
{
    if (!c || c->disconnected) { errno=EPIPE; return 0; }
    uint32_t token=c->request+1; if (!token) token=1;
    if (send_packet(c,op,id,generation,payload,bytes,fd,token)<0) return 0;
    c->request=token; return token;
}
int du3_notify(struct du3_connection *c, unsigned op, uint32_t id,
               uint32_t generation, const void *payload, unsigned bytes)
{
    /* Only operations whose caller needs no RESULT. A mode change, window
     * creation or GL PRESENT must retain its definitive acknowledgement. */
    if (op!=DESK_DAMAGE && op!=DESK_SCROLL && op!=DESK_TEXT_CARET &&
        op!=DESK_V3_SOUND && op!=DESK_ACCESS_PUBLISH &&
        /* fx-w32resize: the ACK of a move/size step is never answered */
        !(op==DESK_V3_SIZEMOVE && payload && bytes==8 && desk_get32(payload)==DESK_SIZEMOVE_ACK) &&
        !(op==DESK_V3_FOREGROUND && payload && bytes>=4 && desk_get32(payload)==DESK_FG_MENU)) {
        errno=EINVAL; return -1;
    }
    return send_packet(c,op,id,generation,payload,bytes,-1,0);
}
int du3_next(struct du3_connection *c, struct desk_packet *p)
{
    if (!c || !p || c->disconnected) { errno=EPIPE; return -1; }
    struct ciuki_message m; int r=c->transport.recv(c->channel,&m,DONTWAIT);
    if (r==0) c->disconnected=1;
    if (r!=1) return r;
    int valid=m.data[0]==DESK_V3_VERSION && desk_parse(&m,0,NULL,p);
    p->attachment_fd=-1; p->clipboard_fd=-1;
    for (unsigned k=0;k<m.fd_count && k<4;k++) if (m.fds[k]>=0) {
        if (valid && p->opcode==DESK_DROP_FILES && !k) p->attachment_fd=m.fds[k];
        else if (valid && p->opcode==DESK_V3_CLIPBOARD_EVENT && m.fd_count==1 && !k) p->clipboard_fd=m.fds[k];
        else c->transport.close(m.fds[k]);
    }
    if (!valid) { c->disconnected=1; errno=EINVAL; return -1; }
    /* The additive lease tuple stays with its window event in desk_packet;
     * callers must replace cached FRAME tokens on every grant. */
    if (p->opcode==DESK_V3_LEASE_EVENT && p->flags!=1) memset(&p->lease,0,sizeof(p->lease));
    return 1;
}
int du3_ui_progress(struct du3_connection *c, uint32_t id, uint32_t generation, uint32_t ping)
{
    if (!c || c->disconnected) { errno=EPIPE; return -1; }
    /* q3exec3: as du3_request, a reply names a live window (the desktop ends
     * the connection for a PONG with window or generation 0). */
    if (!id || !generation) { errno=EINVAL; return -1; }
    struct ciuki_message m; desk_v3_message(&m,DESK_PONG,4,0,id,generation); desk_put32(m.data+16,ping);
    return c->transport.send(c->channel,&m,DONTWAIT);
}
uint32_t du3_window_order(struct du3_connection *c, uint32_t id, uint32_t generation,
    uint32_t flags, uint32_t after, uint32_t after_generation, uint32_t owner, uint32_t owner_generation)
{
    uint8_t b[20];
    desk_put32(b,flags); desk_put32(b+4,after); desk_put32(b+8,after_generation);
    desk_put32(b+12,owner); desk_put32(b+16,owner_generation);
    return du3_request(c,DESK_V3_WINDOW_ORDER,id,generation,b,sizeof(b),-1);
}

uint32_t du3_power_reply(struct du3_connection *c, uint32_t id,
    uint32_t generation, uint32_t serial, uint32_t answer)
{
    uint8_t b[8];desk_put32(b,serial);desk_put32(b+4,answer);
    return du3_request(c,DESK_POWER_REPLY,id,generation,b,sizeof(b),-1);
}
