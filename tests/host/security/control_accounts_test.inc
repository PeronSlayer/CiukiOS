/* fx-uaccounts: Control Panel -> User Accounts end to end. The production
 * Control Panel (apps/control/main.c's native loop, cp_job worker,
 * completion channel and accounts glue; app.c's page: control_panel_test.c)
 * runs as /Programs/control, a session child of the desktop with the
 * desktop's credential and no service role, against the production ACCOUNT
 * server, LOGON and the k01/k07 kernel of the H10 harness. Its ACCOUNTS link
 * and QUERY_SELF reach the kernel through the same syscall boundary as every
 * other harness process (b_security/b_send/b_recv/b_close). The worker
 * thread drives the kernel model (c_wait -> world) while the Control Panel's
 * thread sleeps in its own poll(); the page must adopt each result on the
 * loop turn after the completion token, on a page without any heartbeat.
 * Included by account_controls_test.inc with -DCIUKI_CONTROL_PANEL.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "control_panel_test.h"

static struct bind ctl_bind;
static const struct lgn_client_sys ctl_sys = { &ctl_bind, b_security, b_send, b_recv, c_wait, b_close, b_now };
static struct process *ctl_p;

/* The desktop launches the Control Panel on `page` (--panel=NAME). */
static void control_start(const char *page)
{
    struct process *d = proc_find(logon.session.launch[0].pid); CHECK(d);
    d->actions[SIGCHLD].handler = SIG_IGN;
    g_current = &controller;
    ctl_bind.t = make_process(d, &ctl_p);
    const struct ciuki_credential *c = security_credential(ctl_p), *dc = security_credential(d);
    CHECK(ctl_p->ppid == d->pid && security_role(ctl_p) == CIUKI_SECURITY_ROLE_NONE);
    CHECK(c->uid == dc->uid && c->session_id == logon.session.id && c->group_count == dc->group_count);
    /* Kernel-generated profile location at the host process boundary. */
    char profile[96]; snprintf(profile,sizeof(profile),"/Windows/Profiles/u%08x",c->uid);
    cpt_open(&ctl_sys, &desk_sys, page, ctl_p->pid, logon.session.id, profile);
    CHECK(cpt_busy());   /* opening the page started the READ worker */
}
static void control_settle(void)
{
    int r = cpt_settle();
    if (r || cpt_busy()) printf("  Control Panel settle=%d busy=%d note=\"%s\"\n", r, cpt_busy(), cpt_note());
    CHECK(!r && !cpt_busy());
}
static void control_stop(void)
{
    cpt_close();
    uint32_t pid = ctl_p->pid;
    stop_collect(ctl_p); CHECK(!proc_find(pid));
    ctl_p = NULL; ctl_bind.t = NULL;
}
static int cpt_find(const char *label)
{
    for (unsigned i = 0; i < cpt_rows(); i++) if (!strcmp(cpt_row(i), label)) return (int)i;
    return -1;
}
static int note_is(const char *text)
{
    if (strcmp(cpt_note(), text)) { printf("  note \"%s\", expected \"%s\"\n", cpt_note(), text); return 0; }
    return 1;
}
static void control_password(const char *old, const char *password)
{
    if (old) cpt_type(CPT_OLD, old);
    cpt_type(CPT_NEW, password); cpt_type(CPT_CONFIRM, password);
    cpt_activate(CPT_GO); CHECK(cpt_busy());
    control_settle();
}

