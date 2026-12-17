/* SPDX-License-Identifier: MIT
 * Setup flow: start-up checks, page sequence, keyboard model, dialogs, the
 * unattended runner and the installation transaction (setup_txn.h).
 *
 * Keyboard (directive f9-03 item 1): Tab/Shift+Tab move the focus in the
 * mockup's reading order, Enter presses the focused button or else the
 * page's default button, Esc goes back (Welcome: exit, Copy: cancel,
 * Rescue/Text: close), F1 shows the page's help, F3 exits Setup after a
 * confirmation, F10 invokes the page primary action (directive item 1). setup_txn_execute is called only by st_install,
 * which only the "Ready to install" page reaches. */
#include "setup.h"
#include "l10n.h"                  /* fx-l10n: the setup text domain and the UI language switch */
#include "../hwreport/report_destination.h"
#include "../hwreport/textframe.h"
#include "../hwreport/bundle.h"       /* fx-testerlogs round 3: the collection's progress and Cancel */
#include "../libdeskui/job.h"
#include "../accounts/adapter.h"   /* sec-user-02: struct acct_io of the repair target */
#include "../libdeskui/power_refusal.h"   /* fx-hlautorun */
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *const page_names[ST_PAGES] = {
    "welcome", "licence", "hardware", "disk", "components", "user", "account", "network", "summary", "copy", "restart",
    "stop", "failed", "status", "rescue", "text", "repair", "recovery"
};
const char *st_page_name(enum st_page p) { return (unsigned)p < ST_PAGES ? page_names[p] : "unknown"; }

static uint64_t now_ns(struct st_app *a) { return a->h.monotonic ? a->h.monotonic(a->h.ctx) : 0; }

void st_log(struct st_app *a, const char *fmt, ...)
{
    char line[400];
    int n = snprintf(line, sizeof(line), "%" PRIu64 " ", now_ns(a) / 1000000u);
    va_list ap; va_start(ap, fmt);
    if (n > 0 && (size_t)n < sizeof(line)) vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, ap);
    va_end(ap);
    setup_log_append(&a->log, line);
}

void st_record(struct st_app *a, const char *fmt, ...)
{
    char line[400];
    va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    if (a->h.record) a->h.record(a->h.ctx, line);
    st_log(a, "%s", line);
}

void st_message(struct st_app *a, const char *title, const char *text, int icon)
{
    static const char *const ok[] = {"OK"};
    du_message(a->ui, ST_DLG_MESSAGE, title, text, icon, ok, 1, 0, 0);
}

/* ---- status records and SETUP.STS ---- */
static void status_file(struct st_app *a, const char *line)
{
    const char *src = a->answers.source;
    if (!a->answers.unattended || !src[0] || src[0] == 'D' || src[1] != ':') return;
    for (int i = 0; i < a->volume_count; i++) {
        if (a->volumes[i].letter != src[0] || !a->volumes[i].usb || !a->volumes[i].writable) continue;
        char path[16], text[200];
        snprintf(path, sizeof(path), "%c:\\SETUP.STS", src[0]);
        int n = snprintf(text, sizeof(text), "%s\r\n", line);
        int r = a->h.write_file ? a->h.write_file(a->h.ctx, path, text, (size_t)n) : -ENOSYS;
        st_log(a, "status file %s result=%d", path, r); /* l10n-ignore: log */
    }
}

static void stopped(struct st_app *a, const char *reason, const char *key)
{
    char line[160];
    snprintf(line, sizeof(line), "[setup] status=stopped reason=%s key=%s", reason, key && key[0] ? key : "-");
    snprintf(a->status_line, sizeof(a->status_line), "%s", line);
    st_record(a, "%s", line);
    status_file(a, line + 8);
}

/* ---- start ---- */
static int compare_names(const void *x, const void *y)
{
    const char *a = x, *b = y;
    for (;; a++, b++) {
        int p = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, q = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (p != q || !p) return p - q;
    }
}

/* C:\system\licenses, labelled through D:\LICENSES\INDEX.TXT when it names
 * a file: "<8.3 name> <original name> [description]" (f9-01's mapping). */
static void licences_clear(struct st_app *a)
{
    free(a->licence_names);a->licence_names=NULL;
    free(a->licence_labels);a->licence_labels=NULL;
    free(a->licence_lines);a->licence_lines=NULL;
    a->licence_count=a->licence_capacity=0;
}
int st_licences_load(struct st_app *a)
{
    licences_clear(a);
    int n = a->h.list_dir ? a->h.list_dir(a->h.ctx, "C:\\system\\licenses", NULL, 0) : -ENOSYS;
    if (n < 0) { st_record(a,"[setup] source path=C:\\system\\licenses result=%d",n);return n; }
    size_t length = 0;
    int index = a->h.read_file(a->h.ctx, "D:\\LICENSES\\INDEX.TXT", a->file, ST_FILE_BYTES - 1, &length);
    st_record(a,"[setup] source path=D:\\LICENSES\\INDEX.TXT result=%d",index);
    if (index) return index;
    a->file[length] = 0;
    /* Reserve one slot per C: notice, one per possible ISO index row and
     * the two index/source links. The read-only inventory is checked again
     * after allocation; a changed source never becomes a partial list. */
    size_t rows=1;for(size_t i=0;i<length;i++)if(a->file[i]=='\n')rows++;
    size_t capacity=(size_t)n+rows+2;
    int e=0;
    if(capacity>UINT32_MAX-16 || capacity>SIZE_MAX/sizeof(*a->licence_labels) ||
       capacity>SIZE_MAX/sizeof(*a->licence_names) || capacity+16>SIZE_MAX/sizeof(*a->licence_lines)) e=-EOVERFLOW;
    if(!e) {
        a->licence_names=calloc(capacity,sizeof(*a->licence_names));
        a->licence_labels=calloc(capacity,sizeof(*a->licence_labels));
        a->licence_lines=calloc(capacity+16,sizeof(*a->licence_lines));
        if(!a->licence_names||!a->licence_labels||!a->licence_lines)e=-ENOMEM;
    }
    if(!e) {
        int listed=a->h.list_dir(a->h.ctx,"C:\\system\\licenses",a->licence_names,(unsigned)capacity);
        if(listed!=n)e=listed<0?listed:-EAGAIN;
    }
    st_record(a,"[setup] source path=C:\\system\\licenses result=%d",e);
    if(e) { licences_clear(a);return e; }
    a->licence_capacity=(unsigned)capacity;a->licence_count=(unsigned)n;
    qsort(a->licence_names, a->licence_count, sizeof(a->licence_names[0]), compare_names);
    for (unsigned i = 0; i < a->licence_count; i++) {
        snprintf(a->licence_labels[i], sizeof(a->licence_labels[i]), "%s", a->licence_names[i]);
        for (char *line = a->file; line && *line;) {
            char *end = strchr(line, '\n');
            char row[200]; size_t k = end ? (size_t)(end - line) : strlen(line);
            if (k >= sizeof(row)) k = sizeof(row) - 1;
            memcpy(row, line, k); row[k] = 0;
            if (k && row[k - 1] == '\r') row[k - 1] = 0;
            char dos[16] = "", original[96] = ""; int used = 0;
            if (sscanf(row, "%15s %95s %n", dos, original, &used) >= 2 && !compare_names(original, a->licence_names[i])) {
                const char *description = row + used;
                if (*description)
                    snprintf(a->licence_labels[i], sizeof(a->licence_labels[i]), "%.40s \xe2\x80\x94 %.50s", a->licence_names[i], description);
                break;
            }
            line = end ? end + 1 : NULL;
        }
    }
    for (char *line = a->file; line && *line;) {
        char *end = strchr(line, '\n');
        char short_name[16], hash[65], origin[128]; unsigned long bytes;
        if (sscanf(line, "%15s %64s %lu %127s", short_name, hash, &bytes, origin) == 4 &&
            short_name[0] == 'L' && strlen(hash) == 64) {
            unsigned i=0;
            const char *base=strrchr(origin, '/');
            for (;i<a->licence_count;i++)
                if (!strncmp(origin,"payload:",8) && base && !compare_names(base+1,a->licence_names[i])) break;
            if (i==a->licence_count) {
                if (a->licence_count==a->licence_capacity) {
                    st_record(a,"[setup] source path=D:\\LICENSES\\INDEX.TXT result=%d",-EOVERFLOW);
                    return -EOVERFLOW;
                }
                a->licence_count++;
                snprintf(a->licence_names[i], sizeof(a->licence_names[i]), "D:\\LICENSES\\%s", short_name);
            }
            snprintf(a->licence_labels[i], sizeof(a->licence_labels[i]), "%s  %.76s", short_name, origin);
        }
        line = end ? end + 1 : NULL;
    }
    if (a->licence_count + 2 > a->licence_capacity) {
        st_record(a,"[setup] source path=D:\\LICENSES\\INDEX.TXT result=%d",-EOVERFLOW);
        return -EOVERFLOW;
    }
    unsigned i=a->licence_count++;
    snprintf(a->licence_names[i], sizeof(a->licence_names[i]), "D:\\LICENSES\\INDEX.TXT");
    snprintf(a->licence_labels[i], sizeof(a->licence_labels[i]), _("License files and origin mapping (INDEX.TXT)"));
    i=a->licence_count++;
    snprintf(a->licence_names[i], sizeof(a->licence_names[i]), "D:\\LICENSES\\SOURCES.TXT");
    snprintf(a->licence_labels[i], sizeof(a->licence_labels[i]), _("Corresponding source archives and origins (SOURCES.TXT)"));
    return 0;
}

