/* G1: Date/Time Properties, included by app.c.
 * Windows 98 model (Resource Kit ch. 23, Table 23.1 "Date/Time: change
 * date, time, and time zone settings"): a "Date & Time" tab with a month
 * calendar and the clock, a "Time Zone" tab with the zone list and
 * "Automatically adjust clock for daylight saving changes". The Internet
 * Time tab adds the XP-style SNTP service controls. Apply sets the
 * zone first, then the local date and time (SetLocalTime semantics: the
 * kernel converts with the zone's rule and writes the RTC in local time).
 * The kernel record comes from host.time_zone (syscall 97).
 * SPDX-License-Identifier: MIT */
enum { C_DT_TABS = 1600, C_DT_DATE_GROUP, C_DT_TIME_GROUP, C_DT_PREV, C_DT_NEXT, C_DT_GRID, C_DT_TIME_L,
       C_DT_TIME, C_DT_ZONES, C_DT_AUTO, C_DT_APPLY, C_DT_MAP, C_DT_SNTP_AUTO = 1620, C_DT_SNTP_SERVERS, C_DT_SNTP_SERVER, C_DT_SNTP_UPDATE, C_DT_SNTP_RESULT };
#include "timezone_map.h"
#define DT_MAP_X 20
#define DT_MAP_Y 40
_Static_assert(sizeof(cp_map_zones) / sizeof(cp_map_zones[0]) == CIUKI_TZ_ZONE_COUNT, "map locations cover bundled zones");
#define DT_GRID_X 36
#define DT_GRID_Y 106
#define DT_CELL_W 32
#define DT_CELL_H 22
_Static_assert(CIUKI_TZ_ZONE_COUNT <= CP_TZ_MAX, "bundled zones fit the list");
/* fx-itterms r3: the Windows 98 Italian time-zone labels of ciuki/tzdata.h (decision 2026-11-29), the
 * same list as Setup's; the catalogue keys spell "&" as "and" (an "&" in a msgid is an accelerator). */
static const char *const dt_zone_names[] = {
    N_("(GMT-12:00) International Date Line West"),
    N_("(GMT-11:00) Midway Island, Samoa"),
    N_("(GMT-10:00) Hawaii"),
    N_("(GMT-09:30) Marquesas Islands"),
    N_("(GMT-09:00) Alaska"),
    N_("(GMT-08:00) Pacific Time (US and Canada)"),
    N_("(GMT-07:00) Arizona"),
    N_("(GMT-07:00) Mountain Time (US and Canada)"),
    N_("(GMT-06:00) Central Time (US and Canada)"),
    N_("(GMT-06:00) Mexico City"),
    N_("(GMT-06:00) Saskatchewan"),
    N_("(GMT-05:00) Eastern Time (US and Canada)"),
    N_("(GMT-05:00) Bogota, Lima, Quito"),
    N_("(GMT-04:00) Atlantic Time (Canada)"),
    N_("(GMT-04:00) Caracas, La Paz"),
    N_("(GMT-03:30) Newfoundland"),
    N_("(GMT-03:00) Brasilia"),
    N_("(GMT-03:00) Buenos Aires"),
    N_("(GMT-02:00) Mid-Atlantic"),
    N_("(GMT-01:00) Azores"),
    N_("(GMT-01:00) Cape Verde Islands"),
    N_("(GMT) Coordinated Universal Time"),
    N_("(GMT) Dublin, Edinburgh, Lisbon, London"),
    N_("(GMT+01:00) Amsterdam, Berlin, Bern, Rome, Stockholm, Vienna"),
    N_("(GMT+01:00) Brussels, Copenhagen, Madrid, Paris"),
    N_("(GMT+01:00) West Central Africa"),
    N_("(GMT+02:00) Athens, Bucharest"),
    N_("(GMT+02:00) Helsinki, Kyiv, Riga, Sofia, Tallinn, Vilnius"),
    N_("(GMT+02:00) Cairo"),
    N_("(GMT+02:00) Jerusalem"),
    N_("(GMT+02:00) Harare, Pretoria"),
    N_("(GMT+03:00) Moscow, St. Petersburg"),
    N_("(GMT+03:00) Istanbul"),
    N_("(GMT+03:00) Nairobi"),
    N_("(GMT+03:30) Tehran"),
    N_("(GMT+04:00) Abu Dhabi, Muscat"),
    N_("(GMT+04:00) Baku"),
    N_("(GMT+04:30) Kabul"),
    N_("(GMT+05:00) Islamabad, Karachi"),
    N_("(GMT+05:00) Tashkent"),
    N_("(GMT+05:30) Chennai, Kolkata, Mumbai, New Delhi"),
    N_("(GMT+05:45) Kathmandu"),
    N_("(GMT+06:00) Dhaka"),
    N_("(GMT+06:30) Yangon (Rangoon)"),
    N_("(GMT+07:00) Bangkok, Hanoi, Jakarta"),
    N_("(GMT+08:00) Beijing, Chongqing, Hong Kong, Urumqi"),
    N_("(GMT+08:00) Kuala Lumpur, Singapore"),
    N_("(GMT+08:00) Perth"),
    N_("(GMT+09:00) Osaka, Sapporo, Tokyo"),
    N_("(GMT+09:00) Seoul"),
    N_("(GMT+09:30) Adelaide"),
    N_("(GMT+09:30) Darwin"),
    N_("(GMT+10:00) Brisbane"),
    N_("(GMT+10:00) Canberra, Melbourne, Sydney"),
    N_("(GMT+10:00) Guam, Port Moresby"),
    N_("(GMT+11:00) Solomon Is., New Caledonia"),
    N_("(GMT+12:00) Auckland, Wellington"),
    N_("(GMT+12:00) Fiji"),
    N_("(GMT+13:00) Nuku'alofa"),
    N_("(GMT+14:00) Kiritimati Island"),
};
_Static_assert(sizeof(dt_zone_names) / sizeof(dt_zone_names[0]) == CIUKI_TZ_ZONE_COUNT, "zone names cover bundled zones");
/* Names of the zone in force ("Current time zone: ..."), the GetTimeZoneInformation names of ciuki/tzdata.h.
 * Italian Windows 98 SE localises them (Std/Dlt of timezone.inf, for example "ora solare Europa occ."); the
 * catalogue carries those names, and names in the same style for the zones Windows 98 does not have. */