static void scenario_control_panel(void)
{
    boot(0);

    /* Administrator: the whole list; create a Standard user; give Guest a
     * password and turn it on (another account: no LOGON password notice). */
    logon_as("Alice", "password");
    control_start("users");
    control_settle();
    const struct cpa_view *v = cpt_view();
    CHECK(v->valid && v->self_uid == 1000 && v->self_admin && !v->self_guest && v->count == 3);
    CHECK(cpt_rows() == 3 && cpt_find("Alice") >= 0 && cpt_find("CiukiAdministrator") >= 0 &&
          cpt_find("Guest") >= 0);
    CHECK(!strcmp(cpt_text(CPT_PASSWORD_GROUP), "Password for Alice") && !cpt_disabled(CPT_TASK0 + CPT_CREATE) &&
          cpt_disabled(CPT_TASK0 + CPT_DELETE) == 1);
    cpt_activate(CPT_TASK0 + CPT_CREATE); CHECK(cpt_task() == 1 + CPT_CREATE);
    cpt_edit(CPT_NAME, "Bob");
    control_password(NULL, "bobpass12");
    CHECK(note_is("The account was created.") && cpt_task() == 0 && cpt_find("Bob") >= 0);
    CHECK(cpa_find(cpt_view(), 1001) && (cpa_find(cpt_view(), 1001)->flags & CPA_ENABLED));
    cpt_select_row((unsigned)cpt_find("Guest"));
    CHECK(!strcmp(cpt_text(CPT_PASSWORD_GROUP), "Password for Guest") && !strcmp(cpt_text(CPT_TASK0 + CPT_PASSWORD), "Set &Password..."));
    cpt_activate(CPT_TASK0 + CPT_PASSWORD); CHECK(cpt_task() == 1 + CPT_PASSWORD && !cpt_text(CPT_OLD));
    control_password(NULL, "guestpass1");
    CHECK(note_is("The password was changed.") && cpt_task() == 0);
    cpt_activate(CPT_TASK0 + CPT_ENABLE); CHECK(cpt_task() == 1 + CPT_ENABLE);
    cpt_activate(CPT_GO); CHECK(cpt_busy());
    control_settle();
    CHECK(note_is("The account was turned on or off.") && cpt_find("Guest") >= 0 && !cpt_password_notices());
    control_stop();
    puts("H12 Control Panel administrator: User Accounts READ adopted from the worker, Create Account, Guest password "
         "reset and turn-on through the page, each adopted on the turn after its completion PASS");
    log_off();

    /* Standard user: his own account only; a wrong old password, then his
     * own password (the LOGON password notice is queued). */
    logon_as("Bob", "bobpass12");
    control_start("users");
    control_settle();
    v = cpt_view();
    CHECK(v->valid && v->self_uid == 1001 && !v->self_admin && !v->self_guest);
    CHECK(cpt_rows() == 1 && cpt_find("Bob") == 0 && cpt_disabled(CPT_TASK0 + CPT_CREATE) == 1 &&
          !cpt_disabled(CPT_TASK0 + CPT_PASSWORD));
    CHECK(note_is("Only a computer administrator can add, remove or change other accounts. To do it, log off and log on as an administrator."));
    cpt_activate(CPT_TASK0 + CPT_PASSWORD); CHECK(cpt_task() == 1 + CPT_PASSWORD && cpt_text(CPT_OLD));
    control_password("wrongpass", "bobpass34");
    CHECK(note_is("The current password is incorrect.") && cpt_task() == 0 && !cpt_password_notices());
    g_ticks += 1000;   /* the failed-password delay */
    cpt_activate(CPT_TASK0 + CPT_PASSWORD);
    control_password("bobpass12", "bobpass34");
    CHECK(note_is("The password was changed.") && cpt_task() == 0 && cpt_password_notices() == 1);
    control_stop();
    puts("H12 Control Panel Standard user: own account only, administrator tasks disabled, wrong old password "
         "refused by the service, own password changed, every result adopted PASS");
    log_off();

    /* Guest through the Passwords launch name (fx-areafix-life2): the
     * Passwords Properties sheet opens after READ; Change Windows Password...
     * opens the own-password task; the old password is required. */
    logon_as("Guest", "guestpass1");
    control_start("passwords");
    control_settle();
    v = cpt_view();
    CHECK(v->valid && v->self_uid == 501 && v->self_guest && !v->self_admin);
    CHECK(cpt_rows() == 0 && cpt_task() == 0 && cpt_disabled(CPT_PW_TABS) == 0 && cpt_disabled(CPT_PW_WINDOWS) == 0);
    cpt_activate(CPT_PW_WINDOWS);
    CHECK(cpt_task() == 1 + CPT_PASSWORD && cpt_text(CPT_OLD));
    control_password("guestpass1", "guestpass2");
    CHECK(note_is("The password was changed.") && cpt_password_notices() == 1);
    control_stop();
    puts("H12 Control Panel Guest: Passwords opens the Passwords Properties sheet after READ, Change Windows Password... "
         "opens the own-password task, password changed with the old one PASS");
}

/* fx-accounts2: the owner's ready image through the real page. CiukiUser
 * (administrator, no password, automatic logon) adds "Mario Rossi" with
 * the password "1" and "Ospite" with none, removes and sets passwords;
 * the new Standard user sees Add disabled with the reason. Every result
 * is the page's own Italian-ready note. */
