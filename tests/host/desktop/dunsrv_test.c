/* fx-bc-nw5: the Dial-Up Server window over a model of the kernel serial
 * Dial-Up slot in its answer role (CIUKI_DUN_ANSWER, syscall 90 semantics):
 * settings text, the CONNECT record, No/Allow caller access, Change
 * Password, Server Type (RAS refused, Require encrypted password), status
 * wording, Disconnect User, restart on changed settings, a busy slot and an
 * administrator-only refusal. SPDX-License-Identifier: MIT */
#include "dunsrv.h"
#include "acc_test.h"
#include <errno.h>

static struct ciuki_dialup kernel = { .version = 1, .size = sizeof(struct ciuki_dialup), .generation = 3 };
static struct ciuki_dialup last_connect; static unsigned connects, disconnects, caller_drops; static int fail_next;
static char stored[256];
static int call(void *ctx, unsigned op, struct ciuki_dialup *r)
{
    (void)ctx; assert(r->version == 1 && r->size == sizeof(*r));
    if (op == CIUKI_DUN_CONNECT) {
        if (fail_next) { int e = fail_next; fail_next = 0; return e; }
        assert(r->generation == kernel.generation && (r->flags & CIUKI_DUN_ANSWER));
        last_connect = *r; connects++;
        kernel = *r; kernel.generation++; kernel.state = CIUKI_DUN_DIALING; kernel.error = 0;
        memset(kernel.password, 0, sizeof(kernel.password));
    } else if (op == CIUKI_DUN_DISCONNECT) {
        assert(r->generation == kernel.generation);
        if (r->flags & CIUKI_DUN_CALLER) { caller_drops++; kernel.state = CIUKI_DUN_DIALING; kernel.address = kernel.peer = 0; }
        else { disconnects++; kernel.state = CIUKI_DUN_OFFLINE; }
    }
    *r = kernel; memset(r->password, 0, sizeof(r->password)); return 0;
}
static int load(void *ctx, char *out, size_t cap) { (void)ctx; size_t n = strlen(stored); if (!n) return -ENOENT; assert(n < cap); memcpy(out, stored, n); return (int)n; }
static int save(void *ctx, const char *text) { (void)ctx; snprintf(stored, sizeof(stored), "%s", text); return 0; }
static const struct dunsrv_backend backend = { call, load, save, NULL };
static void type(struct du_ui *u, struct du_widget *w, const char *text)
{ (void)u; size_t n = strlen(w->text); snprintf(w->text + n, sizeof(w->text) - n, "%s", text); }