static const char *const dt_zone_time_names[] __attribute__((unused)) = {
    N_("Dateline Standard Time"),
    N_("UTC-11"),
    N_("Hawaiian Standard Time"),
    N_("Marquesas Standard Time"),
    N_("Alaskan Standard Time"),
    N_("Alaskan Daylight Time"),
    N_("Pacific Standard Time"),
    N_("Pacific Daylight Time"),
    N_("US Mountain Standard Time"),
    N_("Mountain Standard Time"),
    N_("Mountain Daylight Time"),
    N_("Central Standard Time"),
    N_("Central Daylight Time"),
    N_("Central Standard Time (Mexico)"),
    N_("Canada Central Standard Time"),
    N_("Eastern Standard Time"),
    N_("Eastern Daylight Time"),
    N_("SA Pacific Standard Time"),
    N_("Atlantic Standard Time"),
    N_("Atlantic Daylight Time"),
    N_("SA Western Standard Time"),
    N_("Newfoundland Standard Time"),
    N_("Newfoundland Daylight Time"),
    N_("E. South America Standard Time"),
    N_("Argentina Standard Time"),
    N_("UTC-02"),
    N_("Azores Standard Time"),
    N_("Azores Daylight Time"),
    N_("Cape Verde Standard Time"),
    N_("Coordinated Universal Time"),
    N_("GMT Standard Time"),
    N_("GMT Daylight Time"),
    N_("W. Europe Standard Time"),
    N_("W. Europe Daylight Time"),
    N_("Romance Standard Time"),
    N_("Romance Daylight Time"),
    N_("W. Central Africa Standard Time"),
    N_("GTB Standard Time"),
    N_("GTB Daylight Time"),
    N_("FLE Standard Time"),
    N_("FLE Daylight Time"),
    N_("Egypt Standard Time"),
    N_("Egypt Daylight Time"),
    N_("Israel Standard Time"),
    N_("Israel Daylight Time"),
    N_("South Africa Standard Time"),
    N_("Russian Standard Time"),
    N_("Turkey Standard Time"),
    N_("E. Africa Standard Time"),
    N_("Iran Standard Time"),
    N_("Arabian Standard Time"),
    N_("Azerbaijan Standard Time"),
    N_("Afghanistan Standard Time"),
    N_("Pakistan Standard Time"),
    N_("West Asia Standard Time"),
    N_("India Standard Time"),
    N_("Nepal Standard Time"),
    N_("Bangladesh Standard Time"),
    N_("Myanmar Standard Time"),
    N_("SE Asia Standard Time"),
    N_("China Standard Time"),
    N_("Singapore Standard Time"),
    N_("W. Australia Standard Time"),
    N_("Tokyo Standard Time"),
    N_("Korea Standard Time"),
    N_("Cen. Australia Standard Time"),
    N_("Cen. Australia Daylight Time"),
    N_("AUS Central Standard Time"),
    N_("E. Australia Standard Time"),
    N_("AUS Eastern Standard Time"),
    N_("AUS Eastern Daylight Time"),
    N_("West Pacific Standard Time"),
    N_("Central Pacific Standard Time"),
    N_("New Zealand Standard Time"),
    N_("New Zealand Daylight Time"),
    N_("Fiji Standard Time"),
    N_("Tonga Standard Time"),
    N_("Line Islands Standard Time"),
};
static const char *dt_zone_label(unsigned zone)
{
    static char key[96];
    if (zone >= CIUKI_TZ_ZONE_COUNT) return "";
    const char *label = ciuki_tz_zones[zone].label;
    if (ciuki_intl_language() != CIUKI_LANG_IT) return label;
    size_t n = 0;
    for (const char *s = label; *s && n + 4 < sizeof(key); s++) {
        if (s[0] == '&' && s[1] == ' ') { memcpy(key + n, "and", 3); n += 3; }
        else key[n++] = *s;
    }
    key[n] = 0;
    const char *text = _(key);
    return text == key || !strcmp(text, key) ? label : text;   /* no catalogue: keep the table's own "&" */
}
static const char *const dt_months[] = {N_("January"), N_("February"), N_("March"), N_("April"), N_("May"), N_("June"), N_("July"),
                                        N_("August"), N_("September"), N_("October"), N_("November"), N_("December")};
static const char *const dt_weekdays[] = {N_("Sunday"), N_("Monday"), N_("Tuesday"), N_("Wednesday"), N_("Thursday"), N_("Friday"), N_("Saturday")};
static int dt_dirty(const struct cp_app *a)
{
    return a->settings_reload_error || a->dt_date_dirty || a->dt_time_dirty || a->dt_zone_dirty || a->internet_dirty ||
        a->cfg.clock_24h!=a->dt_clock_24h_saved || a->cfg.clock_seconds!=a->dt_clock_seconds_saved;
}
static void dt_sync(struct cp_app *a)
{
    if(a->page!=CP_DATETIME) return;
    struct du_widget *w=du_get(a->ui,C_DT_APPLY);
    if(w) { int disabled=a->dt_saving || !dt_dirty(a);
        if(w->disabled!=disabled) { w->disabled=disabled; du_invalidate_widget(a->ui,w->id); } }
}

static int64_t dt_days(int64_t y, int m, int d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
static void dt_civil(int64_t days, int *y, int *m, int *d)
{
    int64_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1); *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}
