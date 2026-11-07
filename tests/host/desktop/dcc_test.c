/* Direct Cable Connection host tests: settings, record, RFC 1002 node
 * status against the production peer server's responder (apps/netshare
 * ns_nb_reply), the window's host/guest flows over a model of the kernel
 * serial Dial-Up slot, the parallel-cable refusal and the View Host path.
 * SPDX-License-Identifier: MIT */
#include "dcc.h"
#include "acc_test.h"
#include "../../../apps/netshare/share.h"
#include <errno.h>
#define PP_HTONL_TEST(x) __builtin_bswap32(x)
int ns_nb_reply(const struct ns_config *, uint32_t, int, const uint8_t *, size_t, uint8_t *, size_t);
void ns_defaults(struct ns_config *);

/* ---- model of the kernel serial slot (syscall 90 DUN semantics) */
static struct ciuki_dialup kernel = { .version = 1, .size = sizeof(struct ciuki_dialup), .generation = 7 };
static struct ciuki_dialup last_connect; static unsigned connects, disconnects, opens, queries; static int fail_next;
static char opened[64], saved[128], stored[128];
static uint8_t sent_query[64]; static uint8_t pending_reply[600]; static int pending_bytes = -EAGAIN;
static int call(void *ctx, unsigned op, struct ciuki_dialup *r)
{
    (void)ctx; assert(r->version == 1 && r->size == sizeof(*r));
    if (op == CIUKI_DUN_CONNECT) {
        if (fail_next) { int e = fail_next; fail_next = 0; return e; }
        assert(r->generation == kernel.generation);
        last_connect = *r; connects++;
        kernel = *r; kernel.generation++; kernel.state = CIUKI_DUN_DIALING; kernel.error = 0;
        memset(kernel.password, 0, sizeof(kernel.password));
    } else if (op == CIUKI_DUN_DISCONNECT) {
        assert(r->generation == kernel.generation); disconnects++;
        kernel.state = CIUKI_DUN_OFFLINE; kernel.address = kernel.peer = 0;
    }
    *r = kernel; memset(r->password, 0, sizeof(r->password)); return 0;
}
static int query(void *ctx, uint32_t peer, const uint8_t *data, size_t n)
{ (void)ctx; assert(peer == kernel.peer && n == 50); memcpy(sent_query, data, n); queries++; return 0; }
static int answer(void *ctx, uint8_t *data, size_t n)
{ (void)ctx; if (pending_bytes < 0) return pending_bytes; assert((size_t)pending_bytes <= n); memcpy(data, pending_reply, (size_t)pending_bytes); int b = pending_bytes; pending_bytes = -EAGAIN; return b; }
static int open_host(void *ctx, const char *unc) { (void)ctx; snprintf(opened, sizeof(opened), "%s", unc); opens++; return 0; }
static int sharing_state = 1;
static int sharing(void *ctx) { (void)ctx; return sharing_state; }
static int load(void *ctx, char *out, size_t cap) { (void)ctx; size_t n = strlen(stored); if (!n) return -ENOENT; assert(n < cap); memcpy(out, stored, n); return (int)n; }
static int save(void *ctx, const char *text) { (void)ctx; snprintf(saved, sizeof(saved), "%s", text); snprintf(stored, sizeof(stored), "%s", text); return 0; }
static const struct dcc_backend backend = { call, query, answer, open_host, sharing, load, save, NULL };

static void type(struct du_ui *u, int id, const char *text)
{ du_focus(u, id); for (const char *p = text; *p; p++) { unsigned ch = (unsigned char)*p; struct du_widget *w = du_get(u, id); size_t n = strlen(w->text); w->text[n] = (char)ch; w->text[n + 1] = 0; } }
static void tick(struct du_ui *u, struct dcc_app *a) { u->now += 250000000ull; dcc_poll(a); }
static void select_port(struct du_ui *u, unsigned port) { du_get(u, DCC_PORT)->value = (int)port; struct du_event e = { .type = DU_EV_SELECT, .id = DCC_PORT, .index = (int)port }; dcc_event(u, &e, u->user); }