int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    /* Settings and record. */
    struct dunsrv_settings s, back; dunsrv_settings_default(&s);
    assert(!s.allow && s.encrypted && s.password_on && s.type == DUNSRV_TYPE_DEFAULT);
    strcpy(s.comment, "Ciuki's server"); char text[256]; assert(dunsrv_settings_format(&s, text, sizeof(text)) > 0);
    assert(!dunsrv_settings_parse(text, &back) && !memcmp(&back, &s, sizeof(s)));
    assert(dunsrv_settings_parse("allow=1\nport=7\n", &back) == -EINVAL);
    struct ciuki_dialup r;
    assert(dunsrv_record(&s, "", 5, &r) == -EINVAL);
    assert(!dunsrv_record(&s, "letmein", 5, &r) && r.flags == (CIUKI_DUN_ANSWER | CIUKI_DUN_COMPRESS | CIUKI_DUN_ENCRYPTED_PASSWORD) && !strcmp(r.password, "letmein") && r.generation == 5);
    s.encrypted = 0; s.password_on = 0; assert(!dunsrv_record(&s, "ignored", 5, &r) && r.flags == (CIUKI_DUN_ANSWER | CIUKI_DUN_COMPRESS) && !r.password[0]);
    s.type = DUNSRV_TYPE_RAS; assert(dunsrv_record(&s, "", 5, &r) == -EOPNOTSUPP);
    struct ciuki_dialup d = { .flags = CIUKI_DUN_ANSWER, .state = CIUKI_DUN_DIALING };
    assert(!strcmp(dunsrv_status(&d, text, sizeof(text)), "Monitoring"));
    d.state = CIUKI_DUN_CONNECTED; d.peer = 0x0237fea9u; assert(!strcmp(dunsrv_status(&d, text, sizeof(text)), "Connected: caller 169.254.55.2"));
    d.flags = CIUKI_DUN_CABLE_HOST; assert(!strcmp(dunsrv_status(&d, text, sizeof(text)), "Idle"));

    /* Window: No caller access first; Allow without a password asks for one. */
    static uint32_t pixels[DUNSRV_W * DUNSRV_H]; static struct du_ui ui; static struct dunsrv_app app;
    du_init(&ui, pixels, DUNSRV_W, DUNSRV_H); dunsrv_attach(&app, &ui, &backend);
    assert(du_get(&ui, DUNSRV_NONE)->value && !du_get(&ui, DUNSRV_ALLOW)->value && du_get(&ui, DUNSRV_PASSWORD)->disabled);
    assert(!strcmp(du_get(&ui, DUNSRV_STATUS)->text, "Idle") && du_get(&ui, DUNSRV_DISCONNECT)->disabled);
    du_render(&ui); at_save(folder, "dunsrv-idle", &ui);
    at_click_widget(&ui, DUNSRV_ALLOW); assert(du_get(&ui, DUNSRV_ALLOW)->value && !du_get(&ui, DUNSRV_PASSWORD)->disabled);
    at_click_widget(&ui, DUNSRV_APPLY);
    assert(!connects && ui.dialog.kind == DU_DLG_MESSAGE && strstr(ui.dialog.text, "Change Password")); at_tap(&ui, DU_KEY_ENTER);
    /* Change Password: the two entries must match. */
    at_click_widget(&ui, DUNSRV_PASSWORD); assert(ui.dialog.id == DUNSRV_D_PASSWORD && ui.dialog.items[5].secret);
    type(&ui, &ui.dialog.items[5], "letmein"); type(&ui, &ui.dialog.items[7], "letmeout");
    /* fx-nestdlg: the reason is a message box owned by the dialog, which stays below it. */
    assert(ui.dialog.accept(&ui, 0, ui.dialog.accept_ctx) == 1 && ui.dialog.kind == DU_DLG_MESSAGE && du_dialog_depth(&ui) == 1 && strstr(ui.dialog.text, "do not match"));
    du_render(&ui); at_save(folder, "dunsrv-password", &ui);
    du_dialog_close(&ui); assert(ui.dialog.id == DUNSRV_D_PASSWORD && !du_dialog_depth(&ui));
    ui.dialog.items[7].text[0] = 0; type(&ui, &ui.dialog.items[7], "letmein");
    assert(!ui.dialog.accept(&ui, 0, ui.dialog.accept_ctx)); du_dialog_close(&ui);
    /* Server Type: the RAS type is refused; encrypted password stays required. */
    at_click_widget(&ui, DUNSRV_TYPE); assert(ui.dialog.id == DUNSRV_D_TYPE && ui.dialog.items[6].disabled && ui.dialog.items[7].value);
    ui.dialog.items[5].value = DUNSRV_TYPE_RAS; assert(ui.dialog.accept(&ui, 0, ui.dialog.accept_ctx) == 1 && ui.dialog.kind == DU_DLG_MESSAGE && strstr(ui.dialog.text, "NetBEUI RAS"));
    du_render(&ui); at_save(folder, "dunsrv-server-type", &ui);
    du_dialog_close(&ui); assert(ui.dialog.id == DUNSRV_D_TYPE && !du_dialog_depth(&ui));
    ui.dialog.items[5].value = DUNSRV_TYPE_PPP; assert(!ui.dialog.accept(&ui, 0, ui.dialog.accept_ctx)); du_dialog_close(&ui);
    /* Apply on COM2: the kernel answers; the password never reaches the settings file. */
    du_get(&ui, DUNSRV_PORT)->value = 1; type(&ui, du_get(&ui, DUNSRV_COMMENT), "Ciuki");
    at_click_widget(&ui, DUNSRV_APPLY);
    assert(connects == 1 && last_connect.port == 1 && last_connect.flags == (CIUKI_DUN_ANSWER | CIUKI_DUN_COMPRESS | CIUKI_DUN_ENCRYPTED_PASSWORD) && !strcmp(last_connect.password, "letmein"));
    assert(strstr(stored, "allow=1\nport=1\n") && strstr(stored, "type=1\n") && strstr(stored, "comment=Ciuki\n") && !strstr(stored, "letmein"));
    assert(!strcmp(du_get(&ui, DUNSRV_STATUS)->text, "Monitoring"));
    /* A caller connects: Disconnect User ends only that call. */
    kernel.state = CIUKI_DUN_CONNECTED; kernel.address = 0x0137fea9u; kernel.peer = 0x0237fea9u;
    ui.now += 600000000ull; dunsrv_poll(&app);
    assert(!strcmp(du_get(&ui, DUNSRV_STATUS)->text, "Connected: caller 169.254.55.2") && !du_get(&ui, DUNSRV_DISCONNECT)->disabled);
    du_invalidate(&ui, (struct du_rect){ 0, 0, DUNSRV_W, DUNSRV_H }); du_render(&ui); at_save(folder, "dunsrv-connected", &ui);
    at_click_widget(&ui, DUNSRV_DISCONNECT); assert(caller_drops == 1 && !disconnects && kernel.state == CIUKI_DUN_DIALING);
    /* Changed settings restart the server once it has stopped. */
    du_get(&ui, DUNSRV_PORT)->value = 2; at_click_widget(&ui, DUNSRV_APPLY);
    assert(disconnects == 1 && app.restart && connects == 1 && strstr(du_get(&ui, DUNSRV_STATUS)->text, "Restarting"));
    dunsrv_poll(&app); assert(!app.restart && connects == 2 && last_connect.port == 2);
    /* OK closes the window; the server keeps answering. A new window shows it. */
    at_click_widget(&ui, DUNSRV_OK); assert(app.closing && kernel.state == CIUKI_DUN_DIALING && disconnects == 1);
    static struct du_ui ui2; static struct dunsrv_app second; static uint32_t pixels2[DUNSRV_W * DUNSRV_H];
    du_init(&ui2, pixels2, DUNSRV_W, DUNSRV_H); dunsrv_attach(&second, &ui2, &backend);
    assert(du_get(&ui2, DUNSRV_ALLOW)->value && du_get(&ui2, DUNSRV_PORT)->value == 2 && !strcmp(du_get(&ui2, DUNSRV_STATUS)->text, "Monitoring"));
    assert(strstr(du_get(&ui2, DUNSRV_PASSWORD_LABEL)->text, "Change Password"));
    /* No caller access stops it. */
    at_click_widget(&ui2, DUNSRV_NONE); at_click_widget(&ui2, DUNSRV_APPLY); assert(disconnects == 2 && kernel.state == CIUKI_DUN_OFFLINE);
    /* Another connection on the serial slot is not taken over; a standard
     * user is refused by the kernel (-EPERM, administrators only). */
    kernel.state = CIUKI_DUN_CONNECTED; kernel.flags = CIUKI_DUN_DEFAULT_ROUTE;
    at_click_widget(&ui2, DUNSRV_ALLOW); at_click_widget(&ui2, DUNSRV_APPLY);
    assert(connects == 2 && ui2.dialog.kind == DU_DLG_MESSAGE && strstr(ui2.dialog.text, "Another Dial-Up")); at_tap(&ui2, DU_KEY_ENTER);
    kernel.state = CIUKI_DUN_OFFLINE; kernel.flags = 0;
    at_click_widget(&ui2, DUNSRV_PASSWORD); type(&ui2, &ui2.dialog.items[5], "pw"); type(&ui2, &ui2.dialog.items[7], "pw");
    assert(!ui2.dialog.accept(&ui2, 0, ui2.dialog.accept_ctx)); du_dialog_close(&ui2);
    fail_next = -EPERM; at_click_widget(&ui2, DUNSRV_APPLY);
    assert(connects == 2 && strstr(ui2.dialog.text, "Only an administrator"));
    du_render(&ui2); at_save(folder, "dunsrv-admin", &ui2);
    puts("PASS dunsrv: settings, record, status wording, Allow/No caller access, Change Password, Server Type (RAS refused), Disconnect User, restart, keeps answering after close, busy slot, administrator only");
    return 0;
}
