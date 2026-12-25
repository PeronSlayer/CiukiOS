/* SPDX-License-Identifier: MIT
 * fx-gtad3d (directive item 4): ntdll's Wine debug boundary
 * (sdk/win32/ntdll/wine_debug.c) records the text of WineD3D's
 * adapter-creation WARN and ERR messages, sanitized, one record per distinct
 * line, bounded; every other message keeps its class/channel/function record
 * (fx-oopcom) or nothing. Messages are fed as Wine 9's include/wine/debug.h
 * wine_dbg_vlog sends them: __wine_dbg_header, then __wine_dbg_output with the
 * formatted text, on the same thread. */
#include <w32/ntdll.h>
#include <w32/services.h>
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
_Thread_local struct w32_teb *w32_model_teb;
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
static char records[16384];
static unsigned text_count;
void w32_diag(const char *event, const char *module, const char *detail) {
    size_t n = strlen(records);
    assert(n + strlen(event) + strlen(module) + strlen(detail) + 4 < sizeof(records));
    snprintf(records + n, sizeof(records) - n, "%s %s %s;", event, module, detail);

    if (!strcmp(event, "wine-text")) {
        text_count++;
        /* The kernel's grammar (diagnostics.c diag_token): tokens only, and
         * the payload's reason stays within its 160-byte field. */
        assert(strlen(detail) < 160);
        for (const char *c = detail; *c; c++)
            assert((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') ||
                   *c == '.' || *c == '_' || *c == '-' || *c == ':');
    }
}
struct channel { unsigned char flags; char name[15]; };
extern int __wine_dbg_header(int, struct channel *, const char *);
extern int __wine_dbg_output(const char *);
extern unsigned char __wine_dbg_get_channel_flags(struct channel *);
enum { FIXME, ERR, WARN, TRACE };
static void message(int cls, struct channel *channel, const char *function, const char *text) {
    if (__wine_dbg_header(cls, channel, function) != -1)
        __wine_dbg_output(text);
}
static void expect(const char *text) {
    if (strcmp(records, text)) {
        printf("records: %s\nexpected: %s\n", records, text);
        assert(0);
    }
    records[0] = 0;
}
int main(void) {
    static struct w32_teb first, second;
    w32_model_teb = &first;
    struct channel d3d = {0xff, "d3d"}, winediag = {0xff, "winediag"}, ole = {0xff, "ole"};
    /* The T23 trial's lines (boot 187, GTA III), as Wine 9's adapter_gl.c prints them. */
    message(ERR, &winediag, "wined3d_adapter_gl_init", "You are using the backbuffer for offscreen rendering. "
            "This is unsupported, and will be removed in a future version.\n");
    message(WARN, &d3d, "wined3d_adapter_gl_init", "No suitable pixel formats found.\n");
    expect("wine winediag err:wined3d_adapter_gl_init;"
           "wine-text winediag err:wined3d_adapter_gl_init:You_are_using_the_backbuffer_for_offscreen_rendering."
           "_This_is_unsupported_and_will_be_removed_in_a_future_version.;"
           "wine-text d3d warn:wined3d_adapter_gl_init:No_suitable_pixel_formats_found.;");
    /* The second adapter attempt prints them again: nothing new. */
    message(ERR, &winediag, "wined3d_adapter_gl_init", "You are using the backbuffer for offscreen rendering. "
            "This is unsupported, and will be removed in a future version.\n");
    message(WARN, &d3d, "wined3d_adapter_gl_init", "No suitable pixel formats found.\n");
    expect("");
    /* An address or a result code is not a new line. */
    message(ERR, &d3d, "wined3d_caps_gl_ctx_create", "Failed to make caps GL context current.\n");
    message(ERR, &d3d, "wined3d_adapter_gl_init", "Failed to get a GL context for adapter 0x55b5b9056f20.\n");
    message(ERR, &d3d, "wined3d_adapter_gl_init", "Failed to get a GL context for adapter 0x0012ff40.\n");
    message(WARN, &d3d, "wined3d_create", "Failed to initialize wined3d object, hr 0x80004005.\n");
    message(WARN, &d3d, "wined3d_create", "Failed to initialize wined3d object, hr 0x8876086a.\n");
    expect("wine d3d err:wined3d_caps_gl_ctx_create;"
           "wine-text d3d err:wined3d_caps_gl_ctx_create:Failed_to_make_caps_GL_context_current.;"
           "wine d3d err:wined3d_adapter_gl_init;"
           "wine-text d3d err:wined3d_adapter_gl_init:Failed_to_get_a_GL_context_for_adapter_0x55b5b9056f20.;"
           "wine-text d3d warn:wined3d_create:Failed_to_initialize_wined3d_object_hr_0x80004005.;");
    /* Not adapter creation, not WineD3D's channels, not WARN/ERR: no text. */
    message(WARN, &d3d, "adapter_gl_create_swapchain", "Failed to initialise swapchain, hr 0x8876086a.\n");
    message(WARN, &d3d, "wined3d_adapter_get_video_memory_info", "Overflow.\n");
    message(ERR, &ole, "wined3d_adapter_gl_init", "C:\\Games\\save.dat\n");
    message(FIXME, &d3d, "wined3d_adapter_find_polyoffset_scale", "No FBOs, cannot determine scale.\n");
    message(TRACE, &d3d, "wined3d_adapter_gl_init", "adapter %p.\n");
    __wine_dbg_output("an output without a header\n");
    expect("wine ole err:wined3d_adapter_gl_init;wine d3d fixme:wined3d_adapter_find_polyoffset_scale;");
    /* Another thread's message while one is pending is not taken over, nor
     * recorded with the first thread's site. */
    assert(__wine_dbg_header(WARN, &d3d, "wined3d_adapter_init_gl_caps") != -1);
    w32_model_teb = &second;
    message(ERR, &d3d, "wined3d_adapter_init_limits", "Second thread.\n");
    w32_model_teb = &first;
    __wine_dbg_output("WGL extensions not supported.\n");
    expect("wine d3d err:wined3d_adapter_init_limits;"
           "wine-text d3d warn:wined3d_adapter_init_gl_caps:WGL_extensions_not_supported.;");
    /* Long text is cut within the kernel's field; characters outside the
     * token set become one '_'. */
    char line[400];
    memset(line, 'x', sizeof(line) - 2);
    line[0] = '"'; line[sizeof(line) - 2] = '\n'; line[sizeof(line) - 1] = 0;
    message(WARN, &d3d, "wined3d_adapter_init_limits", line);
    assert(text_count == 7 && strlen(strchr(strchr(records, ':') + 1, ':')) > 100);
    assert(!strncmp(records, "wine-text d3d warn:wined3d_adapter_init_limits:xxx", 50));
    records[0] = 0;
    /* At most 32 distinct lines per process. */
    for (unsigned i = 0; i < 40; i++) {
        char text[64];
        snprintf(text, sizeof(text), "Line %c%c.\n", 'a' + i % 26, 'a' + i / 26);
        message(WARN, &d3d, "wined3d_adapter_init_limits", text);
    }
    printf("wine-text records: %u\n", text_count);
    assert(text_count == 32);
    /* fx-gtad3d round 2 (review r1 finding 7): once the slots are spent the
     * site's names are not read: an ERR or WARN costs the slot count only.
     * A function name on an unreadable page would fault in the comparison. */
    char *page = mmap(NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(page != MAP_FAILED);
    records[0] = 0;
    /* fx-glcost: and the header answers -1, so the caller formats nothing. */
    assert(__wine_dbg_header(WARN, &d3d, page) == -1);
    __wine_dbg_output("Not recorded.\n");
    assert(!records[0] && text_count == 32);
    assert(!munmap(page, 4096));
    /* fx-glcost (directive item 2): upstream's lazy channel flags (Wine
     * 10.0 dlls/ntdll/unix/debug.c default_flags, __wine_dbg_get_channel_flags):
     * a channel's first message resolves its flags and stores them, so the
     * inline test of debug.h refuses every later message of a disabled class
     * before its arguments are evaluated. ERR and FIXME everywhere; WARN only
     * on d3d and winediag, whose adapter-creation lines the record above
     * keeps (as WINEDEBUG=warn+d3d,warn+winediag); TRACE nowhere. */
    struct channel fresh = {0xff, "ddraw"}, fresh_d3d = {0xff, "d3d"}, fresh_diag = {0xff, "winediag"};
    struct channel near = {0xff, "d3d8"}, full = {0xff, {0}};
    memcpy(full.name, "winediag_longer", 15); /* 15 characters, no terminator */
    assert(__wine_dbg_header(WARN, &fresh, "f") == -1 && fresh.flags == 3);
    assert(__wine_dbg_header(TRACE, &fresh, "f") == -1 && fresh.flags == 3);
    assert(__wine_dbg_get_channel_flags(&fresh_d3d) == 7 && fresh_d3d.flags == 7);
    assert(__wine_dbg_get_channel_flags(&fresh_diag) == 7 && fresh_diag.flags == 7);
    assert(__wine_dbg_get_channel_flags(&near) == 3 && __wine_dbg_get_channel_flags(&full) == 3);
    /* A resolved channel (INIT clear) is returned as it is, never resolved again. */
    struct channel resolved = {0x01, "d3d"};
    assert(__wine_dbg_get_channel_flags(&resolved) == 1 && resolved.flags == 1);
    assert(__wine_dbg_header(ERR, &resolved, "wined3d_adapter_gl_init") == -1);
    assert(!records[0]);
    /* An enabled ERR or FIXME outside the adapter-creation sites is recorded
     * by class, channel and function, and its text is not formatted (-1);
     * a WARN of d3d outside the sites likewise, the second time from the
     * miss cache. */
    struct channel quartz = {0xff, "quartz"};
    assert(__wine_dbg_header(FIXME, &quartz, "media_seeking_SetRate") == -1);
    expect("wine quartz fixme:media_seeking_SetRate;");
    struct channel draw = {0xff, "d3d"};
    assert(__wine_dbg_header(WARN, &draw, "wined3d_device_context_draw") == -1);
    assert(__wine_dbg_header(WARN, &draw, "wined3d_device_context_draw") == -1);
    assert(!records[0]);
    puts("PASS fx-gtad3d ntdll wine-text: WineD3D adapter-creation WARN/ERR text, sanitized, one per distinct line, "
         "32 per process, never another site, channel or thread's text; spent slots read no name");
    puts("PASS fx-glcost ntdll debug channels: upstream lazy flags (ERR|FIXME, WARN on d3d/winediag only, no TRACE), "
         "no text formatted for a message nothing keeps");
    return 0;
}
