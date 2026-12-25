/* fx-pointprint c35: WM_HELP between USER32 and Win16 code with the 18-byte Win16 HELPINFO (Windows 95 SDK 16-bit
 * WINUSER.H, WINVER 0x0400: DWORD cbSize; int iContextType; int iCtrlId; HANDLE hItemHandle; DWORD dwContextId;
 * POINT MousePos). The expected guest bytes are written out here independently of records.c.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct w16ui ui;
static uint8_t memory[65536];
static unsigned live, temporaries, entered;
static struct w16ui_message seen;
static uint8_t seen_help[18];
static int read_guest(void *o, uint32_t p, void *out, uint32_t n) {
    (void)o; if (p >> 16 != 0x87 || n > 65536u - (p & 65535)) return 0;
    memcpy(out, memory + (p & 65535), n); return 1;
}
static int write_guest(void *o, uint32_t p, const void *in, uint32_t n) {
    (void)o; if (p >> 16 != 0x87 || n > 65536u - (p & 65535)) return 0;
    memcpy(memory + (p & 65535), in, n); return 1;
}
static void *allocate(void *o, uint32_t n) { (void)o; void *p = malloc(n); if (p) live++; return p; }
static void release(void *o, void *p) { (void)o; assert(live); live--; free(p); }
static int temporary(void *o, uint32_t n, uint32_t *p) {
    (void)o; assert(n == 18 && !temporaries); temporaries++; *p = 0x875000; return 1;
}
static void free_temporary(void *o, uint32_t p) { (void)o; assert(p == 0x875000 && temporaries); temporaries--; }
static int enter16_typed(void *o, uint32_t proc, uint16_t instance, unsigned kind, const struct w16ui_message *m, uint32_t *out) {
    (void)o; assert(proc == 0x870040 && instance == 3 && (kind == W16UI_PROC_WINDOW || kind == W16UI_PROC_DIALOG));
    seen = *m; entered++;
    if (m->lparam) { assert(m->lparam == 0x875000 && temporaries == 1); memcpy(seen_help, memory + 0x5000, 18); }
    *out = 1; return 1;
}
static void expect(const uint8_t *g, uint16_t type, uint16_t control, uint16_t item, uint32_t context, uint16_t x, uint16_t y) {
    const uint8_t want[18] = {18, 0, 0, 0, (uint8_t)type, (uint8_t)(type >> 8), (uint8_t)control, (uint8_t)(control >> 8),
        (uint8_t)item, (uint8_t)(item >> 8), (uint8_t)context, (uint8_t)(context >> 8), (uint8_t)(context >> 16),
        (uint8_t)(context >> 24), (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8)};
    assert(!memcmp(g, want, 18));
}
int main(void) {
    struct w16ui_ops ops = {.read = read_guest, .write = write_guest, .allocate = allocate, .release = release,
        .temporary = temporary, .free_temporary = free_temporary, .enter16_typed = enter16_typed};
    w16ui_init(&ui, &ops, 0, 1);
    uint16_t owner, button, menu;
    assert(w16ui_handle16(&ui, W16UI_WINDOW, 0x2401, &owner) && w16ui_handle16(&ui, W16UI_WINDOW, 0x2402, &button));
    assert(w16ui_handle16(&ui, W16UI_MENU, 0x2501, &menu));
    /* 1. The table lists WM_HELP as a pointer message: deliverable to 16-bit code, synchronous only. */
    assert(w16ui_message_class(0x53) == W16UI_POINTER && w16ui_deliverable16(0x53));

    /* 2. USER32 -> a Win16 window procedure (F1, What's This?, a message box's help event to its Win16 owner). */
    HELPINFO hi = {.cbSize = sizeof(HELPINFO), .iContextType = HELPINFO_WINDOW, .iCtrlId = -1,
                   .hItemHandle = (HANDLE)(uintptr_t)0x2402, .dwContextId = 0x12345678u, .MousePos = {-5, 700}};
    struct w16ui_call call = {(HWND)(uintptr_t)0x2401, 0x53, 0, (LPARAM)&hi};
    intptr_t result = 0;
    assert(w16ui_call16_as(&ui, 0x870040, 3, W16UI_PROC_WINDOW, &call, &result) && result == 1 && entered == 1);
    assert(seen.hwnd == owner && seen.message == 0x53 && seen.wparam == 0 && seen.lparam == 0x875000);
    expect(seen_help, 1, 0xffff, button, 0x12345678u, 0xfffb, 700);
    assert(!temporaries && !live && !ui.depth && !ui.callback_depth);
    /* A menu item (HELPINFO_MENUITEM): the 16-bit menu handle; a dialog procedure gets the same record. */
    hi.iContextType = HELPINFO_MENUITEM; hi.iCtrlId = 0x123; hi.hItemHandle = (HANDLE)(uintptr_t)0x2501; hi.dwContextId = 7;
    hi.MousePos = (POINT){10, -20};
    assert(w16ui_call16_as(&ui, 0x870040, 3, W16UI_PROC_DIALOG, &call, &result) && entered == 2);
    expect(seen_help, 2, 0x123, menu, 7, 10, 0xffec);
    /* No HELPINFO: lParam stays 0, no guest copy. */
    call.lparam = 0; memset(seen_help, 0xee, sizeof(seen_help));
    assert(w16ui_call16_as(&ui, 0x870040, 3, W16UI_PROC_WINDOW, &call, &result) && entered == 3);
    assert(seen.message == 0x53 && seen.lparam == 0 && !temporaries && seen_help[0] == 0xee);

    /* 3. Win16 code -> USER32 (SendMessage16, DefWindowProc16): a native HELPINFO for the call. */
    const uint8_t guest[18] = {18, 0, 0, 0, 1, 0, 0xfe, 0xff, (uint8_t)button, (uint8_t)(button >> 8),
                               0x0d, 0xf0, 0xad, 0x0b, 0x9c, 0xff, 0x10, 0x00};
    memcpy(memory + 0x0600, guest, sizeof(guest));
    struct w16ui_scope scope;
    struct w16ui_message m = {owner, 0x53, 0, 0x870600};
    assert(w16ui_begin(&ui, &scope, &m, 0, 0));
    const HELPINFO *n = (const HELPINFO *)scope.call.lparam;
    assert(n && scope.call.message == 0x53 && scope.call.hwnd == (HWND)(uintptr_t)0x2401 && !scope.declined);
    assert(n->cbSize == sizeof(HELPINFO) && n->iContextType == HELPINFO_WINDOW && n->iCtrlId == -2);
    assert(n->hItemHandle == (HANDLE)(uintptr_t)0x2402 && n->dwContextId == 0x0badf00du);
    assert(n->MousePos.x == -100 && n->MousePos.y == 16);
    /* Round trip: back to 16 bits, the same bytes. */
    uint8_t again[18];
    assert(w16ui_helpinfo16(&ui, n, again) && !memcmp(again, guest, 18));
    assert(w16ui_finish(&ui, &scope, 0, 0) && !live);
    /* A menu item handle that names no menu fails the call; a NULL HELPINFO is passed as NULL. */
    memory[0x0604] = 2;
    memory[0x0608] = 0x77; memory[0x0609] = 0x07;
    assert(!w16ui_begin(&ui, &scope, &m, 0, 0) && ui.error == W16UI_INVALID_HANDLE && !live);
    m.lparam = 0;
    assert(w16ui_begin(&ui, &scope, &m, 0, 0) && scope.call.lparam == 0 && !scope.declined);
    w16ui_cancel(&ui, &scope);
    /* 4. PostMessage16 of WM_HELP is refused, as USER refuses a posted pointer message (ERROR_MESSAGE_SYNC_ONLY). */
    m.lparam = 0x870600; memory[0x0604] = 1;
    assert(!w16ui_begin(&ui, &scope, &m, 0, 1) && ui.error == W16UI_SYNC_ONLY && !live);
    /* 5. The posted-message packer (GetMessage) and the WH_CALLWNDPROC packer take a WM_HELP without a HELPINFO. */
    struct w16ui_message packed;
    const struct w16ui_call bare = {(HWND)(uintptr_t)0x2401, 0x53, 0, 0};
    assert(w16ui_pack16(&ui, &bare, &packed) && packed.hwnd == owner && packed.message == 0x53 && !packed.lparam);
    const struct w16ui_call full = {(HWND)(uintptr_t)0x2401, 0x53, 0, (LPARAM)&hi};
    assert(!w16ui_pack16(&ui, &full, &packed));
    puts("PASS c35 WM_HELP to and from Win16 code with the 18-byte Win16 HELPINFO");
    return 0;
}
