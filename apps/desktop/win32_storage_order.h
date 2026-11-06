/* SPDX-License-Identifier: MIT
 * UI snapshot for an end-session RPC. No worker reads the live client array. */
#ifndef DESK_WIN32_STORAGE_ORDER_H
#define DESK_WIN32_STORAGE_ORDER_H
struct restart_order { uint8_t bytes[DESK_CLIENTS*8]; unsigned count; };
static void restart_order_capture(struct restart_order *order)
{
    order->count=0;
    if (!owner) return;
    int indices[DESK_CLIENTS];
    for (unsigned i=0;i<DESK_CLIENTS;i++) if (owner->clients[i].window && owner->clients[i].v3_win32_hwnd) {
        unsigned at=order->count++;
        while (at && owner->clients[indices[at-1]].order<owner->clients[i].order) { indices[at]=indices[at-1]; --at; }
        indices[at]=(int)i;
    }
    for (unsigned i=0;i<order->count;i++) {
        const struct desk_client *c=&owner->clients[indices[i]];
        desk_put32(order->bytes+i*8,c->v3_win32_hwnd); desk_put32(order->bytes+i*8+4,c->pid);
    }
}
#endif