int st_text_load(struct st_app *a, const char *title, const char *path, const char *text, size_t length)
{
    if (!a->text_ready) return -ENOMEM;
    char *buffer = a->text.text;
    if (path) {
        int r = a->h.read_file(a->h.ctx, path, buffer, a->text.cap, &length);
        st_record(a,"[setup] source path=%s result=%d",path,r);
        if (r == -EFBIG) return r;
        if (r) return r;
    } else {
        if (length > a->text.cap) length = a->text.cap;
        memmove(buffer, text, length);
    }
    /* The viewer shows Latin-1 text; drop CR and the NULs of binary files. */
    size_t k = 0;
    for (size_t i = 0; i < length; i++) if (buffer[i] != '\r' && buffer[i]) buffer[k++] = buffer[i];
    buffer[k] = 0;
    memcpy(a->text.undo, buffer, k);
    int r = du_ta_set_text(&a->text, a->text.undo, k);
    a->text.readonly = 1; du_ta_set_wrap(&a->text, 1);
    snprintf(a->text_title, sizeof(a->text_title), "%s", title);
    return r;
}

static void start_unattended(struct st_app *a);
int st_init(struct st_app *a, struct du_ui *u, const struct st_host *h)
{
    memset(a, 0, sizeof(*a));
    a->ui = u; a->h = *h;
    u->event = NULL; u->user = a;u->text_caret=st_text_caret;
    a->file = malloc(ST_FILE_BYTES);
    int memory = !a->file || du_ta_init(&a->text, ST_TEXT_BYTES);
    a->text_ready = !memory;
    setup_answers_defaults(&a->answers);
    a->tz = st_zone_index(0); a->kbd = 1;
    a->now = now_ns(a);
    st_record(a, "[setup] start version=1 design=%dx%d", ST_W, ST_H);
    if (memory) {
        /* D9: an allocation failure is a stop, never a degraded Setup. */
        a->failed_class = SETUP_ERR_MEMORY;
        stopped(a, st_error_id(SETUP_ERR_MEMORY), "start");
        a->page = ST_PAGE_FAILED;
        st_page_build(a);
        return 0;
    }
    st_inventory(a);
    st_hw_evaluate(a);
    int licences = st_licences_load(a);
    if(licences==-ENOMEM) {
        a->failed_class=SETUP_ERR_MEMORY;stopped(a,st_error_id(SETUP_ERR_MEMORY),"LICENSES");
        st_goto(a,ST_PAGE_FAILED);return 0;
    }
    if(licences || !a->release[0] || !a->sizes_ok)a->failed_class=SETUP_ERR_SOURCE_READ;
    int answers = st_answers_load(a);
    uint32_t requested=a->answers.components;
    a->answers.components=st_components_select(a,requested);
    if(!(a->answers.components&SETUP_COMP_WINDOWS))a->answers.lobby=0;
    if(requested!=a->answers.components)
        st_record(a,"[setup] components unavailable=0x%02x selected=0x%02x",requested&~a->answers.components,a->answers.components);
    /* fx-l10n: Setup speaks the answer file's Language (English otherwise)
     * until the language page changes it (st_language_choose). */
    ciuki_intl_set_language(!strcmp(a->answers.language, "it") ? "it" : "en");
    for (unsigned i = 0; i < st_keyboard_count; i++) if (!strcmp(st_keyboards[i].id, a->answers.keyboard)) a->kbd = (int)i;
    /* A TimeZone answer wins; Language=it also defaults to Rome when an
     * answer file leaves Keyboard at its default (fx-timezone). */
    int zone = st_zone_find(a->answers.tz_zone);
    if (zone < 0 && (a->answers.present & (1u << SETUP_KEY_TIME_ZONE))) zone = st_zone_index(a->answers.tz_minutes);
    if (zone >= 0) a->tz_chosen = 1;
    else zone = st_zone_find(tz_default_zone(a->answers.language, a->answers.keyboard));
    if (zone >= 0) a->tz = zone;
    a->clock_utc = a->answers.clock == SETUP_CLOCK_UTC;
    a->net_manual = a->answers.network == SETUP_NET_STATIC;
    st_record(a, "[setup] mode=%s answers=%s hardware=%s", a->unattended ? "unattended" : "interactive",
              a->answers.source[0] ? a->answers.source : "none", a->stop ? st_stop_code(a->stop) : "supported");
    if (licences || !a->release[0] || !a->sizes_ok || a->failed_class==SETUP_ERR_SOURCE_READ) {
        a->failed_class = SETUP_ERR_SOURCE_READ;
        stopped(a, "source_read", licences ? "LICENSES" : !a->release[0] ? "RELEASE.JSON" : !a->sizes_ok ? "CDMANIFE.JSN" : a->status.key);
        st_goto(a, ST_PAGE_FAILED);
        return 0;
    }
    if (a->stop) {
        static const char *const keys[] = {"none", "video", "disk0", "cd", "disk"};
        if (a->unattended) stopped(a, "hardware", keys[a->stop]);
        else st_record(a, "[setup] refused reason=hardware key=%s code=%s", keys[a->stop], st_stop_code(a->stop));
        st_goto(a, ST_PAGE_STOP);
        return 0;
    }
    if (answers < 0) {
        stopped(a, a->status.reason, a->status.key);
        st_goto(a, ST_PAGE_STATUS);
        return 0;
    }
    st_goto(a, ST_PAGE_WELCOME);
    if (a->unattended) start_unattended(a);
    return 0;
}

/* sec-user-02: secrets and the seed never outlive their use (contract 5.1). */
void st_accounts_clear(struct st_app *a)
{
    st_secret_wipe(&a->acct, sizeof(a->acct));
    a->answers.account_seed = NULL; a->answers.account_seed_length = 0;
    a->plan.answers.account_seed = NULL; a->plan.answers.account_seed_length = 0;
}

void st_free(struct st_app *a)
{
    a->ui->text_caret=NULL;
    st_accounts_clear(a);
    if (a->text_ready) du_ta_free(&a->text);
    free(a->file); a->file = NULL; a->text_ready = 0;
    licences_clear(a);
    free(a->link_text); a->link_text = NULL; a->link_length = 0;
}

/* fx-l10n: the language page's choice ("it" or "en"): Setup's own UI
 * switches at once, the answer becomes the installed machine default
 * (configuration.c: desktop.cfg ui_language= and the regional formats),
 * and, like Windows' locale defaults, Italian preselects the Italian
 * keyboard and, while the user has not picked a zone, Europe/Rome. */
int st_language_choose(struct st_app *a, const char *code)
{
    if (!code || (strcmp(code, "it") && strcmp(code, "en"))) return -1;
    snprintf(a->answers.language, sizeof(a->answers.language), "%s", code);
    a->answers.present |= 1u << SETUP_KEY_LANGUAGE;
    ciuki_intl_set_language(code);
    st_hw_evaluate(a);   /* fx-l10n (setup-ext): the hardware rows in the new language; HARDWARE.TXT stays English */
    if (!strcmp(code, "it") && !(a->answers.present & (1u << SETUP_KEY_KEYBOARD)))
        for (unsigned i = 0; i < st_keyboard_count; i++) if (!strcmp(st_keyboards[i].id, "it")) a->kbd = (int)i;
    if (!a->tz_chosen) {
        int zone = st_zone_find(tz_default_zone(code, st_keyboards[a->kbd].id));
        if (zone >= 0) a->tz = zone;
    }
    st_record(a, "[setup] language=%s", code);
    return 0;
}

void st_goto(struct st_app *a, enum st_page p)
{
    if (a->page != p || !a->ui->count) st_log(a, "page %s -> %s", st_page_name(a->page), st_page_name(p)); /* l10n-ignore: log */
    a->page = p;
    if (p < ST_PAGE_SUMMARY) a->plan_ok = 0;
    /* Entering the Passwords page (forward or Back) starts from empty fields:
     * earlier secrets and the seed built from them are wiped. */
    if (p <= ST_PAGE_ACCOUNT && !a->executing) st_accounts_clear(a);
    if (p == ST_PAGE_REPAIR || p == ST_PAGE_RESCUE) st_secret_wipe(a->acct.secret, sizeof(a->acct.secret));
    if (p == ST_PAGE_RESTART) {
        a->restart_state = 0;
        a->countdown_deadline = now_ns(a) + (uint64_t)ST_COUNTDOWN_S * 1000000000ull;
    }
    st_page_build(a);
    st_record(a, "[setup] page=%s", st_page_name(p));
    if (p == ST_PAGE_DISK) {
        const struct st_disk *d=st_selected_disk(a);
        if(d && d->installable)
            st_record(a, "[setup] destination disk=%u install=%s",d->slot*2u+d->unit,
                      d->install == ST_INSTALL_INCOMPLETE ? "incomplete" :
                      d->install == ST_INSTALL_DONE ? "installed" : "none");
    }
}

/* ---- validation of the pages that take typed answers ---- */
static int parse_clock(const char *s, int64_t *local)
{
    int y, mo, d, h, mi; char tail;
    if (sscanf(s, "%4d-%2d-%2d %2d:%2d%c", &y, &mo, &d, &h, &mi, &tail) != 5) return -1;
    if (y < 1999 || y > 2099 || mo < 1 || mo > 12 || d < 1 || h > 23 || mi > 59 || h < 0 || mi < 0) return -1;
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int leap = (y % 4 == 0 && y % 100) || y % 400 == 0;
    if (d > days[mo - 1] + (mo == 2 && leap)) return -1;
    /* Days from 1970-01-01 (proleptic Gregorian). */
    int64_t yy = y - (mo <= 2), era = yy / 400, yoe = yy - era * 400;
    int64_t doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    *local = (era * 146097 + doe - 719468) * 86400 + h * 3600 + mi * 60;
    return 0;
}

