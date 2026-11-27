/* Internet Time settings codec; no filesystem or network calls.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/sntp.h>
#include <stddef.h>
#include <string.h>
bool sntp_server_valid(const char s[128])
{
    unsigned label = 0;
    for (unsigned i = 0; i < 128; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!c) return i && label && s[i-1] != '-';
        if (c == '.') { if (!label || s[i-1] == '-') return false; label = 0; }
        else {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || (c == '-' && label))) return false;
            if (++label > 63) return false;
        }
    }
    return false;
}

bool sntp_config_parse(const char *text, size_t n, char server[128], bool *on)
{
    if (n <= 28 || n > 155 || memcmp(text,"version=1\nenabled=",18) ||
        (text[18] != '0' && text[18] != '1') || memcmp(text+19,"\nserver=",8) || text[n-1] != '\n') return false;
    size_t len = n - 28;
    char name[128] = {0}; memcpy(name,text+27,len);
    if (!sntp_server_valid(name)) return false;
    memcpy(server,name,128); *on = text[18] == '1'; return true;
}