static int dt_month_days(int y, int m)
{
    static const int n[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return n[m - 1] + (m == 2 && !(y % 4) && (y % 100 || !(y % 400)));
}
static int64_t dt_floor_day(int64_t s) { return (s >= 0 ? s : s - 86399) / 86400; }

/* The kernel record, or the host clock as UTC when the service is absent. */
static void dt_refresh(struct cp_app *a)
{
    struct ciuki_time_zone q;
    memset(&q, 0, sizeof(q));
    a->time_ok = a->host.time_zone && !a->host.time_zone(a->host.ctx, &q, CIUKI_TIME_GET);
    if (!a->time_ok) {
        uint64_t now = a->host.now ? a->host.now(a->host.ctx) : 0;
        memset(&q, 0, sizeof(q));
        q.utc_seconds = q.local_seconds = (int64_t)now;
        strcpy(q.rule, "UTC0"); strcpy(q.standard_name, "UTC");
    }
    q.zone[sizeof(q.zone) - 1] = q.rule[sizeof(q.rule) - 1] = 0;
    q.standard_name[sizeof(q.standard_name) - 1] = q.daylight_name[sizeof(q.daylight_name) - 1] = 0;
    a->time = q;
}
static int dt_zone_of(const struct ciuki_time_zone *q)
{
    int i = ciuki_tz_find(q->zone);
    if (i < 0) for (unsigned k = 0; k < CIUKI_TZ_ZONE_COUNT; k++)
        if (!strcmp(ciuki_tz_zones[k].tz, q->rule)) { i = (int)k; break; }
    if (i < 0) i = ciuki_tz_find_minutes(q->standard_minutes);
    return i < 0 ? ciuki_tz_find(CIUKI_TZ_UTC) : i;
}
static void dt_selection(struct cp_app *a, int force)
{
    int y, m, d;
    dt_civil(dt_floor_day(a->time.local_seconds), &y, &m, &d);
    if (force || !a->dt_date_dirty) { a->dt_year = y; a->dt_month = m; a->dt_day = d; }
    if (force || !a->dt_zone_dirty) {
        a->dt_zone = dt_zone_of(&a->time);
        a->dt_auto = !a->time_ok || !!(a->time.flags & CIUKI_TIME_AUTO_DST);
    }
    if (force) a->dt_time_dirty = 0;
}
static int dt_has_dst(int zone) { return zone >= 0 && ciuki_tz_zones[zone].daylight[0]; }

/* "Mm.w.d[/time]" as words; 0 when the rule uses another date form. */
static int dt_change(const char *s, char *out, size_t n)
{
    unsigned m = 0, w = 0, d = 0, h = 2, mi = 0;
    if (*s++ != 'M') return 0;
    while (*s >= '0' && *s <= '9') m = m * 10 + (unsigned)(*s++ - '0');
    if (*s++ != '.' || *s < '1' || *s > '5') return 0;
    w = (unsigned)(*s++ - '0');
    if (*s++ != '.' || *s < '0' || *s > '6') return 0;
    d = (unsigned)(*s++ - '0');
    if (*s == '/') {
        s++; h = 0;
        if (*s == '-') return 0;
        while (*s >= '0' && *s <= '9') h = h * 10 + (unsigned)(*s++ - '0');
        if (*s == ':') { s++; while (*s >= '0' && *s <= '9') mi = mi * 10 + (unsigned)(*s++ - '0'); }
    }
    if (!m || m > 12) return 0;
    /* fx-l10n: Italian ordinals agree with the weekday (domenica is feminine). */
    static const char *const nth[] = {"", NC_("ordinal", "First"), NC_("ordinal", "Second"), NC_("ordinal", "Third"), NC_("ordinal", "Fourth"), NC_("ordinal", "Last")};
    static const char *const nth_f[] = {"", NC_("ordinal feminine", "First"), NC_("ordinal feminine", "Second"), NC_("ordinal feminine", "Third"), NC_("ordinal feminine", "Fourth"), NC_("ordinal feminine", "Last")};
    const char *ordinal = !w ? "" : d == 0 ? C_("ordinal feminine", nth_f[w]) : C_("ordinal", nth[w]);
    snprintf(out, n, _("%s %s of %s %02u:%02u"), ordinal, _(dt_weekdays[d]), _(dt_months[m - 1]), h % 24, mi % 60);
    return 1;
}
static void dt_texts(struct cp_app *a)
{
    const struct ciuki_tz_zone *z = a->dt_zone >= 0 ? &ciuki_tz_zones[a->dt_zone] : NULL;
    const char *rule = z ? z->tz : a->time.rule;
    const char *comma = strchr(rule, ',');
    char start[96], end[96];
    if (!z || !z->daylight[0]) snprintf(a->dt_dst_line, sizeof(a->dt_dst_line), _("This time zone does not observe daylight saving time."));
    else if (comma && dt_change(comma + 1, start, sizeof(start)) && strchr(comma + 1, ',') &&
             dt_change(strchr(comma + 1, ',') + 1, end, sizeof(end)))
        snprintf(a->dt_dst_line, sizeof(a->dt_dst_line), _("Daylight time: %s to %s"), start, end);
    else snprintf(a->dt_dst_line, sizeof(a->dt_dst_line), _("Daylight saving time applies (rule %s)."), rule);
    /* Windows 98 names the zone in force: "Current time zone: W. Europe
     * Daylight Time" (GetTimeZoneInformation names). */
    int daylight = !!(a->time.flags & CIUKI_TIME_DAYLIGHT);
    int current = dt_zone_of(&a->time);
    const struct ciuki_tz_zone *c = current >= 0 ? &ciuki_tz_zones[current] : NULL;
    const char *name = !c ? (daylight ? a->time.daylight_name : a->time.standard_name) :
                       daylight && c->daylight[0] ? c->daylight : c->standard;
    snprintf(a->dt_zone_line, sizeof(a->dt_zone_line), _("Current time zone: %s"), _(name));
}
static void dt_time_text(const struct cp_app *a, char *out, size_t n)
{
    int64_t s = a->time.local_seconds - dt_floor_day(a->time.local_seconds) * 86400;
    snprintf(out, n, "%02d:%02d:%02d", (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60));
}

static const char *const internet_servers[] = {"pool.ntp.org", "time.windows.com", "time.nist.gov"};
static void internet_refresh(struct cp_app *a)
{
    struct ciuki_sntp q = {0};
    a->internet_ok = a->host.internet_time && !a->host.internet_time(a->host.ctx, &q, CIUKI_SNTP_GET);
    if (!a->internet_ok) {
        snprintf(a->internet_result, sizeof(a->internet_result), "%s", _("Internet Time is unavailable."));
        return;
    }
    a->internet_time = q;
    if (!a->internet_dirty) {
        snprintf(a->internet_server, sizeof(a->internet_server), "%s", q.server);
        a->internet_enabled = !!(q.flags & CIUKI_SNTP_ENABLED);
    }
    const char *result = q.result == CIUKI_SNTP_SLEW ? _("Clock correction accepted (slew).") :
        q.result == CIUKI_SNTP_STEP ? _("The clock was synchronized.") :
        q.result == CIUKI_SNTP_KOD ? _("The server refused synchronization (KoD).") :
        q.result == CIUKI_SNTP_TIMEOUT ? _("The time server did not respond.") :
        q.result == CIUKI_SNTP_INVALID ? _("The time server sent an invalid reply.") :
        q.result == CIUKI_SNTP_DNS ? _("The time server could not be resolved.") :
        q.result == CIUKI_SNTP_IO ? _("The clock or settings could not be saved.") : _("No synchronization yet.");
    if (q.flags & CIUKI_SNTP_PENDING) result = _("Synchronization or settings update in progress...");
    else if (!(q.flags & CIUKI_SNTP_NETWORK)) result = _("Waiting for a network connection.");
    snprintf(a->internet_result, sizeof(a->internet_result), "%s", result);
    text(a, C_DT_SNTP_RESULT, a->internet_result);
    char last[96];
    if (q.last_utc) {
        int y, m, d; dt_civil(dt_floor_day(q.last_utc), &y, &m, &d);
        int64_t sec = q.last_utc % 86400;
        snprintf(last, sizeof(last), _("Last synchronization (UTC): %04d-%02d-%02d %02d:%02d:%02d"),
                 y,m,d,(int)(sec/3600),(int)(sec/60%60),(int)(sec%60));
    } else snprintf(last, sizeof(last), "%s", _("Last synchronization: never"));
    text(a, 1626, last);
    struct du_widget *w = du_get(a->ui, C_DT_SNTP_UPDATE);
    if (w) w->disabled = !(q.flags & CIUKI_SNTP_AUTHORITY) || !(q.flags & CIUKI_SNTP_NETWORK) ||
        !(q.flags & CIUKI_SNTP_ENABLED) || (q.flags & CIUKI_SNTP_PENDING) || a->internet_dirty;
}
static void internet_apply(struct cp_app *a)
{
    struct ciuki_sntp q = {0};
    struct du_widget *w = du_get(a->ui, C_DT_SNTP_SERVER);
    if (w) snprintf(a->internet_server,sizeof(a->internet_server),"%s",w->text);
    snprintf(q.server,sizeof(q.server),"%s",a->internet_server);
    q.flags = a->internet_enabled ? CIUKI_SNTP_ENABLED : 0;
    int e = a->host.internet_time ? a->host.internet_time(a->host.ctx,&q,CIUKI_SNTP_SET) : -ENOSYS;
    if (e) text(a,C_STATUS,_("Internet Time settings could not be applied."));
    else { a->internet_dirty = 0; internet_refresh(a); text(a,C_STATUS,_("Internet Time settings queued.")); }
}

/* The clock and date lines; called every second by cp_tick. */
static void dt_tick(struct cp_app *a)
{
    dt_refresh(a);
    if (a->dt_tab == 2) internet_refresh(a);
    dt_selection(a, 0);
    int64_t t = a->time.local_seconds, day = dt_floor_day(t), s = t - day * 86400;
    unsigned h = (unsigned)(s / 3600), m = (unsigned)(s / 60 % 60), sec = (unsigned)(s % 60);
    char previous[sizeof(a->clock_line)]; memcpy(previous, a->clock_line, sizeof(previous));
    if (a->cfg.clock_24h) snprintf(a->clock_line, sizeof(a->clock_line), a->cfg.clock_seconds ? "%02u:%02u:%02u" : "%02u:%02u", h, m, sec);
    else if (a->cfg.clock_seconds) snprintf(a->clock_line, sizeof(a->clock_line), "%u:%02u:%02u %s", h % 12 ? h % 12 : 12, m, sec, h < 12 ? "AM" : "PM");
    else snprintf(a->clock_line, sizeof(a->clock_line), "%u:%02u %s", h % 12 ? h % 12 : 12, m, h < 12 ? "AM" : "PM");
    int y, mo, d; dt_civil(day, &y, &mo, &d);
    int64_t w = (day + 4) % 7;
    snprintf(a->date_line, sizeof(a->date_line), "%s, %d %s %d", _(dt_weekdays[w < 0 ? w + 7 : w]), d, _(dt_months[mo - 1]), y);
    text(a, C_DATE, a->date_line);
    dt_texts(a);
    text(a, C_TIME_NOTE1, a->dt_tab == 2 ? "" : a->dt_tab ? a->dt_dst_line : a->dt_zone_line);
    struct du_widget *e = du_get(a->ui, C_DT_TIME);
    if (e && !a->dt_time_dirty && a->ui->focus != (int)(e - a->ui->widgets)) {
        dt_time_text(a, a->dt_time_text, sizeof(a->dt_time_text));
        if (strcmp(e->text, a->dt_time_text)) { du_set_text(e, a->dt_time_text); du_invalidate_widget(a->ui, C_DT_TIME); }
    }
    if (a->page == CP_DATETIME && !a->dt_tab) {
        if (strcmp(previous, a->clock_line)) du_invalidate(a->ui, (struct du_rect){300, 62, 228, 54});
        if (!a->dt_date_dirty) du_invalidate(a->ui, (struct du_rect){24, 56, 248, 184});
    }
}

static void dt_build(struct cp_app *a)
{
    struct du_ui *u = a->ui;
    struct du_widget *w;
    dt_refresh(a); dt_selection(a, 0);
    a->dt_tabs[0].text[0] = _("Date & Time"); a->dt_tabs[1].text[0] = _("Time Zone");
    a->dt_tabs[2].text[0] = _("Internet Time");
    w = du_get(u, C_TABS); w->id = C_DT_TABS; w->items = a->dt_tabs; w->count = 3; w->active = (unsigned)a->dt_tab;
    int can = a->time_ok && (a->time.flags & CIUKI_TIME_AUTHORITY);
    if (!a->dt_tab) {
        add(a, DU_GROUP, C_DT_DATE_GROUP, 20, 40, 260, 250, _("Date"));
        add(a, DU_BUTTON, C_DT_PREV, 32, 60, 26, 22, "<")->disabled=!can;
        add(a, DU_BUTTON, C_DT_NEXT, 242, 60, 26, 22, ">")->disabled=!can;
        /* One hit target under the painted grid: the pointer picks the day. */
        add(a, DU_TOOLBUTTON, C_DT_GRID, DT_GRID_X, DT_GRID_Y, 7 * DT_CELL_W, 6 * DT_CELL_H, "")->disabled=!can;
        add(a, DU_LABEL, C_DATE, 32, 266, 240, 14, a->date_line);
        add(a, DU_GROUP, C_DT_TIME_GROUP, 288, 40, 252, 250, _("Time"));
        add(a, DU_LABEL, C_DT_TIME_L, 300, 132, 80, 16, _("&Time:"));
        if (!a->dt_time_dirty) dt_time_text(a, a->dt_time_text, sizeof(a->dt_time_text));
        w = add(a, DU_EDIT, C_DT_TIME, 380, 128, 100, 22, a->dt_time_text); w->disabled = !can;
        add(a, DU_CHECKBOX, C_H24, 300, 166, 228, 24, _("&24-hour clock"));
        add(a, DU_CHECKBOX, C_SECONDS, 300, 196, 228, 24, _("Show &seconds"));
        add(a, DU_LABEL, C_TIME_NOTE2, 300, 230, 236, 14, (a->time.flags & CIUKI_TIME_RTC_LOCAL) ? _("The battery clock keeps local time.") : _("The battery clock keeps UTC."));
        /* fx-resize: the calendar keeps its size (Windows 98's Date/Time Properties is a fixed sheet); the Time
         * group takes the new width and its controls keep their proportions inside it. */
        du_span(du_get(u, C_DT_DATE_GROUP), 0, 0, 0, 0);
        du_span(du_get(u, C_DT_TIME_GROUP), 0, DU_SPAN_FULL, 0, 0);
    } else if (a->dt_tab == 1) {
        for (unsigned k = 0; k < CIUKI_TZ_ZONE_COUNT; k++)
            a->dt_zone_items[k] = (struct du_item){.text = {dt_zone_label(k)}, .selected = (int)k == a->dt_zone};
        w = add(a, DU_TOOLBUTTON, C_DT_MAP, DT_MAP_X, DT_MAP_Y, CP_MAP_WIDTH, CP_MAP_HEIGHT, "");
        w->disabled = !can;
        snprintf(w->tip, sizeof(w->tip), _("Choose the nearest representative location; use the list for exact zone selection."));
        add(a, DU_LABEL, 1612, 276, 52, 256, 18, _("Time zone map"));
        add(a, DU_LABEL, 1613, 276, 80, 256, 18, _("Click a location or use the list below."));
        add(a, DU_LABEL, 1614, 276, 112, 256, 18, a->dt_zone >= 0 ? cp_map_zones[a->dt_zone].id : "");
        add(a, DU_LABEL, 1615, 276, 138, 256, 18, _("Locations, not time zone boundaries."));
        w = add(a, DU_LISTVIEW, C_DT_ZONES, 20, 172, 520, 76, "");
        w->items = a->dt_zone_items; w->count = CIUKI_TZ_ZONE_COUNT; w->view = DU_DETAILS;
        w->column_count = 1; w->columns[0] = (struct du_column){_("Time zone"), 496, 0};
        w->active = a->dt_zone >= 0 ? (unsigned)a->dt_zone : 0; w->disabled = !can; w->inactive_selection = 1;
        du_list_ensure(w, w->active);
        w = add(a, DU_CHECKBOX, C_DT_AUTO, 20, 254, 520, 24, _("&Automatically adjust clock for daylight saving changes"));
        w->value = a->dt_auto; w->disabled = !can || !dt_has_dst(a->dt_zone);
        add(a, DU_LABEL, C_TIME_NOTE2, 20, 300, 520, 14, (a->time.flags & CIUKI_TIME_RTC_LOCAL) ?
            _("The battery clock keeps local time; CiukiOS moves it at each daylight saving change.") : _("The battery clock keeps UTC."));
    }
    if (a->dt_tab == 2) {
        internet_refresh(a);
        can = a->internet_ok && (a->internet_time.flags & CIUKI_SNTP_AUTHORITY);
        w = add(a,DU_CHECKBOX,C_DT_SNTP_AUTO,20,48,520,24,_("Automatically synchronize with an Internet time server"));
        w->value = a->internet_enabled; w->disabled = !can;
        for (unsigned i=0;i<3;i++) a->internet_servers[i] = (struct du_item){.text={internet_servers[i]}};
        w = add(a,DU_LISTVIEW,C_DT_SNTP_SERVERS,20,84,310,76,"");
        w->items=a->internet_servers; w->count=3; w->view=DU_DETAILS;
        w->column_count=1; w->columns[0]=(struct du_column){_("Server"),286,0}; w->disabled=!can;
        add(a,DU_LABEL,1625,20,176,72,18,_("Server:"));
        w=add(a,DU_EDIT,C_DT_SNTP_SERVER,96,172,310,24,a->internet_server); w->disabled=!can;
        w=add(a,DU_BUTTON,C_DT_SNTP_UPDATE,416,172,124,24,_("Update Now")); w->disabled=!can;
        add(a,DU_LABEL,C_DT_SNTP_RESULT,20,216,520,18,a->internet_result);
        add(a,DU_LABEL,1626,20,244,520,18,"");
        add(a,DU_LABEL,1627,20,272,520,18,_("Automatic synchronization runs weekly when connected."));
        internet_refresh(a);
    }
    dt_texts(a);
    add(a, DU_LABEL, C_TIME_NOTE1, 20, 284, 520, 14, a->dt_tab == 2 ? "" : a->dt_tab ? a->dt_dst_line : a->dt_zone_line);
    if (!a->dt_tab) du_get(u, C_TIME_NOTE1)->box = (struct du_rect){20, 298, 520, 14};
    property_commands(a,C_DT_APPLY);
    du_get(u,C_DT_APPLY)->disabled=!can;
    if (!a->time_ok) text(a, C_STATUS, _("The time zone service is not available: the clock is shown in UTC."));
    else if (!can) text(a, C_STATUS, _("Only the desktop and Control Panel may change the clock."));
}

/* Regional Settings uses Windows' Monday=0; the calendar uses Sunday=0. */
static int dt_week_start(const struct cp_app *a)
{
    int day=a->cfg.regional.value[REG_FIRSTDAY][0]-'0';
    return day>=0 && day<=6 ? (day+1)%7 : 0;
}
static int dt_grid_lead(const struct cp_app *a)
{
    int lead=(int)((dt_days(a->dt_year,a->dt_month,1)+4-dt_week_start(a))%7);
    return lead<0 ? lead+7 : lead;
}
static void dt_paint(struct cp_app *a, struct du_canvas *c)
{
    if (a->dt_tab == 2) return;
    if (a->dt_tab) {
        const uint32_t ocean = DU_SELECT, land = DU_FACE;
        du_fill(c, (struct du_rect){DT_MAP_X, DT_MAP_Y, CP_MAP_WIDTH, CP_MAP_HEIGHT}, ocean);
        for (int y = 0; y < CP_MAP_HEIGHT; y++) for (int x = 0; x < CP_MAP_WIDTH;) {
            unsigned bit = (unsigned)(y * CP_MAP_WIDTH + x);
            if (!(cp_map_land[bit / 8] & (1u << (bit % 8)))) { x++; continue; }
            int start = x;
            do { x++; bit++; } while (x < CP_MAP_WIDTH && (cp_map_land[bit / 8] & (1u << (bit % 8))));
            du_fill(c, (struct du_rect){DT_MAP_X + start, DT_MAP_Y + y, x - start, 1}, land);
        }
        for (unsigned i = 0; i < CIUKI_TZ_ZONE_COUNT; i++) {
            int x = DT_MAP_X + cp_map_zones[i].x, y = DT_MAP_Y + cp_map_zones[i].y;
            du_fill(c, (struct du_rect){x, y, 2, 2}, DU_INK);
        }
        if (a->dt_zone >= 0 && (unsigned)a->dt_zone < CIUKI_TZ_ZONE_COUNT) {
            int x = DT_MAP_X + cp_map_zones[a->dt_zone].x, y = DT_MAP_Y + cp_map_zones[a->dt_zone].y;
            du_outline(c, (struct du_rect){x - 3, y - 3, 8, 8}, DU_WINDOW);
            du_outline(c, (struct du_rect){x - 2, y - 2, 6, 6}, DU_INK);
        }
        du_edge(c, (struct du_rect){DT_MAP_X - 1, DT_MAP_Y - 1, CP_MAP_WIDTH + 2, CP_MAP_HEIGHT + 2}, DU_SUNKEN);
        return;
    }
    char text[48];
    /* fx-resize: the clock well sits in the Time group and the month between its arrows wherever the resized page
     * put them (built: the group at 288, the well 12 px inside, 228 wide; the title centred at 150). */
    const struct du_widget *tg = du_get(a->ui, C_DT_TIME_GROUP), *prev = du_get(a->ui, C_DT_PREV), *next = du_get(a->ui, C_DT_NEXT);
    struct du_rect well = tg ? (struct du_rect){tg->box.x + 12, tg->box.y + 22, tg->box.w - 24, 54} : (struct du_rect){300, 62, 228, 54};
    int title = prev && next ? (prev->box.x + prev->box.w + next->box.x) / 2 : 150;
    du_well(c, well, DU_WINDOW);
    int font = desk_theme->font_large;
    du_text_font(c, font, well.x + (well.w - du_text_width_font(font, a->clock_line)) / 2, well.y + 27 - desk_font_cap(font) / 2, a->clock_line, DU_SELECT);
    snprintf(text, sizeof(text), "%s %d", _(dt_months[a->dt_month - 1]), a->dt_year);
    du_text(c, title - du_text_width(text) / 2, prev ? prev->box.y + 6 : 66, text, DU_INK);
    struct du_rect frame = {DT_GRID_X - 2, DT_GRID_Y - 18, 7 * DT_CELL_W + 4, 6 * DT_CELL_H + 20};
    du_fill(c, frame, DU_WINDOW); du_edge(c, frame, DU_SUNKEN);
    const char *const heads[7] = {C_("weekday initials", "Su"), C_("weekday initials", "Mo"), C_("weekday initials", "Tu"), C_("weekday initials", "We"), C_("weekday initials", "Th"), C_("weekday initials", "Fr"), C_("weekday initials", "Sa")};
    du_fill(c, (struct du_rect){DT_GRID_X, DT_GRID_Y - 16, 7 * DT_CELL_W, 14}, DU_SELECT);
    for (int i = 0; i < 7; i++) {
        const char *head=heads[(i+dt_week_start(a))%7];
        du_text(c, DT_GRID_X + i * DT_CELL_W + (DT_CELL_W - du_text_width(head)) / 2, DT_GRID_Y - 12, head, DU_SELECT_INK);
    }
    int lead=dt_grid_lead(a);
    int days = dt_month_days(a->dt_year, a->dt_month);
    for (int k = 0; k < days; k++) {
        int cell = (int)lead + k;
        struct du_rect r = {DT_GRID_X + cell % 7 * DT_CELL_W, DT_GRID_Y + cell / 7 * DT_CELL_H, DT_CELL_W, DT_CELL_H};
        uint32_t ink = DU_INK;
        if (k + 1 == a->dt_day) { du_fill(c, (struct du_rect){r.x + 1, r.y + 1, r.w - 2, r.h - 2}, DU_SELECT); ink = DU_SELECT_INK; }
        snprintf(text, sizeof(text), "%d", k + 1);
        du_text(c, r.x + (r.w - du_text_width(text)) / 2, r.y + (r.h - DU_GLYPH_H) / 2, text, ink);
    }
}

/* "H:MM", "H:MM:SS", optional AM/PM. */
static int dt_parse_time(const char *s, int *seconds)
{
    int part[3] = {0, 0, 0}, n = 0, digits = 0;
    while (*s == ' ') s++;
    for (; *s && *s != ' ' && *s != 'A' && *s != 'P' && *s != 'a' && *s != 'p'; s++) {
        if (*s == ':') { if (!digits || ++n > 2) return -1; digits = 0; continue; }
        if (*s < '0' || *s > '9' || ++digits > 2) return -1;
        part[n] = part[n] * 10 + (*s - '0');
    }
    if (!digits || n < 1) return -1;
    while (*s == ' ') s++;
    if (*s) {
        int pm = *s == 'P' || *s == 'p';
        if ((s[1] != 'M' && s[1] != 'm') || s[2] || part[0] < 1 || part[0] > 12) return -1;
        part[0] = part[0] % 12 + (pm ? 12 : 0);
    }
    if (part[0] > 23 || part[1] > 59 || part[2] > 59) return -1;
    *seconds = part[0] * 3600 + part[1] * 60 + part[2];
    return 0;
}
static const char *dt_error(int e)
{
    return e == -EPERM ? _("You do not have permission to change the system time.") :
           e == -EINVAL ? _("Choose a date from 1980 to 2079 and type the time as hh:mm:ss.") :
           e == -EBUSY ? _("The clock is being changed by another program; try again.") : _("The clock could not be set.");
}
static void dt_apply(struct cp_app *a)
{
    if(!dt_dirty(a)) return;
    if(a->settings_reload_error && !a->dt_date_dirty && !a->dt_time_dirty && !a->dt_zone_dirty && !a->internet_dirty &&
        a->cfg.clock_24h==a->dt_clock_24h_saved && a->cfg.clock_seconds==a->dt_clock_seconds_saved) {
        cp_settings_reload_result(a,!a->host.apply || a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0));
        text(a,C_STATUS,a->settings_reload_error ? _("Settings saved. Choose Apply to retry updating the desktop.") : _("Settings saved and applied."));
        dt_sync(a); return;
    }
    if(a->internet_dirty) { internet_apply(a); if(a->internet_dirty) return; }
    struct ciuki_time_zone q;
    int e = 0, changed = 0;
    struct du_widget *w = du_get(a->ui, C_DT_TIME);
    if (w) snprintf(a->dt_time_text, sizeof(a->dt_time_text), "%s", w->text);
    int seconds = 0;
    if ((a->dt_time_dirty || a->dt_date_dirty) && dt_parse_time(a->dt_time_text, &seconds)) {
        text(a, C_STATUS, _("Type the time as hh:mm:ss (24-hour) or h:mm AM/PM.")); return;
    }
    if ((a->dt_zone_dirty || a->dt_time_dirty || a->dt_date_dirty) && !a->host.time_zone) { text(a, C_STATUS, dt_error(-ENOSYS)); return; }
    if (a->dt_zone_dirty && a->dt_zone >= 0) {
        memset(&q, 0, sizeof(q));
        snprintf(q.zone, sizeof(q.zone), "%s", ciuki_tz_zones[a->dt_zone].id);
        snprintf(q.rule, sizeof(q.rule), "%s", ciuki_tz_zones[a->dt_zone].tz);
        q.flags = a->dt_auto && dt_has_dst(a->dt_zone) ? CIUKI_TIME_AUTO_DST : 0;
        e = a->host.time_zone(a->host.ctx, &q, CIUKI_TIME_SET_ZONE);
        changed |= !e;
    }
    if (!e && (a->dt_time_dirty || a->dt_date_dirty)) {
        memset(&q, 0, sizeof(q));
        q.local_seconds = dt_days(a->dt_year, a->dt_month, a->dt_day) * 86400 + seconds;
        e = a->host.time_zone(a->host.ctx, &q, CIUKI_TIME_SET_LOCAL);
        changed |= !e;
    }
    if (e) { text(a, C_STATUS, dt_error(e)); return; }
    a->dt_zone_dirty = a->dt_date_dirty = a->dt_time_dirty = 0;
    if(a->cfg.clock_24h!=a->dt_clock_24h_saved || a->cfg.clock_seconds!=a->dt_clock_seconds_saved) {
        static struct ciuki_settings current; static char out[CFG_TEXT_MAX];
        if(load_for_save(a,&current)) return;
        if(a->cfg.clock_24h!=a->dt_clock_24h_saved) current.clock_24h=a->cfg.clock_24h;
        if(a->cfg.clock_seconds!=a->dt_clock_seconds_saved) current.clock_seconds=a->cfg.clock_seconds;
        size_t n=cfg_format(&current,out,sizeof(out));
        if(save_settings(a,out,n)) { text(a,C_STATUS,_("The settings could not be saved.")); return; }
        if(a->host.apply) a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0);
        a->dt_saving=a->host.save_async;
        if(!a->dt_saving) { a->dt_clock_24h_saved=a->cfg.clock_24h; a->dt_clock_seconds_saved=a->cfg.clock_seconds; }
        changed=1;
    }
    snprintf(a->status, sizeof(a->status), "%s", changed ? _("The date, time and time zone were applied.") : _("No changes to apply."));
    dt_refresh(a); dt_selection(a, 1);
    build(a);
    text(a, C_STATUS, a->status);
}