static int mask_prefix(const uint8_t m[4], unsigned *prefix)
{
    uint32_t v = (uint32_t)m[0] << 24 | (uint32_t)m[1] << 16 | (uint32_t)m[2] << 8 | m[3];
    unsigned n = 0;
    while (n < 32 && (v & (0x80000000u >> n))) n++;
    if (n < 32 && (v << n)) return -1;
    *prefix = n;
    return 0;
}

static int invalid(struct st_app *a, int focus, const char *text)
{
    du_focus(a->ui, focus);
    st_message(a, _("CiukiOS Setup"), text, DU_DLG_ICON_WARNING);
    return -1;
}

static int validate(struct st_app *a)
{
    struct setup_answers *s = &a->answers;
    if (a->page == ST_PAGE_USER) {
        if (strlen(du_get(a->ui, ST_ID_COMPUTER)->text) > SETUP_COMPUTER_MAX)
            return invalid(a, ST_ID_COMPUTER, _("Type a computer name of at most 15 characters."));
        if (strlen(du_get(a->ui, ST_ID_USER)->text) >= sizeof(s->user_name) || !setup_valid_user(s->user_name))
            return invalid(a, ST_ID_USER, _("Type a user name of up to 20 characters; spaces and accented letters are allowed, "
                                          "but not \" / \\ [ ] : ; | = , + * ? < >. "
                                          "SYSTEM, CiukiAdministrator, CiukiUser, Guest, Administrators, Users and Guests are reserved."));
        if (!setup_valid_computer(s->computer_name))
            return invalid(a, ST_ID_COMPUTER, _("Type a computer name of 1 to 15 letters, digits or hyphens. It cannot be only digits or start or end with a hyphen."));
        int64_t local;
        if (parse_clock(a->clock_text, &local)) return invalid(a, ST_ID_CLOCK, _("Type the date and time as YYYY-MM-DD HH:MM."));
        int64_t now = a->h.realtime ? a->h.realtime(a->h.ctx) : 0;
        int64_t shown = a->clock_shown - a->clock_shown % 60;   /* the minute that was shown */
        int64_t typed = st_zone_local_to_utc(st_zone_find(s->tz_zone), s->tz_minutes, local);
        s->clock_adjust_s = st_clock_basis(a, now) - now;
        if (a->clock_edited && typed != shown) s->clock_adjust_s = typed - (now - now % 60);
        s->present |= 1u << SETUP_KEY_USER_NAME | 1u << SETUP_KEY_COMPUTER_NAME | 1u << SETUP_KEY_KEYBOARD |
                      1u << SETUP_KEY_TIME_ZONE | 1u << SETUP_KEY_CLOCK;
    }
    if (a->page == ST_PAGE_ACCOUNT) {
        /* sec-user-02, fx-accounts2: 0-127 printable characters (empty: no
         * password), both confirmed, then the seed of
         * salted verifiers is built at once and every plaintext is wiped. */
        char (*sec)[ST_SECRET_BYTES] = a->acct.secret;
        const char *problem = NULL; int focus_id = ST_ID_SECRET;
        if (!st_password_valid(sec[0])) problem = _("A password can have up to 127 characters: letters, digits, spaces and symbols.");
        else if (strcmp(sec[0], sec[1])) { problem = _("The two passwords for your account do not match. Type them again."); }
        else if (!st_password_valid(sec[2])) { problem = _("The recovery password for CiukiAdministrator can have up to 127 characters."); focus_id = ST_ID_SECRET + 2; }
        else if (strcmp(sec[2], sec[3])) { problem = _("The two recovery passwords do not match. Type them again."); focus_id = ST_ID_SECRET + 2; }
        if (problem) {
            st_secret_wipe(a->acct.secret, sizeof(a->acct.secret));
            a->ui->dirty = 1;
            return invalid(a, focus_id, problem);
        }
        int r = a->h.entropy ? st_seed_build(a->acct.seed, s->user_name, sec[0], sec[2], a->h.entropy, a->h.ctx) : -ENOSYS;
        st_secret_wipe(a->acct.secret, sizeof(a->acct.secret));
        a->ui->dirty = 1;
        st_log(a, "accounts seed result=%d", r); /* l10n-ignore: log */
        if (r) {
            st_accounts_clear(a);
            return invalid(a, ST_ID_SECRET, r == -EAGAIN || r == -ENOSYS ?
                _("Setup cannot prepare the accounts yet: the system has not gathered enough randomness. Wait a few seconds, then type the passwords again.") :
                _("Setup cannot prepare the accounts. Type the passwords again."));
        }
        a->acct.seed_ready = 1;
        s->account_seed = a->acct.seed; s->account_seed_length = sizeof(a->acct.seed);
    }
    if (a->page == ST_PAGE_NETWORK) {
        if (a->adapter_none) s->network = SETUP_NET_NONE;
        else if (!a->net_manual) s->network = SETUP_NET_DHCP;
        else {
            uint8_t ip[4], mask[4], gw[4] = {0}, dns[4] = {0};
            unsigned prefix = 0;
            const struct du_widget *w[4];
            for (int i = 0; i < 4; i++) w[i] = du_get(a->ui, ST_ID_IP + i);
            static const char text[] = N_("Type a valid IP address and subnet mask, or choose Automatic (DHCP). The gateway and the DNS server may be left empty.");
            if (!w[0] || setup_parse_ipv4(w[0]->text, ip)) return invalid(a, ST_ID_IP, _(text));
            if (!w[1] || setup_parse_ipv4(w[1]->text, mask) || mask_prefix(mask, &prefix)) return invalid(a, ST_ID_MASK, _(text));
            if (w[2] && w[2]->text[0] && setup_parse_ipv4(w[2]->text, gw)) return invalid(a, ST_ID_GATEWAY, _(text));
            if (w[3] && w[3]->text[0] && setup_parse_ipv4(w[3]->text, dns)) return invalid(a, ST_ID_DNS, _(text));
            if (!setup_static_valid(ip, prefix, gw, dns)) return invalid(a, ST_ID_IP, _(text));
            s->network = SETUP_NET_STATIC; s->prefix = (uint8_t)prefix;
            memcpy(s->ip, ip, 4); memcpy(s->gateway, gw, 4); memcpy(s->dns, dns, 4);
        }
        s->present |= 1u << SETUP_KEY_NETWORK | 1u << SETUP_KEY_IPX;
    }
    if (a->page == ST_PAGE_LICENCE && !s->accept_licences) return -1;
    if (a->page == ST_PAGE_LICENCE) s->present |= 1u << SETUP_KEY_ACCEPT_LICENCES;
    if (a->page == ST_PAGE_COMPONENTS) {
        if (!setup_components_valid(s->components)) return -1;
        s->present |= 1u << SETUP_KEY_COMPONENTS;
    }
    if (a->page == ST_PAGE_DISK) {
        if (a->stop) return -1;
        const struct st_disk *d=st_selected_disk(a);
        if(!d || !d->installable)return -1;
        s->disk=d->slot || d->unit ? (enum setup_disk_select)(SETUP_DISK_SLOT_BASE+d->slot*2u+d->unit) : SETUP_DISK_ATA0;
        s->present |= 1u << SETUP_KEY_DISK;
    }
    return 0;
}

/* ---- prepare (summary page) ---- */
static void prepare(struct st_app *a)
{
    struct setup_answers *s = &a->answers;
    s->components=st_components_select(a,s->components);
    if (!s->unattended) { s->erase_disk = 1; }   /* consent: Install on the summary */
    s->hardware_report = a->report; s->hardware_report_length = a->report_length;
    s->log = &a->log;
    if (a->acct.seed_ready) { s->account_seed = a->acct.seed; s->account_seed_length = sizeof(a->acct.seed); }
    memset(&a->plan, 0, sizeof(a->plan));
    int r = setup_txn_prepare(s, &a->plan);
    if (!r && (a->plan.version!=SETUP_TXN_VERSION || a->plan.erased_partitions>SETUP_ERASED_MAX ||
        a->plan.erased_total<a->plan.erased_partitions)) r=-SETUP_ERR_INTERNAL;
    a->plan_ok = r == 0;
    st_log(a, "prepare result=%d required=%" PRIu64 " overhead=%" PRIu64 " reserve=%" PRIu64 " free_after=%" PRIu64, /* l10n-ignore: log */
           r, a->plan.required_bytes, a->plan.overhead_bytes, a->plan.reserve_bytes, a->plan.free_after_bytes);
    if (r == 0) { st_goto(a, ST_PAGE_SUMMARY); return; }
    enum setup_error_class cls = (enum setup_error_class)(r < 0 ? -r : SETUP_ERR_INTERNAL);
    a->error_valid = !setup_txn_last_error(&a->error);
    if (a->unattended || cls == SETUP_ERR_MEMORY) {
        a->failed_class = cls;
        stopped(a, st_error_id(cls), "prepare");
        st_goto(a, ST_PAGE_FAILED);
        return;
    }
    int retry = cls == SETUP_ERR_SOURCE_READ || cls == SETUP_ERR_MEDIA_REMOVED;
    const char *const both[] = {_("Retry"), _("Cancel")}, *const cancel[] = {_("Cancel")};
    char text[400];
    snprintf(text, sizeof(text), _("%s\n\nNothing has been written to the disk."), st_error_text(cls));
    a->failed_class = cls;
    du_message(a->ui, ST_DLG_PREPARE, st_error_title(cls), text, DU_DLG_ICON_ERROR, retry ? both : cancel, retry ? 2 : 1, 0, retry ? 1 : 0);
}

