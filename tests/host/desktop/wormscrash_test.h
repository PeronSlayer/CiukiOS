/* Replay the exact raw keyboard error output through the production desktop.
 * SPDX-License-Identifier: MIT */
#include "../wormscrash_wire.h"
static int create_at(int root, int fd, unsigned id, unsigned style, int x, int y, unsigned w, unsigned h);
static void wormscrash_keyboard_loss(void)
{
    struct ciuki_input_event events[4][32]; unsigned counts[4];
    if (!wormscrash_load(events, counts)) return;
    unsigned saved_leases=leases, saved_revokes=revokes, saved_revoke_calls=revoke_calls;
    for (unsigned v=0; v<4; v++) {
        /* A full-screen game, with its old topmost front end hidden but
         * still alive. A visible front end correctly pauses direct display
         * ownership; generic create() is only a 200x100 captioned window. */
        setup(); int root=peer(10,42), game=create_at(root,20,1,DESK_V3_POPUP,0,0,320,200);
        int front=create_state(root,21,2,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0,2); /* old front end */
        assert(!desk_scene_visible(&d,&d.clients[front]));
        struct desk_box game_box=desk_content(&d.clients[game]);
        assert(!game_box.x && !game_box.y && game_box.w==320 && game_box.h==200);
        desk_focus(&d,game); flush();
        d.lease_route=fake_lease_route; route_count=0; route_error=0;
        d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1);
        struct ciuki_message m; msg(&m,DESK_V3_POINTER,20,1,1);
        desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_CLIP);
        desk_put32(m.data+28,320); desk_put32(m.data+32,200);
        assert(!desk_v3_receive(&d,root,&m));
        desk_lease_route_tick(&d);
        assert(d.v3_lease_state==1 && !d.v3_lease_composed);
        if (strcmp(desk_lease_route_state(&d),"armed-cover"))
            fprintf(stderr,"wormscrash route=%s calls=%u flags=%u\n",desk_lease_route_state(&d),route_count,route_count ? route_calls[0].flags : 0);
        assert(!strcmp(desk_lease_route_state(&d),"armed-cover"));
        assert(route_count==1 && route_calls[0].window==1 &&
               (route_calls[0].flags&(CIUKI_INPUT_LEASE_ARM|CIUKI_INPUT_LEASE_COVER|CIUKI_INPUT_LEASE_CLIP))==
                   (CIUKI_INPUT_LEASE_ARM|CIUKI_INPUT_LEASE_COVER|CIUKI_INPUT_LEASE_CLIP));
        flush(); unsigned before=fake_sent, routes=route_count;
        for (unsigned k=0; k<counts[v]; k++) desk_input(&d,&events[v][k]);
        assert(d.focus==game && d.v3_pointer_window==game+1 &&
               d.clients[game].v3_pointer==(DESK_V3_CAPTURE|DESK_V3_CLIP));
        assert(!d.keys[0x11] && d.keys[0x1e] && d.keys[0x1d] && (d.buttons&5)==5);
        desk_lease_route_tick(&d); assert(route_count==routes);
        struct ciuki_input_event right={.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_RIGHT,.value=1};
        desk_input(&d,&right); right.value=0; desk_input(&d,&right); flush();
        unsigned right_edges=0;
        for (unsigned k=before; k<fake_sent; k++) {
            struct desk_packet p;
            assert(desk_parse(&fake_messages[k],0,NULL,&p));
            assert(p.opcode!=DESK_V3_POINTER_STATE || (p.flags&DESK_V3_CAPTURE));
            if (p.opcode==DESK_BUTTON && p.event.code==CIUKI_BUTTON_RIGHT) {
                assert(p.window_id==1); right_edges++;
            }
        }
        assert(right_edges==2 && d.focus==game);
        cleanup();
    }
    leases=saved_leases; revokes=saved_revokes; revoke_calls=saved_revoke_calls;
    puts("PASS fx-wormscrash desktop: raw 00/FF/parity/timeout keep capture, clip, focus and route; right-click reaches game, no pointer loss");
}