/* 1 when the event belongs to Date/Time Properties. */
static int dt_event(struct cp_app *a, const struct du_event *e)
{
    if (a->page != CP_DATETIME) return 0;
    struct du_ui *u = a->ui;
    switch (e->id) {
    case C_DT_SNTP_AUTO:
        a->internet_enabled = du_get(u,C_DT_SNTP_AUTO)->value != 0; a->internet_dirty=1; internet_refresh(a); return 1;
    case C_DT_SNTP_SERVER:
        if (e->type == DU_EV_CHANGE) { a->internet_dirty=1; internet_refresh(a); } return 1;
    case C_DT_SNTP_SERVERS:
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < 3) {
            snprintf(a->internet_server,sizeof(a->internet_server),"%s",internet_servers[e->index]);
            du_set_text(du_get(u,C_DT_SNTP_SERVER),a->internet_server);
            du_invalidate_widget(u,C_DT_SNTP_SERVER); a->internet_dirty=1; internet_refresh(a);
        }
        return 1;
    case C_DT_SNTP_UPDATE:
        if (e->type == DU_EV_ACTIVATE && a->host.internet_time) {
            struct ciuki_sntp q={0}; int err=a->host.internet_time(a->host.ctx,&q,CIUKI_SNTP_UPDATE);
            if (err) text(a,C_STATUS,_("Synchronization could not start; check the network and try again later."));
            else internet_refresh(a);
        }
        return 1;
    case C_DT_TABS:
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < 3 && e->index != a->dt_tab) {
            struct du_widget *w = du_get(u, C_DT_TIME);
            if (w) snprintf(a->dt_time_text, sizeof(a->dt_time_text), "%s", w->text);
            w = du_get(u, C_DT_SNTP_SERVER);
            if (w) snprintf(a->internet_server, sizeof(a->internet_server), "%s", w->text);
            a->dt_tab = e->index; build(a);
        }
        return 1;
    case C_DT_PREV: case C_DT_NEXT:
        if (e->type == DU_EV_ACTIVATE) {
            int m = a->dt_month + (e->id == C_DT_NEXT ? 1 : -1), y = a->dt_year;
            if (m < 1) { m = 12; y--; } else if (m > 12) { m = 1; y++; }
            if (y < 1980 || y > 2079) return 1;
            a->dt_year = y; a->dt_month = m;
            if (a->dt_day > dt_month_days(y, m)) a->dt_day = dt_month_days(y, m);
            a->dt_date_dirty = 1;
            du_invalidate(u, (struct du_rect){24, 56, 248, 184});
        }
        return 1;
    case C_DT_GRID:
        if (e->type == DU_EV_ACTIVATE) {
            int col = (u->mouse_x - DT_GRID_X) / DT_CELL_W, row = (u->mouse_y - DT_GRID_Y) / DT_CELL_H;
            int lead=dt_grid_lead(a);
            int day = row * 7 + col - (int)lead + 1;
            if (u->mouse_x >= DT_GRID_X && u->mouse_y >= DT_GRID_Y && col < 7 && row < 6 && day >= 1 && day <= dt_month_days(a->dt_year, a->dt_month)) {
                a->dt_day = day; a->dt_date_dirty = 1;
                du_invalidate(u, (struct du_rect){24, 56, 248, 184});
            }
        }
        return 1;
    case C_DT_TIME:
        if (e->type == DU_EV_CHANGE) a->dt_time_dirty = 1;
        return 1;
    case C_DT_MAP:
        if (e->type == DU_EV_ACTIVATE && (a->time.flags & CIUKI_TIME_AUTHORITY)) {
            int x = u->mouse_x - DT_MAP_X, y = u->mouse_y - DT_MAP_Y;
            if (x < 0 || x >= CP_MAP_WIDTH || y < 0 || y >= CP_MAP_HEIGHT) return 1;
            unsigned best = a->dt_zone >= 0 ? (unsigned)a->dt_zone : 0;
            int distance = CP_MAP_WIDTH * CP_MAP_WIDTH + CP_MAP_HEIGHT * CP_MAP_HEIGHT;
            for (unsigned k = 0; k < CIUKI_TZ_ZONE_COUNT; k++) {
                int dx = abs(x - cp_map_zones[k].x), dy = y - cp_map_zones[k].y;
                if (dx > CP_MAP_WIDTH / 2) dx = CP_MAP_WIDTH - dx;
                int d = dx * dx + dy * dy;
                if (d < distance || (d == distance && (int)k == a->dt_zone)) { best = k; distance = d; }
            }
            struct du_event select = {.type = DU_EV_SELECT, .id = C_DT_ZONES, .index = (int)best};
            return dt_event(a, &select);
        }
        return 1;
    case C_DT_ZONES:
        if (e->type == DU_EV_SELECT && e->index >= 0 && (unsigned)e->index < CIUKI_TZ_ZONE_COUNT) {
            int had = dt_has_dst(a->dt_zone);
            a->dt_zone = e->index; a->dt_zone_dirty = 1;
            a->dt_auto = dt_has_dst(a->dt_zone) ? (had ? a->dt_auto : 1) : 0;
            struct du_widget *w = du_get(u, C_DT_AUTO);
            w->disabled = !dt_has_dst(a->dt_zone) || !(a->time.flags & CIUKI_TIME_AUTHORITY); w->value = a->dt_auto;
            du_invalidate_widget(u, C_DT_AUTO);
            dt_texts(a); text(a, C_TIME_NOTE1, a->dt_dst_line);
            struct du_widget *list = du_get(u, C_DT_ZONES);
            list->active = (unsigned)a->dt_zone;
            for (unsigned k = 0; k < CIUKI_TZ_ZONE_COUNT; k++) a->dt_zone_items[k].selected = (int)k == a->dt_zone;
            du_list_ensure(list, list->active); du_invalidate_widget(u, C_DT_ZONES);
            text(a, 1614, cp_map_zones[a->dt_zone].id);
            du_invalidate_widget(u, C_DT_MAP);
            text(a, C_STATUS, _("Choose Apply to use this time zone."));
        }
        return 1;
    case C_DT_AUTO:
        if (e->type == DU_EV_CHANGE || e->type == DU_EV_ACTIVATE) {
            a->dt_auto = du_get(u, C_DT_AUTO)->value != 0; a->dt_zone_dirty = 1;
            text(a, C_STATUS, _("Choose Apply to use this time zone."));
        }
        return 1;
    case C_DT_APPLY:
        if (e->type == DU_EV_ACTIVATE) dt_apply(a);
        return 1;
    default: return 0;
    }
}