/* ---- the transaction ---- */
static int is_system_path(const char *p)
{
    while (*p == '\\' || *p == '/') p++;
    /* The native layout roots system files below /CiukiOS. */
    const char *prefix = "ciukios";
    unsigned matched = 0;
    while (prefix[matched] && p[matched] && (p[matched] | 0x20) == prefix[matched]) matched++;
    if (!prefix[matched] && (p[matched] == '/' || p[matched] == '\\')) p += matched + 1;
    static const char *const roots[] = {"system", "windows", "programs"};
    for (unsigned i = 0; i < 3; i++) {
        size_t n = strlen(roots[i]), k = 0;
        while (k < n && p[k] && (p[k] | 0x20) == roots[i][k]) k++;
        if (k == n && (p[n] == '\\' || p[n] == '/' || !p[n])) return i < 2;
    }
    return 0;
}

/* ---- ACPI power button (lead decision 2026-10-23) ----
 * In Setup mode no desktop observes the kernel's coalesced shutdown request,
 * so Setup owns it with its own dialog. Before the copy, confirmation powers
 * off through call 73 OFF (storage flush, native device quiesce, the stopped
 * latch, then ACPI S5 or APM Off). During the copy the dialog warns that the
 * installation is incomplete, defaults to continuing, and a confirmed power
 * off first cancels libsetup at its next safe boundary. */
static void power_tick(struct st_app *a)
{
    if (!a->power_action || now_ns(a)<a->power_next) return;
    int action=a->power_action;
    int (*request)(void *)=action==CIUKI_POWER_OFF ? a->h.power_off : a->h.reboot;
    int e=request ? request(a->h.ctx) : -ENOSYS;
    if (!e) { a->power_action=0; a->quit=1; return; }
    int progress=a->h.power_query ? a->h.power_query(a->h.ctx) : -ENOSYS;
    uint64_t now=now_ns(a);
    if (progress>=0 && !(progress&(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN)) &&
        e==-EBUSY && now<a->power_deadline) {
        a->power_next=now+250000000ull;
        return;
    }
    a->power_action=0;
    a->power_terminal=progress<0 || (progress&(CIUKI_POWER_STOPPED|CIUKI_POWER_UNCERTAIN));
    st_record(a,"[setup] %s request refused: %d progress=%d",action==CIUKI_POWER_OFF ? "power off" : "restart",e,progress); /* l10n-ignore: log */
    char text[384];
    if (progress<0 || (progress&CIUKI_POWER_UNCERTAIN))
        du_power_uncertain_text(text,sizeof(text),-e,progress<0 ? 0u : (uint32_t)progress);   /* fx-hlautorun */
    else if (progress&CIUKI_POWER_STOPPED) {
        if (e==-ENOTSUP) snprintf(text,sizeof(text),_("Programs are closed and devices have stopped.\nIt is now safe to turn off your computer."));
        else snprintf(text,sizeof(text),_("Programs are closed and devices have stopped.\nIt is now safe to turn off your computer.\nPower-off returned error %d."),-e);
    } else {
        a->power_requested=0; a->restart_requested=0;
        if (action==CIUKI_POWER_REBOOT) { a->restart_state=0; a->countdown_deadline=UINT64_MAX; }
        snprintf(text,sizeof(text),_("%s failed (error %d): %s. Try again in a moment."),
                 action==CIUKI_POWER_OFF ? _("Shut down") : _("Restart"),-e,ciuki_strerror(-e));
    }
    st_message(a,action==CIUKI_POWER_OFF ? _("Shut down") : _("Restart"),text,DU_DLG_ICON_WARNING);
}
static void power_begin(struct st_app *a, int action)
{
    if (a->power_action || a->power_terminal || a->quit) return;
    a->power_action=action;
    a->power_next=now_ns(a); a->power_deadline=a->power_next+5000000000ull;
    power_tick(a);
}
static void power_off_now(struct st_app *a, const char *source)
{
    if (source) st_record(a, "[setup] power off source=%s page=%s", source, st_page_name(a->page));
    else st_record(a, "[setup] power off");
    a->power_requested = 1;
    power_begin(a,CIUKI_POWER_OFF);
}

static void power_dialog(struct st_app *a)
{
    const char *const before[] = {_("Power off"), _("Resume")};
    const char *const during[] = {_("Power off"), _("Continue installation")};
    if (a->executing)
        du_message(a->ui, ST_DLG_POWER, _("Exit Setup and power off?"),
                   _("The installation is incomplete. If you power off now, the disk is not bootable. "
                   "Restart Setup from the CD to install again.\n\nExit Setup and power off?"),
                   DU_DLG_ICON_WARNING, during, 2, 1, 1);
    else
        du_message(a->ui, ST_DLG_POWER, _("Exit Setup and power off?"),
                   a->execute_calls ? _("Exit Setup and power off the computer? If Setup did not complete, restart from the CD to install again.") :
                   _("CiukiOS is not installed. Nothing has been written to the disk.\n\nExit Setup and power off the computer?"),
                   DU_DLG_ICON_QUESTION, before, 2, 0, 1);
    a->ui->dirty = 1;
}

static void power_poll(struct st_app *a)
{
    if (!a->h.power_status || a->quit || a->power_requested || a->power_after_copy) return;
    if (a->now >= a->power_poll_at) {
        a->power_poll_at = a->now + ST_POWER_POLL_NS;
        struct ciuki_power_status p = {.version = CIUKI_POWER_VERSION, .size = sizeof(p)};
        if (!a->h.power_status(a->h.ctx, &p) && p.version == CIUKI_POWER_VERSION && p.size == sizeof(p) &&
            p.shutdown_requests != a->power_seen) {
            a->power_seen = p.shutdown_requests;
            a->power_pending = 1;
            st_record(a, "[setup] power button request=%u page=%s", (unsigned)p.shutdown_requests, st_page_name(a->page));
        }
    }
    /* Never replace another dialog (an error modal may be waiting on it). */
    if (!a->power_pending || a->ui->dialog.kind) return;
    a->power_pending = 0;
    power_dialog(a);
}

static int pump(struct st_app *a, int wait)
{
    struct ciuki_input_event events[CIUKI_INPUT_READ_MAX];
    int n = a->h.input ? a->h.input(a->h.ctx, events, CIUKI_INPUT_READ_MAX) : -1;
    for (int i = 0; i < n; i++) st_input_event(a, &events[i]);
    a->now = now_ns(a);
    du_tick(a->ui,a->now);
    power_poll(a);
    if (a->page == ST_PAGE_COPY && a->now >= a->tip_deadline) {
        a->tip = (a->tip + 1) % st_tip_count;
        a->tip_deadline = a->now + (uint64_t)ST_TIP_S * 1000000000ull;
        a->ui->dirty = 1;
    }
    if (a->ui->dirty && a->h.present) { st_render(a); a->h.present(a->h.ctx, a->ui->canvas.pixels, a->ui->canvas.width, a->ui->canvas.height); }
    if (n == 0 && wait && a->h.idle) a->h.idle(a->h.ctx, 10000000u);
    return n;
}

static void cb_progress(void *ctx, const struct setup_progress *p)
{
    struct st_app *a = ctx;
    /* Phase changes and MiB copy boundaries only: bounded production
     * diagnostics, without file names or account material. */
    if (p->phase != a->progress.phase ||
        (p->phase == SETUP_PHASE_COPY && p->bytes_done < p->bytes_total &&
         (p->bytes_done >> 20) != (a->progress.bytes_done >> 20)))
        st_record(a, "[setup] progress phase=%u bytes=%" PRIu64 " total=%" PRIu64,
                  (unsigned)p->phase, p->bytes_done, p->bytes_total);
    /* CONFIGURE is entered only after COPY's read-back verification walk. */
    if (p->phase == SETUP_PHASE_CONFIGURE && a->progress.phase == SETUP_PHASE_COPY)
        a->verified_files = a->progress.files_done;
    a->progress = *p; a->progress.step = NULL;
    snprintf(a->step, sizeof(a->step), "%s", p->step ? p->step : "");
    if (p->phase == SETUP_PHASE_COPY && a->step[0] && strcmp(a->step, "begin")) {
        int system = is_system_path(a->step);
        a->copy_row_system = system;
        if (!system) a->copy_row_programs = 1;
    }
    a->ui->dirty = 1;
    uint64_t now = now_ns(a);
    if (now - a->last_frame >= 50000000u || p->phase == SETUP_PHASE_COMPLETE) { a->last_frame = now; pump(a, 0); }
}

static int modal(struct st_app *a, int id)
{
    a->modal_id = id; a->modal_result = -1;
    a->ui->dirty = 1;
    while (a->modal_result < 0) {
        if (pump(a, 1) < 0) { st_log(a, "input closed during dialog %d", id); du_dialog_close(a->ui); a->modal_result = 1000; } /* l10n-ignore: log */
        if (a->quit) break;
    }
    a->modal_id = 0;
    return a->modal_result;
}

