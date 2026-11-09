/* Control Panel > Telephony and Control Panel > Modems: the Win32 helper
 * the native Control Panel starts, as telephon.cpl and modem.cpl call
 * tapi32's configuration UI in Windows 98. "telephon modems" opens Modems
 * Properties; anything else opens Dialing Properties with the Telephony
 * Drivers tab.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/tapi.h>
extern char *W32API GetCommandLineA(void);
extern void W32API ExitProcess(uint32_t);

static int word(const char *s, const char *w)
{
    while (*w) { char a = *s, b = *w; if (a >= 'A' && a <= 'Z') a = (char)(a + 32); if (a != b) return 0; s++; w++; }
    return !*s || *s == ' ';
}
void W32API entry(void)
{
    const char *c = GetCommandLineA();
    if (*c == '"') { c++; while (*c && *c != '"') c++; if (*c) c++; } else while (*c && *c != ' ') c++; /* l10n-ignore: parser */
    while (*c == ' ' || *c == '/' || *c == '-') c++;
    LONG e = internalConfig(0, word(c, "modems") ? "modems" : "telephony", 0, TAPI_CURRENT_VERSION);
    ExitProcess(e && e != (LONG)LINEERR_INUSE ? 1u : 0u);
}