int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    /* Settings text and the kernel record. */
    struct dcc_settings s; dcc_settings_default(&s);
    char text[128]; assert(dcc_settings_format(&s, text, sizeof(text)) > 0);
    struct dcc_settings back; assert(!dcc_settings_parse(text, &back) && !memcmp(&back, &s, sizeof(s)));
    assert(dcc_settings_parse("role=host\nport=9\nbaud=115200\npassword=0\n", &back) == -EINVAL);
    assert(dcc_settings_parse("role=host\nport=1\nbaud=1234\npassword=0\n", &back) == -EINVAL);
    assert(dcc_settings_parse("role=host\nport=1\n", &back) == -EINVAL);
    struct ciuki_dialup r;
    s = (struct dcc_settings){ DCC_HOST, 1, 57600, 1 };
    assert(dcc_record(&s, "", 3, &r) == -EINVAL);
    assert(!dcc_record(&s, "cable", 3, &r) && r.flags == CIUKI_DUN_CABLE_HOST && r.port == 1 && r.baud == 57600 && !strcmp(r.password, "cable") && r.generation == 3);
    s.password_on = 0; assert(!dcc_record(&s, "ignored", 3, &r) && !r.password[0]);
    s = (struct dcc_settings){ DCC_GUEST, 0, 115200, 0 };
    assert(!dcc_record(&s, "pw", 1, &r) && r.flags == CIUKI_DUN_CABLE_GUEST && !strcmp(r.password, "pw") && !(r.flags & CIUKI_DUN_DEFAULT_ROUTE));
    s.port = DCC_LPT; assert(dcc_record(&s, "", 1, &r) == -EOPNOTSUPP);
    char unc[32]; assert(dcc_host_path(0, unc, sizeof(unc)) == -EINVAL);

    /* RFC 1002 node status against the production netshare responder. */
    uint8_t q[50]; assert(dcc_nbstat_query(q, 0x1234) == 50 && q[46] == 0 && q[47] == 0x21);
    struct ns_config *config = calloc(1, sizeof(*config)); assert(config);
    ns_defaults(config); strcpy(config->computer, "CIUKIHOST"); config->files = 1;
    uint8_t reply[600]; int n = ns_nb_reply(config, 0, 0, q, sizeof(q), reply, sizeof(reply)); assert(n > 57);
    char name[16]; assert(!dcc_nbstat_parse(reply, (size_t)n, 0x1234, name) && !strcmp(name, "CIUKIHOST"));
    assert(dcc_nbstat_parse(reply, (size_t)n, 0x9999, name) == -EPROTO);
    assert(dcc_nbstat_parse(reply, 40, 0x1234, name) == -EPROTO);
    reply[57 + 16] |= 0x80; reply[57 + 18 + 16] |= 0x80;   /* both unique names marked group: none left */
    assert(dcc_nbstat_parse(reply, (size_t)n, 0x1234, name) == -ENOENT);

    /* Window: first run opens the setup page; the parallel cable is refused. */
    static uint32_t pixels[DCC_W * DCC_H]; static struct du_ui ui; static struct dcc_app app;
    du_init(&ui, pixels, DCC_W, DCC_H);
    dcc_attach(&app, &ui, &backend);
    assert(app.page == DCC_PAGE_SETUP && !du_get(&ui, DCC_ROLE_HOST)->hidden && du_get(&ui, DCC_START)->hidden);
    assert(du_get(&ui, DCC_ROLE_GUEST)->value && du_get(&ui, DCC_USE_PASSWORD)->disabled);
    du_render(&ui); at_save(folder, "dcc-setup", &ui);
    select_port(&ui, DCC_LPT); at_click_widget(&ui, DCC_FINISH);
    assert(ui.dialog.kind == DU_DLG_MESSAGE && ui.dialog.id == DCC_D_PARALLEL && strstr(ui.dialog.text, "Parallel") && !connects && !saved[0]);
    du_render(&ui); at_save(folder, "dcc-parallel", &ui);
    at_tap(&ui, DU_KEY_ENTER); assert(ui.dialog.kind == DU_DLG_NONE);

    /* Guest on COM2: Finish saves the choice and connects at once. */
    select_port(&ui, 1); type(&ui, DCC_PASSWORD, "cable");
    at_click_widget(&ui, DCC_FINISH);
    assert(connects == 1 && last_connect.flags == CIUKI_DUN_CABLE_GUEST && last_connect.port == 1 && last_connect.baud == 115200 && !strcmp(last_connect.password, "cable"));
    assert(!strcmp(saved, "role=guest\nport=1\nbaud=115200\npassword=0\n") && !strstr(saved, "cable"));
    assert(app.page == DCC_PAGE_STATUS && strstr(du_get(&ui, DCC_STATUS)->text, "Connecting to the host computer over Serial cable on COM2"));
    assert(du_get(&ui, DCC_VIEW)->disabled && !strcmp(du_get(&ui, DCC_START)->text, "&Disconnect"));
    /* PPP up: the guest names the host with a node-status query. */
    kernel.state = CIUKI_DUN_CONNECTED; kernel.address = PP_HTONL_TEST(0xa9fe3702u); kernel.peer = PP_HTONL_TEST(0xa9fe3701u);
    tick(&ui, &app); assert(queries == 1 && !du_get(&ui, DCC_VIEW)->disabled);
    uint16_t id = (uint16_t)(sent_query[0] << 8 | sent_query[1]);
    pending_bytes = ns_nb_reply(config, 0, 0, sent_query, 50, pending_reply, sizeof(pending_reply)); assert(pending_bytes > 0 && id);
    tick(&ui, &app); assert(!strcmp(app.host_name, "CIUKIHOST"));
    assert(strstr(du_get(&ui, DCC_STATUS)->text, "Connected to host CIUKIHOST (169.254.55.1) over Serial cable on COM2"));
    du_render(&ui); at_save(folder, "dcc-guest-connected", &ui);
    at_click_widget(&ui, DCC_VIEW); assert(opens == 1 && !strcmp(opened, "\\\\169.254.55.1"));
    tick(&ui, &app); assert(queries == 1);   /* the name is known: no more queries */
    /* Disconnect, then a failure is reported in Windows wording. */
    at_click_widget(&ui, DCC_START); assert(disconnects == 1 && kernel.state == CIUKI_DUN_OFFLINE && !app.running);
    assert(strstr(du_get(&ui, DCC_STATUS)->text, "Not connected"));
    at_click_widget(&ui, DCC_START); assert(connects == 2);
    kernel.state = CIUKI_DUN_FAILED; kernel.error = -EACCES; tick(&ui, &app);
    assert(!app.running && strstr(du_get(&ui, DCC_STATUS)->text, "password was not accepted"));
    kernel.state = CIUKI_DUN_OFFLINE; kernel.error = 0;

    /* Change to host with a password: Listen; the host waits again when its
     * guest hangs up; File and Printer Sharing off is pointed out. */
    at_click_widget(&ui, DCC_CHANGE); assert(app.page == DCC_PAGE_SETUP);
    at_click_widget(&ui, DCC_ROLE_HOST); assert(!du_get(&ui, DCC_USE_PASSWORD)->disabled && du_get(&ui, DCC_PASSWORD)->disabled);
    at_click_widget(&ui, DCC_USE_PASSWORD); assert(!du_get(&ui, DCC_PASSWORD)->disabled);
    du_get(&ui, DCC_PASSWORD)->text[0] = 0; at_click_widget(&ui, DCC_FINISH);
    assert(ui.dialog.kind == DU_DLG_MESSAGE && connects == 2); at_tap(&ui, DU_KEY_ENTER);
    type(&ui, DCC_PASSWORD, "s3cret"); sharing_state = 0; at_click_widget(&ui, DCC_FINISH);
    assert(connects == 3 && last_connect.flags == CIUKI_DUN_CABLE_HOST && !strcmp(last_connect.password, "s3cret") && last_connect.port == 1);
    assert(!strcmp(saved, "role=host\nport=1\nbaud=115200\npassword=1\n"));
    assert(strstr(du_get(&ui, DCC_STATUS)->text, "Waiting for the guest computer") && du_get(&ui, DCC_VIEW)->hidden);
    assert(strstr(du_get(&ui, DCC_DETAIL)->text, "File and Printer Sharing is off"));
    du_render(&ui); at_save(folder, "dcc-host-waiting", &ui);
    kernel.state = CIUKI_DUN_CONNECTED; kernel.address = PP_HTONL_TEST(0xa9fe3701u); kernel.peer = PP_HTONL_TEST(0xa9fe3702u);
    tick(&ui, &app); assert(strstr(du_get(&ui, DCC_STATUS)->text, "Connected to the guest computer (169.254.55.2)") && queries == 1);
    kernel.state = CIUKI_DUN_OFFLINE; kernel.address = kernel.peer = 0;
    tick(&ui, &app); assert(connects == 4 && app.running && strstr(du_get(&ui, DCC_STATUS)->text, "Waiting for the guest"));
    /* A connection already using the serial slot is not taken over. */
    assert(dcc_close(&app) == 1 && disconnects == 2 && kernel.state == CIUKI_DUN_OFFLINE);
    static struct du_ui ui2; static struct dcc_app second; static uint32_t pixels2[DCC_W * DCC_H];
    du_init(&ui2, pixels2, DCC_W, DCC_H); dcc_attach(&second, &ui2, &backend);
    assert(second.page == DCC_PAGE_STATUS && second.settings.role == DCC_HOST && second.settings.port == 1 && second.settings.password_on);
    kernel.state = CIUKI_DUN_CONNECTED; kernel.flags = CIUKI_DUN_DEFAULT_ROUTE;
    at_click_widget(&ui2, DCC_START); assert(connects == 4 && ui2.dialog.kind == DU_DLG_MESSAGE && strstr(ui2.dialog.text, "Another Dial-Up"));
    kernel.state = CIUKI_DUN_OFFLINE; at_tap(&ui2, DU_KEY_ENTER);
    at_click_widget(&ui2, DCC_START); assert(connects == 4 && strstr(ui2.dialog.text, "Passwords are not saved")); at_tap(&ui2, DU_KEY_ENTER);
    type(&ui2, DCC_PASSWORD, "s3cret");
    fail_next = -EBUSY; at_click_widget(&ui2, DCC_START); assert(connects == 4 && strstr(ui2.dialog.text, "COM2 is in use"));
    /* A standard user cannot be the host (the kernel refuses with -EPERM). */
    at_tap(&ui2, DU_KEY_ENTER); fail_next = -EPERM; at_click_widget(&ui2, DCC_START);
    assert(connects == 4 && strstr(ui2.dialog.text, "Only an administrator") && strstr(ui2.dialog.text, "guest"));
    free(config);
    puts("PASS dcc: settings, record, RFC 1002 node status with the netshare responder, parallel refusal, guest connect/name/View Host, host listen/password/re-listen, sharing notice, serial slot conflicts");
    return 0;
}