static enum setup_decision cb_error(void *ctx, const struct setup_error *e)
{
    struct st_app *a = ctx;
    a->error = *e; a->error_valid = 1;
    int retry = e->retryable && e->attempt < SETUP_RETRY_MAX &&
                (e->cls == SETUP_ERR_SOURCE_READ || e->cls == SETUP_ERR_MEDIA_REMOVED);
    st_log(a, "error class=%s err=%d phase=%d path=%s lba=%" PRIu64 " attempt=%u retryable=%d", /* l10n-ignore: log */
           st_error_id(e->cls), e->err, e->phase, e->path, e->lba, e->attempt, e->retryable);
    if (a->unattended) return retry ? SETUP_DECISION_RETRY : SETUP_DECISION_CANCEL;
    if (a->ui->dialog.kind && a->ui->dialog.id == ST_DLG_CANCEL) du_dialog_close(a->ui);
    /* The error decides first; an unanswered power request is asked again. */
    if (a->ui->dialog.kind && a->ui->dialog.id == ST_DLG_POWER) { a->power_pending = 1; du_dialog_close(a->ui); }
    char text[700], where[300] = "";
    if (e->path[0]) snprintf(where, sizeof(where), _("\n\nFile: %s"), e->path);
    else if (e->count) snprintf(where, sizeof(where), _("\n\nSectors: LBA %llu, %llu sectors"), (unsigned long long)e->lba, (unsigned long long)e->count);
    snprintf(text, sizeof(text), _("%s%s\n\nAttempt %u of %u."), st_error_text(e->cls), where, e->attempt, SETUP_RETRY_MAX);
    const char *const both[] = {_("Retry"), _("Cancel")}, *const cancel[] = {_("Cancel")};
    du_message(a->ui, ST_DLG_ERROR, st_error_title(e->cls), text, DU_DLG_ICON_ERROR, retry ? both : cancel, retry ? 2 : 1, 0, retry ? 1 : 0);
    int choice = modal(a, ST_DLG_ERROR);
    st_log(a, "error decision=%s", retry && choice == 0 ? "retry" : "cancel"); /* l10n-ignore: log */
    return retry && choice == 0 ? SETUP_DECISION_RETRY : SETUP_DECISION_CANCEL;
}

static bool cb_cancel(void *ctx)
{
    struct st_app *a = ctx;
    uint64_t now = now_ns(a);
    if (now - a->last_frame >= 50000000u) { a->last_frame = now; pump(a, 0); }
    return a->cancel != 0;
}

static void cb_log(void *ctx, const char *line) { setup_log_append(&((struct st_app *)ctx)->log, line); }

static void install_run(struct st_app *a);
static void install(struct st_app *a)
{
    install_run(a);
    /* A power off confirmed during the copy runs once libsetup stopped. */
    if (a->power_after_copy) { a->power_after_copy = 0; power_off_now(a, "button"); }
}

static void install_run(struct st_app *a)
{
    if (a->page != ST_PAGE_SUMMARY || !a->plan_ok || a->executing || a->execute_calls) return;
    a->plan.answers.log = &a->log;
    a->plan.answers.hardware_report = a->report; a->plan.answers.hardware_report_length = a->report_length;
    a->execute_calls++;
    a->executing = 1; a->cancel = 0; a->error_valid = 0;
    memset(&a->progress, 0, sizeof(a->progress)); a->step[0] = 0;
    a->verified_files = 0; a->copy_row_system = a->copy_row_programs = 0;
    a->tip = 0; a->tip_deadline = now_ns(a) + (uint64_t)ST_TIP_S * 1000000000ull;
    st_record(a, "[setup] install disk=%u components=0x%02x unattended=%d", a->plan.destination_disk, a->plan.components, a->unattended);
    st_goto(a, ST_PAGE_COPY);
    pump(a, 0);
    static const struct setup_callbacks callbacks = {cb_progress, cb_error, cb_cancel, cb_log};
    int r = setup_txn_execute(&a->plan, &callbacks, a);
    a->executing = 0;
    st_accounts_clear(a);   /* sec-user-02: the staged seed is on the disk or the install failed */
    /* An unanswered power dialog is asked again with the post-copy text. */
    if (a->ui->dialog.kind && a->ui->dialog.id == ST_DLG_POWER) a->power_pending = 1;
    if (a->ui->dialog.kind) du_dialog_close(a->ui);
    st_log(a, "execute result=%d", r); /* l10n-ignore: log */
    if (r == 0) {
        a->progress.phase = SETUP_PHASE_COMPLETE;
        a->dest_letter = a->h.dest_letter ? a->h.dest_letter(a->h.ctx,a->plan.destination_disk) : 0;
        char line[200];
        snprintf(line, sizeof(line), "[setup] status=complete release=%s disk=%u letter=%c", a->release[0] ? a->release : "unknown", a->plan.destination_disk,
                 a->dest_letter ? a->dest_letter : '?');
        st_record(a, "%s", line);
        status_file(a, line + 8);
        st_goto(a, ST_PAGE_RESTART);
        return;
    }
    enum setup_error_class cls = (enum setup_error_class)(r < 0 && -r <= SETUP_ERR_INTERNAL ? -r : SETUP_ERR_INTERNAL);
    int dialog_shown = a->error_valid;
    struct setup_error last;
    if (!setup_txn_last_error(&last) && last.cls != SETUP_ERR_NONE) { a->error = last; a->error_valid = 1; }
    a->failed_class = cls;
    if (cls != SETUP_ERR_CANCELLED && !a->unattended && !dialog_shown) {
        /* D8: one dialog; Retry only for retryable errors, which libsetup
         * already offered through on_error. */
        char text[700], where[300] = "";
        if (a->error_valid && a->error.path[0]) snprintf(where, sizeof(where), _("\n\nFile: %s"), a->error.path);
        else if (a->error_valid && a->error.count) snprintf(where, sizeof(where), _("\n\nSectors: LBA %llu, %llu sectors"), (unsigned long long)a->error.lba, (unsigned long long)a->error.count);
        snprintf(text, sizeof(text), _("%s%s\n\nAttempt %u of %u."), st_error_text(cls), where, a->error_valid && a->error.attempt ? a->error.attempt : 1, SETUP_RETRY_MAX);
        const char *const cancel[] = {_("Cancel")};
        du_message(a->ui, ST_DLG_ERROR, st_error_title(cls), text, DU_DLG_ICON_ERROR, cancel, 1, 0, 0);
        modal(a, ST_DLG_ERROR);
    }
    static const char *const phases[] = {"plan", "partition", "format", "copy", "configure", "publish", "complete"};
    stopped(a, st_error_id(cls), phases[a->error_valid && (unsigned)a->error.phase <= SETUP_PHASE_COMPLETE ? a->error.phase : a->progress.phase]);
    st_goto(a, ST_PAGE_FAILED);
}

/* ---- restart (screen 10) ---- */
static void reboot(struct st_app *a)
{
    a->restart_state = 2; a->ui->dirty = 1;
    st_record(a, "[setup] restart policy=%s", a->answers.restart == SETUP_RESTART_WAIT ? "wait" :
              a->answers.restart == SETUP_RESTART_FORCE ? "force" : "eject");
    a->restart_requested = 1;
    power_begin(a,CIUKI_POWER_REBOOT);
}

static void begin_restart(struct st_app *a)
{
    if (a->restart_state) return;
    uint64_t now = now_ns(a);
    a->restart_state = 1; a->ui->dirty = 1;
    if (a->answers.restart != SETUP_RESTART_FORCE && a->h.eject) {
        int r = a->h.eject(a->h.ctx);
        st_log(a, "eject result=%d", r); /* l10n-ignore: log */
    }
    a->eject_deadline = a->answers.restart == SETUP_RESTART_WAIT ? UINT64_MAX : now + (uint64_t)ST_EJECT_WAIT_S * 1000000000ull;
}

static void restart_tick(struct st_app *a)
{
    uint64_t now = a->now;
    if (a->restart_state == 0) {
        if (now >= a->countdown_deadline) begin_restart(a);
        else {
            static uint64_t shown;
            uint64_t s = (a->countdown_deadline - now) / 1000000000ull;
            if (s != shown) { shown = s; a->ui->dirty = 1; }
        }
        return;
    }
    if (a->restart_state != 1) return;
    int present = a->h.media_present ? a->h.media_present(a->h.ctx) : -1;
    if ((a->answers.restart != SETUP_RESTART_FORCE && present == 0) || now >= a->eject_deadline) reboot(a);
}

/* ---- rescue ---- */
/* The rescue page's hardware report is the f9-07 program run headless
 * (--rescue --text-fd=3, no window and no file writes): Setup receives the exact
 * CIUKIREP.TXT text, shows it in its own viewer and keeps it for the USB save.
 * Any failure shows Setup's own report instead. */
static void text_open(struct st_app *a, const char *title, const char *path, const char *text, size_t length);
_Static_assert(HR_LINK_MAX <= ST_TEXT_BYTES, "the received report must fit the text viewer");
static void rescue_report(struct st_app *a)
{
    char reason[ST_LINK_REASON];
    /* fx-testerlogs round 3: the same provider the log collection runs (rescue.c). */
    int r = st_rescue_report_fetch(a, reason);
    if (!r) {
        st_record(a, "[rescue] action=hardware_report result=app bytes=%u", (unsigned)a->link_length);
        text_open(a, _("Hardware report"), NULL, a->link_text, a->link_length);
        return;
    }
    st_record(a, "[rescue] action=hardware_report result=fallback reason=%s", reason);
    text_open(a, _("Hardware report"), NULL, a->report, a->report_length);
}