static void control_create(const char *name, const char *password, int admin)
{
    cpt_activate(CPT_TASK0 + CPT_CREATE); CHECK(cpt_task() == 1 + CPT_CREATE);
    cpt_edit(CPT_NAME, name);
    if (admin) cpt_activate(CPT_ADMIN);
    control_password(NULL, password);
}
static void scenario_control_accounts2(void)
{
    boot(1); active(); CHECK(logon.session.blank);
    control_start("users"); control_settle();
    CHECK(cpt_find("CiukiUser") >= 0 && !cpt_disabled(CPT_TASK0 + CPT_CREATE));
    CHECK(strstr(cpt_text(CPT_PASSWORD_STATE), "no password") && cpt_disabled(CPT_TASK0 + CPT_REMOVE) == 1);
    control_create("  Mario Rossi ", "1", 0);   /* blanks around the name are trimmed */
    CHECK(note_is("The account was created.") && cpt_find("Mario Rossi") >= 0);
    control_create("Ospite", "", 0);
    CHECK(note_is("The account was created.") && cpt_find("Ospite") >= 0);
    control_create("mario rossi", "2", 0);
    CHECK(note_is("Another account already has this name, or the name is reserved. Choose a different name.") && cpt_find("mario rossi") < 0);
    control_create("Mario/Rossi", "2", 0);
    CHECK(strstr(cpt_note(), "cannot contain"));
    control_create("Nome davvero troppo lungo", "2", 0);
    CHECK(note_is("The name is too long: use at most 20 characters."));
    cpt_activate(CPT_TASK0 + CPT_CREATE); cpt_edit(CPT_NAME, "Anna");
    cpt_type(CPT_NEW, "uno"); cpt_type(CPT_CONFIRM, "due"); cpt_activate(CPT_GO); control_settle();
    CHECK(note_is("The two passwords do not match. Type the same password in both boxes."));
    /* Remove Password on Mario (an administrator's change of another account). */
    cpt_select_row((unsigned)cpt_find("Mario Rossi"));
    CHECK(strstr(cpt_text(CPT_PASSWORD_STATE), "Set or change") && !cpt_disabled(CPT_TASK0 + CPT_REMOVE));
    cpt_activate(CPT_TASK0 + CPT_REMOVE); CHECK(cpt_task() == 1 + CPT_REMOVE && !cpt_text(CPT_NEW) && !cpt_text(CPT_OLD));
    cpt_activate(CPT_GO); CHECK(cpt_busy()); control_settle();
    CHECK(note_is("The password was removed. The account now logs on at this computer without a password."));
    CHECK(strstr(cpt_text(CPT_PASSWORD_STATE), "no password") && cpt_disabled(CPT_TASK0 + CPT_REMOVE) == 1);
    /* ...and give it "ciao" again. */
    cpt_activate(CPT_TASK0 + CPT_PASSWORD); control_password(NULL, "ciao");
    CHECK(note_is("The password was changed.") && !cpt_disabled(CPT_TASK0 + CPT_REMOVE));
    /* The session owner's set/remove transition, through the real page
     * and desktop notification rather than the service helper alone. */
    cpt_select_row((unsigned)cpt_find("CiukiUser"));
    cpt_activate(CPT_TASK0+CPT_PASSWORD); control_password(NULL,"1");
    CHECK(!logon.session.blank);
    cpt_activate(CPT_TASK0+CPT_REMOVE); cpt_type(CPT_OLD,"1"); cpt_activate(CPT_GO); control_settle();
    CHECK(logon.session.blank && (desk_event(LGN_NOTICE_QUERY).flags&LGN_EVENT_BLANK));
    struct lgn_progress progress; CHECK(!desk_lock(&progress) && progress.status==LGN_STATUS_NO_PASSWORD && !gate_trusted());
    CHECK((desk_event(LGN_NOTICE_SAVER).flags&LGN_EVENT_BLANK) && !gate_trusted());
    CHECK((desk_event(LGN_NOTICE_STANDBY).flags&LGN_EVENT_BLANK) && !gate_trusted());
    char unicode_secret[512]={0}; for(unsigned k=0;k<127;k++) memcpy(unicode_secret+2*k,"é",2);
    control_create("UTF8 password",unicode_secret,0);
    CHECK(note_is("The account was created.") && cpt_find("UTF8 password")>=0);
    control_stop();
    puts("H12 Control Panel fx-accounts2 administrator: ready-image CiukiUser adds \"Mario Rossi\" (password \"1\", "
         "blanks trimmed) and \"Ospite\" (no password); duplicate, forbidden character, long name and mismatch give "
         "their own reasons; Remove Password then a new password through the page PASS");
    log_off();
    logon_as("Mario Rossi", "ciao");
    control_start("users"); control_settle();
    CHECK(cpt_rows() == 1 && cpt_disabled(CPT_TASK0 + CPT_CREATE) == 1 &&
          note_is("Only a computer administrator can add, remove or change other accounts. To do it, log off and log on as an administrator."));
    control_stop();
    log_off();
    logon_as("Ospite", ""); CHECK(logon.session.blank);
    puts("H12 Control Panel fx-accounts2 Standard user: Add disabled with the reason; the new accounts log on with "
         "\"ciao\" and with no password PASS");
}

