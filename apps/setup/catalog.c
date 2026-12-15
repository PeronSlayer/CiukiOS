/* SPDX-License-Identifier: MIT
 * Setup's fixed tables: the component rows of screen 6 (labels from the
 * approved mockup), keyboard layouts (the Control Panel's ids,
 * apps/desktop/settings.h), time zones, "Did you know?" tips, the texts of
 * the error classes of plan §7, and the size arithmetic of screen 6. */
#include "setup.h"
#include "l10n.h"
#include <string.h>
#include <ciuki/tzrule.h>
#include <stdio.h>

const struct st_component st_components[SETUP_COMP_COUNT] = {
    {SETUP_COMP_SYSTEM, "system", N_("CiukiOS system, desktop, Control Panel, Files, Music, Paint, Notepad"), 0},
    {SETUP_COMP_DOS, "dos", N_("DOS personality (CiukiDOS, DOS Box, DPMI, Sound Blaster, IPX LAN)"), 0},
    {SETUP_COMP_WINDOWS, "windows", N_("Windows 9x game personality (Win32, DirectX 7 class, OpenGL)"), 0},
    {SETUP_COMP_NETSURF, "netsurf", N_("NetSurf web browser with HTTPS"), 0},
    {SETUP_COMP_GAMES, "games", N_("Shareware games: DOOM, Quake, Wolfenstein 3D"), SETUP_COMP_DOS},
    {SETUP_COMP_DEVTOOLS, "devtools", N_("Developer tools: CiukIDE, TCC, Lua, SDK samples"), 0},
    {SETUP_COMP_SOUNDFONT, "soundfont", N_("General MIDI soundfont for Windows game music"), 0},
    {SETUP_COMP_SOURCES, "sources", N_("Install the source archives"), 0},
};

uint32_t st_components_available(const struct st_app *a)
{
    uint32_t mask=0;
    if(a->sizes_ok)for(unsigned i=0;i<SETUP_COMP_COUNT;i++)
        if(a->sizes[i].known && a->sizes[i].files)mask|=st_components[i].bit;
    return mask;
}
uint32_t st_components_select(const struct st_app *a,uint32_t selected)
{
    selected&=st_components_available(a);
    /* A removed dependency can in turn remove another selected component. */
    uint32_t before;
    do{
        before=selected;
        for(unsigned i=0;i<SETUP_COMP_COUNT;i++)
            if(st_components[i].requires & ~selected)selected&=~st_components[i].bit;
    }while(before!=selected);
    return selected;
}

/* Mockup order; the ids are cfg_keyboard_names (apps/desktop/settings.c). */
const struct st_keyboard st_keyboards[] = {
    {"it", N_("Italian (QWERTY, 142)")},
    {"us", N_("US English (101)")},
};
const unsigned st_keyboard_count = sizeof(st_keyboards) / sizeof(st_keyboards[0]);

/* G1: zones come from ciuki/tzdata.h (IANA rules); the "+hh:mm" form of
 * SETUP.INF TimeZone= stays a fixed offset (zone < 0 below). */
int st_zone_index(int minutes) { return ciuki_tz_find_minutes(minutes); }
int st_zone_find(const char *id) { return id && id[0] ? ciuki_tz_find(id) : -1; }
static int zone_rule(int zone, int minutes, struct tzr *r)
{
    if (zone >= 0 && zone < (int)st_zone_count && tzr_parse(st_zones[zone].tz, r)) return 1;
    char text[TZR_TEXT];
    return tzr_fixed_text(minutes, text, sizeof(text)) && tzr_parse(text, r);
}
int32_t st_zone_offset(int zone, int minutes, int64_t utc)
{
    struct tzr r;
    return zone_rule(zone, minutes, &r) ? tzr_offset(&r, utc, 0) : minutes * 60;
}
int64_t st_zone_local_to_utc(int zone, int minutes, int64_t local)
{
    struct tzr r;
    return zone_rule(zone, minutes, &r) ? tzr_local_to_utc(&r, local, -1, 0) : local - (int64_t)minutes * 60;
}

/* The first tip is the approved mockup text. */
const char *const st_tips[] = {
    N_("CiukiOS runs DOS games in their own virtual machine with a Sound Blaster 16 and an IPX network card, so DOOM and Duke Nukem 3D play on the LAN exactly as they did in 1996. Press F12 in the DOS Box to change the kernel, memory and network settings per game."),
    N_("Everything you choose in Setup can be added or removed later from Control Panel \xe2\x80\xba Programs."),
    N_("If the screen stays black after a restart, press S at the boot menu for safe video."),
    N_("Secure web sites (HTTPS) need a correct clock. Setup writes the time you confirmed to the battery-backed clock of this computer."),
    N_("CiukiOS is dedicated to Ciuki, the dog in the portrait."),
};
const unsigned st_tip_count = sizeof(st_tips) / sizeof(st_tips[0]);