/* ---- rescue ---- */
static void rescue_open(struct st_app *a)
{
    a->rescue_return = a->page;
    st_record(a,"[rescue] action=inventory result=ok");
    int disks = a->h.disks ? a->h.disks(a->h.ctx, a->disks, 16) : -1;
    a->disk_count = disks > 0 && disks <= 16 ? disks : 0;
    int n = a->h.volumes ? a->h.volumes(a->h.ctx, a->volumes, 26) : -1;   /* a USB drive may be new */
    a->volume_count = n > 0 && n <= 26 ? n : 0;
    a->status_line[0] = 0;
    st_goto(a, ST_PAGE_RESCUE);
}

static void text_open(struct st_app *a, const char *title, const char *path, const char *text, size_t length)
{
    int r = st_text_load(a, title, path, text, length);
    if (r) {
        char line[200]; snprintf(line, sizeof(line), _("Setup cannot read %s (error %d)."), path ? path : title, -r);
        st_message(a, _("CiukiOS Setup"), line, DU_DLG_ICON_WARNING);
        return;
    }
    a->back_page = a->page;
    st_goto(a, ST_PAGE_TEXT);
}

void st_licence_open(struct st_app *a, unsigned index)
{
    if (index >= a->licence_count) return;
    char path[128];
    if (a->licence_names[index][1] == ':') snprintf(path, sizeof(path), "%s", a->licence_names[index]);
    else snprintf(path, sizeof(path), "C:\\system\\licenses\\%s", a->licence_names[index]);
    text_open(a, a->licence_names[index], path, NULL, 0);
}

/* ---- sec-user-02: confirmed lost-password repair (contract 5.3, K-Q7) ----
 * Under physical control, from the Rescue console only: the operator picks
 * an identified installation, reads the backup warning, types the new
 * recovery password twice and confirms; only then is anything written, and
 * only that installation's protected account files. Nothing is written for
 * an inconsistent or unfinished store, which stays closed. */
static int repair_store(struct st_app *a, char letter, struct acct_io *io)
{ return a->h.repair_io ? a->h.repair_io(a->h.ctx, letter, io) : -ENOSYS; }
static void repair_describe(struct st_app *a, int r)
{
    const char *text = "";
    if (r == 0) text = a->repair.recovery_configured ?
        _("The account database is intact. CiukiAdministrator already has a password; Setup replaces it.") :
        _("The account database is intact. CiukiAdministrator has no password yet; Setup sets one.");
    else if (r == -EBUSY) text = _("An earlier change to the accounts is waiting to finish. Start CiukiOS normally once, then run the repair again if you still cannot sign in.");
    else if (r == -EIO) text = _("The account files of this installation are damaged or inconsistent. Setup cannot repair them: back up your data and reinstall CiukiOS.");
    else if (r) text = _("Setup cannot read the account files of this installation.");
    snprintf(a->repair_status, sizeof(a->repair_status), "%s", text);
}
static void repair_open(struct st_app *a)
{
    struct st_repair probe;
    if (a->page != ST_PAGE_REPAIR) {
        a->repair_volumes = 0; a->repair_choice = 0;
        for (int i = 0; i < a->volume_count && a->repair_volumes < 4; i++) {
            const struct st_volume *v = &a->volumes[i];
            if (v->letter == 'C' || v->letter == 'D' || v->usb) continue;   /* the Setup media and USB sticks */
            struct acct_io io;
            if (repair_store(a, v->letter, &io)) continue;
            int r = st_repair_inspect(&io, &probe);
            if (r == -ENOENT || r == -EINVAL || r == -ENOSYS) continue;
            a->repair_letters[a->repair_volumes++] = v->letter;
        }
        a->repair_state = 0;
    }
    a->repair_status[0] = 0;
    if (a->repair_volumes) {
        struct acct_io io;
        int r = repair_store(a, a->repair_letters[a->repair_choice], &io);
        if (!r) r = st_repair_inspect(&io, &a->repair);
        repair_describe(a, r);
        if (r && a->repair_state == 0) a->repair_state = 2;
    }
    st_record(a, "[rescue] action=account_repair_open installations=%d", a->repair_volumes);
    st_goto(a, ST_PAGE_REPAIR);
}
static void repair_confirm(struct st_app *a)
{
    if (a->page != ST_PAGE_REPAIR || !a->repair_volumes || a->repair_state) return;
    const char *problem = NULL;
    if (!st_password_valid(a->acct.secret[0])) problem = _("The recovery password can have up to 127 characters: letters, digits, spaces and symbols.");
    else if (strcmp(a->acct.secret[0], a->acct.secret[1])) problem = _("The two passwords do not match. Type them again.");
    if (problem) {
        st_secret_wipe(a->acct.secret, sizeof(a->acct.secret));
        du_focus(a->ui, ST_ID_SECRET); a->ui->dirty = 1;
        st_message(a, _("Reset the recovery password"), problem, DU_DLG_ICON_WARNING);
        return;
    }
    const char *const buttons[] = {_("Reset password"), _("Cancel")};
    char text[300];
    snprintf(text, sizeof(text), _("Set a new password for CiukiAdministrator on the installation on drive %c:?\n\n"
             "Setup writes the account files of that installation. The other files and accounts are not changed."),
             a->repair_letters[a->repair_choice]);
    du_message(a->ui, ST_DLG_REPAIR, _("Reset the recovery password"), text, DU_DLG_ICON_WARNING, buttons, 2, 1, 1);
}
static void repair_run(struct st_app *a)
{
    char letter = a->repair_letters[a->repair_choice];
    struct acct_io io;
    int r = repair_store(a, letter, &io);
    if (!r) r = a->h.entropy ? st_repair_execute(&io, a->acct.secret[0], a->h.entropy, a->h.ctx, &a->repair) : -ENOSYS;
    st_secret_wipe(a->acct.secret, sizeof(a->acct.secret));
    if (!r) {
        a->repair_state = 1;
        st_record(a, "[rescue] action=account_repair result=ok letter=%c generation=%llu", letter, (unsigned long long)a->repair.next_generation);
    } else {
        a->repair_state = 2;
        repair_describe(a, r == -EBUSY || r == -EIO ? r : -EPERM);
        if (r == -EAGAIN || r == -ENOSYS)
            snprintf(a->repair_status, sizeof(a->repair_status), "%s", _("The system has not gathered enough randomness yet. Close this page, wait a few seconds and try again."));
        else if (r != -EBUSY && r != -EIO)
            snprintf(a->repair_status, sizeof(a->repair_status), _("Setup could not write the account files (error %d). If a change was written, CiukiOS finishes it at the next start."), -r);
        st_record(a, "[rescue] action=account_repair result=failed letter=%c error=%d", letter, r);
    }
    st_page_build(a);
}

/* ---- navigation ---- */

static void next(struct st_app *a)
{
    if (!a->unattended) { st_page_collect(a); if (validate(a)) return; }
    switch (a->page) {
    case ST_PAGE_WELCOME: st_goto(a, ST_PAGE_LICENCE); break;
    case ST_PAGE_LICENCE: st_goto(a, a->stop ? ST_PAGE_STOP : ST_PAGE_HARDWARE); break;
    case ST_PAGE_HARDWARE: if (!a->stop) st_goto(a, ST_PAGE_DISK); break;
    case ST_PAGE_DISK: st_goto(a, ST_PAGE_COMPONENTS); break;
    case ST_PAGE_COMPONENTS: st_goto(a, ST_PAGE_USER); break;
    case ST_PAGE_USER: st_goto(a, ST_PAGE_ACCOUNT); break;
    case ST_PAGE_ACCOUNT: st_goto(a, ST_PAGE_NETWORK); break;
    case ST_PAGE_NETWORK: prepare(a); break;
    case ST_PAGE_SUMMARY: install(a); break;
    default: break;
    }
}

static void back(struct st_app *a)
{
    if (a->page <= ST_PAGE_WELCOME || a->page > ST_PAGE_SUMMARY) return;
    st_page_collect(a);
    st_goto(a, (enum st_page)(a->page - 1));
}

static void exit_request(struct st_app *a)
{
    if (a->page == ST_PAGE_COPY) { st_action(a, ST_ID_CANCEL); return; }
    const char *const buttons[] = {_("Exit Setup"), _("Resume")};
    du_message(a->ui, ST_DLG_EXIT, _("Exit Setup"),
               a->execute_calls ? _("Exit Setup and restart the computer? If Setup did not complete, restart from the CD to install again.") :
               _("CiukiOS is not installed. Nothing has been written to the disk.\n\nExit Setup and restart the computer?"),
               DU_DLG_ICON_QUESTION, buttons, 2, 1, 1);
}

/* ---- fx-testerlogs round 3 (review-testerlogs-2 P2-12): Collect logs to USB ----
 * As the desktop's collector: what is included and removed and the size
 * estimate before anything is written, then progress and Cancel while the
 * archive is written (the page's Collect button reads Cancel, Esc cancels),
 * and the result. Nothing is published unless the archive is complete. */