/* fx-secfix: an acceptance case's keystrokes on the ready image's User
 * Accounts page (CiukiUser, administrator with no password, automatic
 * logon; uids 500, 501, 1000). stdin holds one runner chord per line (hex
 * set-1 codes, built by test_control_panel_accounts.py from the suite with
 * the runner's own acceptance.chord/text_chords) and "#" step markers. The
 * page's [control] records (stderr) and the ACCOUNT service's [accounts]
 * records (stdout) are matched by the suite's own wait patterns. */
static void scenario_control_keys(void)
{
    boot(1); active(); CHECK(logon.session.blank);
    service_records = 1;
    control_start("users"); control_settle();
    CHECK(cpt_find("CiukiUser") >= 0 && cpt_find("CiukiAdministrator") >= 0 && cpt_find("Guest") >= 0);
    char line[128]; unsigned chords = 0;
    while (fgets(line, sizeof(line), stdin)) {
        if (line[0] == '#') {
            line[strcspn(line, "\n")] = 0;
            printf("  step%s: focus=%d task=%d\n", line + 1, cpt_focused(), cpt_task());
            continue;
        }
        unsigned codes[4], n = 0; char *p = line, *end;
        while (n < 4) {
            unsigned long code = strtoul(p, &end, 16);
            if (end == p) break;
            CHECK(code && code <= 0x200);
            codes[n++] = (unsigned)code; p = end;
        }
        CHECK(n);
        int r = cpt_chord(codes, n);
        if (r) printf("  chord %u settle=%d busy=%d\n", chords, r, cpt_busy());
        CHECK(!r);
        if (cpt_busy()) control_settle();
        chords++;
    }
    printf("  replayed %u chords: focus=%d task=%d note=\"%s\"\n", chords, cpt_focused(), cpt_task(), cpt_note());
    service_records = 0;
    control_stop();
    puts("H12 Control Panel keys: the suite's chords replayed through DESK_KEY on the production page PASS");
}

/* First-password cases expose a missing notice as LOGON still being blank.
 * Each is a fresh process/scenario, with real FIFO delivery and desktop dispatch. */
static void scenario_control_completion(const char *mode)
{
    boot(1); active(); CHECK(logon.session.blank);
    control_start("users"); control_settle();
    int other=!strcmp(mode,"other");
    if (other) cpt_select_row((unsigned)cpt_find("Guest"));
    cpt_activate(CPT_TASK0+CPT_PASSWORD);
    cpt_type(CPT_NEW,"ciukipass1"); cpt_type(CPT_CONFIRM,"ciukipass1");
    cpt_activate(CPT_GO); CHECK(cpt_busy());
    if (!strcmp(mode,"selection")) cpt_select_row((unsigned)cpt_find("Guest"));
    if (other) cpt_select_row((unsigned)cpt_find("CiukiUser"));
    if (!strcmp(mode,"close")) { cpt_request_close(); CHECK(!cpt_closed()); }
    if (!strcmp(mode,"modal") || !strcmp(mode,"capture") || !strcmp(mode,"accept")) {
        int capture=!strcmp(mode,"capture");
        cpt_hold(capture);
        if (!strcmp(mode,"accept")) cpt_accept_close();
        cpt_wait_ready();
        CHECK(cpt_guarded_turn(capture));
        CHECK(logon.session.blank && !cpt_password_notices());
        cpt_release(capture);
    }
    if (!strcmp(mode,"queue")) cpt_full_queue();
    control_settle();
    CHECK(cpt_password_notices()==(other ? 0u : 1u));
    CHECK(logon.session.blank==other);
    if (!strcmp(mode,"close") || !strcmp(mode,"queue") || !strcmp(mode,"accept")) CHECK(cpt_closed());
    if (!other) {
        CHECK(!(desk_event(LGN_NOTICE_QUERY).flags&LGN_EVENT_BLANK));
        struct lgn_progress p;
        CHECK(!desk_lock(&p) && !p.status && gate_trusted());
        RUN_UNTIL(!logon.enter_reason,100);
        CHECK(logon.mode==LGN_MODE_LOCKED);
        p=authenticate(3,1000,NULL,"ciukipass1");
        CHECK(p.disposition==LGN_AUTHENTICATED && !gate_trusted());
    }
    control_stop();
    printf("H12 Control Panel completion %s: real desktop notification and LOGON state PASS\n",mode);
}