uint64_t st_partition_sectors(uint64_t capacity)
{
    uint64_t limit = (uint64_t)1 << 28;   /* partition.c: start + count <= 2^28 */
    uint64_t end = capacity < limit ? capacity : limit;
    return end > 2048 ? end - 2048 : 0;
}

/* Payload of the selected components, rounded to 4 KiB clusters where the
 * catalogue records it, else bytes plus half a cluster of slack per file. */
uint64_t st_required_estimate(const struct st_app *a, uint32_t components)
{
    uint64_t total = 0;
    for (unsigned i = 0; i < SETUP_COMP_COUNT; i++) {
        const struct st_size *s = &a->sizes[i];
        if (!(components & st_components[i].bit) || !s->known) continue;
        total += s->alloc_bytes || !s->bytes ? s->alloc_bytes : s->bytes + (uint64_t)s->files * 2048u;
    }
    return total;
}

static const char *const error_ids[] = {
    "none", "source_read", "source_mismatch", "media_removed", "dest_write", "dest_flush", "dest_full",
    "dest_changed", "lease", "consistency", "cancelled", "memory", "internal"
};
const char *st_error_id(enum setup_error_class c)
{ return (unsigned)c < sizeof(error_ids) / sizeof(error_ids[0]) ? error_ids[c] : "internal"; }

const char *st_error_title(enum setup_error_class c)
{
    switch (c) {
    case SETUP_ERR_SOURCE_READ: return _("Setup cannot read the CD");
    case SETUP_ERR_MEDIA_REMOVED: return _("Insert the CiukiOS Setup CD");
    case SETUP_ERR_SOURCE_MISMATCH: return _("Wrong or damaged Setup CD");
    case SETUP_ERR_DEST_FULL: return _("The hard disk is full");
    case SETUP_ERR_DEST_CHANGED: return _("The disk has changed");
    case SETUP_ERR_CANCELLED: return _("Setup was canceled");
    case SETUP_ERR_MEMORY: return _("Not enough memory");
    default: return _("Setup cannot write to the hard disk");
    }
}

const char *st_error_text(enum setup_error_class c)
{
    switch (c) {
    case SETUP_ERR_SOURCE_READ: return _("Setup cannot read the CD. Clean the disc and check that the drive is closed, then choose Retry.");
    case SETUP_ERR_MEDIA_REMOVED: return _("Insert the CiukiOS Setup CD into the drive, then choose Retry.");
    case SETUP_ERR_SOURCE_MISMATCH: return _("The CD in the drive is not the Setup CD that started this installation, or a file on it is damaged.");
    case SETUP_ERR_DEST_WRITE: return _("The hard disk did not accept the data written to it.");
    case SETUP_ERR_DEST_FLUSH: return _("The disk did not confirm the write.");
    case SETUP_ERR_DEST_FULL: return _("The hard disk has no space left for the selected components.");
    case SETUP_ERR_DEST_CHANGED: return _("The disk has changed since the preview.");
    case SETUP_ERR_LEASE: return _("Setup could not take exclusive control of the hard disk.");
    case SETUP_ERR_CONSISTENCY: return _("The check of the new system volume found errors.");
    case SETUP_ERR_CANCELLED: return _("Setup was canceled before the installation was complete.");
    case SETUP_ERR_MEMORY: return _("Setup ran out of memory and stopped instead of continuing with less.");
    default: return _("Setup stopped because of an internal error.");
    }
}

/* fx-l10n: the Windows Italian names of the time zones of
 * src/kernel/include/ciuki/tzdata.h (kernel header, not scanned): this list
 * only puts their English labels into the setup catalog; the pages show
 * _(st_zones[i].label). tests/host/setup/setup_test.c keeps it complete. */
const char *const st_zone_names[] = {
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
const unsigned st_zone_names_count = sizeof(st_zone_names) / sizeof(st_zone_names[0]);
/* The UI-language label of zone i. The catalog's msgids spell "&" as "and"
 * (an "&" in a msgid is an accelerator for scripts/l10n.py); English keeps
 * the table's own label. */
const char *st_zone_label(unsigned zone)
{
    static char key[96];
    if (zone >= st_zone_count) return "";
    const char *label = st_zones[zone].label;
    if (ciuki_intl_language() != CIUKI_LANG_IT) return label;
    size_t n = 0;
    for (const char *s = label; *s && n + 4 < sizeof(key); s++) {
        if (s[0] == '&' && s[1] == ' ') { memcpy(key + n, "and", 3); n += 3; }
        else key[n++] = *s;
    }
    key[n] = 0;
    return _(key);
}
