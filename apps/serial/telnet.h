/* SPDX-License-Identifier: MIT
 * /Programs/telnet: the Windows 98 Telnet client (NW-10): Connect > Remote
 * System (host name, port, terminal type) and the four most recent
 * connections, Edit > Copy and Paste, Terminal > Start/Stop Logging and
 * Preferences (local echo, blinking and block cursor, VT100 arrows, buffer
 * size 25-399, VT-52 or VT-100/ANSI emulation), saved per user. The session
 * speaks the Telnet protocol (RFC 854/855) with the option negotiation of
 * RFC 1143, ECHO (RFC 857), SUPPRESS-GO-AHEAD (RFC 858), TERMINAL-TYPE
 * (RFC 1091) and NAWS (RFC 1073), on the VT100/VT52 screen of screen.c. */
#ifndef CIUKI_TELNET_H
#define CIUKI_TELNET_H
#include "screen.h"
#include "telnet_font.h"
#include "../libdeskui/deskui.h"
#include "../control/job.h"
#include <stdio.h>
#define TELNET_W 568
#define TELNET_H 436
#define TELNET_RECENT 4
#define TELNET_TX 8192
enum telnet_state { TELNET_IDLE, TELNET_CONNECTING, TELNET_ONLINE };
enum { TELNET_NO, TELNET_YES, TELNET_WANTYES, TELNET_WANTNO };    /* RFC 1143 option states */
struct telnet_prefs {
    int local_echo, blink, block_cursor, vt100_arrows, buffer, emulation;   /* emulation: SCREEN_VT100 or SCREEN_VT52 */
    char recent[TELNET_RECENT][160];          /* "host port termtype" */
    /* fx-gap61 (NW-10): Preferences > Fonts... (fixed-pitch face, size, style,
     * text colour) and Background Color...; "" is the built-in face. */
    char font[64]; unsigned font_points, font_style;
    uint32_t text_color, background;
};
struct telnet_session {
    int (*connect)(void *ctx, const char *host, unsigned port, int *fd);   /* runs on the worker */
    void *connect_ctx;
    enum telnet_state state; int fd;
    char host[128], term_type[16]; unsigned port;
    struct telnet_prefs prefs;
    struct screen screen; int scroll_back;
    unsigned char us[256], him[256];          /* RFC 1143 state per option */
    int iac, verb, sub_length, cr; unsigned char sub[64];
    uint8_t tx[TELNET_TX]; unsigned tx_used;
    FILE *log; char log_path[512]; int log_escape;
    struct cp_job job; volatile int cancel; int job_error, job_fd;
    char message[160];
    uint64_t received, sent;
};
void telnet_init(struct telnet_session *);
int telnet_prefs_load(struct telnet_prefs *, const char *path);   /* missing file: the defaults */
int telnet_prefs_save(const struct telnet_prefs *, const char *path);
void telnet_prefs_default(struct telnet_prefs *);
void telnet_apply_prefs(struct telnet_session *);
/* Starts a connection on the worker; telnet_pump finishes it. */
int telnet_connect(struct telnet_session *, const char *host, unsigned port, const char *term_type);
int telnet_start(struct telnet_session *, int fd);            /* an open socket: online now (also used by the tests) */
void telnet_disconnect(struct telnet_session *);
void telnet_pump(struct telnet_session *);                    /* reads the socket, finishes connects, flushes output */
void telnet_receive(struct telnet_session *, const uint8_t *, size_t);
size_t telnet_send_text(struct telnet_session *, const char *text, size_t n);   /* typed or pasted text, IAC escaped, local echo */
size_t telnet_key(struct telnet_session *, unsigned key, unsigned ch, unsigned modifiers);
int telnet_log_start(struct telnet_session *, const char *path);
void telnet_log_stop(struct telnet_session *);
void telnet_remember(struct telnet_prefs *, const char *host, unsigned port, const char *term_type);
int telnet_parse_recent(const char *entry, char *host, size_t cap, unsigned *port, char *term_type, size_t term_cap);
unsigned telnet_port_number(const char *text);                /* "telnet", "daytime", "echo", "qotd", "chargen" or a number */

struct telnet_app {
    uint64_t text_blink_phase;
    struct du_ui *ui; struct telnet_session s;
    struct du_menu menus[4]; struct du_menu_item connect_items[8], edit_items[2], terminal_items[3], help_items[1];
    char recent_labels[TELNET_RECENT][180];
    char prefs_path[512]; const char *documents;
    void (*quit)(void *host); void *host;
    void (*title)(void *host, const char *title);
    struct du_item port_items[5], term_items[3];
    /* fx-gap61 (NW-10): the terminal face, the choices pending in the open
     * Preferences dialog, and the mouse selection in screen lines (negative:
     * scroll-back history, -1 the newest history line). */
    struct telnet_font font, probe;     /* probe: the Font dialog's sample and validation */
    struct telnet_prefs pending; uint32_t custom_colors[16];
    int selecting, has_selection, sel_line0, sel_col0, sel_line1, sel_col1;
};
enum { TV_CANVAS = 1, TV_STATUS, TV_TIMER = 1,
       TV_CONNECT = 10, TV_DISCONNECT, TV_EXIT, TV_RECENT0, TV_RECENT1, TV_RECENT2, TV_RECENT3,
       TV_COPY = 20, TV_PASTE, TV_LOG_START, TV_LOG_STOP, TV_PREFERENCES, TV_ABOUT,
       TV_D_CONNECT = 40, TV_D_PREFS, TV_D_LOG, TV_D_INFO, TV_D_FONT, TV_D_COLOR,
       TV_P_FONTS = 517, TV_P_BACKGROUND };
/* The terminal grid's box in the window for the current face. */
struct du_rect telnet_grid_box(const struct telnet_app *);
/* Selection text (CR LF between lines, trailing blanks dropped); NULL without a selection. Caller frees. */
char *telnet_selection_text(const struct telnet_app *);
/* Applies the face of the preferences; on failure the built-in face is used. */
void telnet_use_font(struct telnet_app *);
void telnet_attach(struct telnet_app *, struct du_ui *);
void telnet_event(struct du_ui *, const struct du_event *, void *);
void telnet_tick(struct telnet_app *);
void telnet_paint(struct du_ui *, void *);
#endif