static void collect_step(void *ctx, unsigned item, unsigned items, uint64_t done, uint64_t total)
{
    struct st_app *a = ctx;
    unsigned percent = total ? (unsigned)(done * 100u / total) : 0;
    if (percent > 100) percent = 100;
    char text[sizeof(a->status_line)];
    /* fx-testerlogs round 4 (review 3 finding 11): item == items is the
     * writing of the complete archive to the USB drive, also cancellable. */
    if (item == HR_PROGRESS_FINALISING) snprintf(text, sizeof(text), "%s", _("Finalising the ZIP. Esc cancels."));
    else if (item == HR_PROGRESS_SYNCING) snprintf(text, sizeof(text), "%s", _("Syncing the ZIP. Keep the medium connected. Cancel stops saving."));
    else if (item == HR_PROGRESS_PUBLISHING) snprintf(text, sizeof(text), "%s", _("Publishing CIUKILOG.ZIP. Keep the medium connected."));
    else if (item >= items) snprintf(text, sizeof(text), _("Saving CIUKILOG.ZIP on the USB drive: %u%%. Esc cancels."), percent);
    else snprintf(text, sizeof(text), _("Collecting logs: %u%%, part %u of %u. Esc cancels."), percent, item + 1, items);
    int changed=strcmp(a->status_line,text)!=0;
    if (changed) { snprintf(a->status_line,sizeof(a->status_line),"%s",text);a->ui->dirty=1; }
    uint64_t now = now_ns(a);
    /* Publication callbacks also run immediately after blocking I/O. Drain
     * queued Esc even if it completed inside the normal repaint interval. */
    if (changed || item==HR_PROGRESS_SYNCING || item==HR_PROGRESS_PUBLISHING || now - a->last_frame >= 50000000u) {
        a->last_frame = now;
        if (pump(a, 0)<0 || a->quit) a->collect_cancel=1;
    }
}
/* Present collection results independently of the disk worker, including
 * a partial collection's warning and the manual upload instructions. */
void st_rescue_result(struct st_app *a, const char *result, int error)
{
    char text[700];
    snprintf(text,sizeof(text),"%s",result);
    if (!error) {
        if (a->upload_result_valid) {
            size_t used=strlen(text);
            snprintf(text+used,sizeof(text)-used,"\n\n%s %s",hr_upload_message(a->upload_result.status),a->upload_result.code);
        }
        size_t used = strlen(text);
        if (!a->upload_result_valid || a->upload_result.status!=HR_UPLOAD_OK)
            snprintf(text + used, sizeof(text) - used, _("\n\nOpen %s; the report page is linked there. Upload the ZIP by hand through the form, with a description of the problem. You can use another computer with Internet access. Only the checked box in this window allows sending."), CIUKI_REPORT_URL);
    }
    snprintf(a->status_line,sizeof(a->status_line),"%s",result);
    st_message(a, _("Collect logs to USB"), text, error ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO);
}
struct upload_work { struct st_app *a; const void *data; size_t bytes; };
static void rescue_upload_work(void *ctx)
{
    struct upload_work *w=ctx; struct st_app *a=w->a;
    a->h.upload_log(a->h.ctx,w->data,w->bytes,a->upload_description,
        &a->collect_cancel,NULL,NULL,&a->upload_result);
}
void st_rescue_upload(struct st_app *a, const void *data, size_t bytes)
{
    a->upload_result=(struct hr_upload_result){.status=HR_UPLOAD_OFFLINE};
    a->upload_result_valid=1;
    snprintf(a->status_line,sizeof(a->status_line),"%s",_("Sending the saved ZIP to ciukios.com... Cancel stops the upload."));
    a->ui->dirty=1; pump(a,0);
    if (a->h.upload_log) {
        struct du_job job={0}; struct upload_work work={a,data,bytes};
        if (du_job_start_ui(&job,rescue_upload_work,&work,a->ui)) a->upload_result.status=HR_UPLOAD_UNAVAILABLE;
        else {
            while (!du_job_ready(&job)) if (pump(a,1)<0 || a->quit) a->collect_cancel=1;
            du_job_finish(&job);
        }
    }
}

static void rescue_collect_ui(struct st_app *a)
{
    a->upload_result_valid=0; a->upload_requested=0;
    snprintf(a->status_line, sizeof(a->status_line), _("Preparing the log collection..."));
    a->ui->dirty = 1; pump(a, 0);
    struct st_rescue_job *job = NULL;
    char result[200];
    int e = st_rescue_prepare(a, &job, result, sizeof(result));
    if (e) {
        snprintf(a->status_line, sizeof(a->status_line), "%s", result);
        st_message(a, _("Collect logs to USB"), result, DU_DLG_ICON_WARNING);
        return;
    }
    uint64_t upper = 0, estimate = st_rescue_estimate(job, &upper);
    char text[700];
    snprintf(text, sizeof(text), _("CIUKILOG.ZIP will hold the logs of the installed system, its hardware report and Setup's records. "
                                   "User and computer names, addresses, file names in user folders and anything typed are removed first. "
                                   "Only the checked box in this window allows sending the scrubbed ZIP and your description to ciukios.com.\n\nEstimated size: about %u KB (at most %u KB) on %c:.\n\nCollect the logs now?"),
             (unsigned)((estimate + 1023) / 1024), (unsigned)((upper + 1023) / 1024), st_rescue_drive(job));
    const char *const buttons[] = {_("Collect"), _("Cancel")};
    du_message(a->ui, ST_DLG_COLLECT, _("Collect logs to USB"), text, DU_DLG_ICON_QUESTION, buttons, 2, 0, 1);
    if (modal(a, ST_DLG_COLLECT) != 0) {
        st_rescue_free(job);
        st_record(a, "[rescue] action=collect_logs result=declined");
        snprintf(a->status_line, sizeof(a->status_line), _("Collection canceled: nothing was saved on the USB drive."));
        a->ui->dirty = 1; return;
    }
    a->collecting = 1; a->collect_cancel = 0;
    a->upload_requested=!a->upload_disabled;
    a->upload_result=(struct hr_upload_result){.status=HR_UPLOAD_SKIPPED};
    a->upload_result_valid=!a->upload_requested;
    st_page_build(a);
    snprintf(a->status_line, sizeof(a->status_line), _("Collecting logs: %u%%, part %u of %u. Esc cancels."), 0u, 1u, 1u);
    struct hr_bundle_progress progress = {a, collect_step, &a->collect_cancel};
    e = st_rescue_run(a, job, &progress, result, sizeof(result));
    a->upload_requested=0;
    st_rescue_free(job);
    a->collecting = 0;
    st_page_build(a);
    st_rescue_result(a, result, e);
    /* A power off confirmed during the collection runs once it stopped. */
    if (a->power_after_copy) { a->power_after_copy = 0; power_off_now(a, "button"); }
}

void st_action(struct st_app *a, int id)
{
    if (a->power_action || a->power_terminal || a->quit) return;
    /* fx-testerlogs round 3: while the logs are collected, Collect (now
     * Cancel), Close and Esc only cancel the collection. */
    if (a->collecting) {
        if (id == ST_ID_COPY_LOGS || id == ST_ID_CLOSE || id == ST_ID_CANCEL) { a->collect_cancel = 1; st_record(a, "[rescue] action=collect_logs cancel=1"); }
        return;
    }
    if (a->executing && id != ST_ID_CANCEL) return;
    switch (id) {
    case ST_ID_DISK_PREV: case ST_ID_DISK_NEXT:
        if(a->page==ST_PAGE_DISK && a->disk_count>0) {
            unsigned n=(unsigned)a->disk_count;
            a->selected_disk=(a->selected_disk+(id==ST_ID_DISK_NEXT ? 1u : n-1u))%n;
            a->plan_ok=0;st_goto(a,ST_PAGE_DISK);
        }
        break;
    case ST_ID_NEXT: { struct du_widget *w = du_get(a->ui, ST_ID_NEXT); if (w && !w->disabled) next(a); break; }
    case ST_ID_BACK: back(a); break;
    case ST_ID_EXIT: exit_request(a); break;
    case ST_ID_CANCEL:
        if (a->page == ST_PAGE_COPY && a->executing && !a->cancel && !a->ui->dialog.kind) {
            const char *const buttons[] = {_("Cancel installation"), _("Continue")};
            du_message(a->ui, ST_DLG_CANCEL, _("Cancel the installation"),
                       _("If you cancel now, the disk is not bootable. Restart Setup from the CD to install again.\n\nCancel the installation?"),
                       DU_DLG_ICON_WARNING, buttons, 2, 1, 1);
        }
        break;
    case ST_ID_RESTART:
        if (a->page == ST_PAGE_RESTART) begin_restart(a);
        else reboot(a);
        break;
    case ST_ID_SHUTDOWN: power_off_now(a, NULL); break;
    case ST_ID_SAVE_REPORT: case ST_ID_LINK_SAVE: {
        char result[200];
        int r = st_save_report(a, result, sizeof(result));
        st_message(a, _("Hardware report"), result, r ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO);
        break;
    }
    case ST_ID_RESCUE: rescue_open(a); break;
    case ST_ID_COPY_LOGS:
        /* fx-testerlogs round 2 (review finding 8): the tester's action writes
         * only the filtered CIUKILOG.ZIP; no unfiltered copy leaves the disk.
         * Round 3 (P2-12): with its estimate, progress and Cancel. */
        if (a->page == ST_PAGE_RESCUE) rescue_collect_ui(a);
        a->ui->dirty = 1; break;
    case ST_ID_REPORT:
        if (a->page == ST_PAGE_RESCUE) { rescue_report(a); break; }
        st_record(a,"[rescue] action=hardware_view result=ok"); text_open(a, _("Hardware report"), NULL, a->report, a->report_length); break;
    case ST_ID_CLOSE:
        if (a->page == ST_PAGE_TEXT) st_goto(a, a->back_page);
        else if (a->page == ST_PAGE_RESCUE) st_goto(a, a->rescue_return);
        else if (a->page == ST_PAGE_REPAIR || a->page == ST_PAGE_RECOVERY) st_goto(a, ST_PAGE_RESCUE);
        break;
    case ST_ID_RECOVERY: st_recovery_open(a); break;          /* fx-bc-st2 */
    case ST_ID_RECOVERY_RUN: st_recovery_confirm(a); break;
    case ST_ID_REPAIR: repair_open(a); break;
    case ST_ID_REPAIR_RUN: repair_confirm(a); break;
    case ST_ID_DEFAULTS: st_components_defaults(a); break;
    }
}

