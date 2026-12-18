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
/* fx-gtad3d round 2 (review r1 finding 7): a channel's flags are masked to
 * 7, so FIXME, ERR and WARN (Wine 10.0 include/wine/debug.h
 * __WINE_DBCL_FIXME 0, __WINE_DBCL_ERR 1, __WINE_DBCL_WARN 2) are formatted
 * on every channel and TRACE (3) never is. A channel's initial flags are
 * 0xff (debug.h WINE_DECLARE_DEBUG_CHANNEL), the lazy-init bit
 * __WINE_DBCL_INIT (7) included, which this mask clears: upstream Wine
 * resolves that bit to its default_flags, ERR and FIXME only with WINEDEBUG
 * unset (dlls/ntdll/unix/debug.c default_flags and
 * __wine_dbg_get_channel_flags), so CiukiOS formats WARN where upstream does
 * not. Formatting is not recording: __wine_dbg_header records ERR and FIXME
 * by function only (wine_diag) and the text of the listed WineD3D sites'
 * ERR and WARN (wine_text_mark); every other line goes nowhere. */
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
 * WINE_DEFAULT_DEBUG_CHANNEL, __func__). This record covers ERR and FIXME
 * (WARN is formatted here, see __wine_dbg_get_channel_flags, but recorded
 * only as the WineD3D text below; TRACE is off). Each distinct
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
/* fx-gtad3d (directive item 4): the text of WineD3D's adapter-creation
 * WARN and ERR messages. The T23 trial (boot 187) lost GTA III's Direct3D
 * HAL with only "class=err channel=winediag function=wined3d_adapter_gl_init"
 * recorded; the cause, WARN("No suitable pixel formats found.") in the same
 * function, was invisible. Only messages of the d3d and winediag channels
 * from the functions that create WineD3D's adapter (Wine 9.0 dlls/wined3d:
 * directx.c wined3d_create, wined3d_init, wined3d_driver_info_init,
 * wined3d_adapter_create_output; adapter_gl.c and utils.c below) are kept:
 * they describe the GL provider (versions, formats, limits, failures), never
 * a program's files, registry or command line. Every other message keeps
 * only its class, channel and function (wine_diag above). Wine prints one
 * message as __wine_dbg_header then __wine_dbg_output on the same thread
 * (include/wine/debug.h wine_dbg_vlog), so the header marks the thread and
 * the output takes its text: printable token characters only, every other
 * run of characters one '_', at most WINE_TEXT_BYTES; one record per distinct
 * line (a number counts as one word, so an adapter's address or a result
 * code does not make a new line), at most WINE_TEXT_SLOTS per process; the
 * kernel bounds them again (src/kernel/proc/win32/diagnostics.c
 * "wine-text"). */
