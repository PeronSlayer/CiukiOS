/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. Original implementation of the Wine
 * 10.0 include/wine/debug.h boundary (cdecl except __wine_dbg_write).
 * No upstream implementation is copied. Debug buffers live in each TEB. */
#include <w32/ntdll.h>
#include <w32/services.h>
struct debug_channel {
    unsigned char flags;
    char name[15];
};
unsigned char __wine_dbg_get_channel_flags(struct debug_channel *channel) {
    if (!channel)
        return 0;
    channel->flags &= 7;
    return channel->flags;
}
/* fx-oopcom: which reused Wine function reported an error. The text of a
 * message is never recorded (it may carry file names, registry data or
 * command lines); the record names only the class, the channel and the
 * function, which are compile-time constants of the Wine DLL (debug.h:
 * WINE_DEFAULT_DEBUG_CHANNEL, __func__). Wine prints ERR and FIXME by
 * default (WINEDEBUG unset); WARN and TRACE stay silent. Each distinct
 * (channel, function) is sent once per process, at most 64; the kernel
 * bounds the records again (src/kernel/proc/win32/diagnostics.c "wine").
 * Before, the InstallShield 6 engine launch failed after combase's
 * ERR("Failed to start ...") with nothing in the trial log (boot 153). */
#define WINE_DIAG_SLOTS 64u
static const void *volatile wine_diag_seen[WINE_DIAG_SLOTS][2];
static volatile LONG wine_diag_used;
static int wine_diag_token(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
           c == '-';
}
static void wine_diag(int cls, const struct debug_channel *channel, const char *function) {
    LONG used = __atomic_load_n(&wine_diag_used, __ATOMIC_ACQUIRE);
    if (used >= (LONG)WINE_DIAG_SLOTS)
        return;
    for (LONG i = 0; i < used; i++)
        if (wine_diag_seen[i][0] == channel && wine_diag_seen[i][1] == function)
            return;
    LONG slot = __atomic_fetch_add(&wine_diag_used, 1, __ATOMIC_ACQ_REL);
    if (slot >= (LONG)WINE_DIAG_SLOTS)
        return;
    wine_diag_seen[slot][0] = channel;
    wine_diag_seen[slot][1] = function;
    /* "err:start_rpcss" / "fixme:CoGetCallContext", channel "ole": tokens only. */
    char name[16], detail[72];
    unsigned n = 0, at = 0;
    for (; n < sizeof(channel->name) && n + 1 < sizeof(name) && channel->name[n]; n++)
        name[n] = wine_diag_token(channel->name[n]) ? channel->name[n] : '_';
    name[n] = 0;
    for (const char *s = cls ? "err:" : "fixme:"; *s;)
        detail[at++] = *s++;
    for (const char *s = function; *s && at + 1 < sizeof(detail); s++)
        detail[at++] = wine_diag_token(*s) ? *s : '_';
    detail[at] = 0;
    if (n)
        w32_diag("wine", name, detail);
}
int __wine_dbg_header(int cls, struct debug_channel *channel, const char *function) {
    if (cls < 0 || cls > 3 || !(__wine_dbg_get_channel_flags(channel) & (1u << cls)))
        return -1;
    if (cls <= 1 && function && *function)
        wine_diag(cls, channel, function);
    return 0;
}
int __wine_dbg_output(const char *text) {
    /* A private, numeric-only stream summary from the patched Animate
     * control. Ordinary upstream debug text remains disabled. */
    unsigned prefix=0;
    while (text && prefix<12 && text[prefix]=="ciuki-frame:"[prefix]) prefix++;
    if (prefix==12) {
        unsigned n=12;
        while (text[n] && n<112 && ((text[n]>='0' && text[n]<='9') || text[n]==':')) n++;
        if (n>12 && !text[n]) w32_diag("frames","comctl32.dll",text+12);
    }
    /* Debug output is disabled by default. Never route arbitrary upstream
     * text (which may include file/registry contents) into W21 records. */
    return (int)w32_strlen(text);
}
int W32API __wine_dbg_write(const char *text, unsigned length) {
    (void)text;
    return (int)length;
}
const char *__wine_dbg_strdup(const char *text) {
    struct w32_teb *teb = NtCurrentTeb();
    char *dst = teb->CoreDebug[teb->CoreDebugIndex++ % 4];
    unsigned n = 0;
    while (text && text[n] && n < 255) {
        dst[n] = text[n];
        n++;
    }
    dst[n] = 0;
    return dst;
}