static void dialog_result(struct st_app *a, int id, int index)
{
    if (a->modal_id && id == a->modal_id) { a->modal_result = index; return; }
    switch (id) {
    case ST_DLG_EXIT:
        if (index == 0) { st_record(a, "[setup] exit page=%s", st_page_name(a->page)); reboot(a); }
        break;
    case ST_DLG_CANCEL:
        if (index == 0 && a->executing) { a->cancel = 1; st_log(a, "cancel requested"); } /* l10n-ignore: log */
        break;
    case ST_DLG_POWER:
        if (index != 0) { st_record(a, "[setup] power button declined page=%s", st_page_name(a->page)); break; }
        if (a->executing) {
            /* Explicitly confirmed over the incomplete-installation warning. */
            a->cancel = 1; a->power_after_copy = 1;
            st_record(a, "[setup] power button confirmed during copy; cancelling");
        } else if (a->collecting) {
            /* fx-testerlogs round 3: the collection stops first (nothing published). */
            a->collect_cancel = 1; a->power_after_copy = 1;
            st_record(a, "[setup] power button confirmed during log collection; cancelling");
        } else power_off_now(a, "button");
        break;
    case ST_DLG_REPAIR:
        if (index == 0) repair_run(a);
        else { st_secret_wipe(a->acct.secret, sizeof(a->acct.secret)); st_record(a, "[rescue] action=account_repair result=declined"); st_page_build(a); }
        break;
    case ST_DLG_RECOVERY:   /* fx-bc-st2 */
        if (index == 0) st_recovery_run(a);
        else { st_record(a, "[rescue] action=system_recovery result=declined"); st_page_build(a); }
        break;
    case ST_DLG_PREPARE:
        if (index == 0 && (a->failed_class == SETUP_ERR_SOURCE_READ || a->failed_class == SETUP_ERR_MEDIA_REMOVED)) prepare(a);
        else if (a->failed_class == SETUP_ERR_DEST_FULL) st_goto(a, ST_PAGE_COMPONENTS);
        break;
    default: break;
    }
}

static void default_action(struct st_app *a)
{
    for (unsigned i = 0; i < a->ui->count; i++) {
        struct du_widget *w = &a->ui->widgets[i];
        if (w->kind == DU_BUTTON && w->def && !w->hidden) { if (!w->disabled) st_action(a, w->id); return; }
    }
}

static void escape(struct st_app *a)
{
    switch (a->page) {
    case ST_PAGE_WELCOME: exit_request(a); break;
    case ST_PAGE_LICENCE: case ST_PAGE_HARDWARE: case ST_PAGE_DISK: case ST_PAGE_COMPONENTS:
    case ST_PAGE_USER: case ST_PAGE_ACCOUNT: case ST_PAGE_NETWORK: case ST_PAGE_SUMMARY: back(a); break;
    case ST_PAGE_COPY: st_action(a, ST_ID_CANCEL); break;
    case ST_PAGE_RESCUE: case ST_PAGE_TEXT: case ST_PAGE_REPAIR: case ST_PAGE_RECOVERY: st_action(a, ST_ID_CLOSE); break;
    default: break;
    }
}

static void on_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct st_app *a = user;
    (void)u;
    switch (e->type) {
    case DU_EV_ACTIVATE: st_action(a, e->id); break;
    case DU_EV_DIALOG: dialog_result(a, e->id, e->index); break;
    case DU_EV_COMMIT: if (!a->executing) default_action(a); break;
    default: st_page_event(a, e); break;
    }
}

void st_input_event(struct st_app *a, const struct ciuki_input_event *ev)
{
    if (a->power_action || a->power_terminal || a->quit) return;
    struct du_ui *u = a->ui;
    u->event = on_event; u->user = a;
    if (ev->type == CIUKI_INPUT_WHEEL && !u->dialog.kind && du_get(u, ST_ID_VIEW) && du_contains(a->view.box, u->mouse_x, u->mouse_y)) {
        st_view_wheel(&a->view, ev->value); u->dirty=1; return;
    }
    if (ev->type == CIUKI_INPUT_KEY && ev->value && ev->code >= 0 && ev->code <= 0x200) {
        unsigned code = (unsigned)ev->code;
        if (code == DU_KEY_LSHIFT || code == DU_KEY_RSHIFT || code == DU_KEY_LCTRL || code == DU_KEY_RCTRL ||
            code == DU_KEY_LALT || code == DU_KEY_RALT || code == DU_KEY_CAPS) { du_input(u, ev); return; }
        u->keys[code] = 1;
        if (a->popup && !u->dialog.kind) {
            if (st_popup_key(a, code)) return;
        }
        if (u->dialog.kind) { du_input(u, ev); return; }
        struct du_widget *f = u->focus >= 0 && (unsigned)u->focus < u->count ? &u->widgets[u->focus] : NULL;
        switch (code) {
        case DU_KEY_F1:
            if (!a->executing || a->page == ST_PAGE_COPY) {
                static const char *const ok[] = {"OK"};
                du_message(u, ST_DLG_HELP, _("CiukiOS Setup Help"), st_help(a->page), DU_DLG_ICON_INFO, ok, 1, 0, 0);
            }
            return;
        case 0x3d: /* F3 */ exit_request(a); return;
        case DU_KEY_F10:
            if (a->page == ST_PAGE_COPY) st_action(a, ST_ID_CANCEL);
            else if (!a->executing) default_action(a);
            return;
        case DU_KEY_ESC: escape(a); return;
        case DU_KEY_ENTER:
            if (f && f->kind == DU_BUTTON && !f->disabled) break;
            if (f && f->kind == DU_CANVAS) {
                struct du_event e = {.type = DU_EV_KEY, .id = f->id, .key = code};
                if (st_page_event(a, &e)) return;
            }
            if (!a->executing) default_action(a);
            return;
        }
    }
    if (ev->type == CIUKI_INPUT_BUTTON && ev->value && a->popup && !u->dialog.kind) {
        st_popup_click(a, u->mouse_x, u->mouse_y);
        return;
    }
    du_input(u, ev);
}

void st_key(struct st_app *a, unsigned code, int value)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_KEY, .code = (int32_t)code, .value = value, .monotonic_ns = now_ns(a)};
    st_input_event(a, &e);
}

/* ---- unattended: the same pages, skipped while their answers are complete ---- */
static void start_unattended(struct st_app *a)
{
    a->answers.accept_licences = 1;
    int64_t now = a->h.realtime ? a->h.realtime(a->h.ctx) : 0;
    a->answers.clock_adjust_s = st_clock_basis(a, now) - now;
    st_log(a, "unattended start"); /* l10n-ignore: log */
}

static void unattended_tick(struct st_app *a)
{
    if (!a->unattended || a->ui->dialog.kind || a->executing) return;
    if (a->page < ST_PAGE_SUMMARY) { st_log(a, "unattended skip %s", st_page_name(a->page)); next(a); } /* l10n-ignore: log */
    else if (a->page == ST_PAGE_SUMMARY && a->plan_ok) install(a);
    else if (a->page == ST_PAGE_RESTART && a->restart_state == 0) begin_restart(a);
}

static void tick(struct st_app *a)
{
    a->now = now_ns(a);
    du_tick(a->ui,a->now);
    power_tick(a);
    if (a->power_action || a->power_terminal || a->quit) return;
    power_poll(a);
    if (a->page == ST_PAGE_NETWORK && a->now >= a->net_refresh_at) {
        a->net_refresh_at = a->now + 250000000ull;
        st_network_refresh(a);
    }
    /* The restart countdown waits while the power dialog asks. */
    if (a->page == ST_PAGE_RESTART && !(a->ui->dialog.kind && a->ui->dialog.id == ST_DLG_POWER)) restart_tick(a);
    if (a->page == ST_PAGE_COPY && a->now >= a->tip_deadline) {
        a->tip = (a->tip + 1) % st_tip_count;
        a->tip_deadline = a->now + (uint64_t)ST_TIP_S * 1000000000ull;
        a->ui->dirty = 1;
    }
    unattended_tick(a);
}

int st_turn(struct st_app *a)
{
    a->ui->event = on_event; a->ui->user = a;
    struct ciuki_input_event events[CIUKI_INPUT_READ_MAX];
    int n = a->h.input ? a->h.input(a->h.ctx, events, CIUKI_INPUT_READ_MAX) : -1;
    for (int i = 0; i < n && !a->quit; i++) st_input_event(a, &events[i]);
    if (!a->quit) tick(a);
    if (a->ui->dirty && a->h.present) {
        st_render(a);
        a->h.present(a->h.ctx, a->ui->canvas.pixels, a->ui->canvas.width, a->ui->canvas.height);
    }
    if (a->power_terminal) {
        if (a->h.idle) a->h.idle(a->h.ctx,10000000u);
        return 0;
    }
    if (n < 0 && !a->unattended && !a->power_action) return -1;
    if (n == 0 && !a->quit && a->h.idle) a->h.idle(a->h.ctx, 10000000u);
    return a->quit;
}

void st_run(struct st_app *a)
{
    while (!st_turn(a)) {}
}