#define WINE_TEXT_SLOTS 32u
#define WINE_TEXT_BYTES 150u
static const char *const wine_text_sites[] = {
    "wined3d_create", "wined3d_init", "wined3d_driver_info_init", "wined3d_adapter_create_output",
    "wined3d_caps_gl_ctx_create", "wined3d_caps_gl_ctx_create_attribs", "wined3d_caps_gl_ctx_destroy",
    "wined3d_parse_gl_version", "wined3d_adapter_gl_init", "wined3d_adapter_init_gl_caps",
    "wined3d_adapter_init_limits", "wined3d_adapter_init_format_info", "wined3d_adapter_find_fill_offset",
    "wined3d_adapter_find_polyoffset_scale",
};
static struct w32_teb *volatile wine_text_owner;
static const char *wine_text_function;
static char wine_text_channel[16];
static int wine_text_class;
static uint32_t wine_text_seen[WINE_TEXT_SLOTS];
static volatile LONG wine_text_used;
static int wine_text_equal(const char *a, const char *b) {
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}
static int wine_text_site(const struct debug_channel *channel, const char *function) {
    char name[16];
    unsigned n = 0;
    for (; n < sizeof(channel->name) && channel->name[n]; n++)
        name[n] = channel->name[n];
    name[n] = 0;
    if (!function || (!wine_text_equal(name, "d3d") && !wine_text_equal(name, "winediag")))
        return 0;
    for (unsigned i = 0; i < sizeof(wine_text_sites) / sizeof(*wine_text_sites); i++)
        if (wine_text_equal(function, wine_text_sites[i]))
            return 1;
    return 0;
}
static void wine_text_mark(int cls, const struct debug_channel *channel, const char *function) {
    /* fx-gtad3d round 2 (review r1 finding 7): the slot count first, so a
     * process whose slots are spent pays one load per ERR or WARN, not the
     * name comparisons. */
    if ((cls != 1 && cls != 2) || __atomic_load_n(&wine_text_used, __ATOMIC_ACQUIRE) >= (LONG)WINE_TEXT_SLOTS ||
        !wine_text_site(channel, function))
        return;
    struct w32_teb *none = 0, *teb = NtCurrentTeb();
    /* One pending message at a time; another thread's is never taken over. */
    if (!teb || !__atomic_compare_exchange_n(&wine_text_owner, &none, teb, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    unsigned n = 0;
    for (; n < sizeof(channel->name) && n + 1 < sizeof(wine_text_channel) && channel->name[n]; n++)
        wine_text_channel[n] = channel->name[n];
    wine_text_channel[n] = 0;
    wine_text_function = function;
    wine_text_class = cls;
}
static int wine_text_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
/* A number word: decimal or hexadecimal digits with at least one decimal
 * digit ("1018", "8876086a"), or 0x and hexadecimal digits. */
static int wine_text_number(const char *w, const char *end) {
    const char *h = end - w > 2 && w[0] == '0' && (w[1] == 'x' || w[1] == 'X') ? w + 2 : w;
    int digit = h != w;
    for (const char *c = h; c < end; c++) {
        if (!wine_text_hex(*c))
            return 0;
        if (*c >= '0' && *c <= '9')
            digit = 1;
    }
    return digit;
}
/* The line's identity: its class, channel, function and words, a number
 * (decimal, hexadecimal or 0x...) counting as one '#'. */
static uint32_t wine_text_hash(const char *s) {
    uint32_t hash = 2166136261u;
    for (const char *c = wine_text_channel; *c; c++)
        hash = (hash ^ (uint8_t)*c) * 16777619u;
    hash = (hash ^ (uint8_t)' ') * 16777619u;
    while (*s) {
        const char *w = s;
        while ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9'))
            s++;
        if (s == w) {
            hash = (hash ^ (uint8_t)*s++) * 16777619u;
            continue;
        }
        if (wine_text_number(w, s)) {
            hash = (hash ^ (uint8_t)'#') * 16777619u;
            continue;
        }
        for (const char *c = w; c < s; c++)
            hash = (hash ^ (uint8_t)*c) * 16777619u;
    }
    return hash;
}
static void wine_text_record(const char *text) {
    char reason[WINE_TEXT_BYTES + 1];
    unsigned at = 0, start;
    for (const char *s = wine_text_class == 1 ? "err:" : "warn:"; *s;)
        reason[at++] = *s++;
    for (const char *s = wine_text_function; *s && at + 2 < 64u; s++)
        reason[at++] = wine_diag_token(*s) ? *s : '_';
    reason[at++] = ':';
    start = at;
    for (const char *s = text; s && *s && at < WINE_TEXT_BYTES; s++) {
        char c = wine_diag_token(*s) ? *s : '_';
        if (c == '_' && (at == start || reason[at - 1] == '_'))
            continue;
        reason[at++] = c;
    }
    while (at > start && reason[at - 1] == '_')
        at--;
    if (at == start)
        return;
    reason[at] = 0;
    uint32_t hash = wine_text_hash(reason);
    LONG used = __atomic_load_n(&wine_text_used, __ATOMIC_ACQUIRE);
    for (LONG i = 0; i < used && i < (LONG)WINE_TEXT_SLOTS; i++)
        if (wine_text_seen[i] == hash)
            return;
    LONG slot = __atomic_fetch_add(&wine_text_used, 1, __ATOMIC_ACQ_REL);
    if (slot >= (LONG)WINE_TEXT_SLOTS)
        return;
    wine_text_seen[slot] = hash;
    w32_diag("wine-text", wine_text_channel, reason);
}
int __wine_dbg_header(int cls, struct debug_channel *channel, const char *function) {
    if (cls < 0 || cls > 3 || !(__wine_dbg_get_channel_flags(channel) & (1u << cls)))
        return -1;
    if (cls <= 1 && function && *function)
        wine_diag(cls, channel, function);
    wine_text_mark(cls, channel, function);
    return 0;
}
int __wine_dbg_output(const char *text) {
    struct w32_teb *teb = NtCurrentTeb();
    if (teb && __atomic_load_n(&wine_text_owner, __ATOMIC_ACQUIRE) == teb) {
        wine_text_record(text);
        __atomic_store_n(&wine_text_owner, (struct w32_teb *)0, __ATOMIC_RELEASE);
    }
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
     * text (which may include file/registry contents) into W21 records;
     * fx-gtad3d: only WineD3D's adapter-creation lines above, sanitized. */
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
