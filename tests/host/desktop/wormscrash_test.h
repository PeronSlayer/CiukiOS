/* Replay the exact raw keyboard error output through the production desktop.
 * SPDX-License-Identifier: MIT */
#include "../wormscrash_wire.h"
static void wormscrash_keyboard_loss(void)
{
    struct ciuki_input_event events[4][32]; unsigned counts[4];
    if (!wormscrash_load(events, counts)) return;
    unsigned saved_leases=leases, saved_revokes=revokes, saved_revoke_calls=revoke_calls;
    for (unsigned v=0; v<4; v++) {
        setup(); int root=peer(10,42), game=create(root,20,1,1,0,0);
        create(root,21,2,1,DESK_V3_POPUP|DESK_V3_TOPMOST,0); /* old front end */
        desk_focus(&d,game); flush();
        d.lease_route=fake_lease_route; route_count=0; route_error=0;
        d.v3_lease=lease; request_lease(root,1); assert(d.v3_lease_state==1);
        struct ciuki_message m; msg(&m,DESK_V3_POINTER,20,1,1);
        desk_put32(m.data+16,DESK_V3_CAPTURE|DESK_V3_CLIP);
        desk_put32(m.data+28,320); desk_put32(m.data+32,200);
        assert(!desk_v3_receive(&d,root,&m));
        desk_lease_route_tick(&d); assert(!strcmp(desk_lease_route_state(&d),"armed"));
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