/* fx-uipolish item 1 (fx-secfix remaining gap): the ready image's
 * CiukiAdministrator and Guest have no password at all (PASSWORD_SET clear,
 * the service's ACCT_PUBLIC_NO_PASSWORD), so Remove Password is grey for
 * them as for the blank CiukiUser, and their state says to create one; the
 * page refuses Remove even when it is activated. A password set through the
 * page makes Remove available; removing it leaves the empty password
 * (CPA_BLANK), never "no password". Windows XP's User Accounts offers
 * "Remove the password" only for an account that has one. */
static void scenario_control_nopassword(void)
{
    boot(1); active(); CHECK(logon.session.blank);
    control_start("users"); control_settle();
    static const char *const builtin[] = {"CiukiAdministrator", "Guest"};
    for (unsigned i = 0; i < 2; i++) {
        int row = cpt_find(builtin[i]); CHECK(row >= 0);
        cpt_select_row((unsigned)row);
        const struct cpa_record *r = cpa_find(cpt_view(), i ? CPA_UID_GUEST : CPA_UID_RECOVERY);
        CHECK(r && (r->flags & CPA_NO_PASSWORD) && !(r->flags & (CPA_BLANK | CPA_ENABLED)));
        if (cpt_disabled(CPT_TASK0 + CPT_REMOVE) != 1) printf("  %s: Remove Password is offered without a password\n", builtin[i]);
        CHECK(cpt_disabled(CPT_TASK0 + CPT_REMOVE) == 1 && !cpt_disabled(CPT_TASK0 + CPT_PASSWORD));
        CHECK(!strcmp(cpt_text(CPT_PASSWORD_STATE), "This account has no password yet. Click Set Password to create one."));
        cpt_activate(CPT_TASK0 + CPT_REMOVE); CHECK(cpt_task() == 0 && !cpt_busy());
        /* A normal boot: the state line and Turn on as stored. */
        cpt_activate(CPT_PROPERTIES);
        CHECK(!strcmp(cpt_text(CPT_LINE0 + 2), "The account is off.") && cpt_dialog_disabled(CPT_TASK0 + CPT_ENABLE) == 0);
        cpt_dialog_close();
    }
    /* CiukiUser has the empty password (blank), not "no password". */
    cpt_select_row((unsigned)cpt_find("CiukiUser"));
    const struct cpa_record *owner = cpa_find(cpt_view(), 1000);
    CHECK(owner && (owner->flags & CPA_BLANK) && !(owner->flags & CPA_NO_PASSWORD));
    CHECK(cpt_disabled(CPT_TASK0 + CPT_REMOVE) == 1 && strstr(cpt_text(CPT_PASSWORD_STATE), "pressing Enter"));
    /* Guest gets a password through the page: Remove becomes available. */
    cpt_select_row((unsigned)cpt_find("Guest"));
    cpt_activate(CPT_TASK0 + CPT_PASSWORD); CHECK(cpt_task() == 1 + CPT_PASSWORD && !cpt_text(CPT_OLD));
    control_password(NULL, "guestpass1");
    CHECK(note_is("The password was changed."));
    const struct cpa_record *guest = cpa_find(cpt_view(), CPA_UID_GUEST);
    CHECK(guest && !(guest->flags & (CPA_NO_PASSWORD | CPA_BLANK)));
    CHECK(!cpt_disabled(CPT_TASK0 + CPT_REMOVE) && !strcmp(cpt_text(CPT_PASSWORD_STATE), "Set or change the selected account's password."));
    cpt_activate(CPT_TASK0 + CPT_REMOVE); CHECK(cpt_task() == 1 + CPT_REMOVE);
    cpt_activate(CPT_GO); CHECK(cpt_busy()); control_settle();
    CHECK(note_is("The password was removed. The account now logs on at this computer without a password."));
    guest = cpa_find(cpt_view(), CPA_UID_GUEST);
    CHECK(guest && (guest->flags & CPA_BLANK) && !(guest->flags & CPA_NO_PASSWORD) && cpt_disabled(CPT_TASK0 + CPT_REMOVE) == 1);
    /* CiukiAdministrator is still without a password. */
    CHECK(cpa_find(cpt_view(), CPA_UID_RECOVERY) && (cpa_find(cpt_view(), CPA_UID_RECOVERY)->flags & CPA_NO_PASSWORD));
    control_stop();
    puts("H12 Control Panel fx-uipolish no password: the ready image's CiukiAdministrator and Guest have Remove Password "
         "grey and refused, \"no password yet\"; a password set through the page makes Remove available and removing it "
         "leaves the empty password PASS");
}

