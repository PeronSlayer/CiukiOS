/* fx-timezone: private locale defaults shared by Setup and boot migration.
 * English has no unique geographic zone: retain CiukiOS's UTC default.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_TZDEFAULT_H
#define CIUKI_TZDEFAULT_H
#include <ciuki/tzdata.h>

static inline const char *tz_default_zone(const char *language, const char *keyboard)
{
    int italian = language && language[0] == 'i' && language[1] == 't' &&
        (!language[2] || language[2] == '_' || language[2] == '-' || language[2] == '.');
    return italian || (keyboard && ciuki_tz_same(keyboard, "it")) ? CIUKI_TZ_DEFAULT_ITALY : CIUKI_TZ_UTC;
}

/* Last complete key=value line, with the same whitespace/comment convention
 * as desktop.cfg. A final line need not have LF; overlong values are ignored. */
static inline int tz_default_value(const char *text, size_t n, const char *key, char out[32])
{
    int found = 0;
    for (size_t i = 0; i < n;) {
        size_t start = i;
        while (i < n && text[i] != '\n') i++;
        size_t end = i; if (i < n) i++;
        while (start < end && (text[start] == ' ' || text[start] == '\t')) start++;
        while (end > start && (text[end-1] == '\r' || text[end-1] == ' ' || text[end-1] == '\t')) end--;
        size_t k = 0;
        while (key[k] && start + k < end && text[start+k] == key[k]) k++;
        if (key[k]) continue;
        size_t eq = start + k;
        while (eq < end && (text[eq] == ' ' || text[eq] == '\t')) eq++;
        if (eq >= end || text[eq] != '=') continue;
        size_t value = eq + 1;
        while (value < end && (text[value] == ' ' || text[value] == '\t')) value++;
        size_t length = end - value;
        if (!length || length >= 32) continue;
        for (size_t j = 0; j < length; j++) out[j] = text[value+j];
        out[length] = 0; found = 1;
    }
    return found;
}

static inline const char *tz_default_settings(const char *text, size_t n)
{
    char value[32];
    /* Regional settings are the country choice; display language and the
     * keyboard are fallbacks for older installations without that line. */
    if (tz_default_value(text, n, "regional_locale", value)) return tz_default_zone(value, 0);
    if (tz_default_value(text, n, "ui_language", value)) return tz_default_zone(value, 0);
    if (tz_default_value(text, n, "keyboard", value)) return tz_default_zone(0, value);
    return CIUKI_TZ_UTC;
}
#endif