/* fx-uipolish item 3 (fx-secusers2 review r1): in a Safe Mode boot User
 * Accounts shows the passworded CiukiAdministrator on, because the boot keeps
 * it on (M-Q1; lead decision 4). Turning it off would change nothing this
 * boot shows and the page used to answer "The account was turned on or
 * off.": its Turn off is now grey, the page says why and refuses the task.
 * Guest's Turn on is still offered. */
static void scenario_control_safe(void)
{
    boot_flags_value = CIUKI_BOOT_SAFE_MODE; g_boot.flags |= CBI_F_SAFE_MODE;
    boot(0);
    logon_as("Alice", "password");
    control_start("users"); control_settle();
    const struct cpa_record *admin = cpa_find(cpt_view(), CPA_UID_RECOVERY);
    CHECK(admin && (admin->flags & CPA_ENABLED) && !(admin->flags & CPA_NO_PASSWORD) && cpt_view()->self_uid == 1000);
    cpt_select_row((unsigned)cpt_find("CiukiAdministrator"));
    CHECK(note_is("The built-in CiukiAdministrator and Guest accounts keep their name and type. "
                  "In Safe Mode CiukiAdministrator is always on. To turn it off, restart CiukiOS normally."));
    cpt_activate(CPT_PROPERTIES);
    if (cpt_dialog_disabled(CPT_TASK0 + CPT_ENABLE) != 1 || !strstr(cpt_text(CPT_LINE0 + 2), "Safe Mode"))
        printf("  Safe Mode Properties: Turn off disabled=%d, \"%s\"\n", cpt_dialog_disabled(CPT_TASK0 + CPT_ENABLE), cpt_text(CPT_LINE0 + 2));
    CHECK(cpt_dialog_disabled(CPT_TASK0 + CPT_ENABLE) == 1 &&
          !strcmp(cpt_text(CPT_TASK0 + CPT_ENABLE), "Turn o&ff the account") &&
          !strcmp(cpt_text(CPT_LINE0 + 2), "The account is on while CiukiOS runs in Safe Mode."));
    cpt_dialog_close();
    uint64_t generation = cpt_view()->generation;
    cpt_activate(CPT_TASK0 + CPT_ENABLE);   /* Properties' Turn off pressed anyway */
    CHECK(cpt_task() == 0 && !cpt_busy() && cpt_view()->generation == generation);
    cpt_dialog_close();
    /* Guest (stored off, no password) keeps Turn on. */
    cpt_select_row((unsigned)cpt_find("Guest"));
    cpt_activate(CPT_PROPERTIES);
    CHECK(cpt_dialog_disabled(CPT_TASK0 + CPT_ENABLE) == 0 && !strcmp(cpt_text(CPT_LINE0 + 2), "The account is off."));
    cpt_dialog_close();
    control_stop();
    puts("H12 Control Panel fx-uipolish Safe Mode: CiukiAdministrator shown on, Turn off grey with the reason and refused "
         "by the page, Guest's Turn on still offered PASS");
}
