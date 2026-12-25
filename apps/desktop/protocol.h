/* SPDX-License-Identifier: MIT
 * F2 desktop protocol v1, with negotiated v2 close requests and the v2
 * task-manager extension (f2-33): window list, End Task, Switch To, launch,
 * and the v2 settings request of the Control Panel (desktop shell).
 * Minor v2.1 negotiates client-allocated replacement surfaces for resizing.
 * Byte encoding, independent of C alignment/padding. SDK: ciuki/desktop.h. */
#ifndef CIUKI_APP_DESKTOP_PROTOCOL_H
#define CIUKI_APP_DESKTOP_PROTOCOL_H
#include <ciuki/abi.h>
#include <stdint.h>
#include <ciuki/present.h>
/* The desktop's system-wide table of connections and windows (DESK_CLIENTS
 * in desktop.h; the window-list stream count, Task Manager, the system tools
 * and USER's window ids use the same constant). Windows 98 has no small
 * limit: its window structures live in USER's 32-bit heap and programs
 * routinely keep hundreds of top-level windows.
 * - Round 3 (fx-bc-w32q): 16 -> 48, bound by the desktop's 128 descriptors
 *   (CIUKI_OPEN_MAX) at a channel and a surface descriptor per window.
 * - Round 4 (lead decision 2026-11-11): the desktop closes a window's surface
 *   descriptor once it is mapped (the mapping keeps the surface) and a
 *   program's windows share its one channel, so descriptors bound programs
 *   (DESK_CLIENT_DESCRIPTORS), not windows. 320 slots hold 256 top-level
 *   windows of one program plus the connections of 60 more, with the four
 *   system slots. An idle slot costs about 6 KiB of desktop memory (transmit
 *   ring, cursor bitmaps and window icons are allocated on first use);
 *   measurements in docs/validation/fx-bc-w32q.md, round 4. */
#define DESK_CLIENT_SLOTS 320u
#define DESK_VERSION 1u
#define DESK_SHELL_VERSION 2u
#define DESK_RESIZE_MINOR 1u       /* v2.1: header byte 2; v1/v2.0 remain unchanged */
#define DESK_PLACEMENT_MINOR 2u /* v2.2: v2.1 plus placement tails */
/* CONFIGURE: v2.1 prefix + ciuki_desktop_placement (40 bytes total).
 * CREATE: v2.1 payload + placement version + placement (optional).
 * No tail selects the existing cascade/Program Run defaults. */
#define DESK_V3_VERSION 3u
#define DESK_V3_SESSION_MINOR 1u /* HELLO byte 2; other packets retain byte 2 = 0 */
#define DESK_CLOSE_USER 0u
#define DESK_CLOSE_RESTART 1u
#define DESK_CLOSE_SHUTDOWN 2u
#define DESK_CLOSE_LOGOFF 3u
#define DESK_CLOSE_DOSMODE 4u
/* Minor 1: SHELL_READY is a connection event (all tuple/request fields 0),
 * empty, sent after HELLO. Recreate windows and re-add tray icons on a new
 * connection. Native SDK: ciuki_desktop_connect(timeout_ms), ciuki/channel.h.
 * Its transport is W32_SVC_RECONNECT, service DESKTOP, pid =
 * timeout ms (UINT32_MAX waits indefinitely), endpoint = 0. The kernel
 * authenticates the current session's desktop; never discover it by PID.
 * CLOSE_REQUEST: reason, ENDSESSION flags (8 bytes); USER close has both 0.
 * QUERY_END_SESSION: serial, ENDSESSION flags (8 bytes), server to window.
 * SESSION_ANSWER: serial, DESK_SESSION_* (8 bytes); serial 0 / AGREE registers
 * a native handler. END_SESSION: serial, ending (0/1), flags (12 bytes).
 * Keep running on ending=0; save and quit on ending=1, even when hidden.
 * Native minor-0 clients keep the empty CLOSE_REQUEST. */
#define DESK_V3_HEADER 16u
#define DESK_V3_OVERLAPPED 0u
#define DESK_V3_POPUP 1u
#define DESK_V3_TOOL 2u
#define DESK_V3_TOPMOST 4u
#define DESK_V3_MODAL 8u
#define DESK_V3_CONTEXTHELP 16u   /* G15 WS_EX_CONTEXTHELP: the "?" caption button (it replaces minimise and zoom) */
#define DESK_V3_DESKTOP 32u /* frameless Web component, beneath icons; POPUP only */
/* fx-bc-w32q round 6 (Windows 98 frames without a caption; Microsoft Learn,
 * Window Styles; SM_CXBORDER 1, SM_CXDLGFRAME 3, SM_CXFRAME 4): a POPUP's
 * frame drawn by the desktop around its content, no caption. BORDER alone
 * is the 1-pixel WS_BORDER line, DLGFRAME alone the 3-pixel raised
 * WS_DLGFRAME edge, both together the 4-pixel WS_THICKFRAME edge (not
 * draggable). NOTASK: WS_EX_TOOLWINDOW without a caption, never on the
 * taskbar ("A tool window does not appear in the taskbar"). POPUP only, not
 * with DESKTOP. */
/* fx-sfix-r7: the frame bits live above bit 8. Bit 6 (64) is
 * DESK_OWNED_NOACTIVATE, which an owned pop-up stores in the same v3_style
 * word, so BORDER at 64 gave every menu, combo list and tooltip a 1-pixel
 * frame (review P1). Bits 6..8 stay reserved for owned-window styles. */
#define DESK_V3_BORDER 512u
#define DESK_V3_DLGFRAME 1024u
#define DESK_V3_NOTASK 2048u
/* Exact captionless frame width, plus an independent sizing capability.
 * Legacy flags retain their original geometry for native clients. */
#define DESK_V3_FRAME_EXACT 4096u
#define DESK_V3_FRAME_SHIFT 13u
#define DESK_V3_FRAME_MASK 57344u
#define DESK_V3_SIZING 65536u
#define DESK_V3_NOICON 131072u /* caption without WS_SYSMENU; task icon remains */
/* fx-followups1: a tooltip (a POPUP window the desktop fades in when it appears and out when it
 * goes: Win32 tooltips_class32 without TTS_NOFADE, libdeskui tooltip pop-ups; window-animations.md
 * section 8). POPUP only, never with DESKTOP or MODAL. It is no frame bit: the frame code ignores it. */
#define DESK_V3_TIP 262144u
/* DS_SYSMODAL/MB_SYSTEMMODAL: an error composed over a retained exclusive
 * drawable. Distinct from ordinary WS_EX_TOPMOST notifications. */
#define DESK_V3_SYSTEM_MODAL 524288u
/* lead 2026-12-10 (owner: a Win32 message box could be resized and maximised): a captioned Win32 window
 * carries its WS_THICKFRAME, WS_MINIMIZEBOX and WS_MAXIMIZEBOX as Windows 98 draws and hit-tests them
 * (Microsoft Learn, Window Styles: WS_THICKFRAME "has a sizing border"; WS_MINIMIZEBOX/WS_MAXIMIZEBOX
 * "has a minimize/maximize button"): FIXED = no sizing border, NOMINBOX/NOMAXBOX = no such button. */
#define DESK_V3_FIXED 1048576u
#define DESK_V3_NOMINBOX 2097152u
#define DESK_V3_NOMAXBOX 4194304u
#define DESK_V3_ICON_ABOUT 256u /* DESK_V3_WINDOW_ICON: the icon is for the next About window (size field 32|256) */
#define DESK_V3_POPUP_BITS (DESK_V3_BORDER|DESK_V3_DLGFRAME|DESK_V3_NOTASK|DESK_V3_FRAME_EXACT|DESK_V3_FRAME_MASK|DESK_V3_SIZING)
#define DESK_V3_STYLES (3647u|DESK_V3_FRAME_EXACT|DESK_V3_FRAME_MASK|DESK_V3_SIZING|DESK_V3_NOICON|DESK_V3_TIP|DESK_V3_SYSTEM_MODAL|\
                        DESK_V3_FIXED|DESK_V3_NOMINBOX|DESK_V3_NOMAXBOX)
/* The width of a POPUP's captionless frame on each side. */
static inline int desk_popup_border(uint32_t style)
{
    if ((style&3u)!=DESK_V3_POPUP) return 0;
    if (style&DESK_V3_FRAME_EXACT) return (int)((style&DESK_V3_FRAME_MASK)>>DESK_V3_FRAME_SHIFT);
    unsigned f=style&(DESK_V3_BORDER|DESK_V3_DLGFRAME);
    return f==(DESK_V3_BORDER|DESK_V3_DLGFRAME) ? 4 : f==DESK_V3_DLGFRAME ? 3 : f ? 1 : 0;
}
/* CREATE_WINDOW: legacy payload = 36 + title bytes, initially shown.
 * Extended payload = legacy payload followed by u32 version, u32 state.
 * State uses PLACE values: 0 shown, 1 minimized, 2 hidden, 3 maximized.
 * The state is installed before CONFIGURE, records or activation. */
/* fx-hlreturn round 6: a PLACE state 0 (shown) may add DESK_V3_PLACE_MODE.
 * DirectDraw shows a hidden exclusive window for the display mode it asks
 * for next (SetDisplayMode), because the desktop grants a mode only to the
 * active application and activates no hidden window. Windows shows that
 * window only after the mode change (Wine 10.0 dlls/ddraw/ddraw.c
 * device_parent_mode_changed: SWP_SHOWWINDOW | SWP_NOACTIVATE once the mode
 * is set), so it is never composed on the old desktop: the desktop keeps it
 * out of the scene and of hit testing until a mode request of its
 * application is answered, its activation is refused, it is hidden or
 * closed, or DESK_MODE_SHOW_NS (desktop.h) passes.
 * Round 7: state 3 (maximised) may add it too. USER sends the bit on every
 * shown PLACE of the window while the hold lasts; a shown PLACE without it
 * ends the hold (SetDisplayMode returned with no answer to a mode request,
 * or the program waits idle for input). */
#define DESK_V3_PLACE_MODE 4u
/* ACTIVATE requests are 8 bytes (focus, app-active). Server events accept
 * an optional third DWORD: the opposite Win32 UI thread, 0 for native/shell.
 * fx-xprocwin round 4 (lead decision 2): a client's app-active word may add
 * DESK_V3_ACTIVATE_QUIET to an activation (focus 1): refused by the
 * foreground lock, the request fails (-EACCES) without flashing the window's
 * taskbar button. USER's SetActiveWindow sends it; SetForegroundWindow and
 * the activation of ShowWindow/SetWindowPos (ReactOS co_WinPosSetWindowPos
 * activates through co_IntSetForegroundWindow) do not. */
#define DESK_V3_ACTIVATE_QUIET 2u
/* Extended DESK_V3_FLASH uses the Win32 FLASHWINFO flag values. */
#define DESK_FLASH_STOP 0u
#define DESK_FLASH_CAPTION 1u
#define DESK_FLASH_TRAY 2u
#define DESK_FLASH_ALL 3u
#define DESK_FLASH_TIMER 4u
#define DESK_FLASH_TIMERNOFG 12u
#define DESK_FLASH_MASK 15u
#define DESK_V3_CREATE_STATE_VERSION 1u
#define DESK_V3_CAPTURE 1u
#define DESK_V3_CLIP 2u
#define DESK_V3_RELATIVE 4u
#define DESK_V3_HIDDEN 8u
/* Internal CDS preflight: one carrier-to-drawable focus handoff. */
#define DESK_V3_LEASE_CARRIER 2u
/* USER associates an actual CDS borrower without a mode switch or focus. */
#define DESK_V3_LEASE_BORROW 3u
/* fx-alttab: LEASE request bit, with action 1 or 2 (v3 only): the program
 * set DirectDraw's exclusive mode with DDSCL_NOWINDOWCHANGES ("DirectDraw is
 * not allowed to minimize or restore the application window on
 * activation", Microsoft Learn, IDirectDraw7::SetCooperativeLevel). Without
 * it, when activation leaves the holder's application, the desktop
 * minimises the holder's full-screen windows together with the revoke
 * (client.c desk_v3_lease_minimize), as DirectDraw minimises the window of
 * a deactivated exclusive-mode program (Wine 10.0 wined3d swapchain.c
 * wined3d_swapchain_activate: ShowWindow(SW_MINIMIZE)). */
#define DESK_V3_LEASE_KEEP_WINDOW 4u
/* An independent request (action 1) made under ChangeDisplaySettings keeps
 * CDS composition policy even when its render layout differs from preflight. */
#define DESK_V3_LEASE_CDS 8u
/* Explicit ChangeDisplaySettings(NULL): restore now, no release grace.
 * V3 only, zero dimensions/depth, authenticated to the holder process. */
#define DESK_V3_LEASE_RESTORE 16u
#define DESK_V3_LEASE_ACTION 3u
/* USER encodes a captionless WS_EX_TOOLWINDOW as POPUP|NOTASK. Both it
 * and the older captioned TOOL can carry CDS preflight, only unowned. */
static inline int desk_v3_lease_carrier_valid(uint32_t style, uint32_t owner)
{
    return !owner && ((style&3u)==DESK_V3_TOOL ||
        ((style&3u)==DESK_V3_POPUP && (style&DESK_V3_NOTASK)));
}
/* WINDOW_ORDER flags; order targets occupy a separate namespace from ids. */
#define DESK_V3_ORDER_Z 1u
#define DESK_V3_ORDER_OWNER 2u
#define DESK_V3_ORDER_TOP 0u
#define DESK_V3_ORDER_BOTTOM 0xffffffffu
#define DESK_V3_ORDER_TOPMOST 0xfffffffeu
#define DESK_V3_ORDER_NOTOPMOST 0xfffffffdu
/* V3 payloads after the 16-byte envelope, all u32 unless noted:
 * HELLO: empty; CREATE: style,owner,owner-generation,x,y,w,h,scale,title-bytes,title;
 * DAMAGE: x,y,w,h; RESIZE: w,h,configure-serial + one surface fd;
 * PLACE: x,y,w,h,scale,show (0 normal,1 minimized,2 hidden),style;
 * TITLE: byte-count,UTF-8; CURSOR: shape,id,visibility-count;
 * CURSOR_BITMAP: id,hot-x,hot-y + one 32x32 ARGB8888 surface fd;
 * POINTER: flags,clip-x,clip-y,clip-w,clip-h; WARP: logical client x,y (a request
 *   is answered DESK_V3_WINDOW_AT before its RESULT 0, fx-wormsmouse round 6);
 * LEASE: action (0 release,1 request,2 CDS carrier request,3 associate CDS borrower; requests may add KEEP_WINDOW, action 1 may add CDS),w,h,bpp;
 * RESULT: request-opcode,signed errno; CONFIGURE: w,h,scale,configure-serial,physical-client-x,physical-client-y,show,style;
 * ACTIVATE: focus,active[,opposite-win32-tid] (server extension only); LEASE_EVENT: state,generation,w,h,bpp;
 * additive 72-byte LEASE_EVENT: above + token,fb-generation,mode,scale,
 * source-w,source-h,pitch,size,format,native-w,native-h,native-bpp,signed-error.
 * Legacy 20-byte events remain readable; v1/v2.1 are unchanged.
 * KEY/MOTION/BUTTON/RELATIVE: original 40-byte ciuki_input_event encoding;
 * CRASH: exception,address,module-byte-count,UTF-8 module; RESTART: flags;
 * POINTER_STATE (server): current pointer flags; zero revokes capture/clip.
 * CLOSE_ACK: disposition (0 declined, 1 deferred), per window. A deferred
 * close has no deadline while the window answers PINGs; an unresponsive one
 * gets the desktop's "This program is not responding" dialog (G3).
 * WINDOW_ORDER: flags (Z=1,OWNER=2), insert-after id/sentinel,generation,
 * owner id,owner-generation. Unselected fields are zero; no descriptors.
 * CLOSE/CLOSED: empty; minor-0 CLOSE_REQUEST: empty (minor 1 above).
 * PING/PONG: UI progress token.
 * HELP (server, G15): empty. The user pressed the "?" caption button of a
 * window created with DESK_V3_CONTEXTHELP; the client enters What's This?
 * (WM_SYSCOMMAND SC_CONTEXTHELP) and answers the next click itself.
 * CREATE/DAMAGE keep XRGB8888; only cursor bitmap uses alpha in its high byte.
 */
enum desk_v3_opcode {
    DESK_V3_RESIZE = 64, DESK_V3_PLACE, DESK_V3_CURSOR_BITMAP,
    DESK_V3_POINTER, DESK_V3_WARP, DESK_V3_LEASE, DESK_V3_RESULT,
    DESK_V3_ACTIVATE, DESK_V3_LEASE_EVENT, DESK_V3_RELATIVE_EVENT,
    DESK_V3_CRASH, DESK_V3_RESTART, DESK_V3_POINTER_STATE,
    DESK_V3_WINDOW_ORDER,
    /* Win32 identity: HWND (4 bytes), optionally followed by owning TID
     * (4 bytes). The TID correlates desktop gaps with kernel activity. */
    DESK_V3_WIN32_HWND,
    DESK_V3_PRESENT, /* 16-byte damage; RESULT after frame, immediate if covered/identical */
    /* G5 system clipboard on the v3 transport: window 0, generation 0,
     * payload exactly as the v2 CLIPBOARD/CLIPBOARD_EVENT below. */
    DESK_V3_CLIPBOARD, DESK_V3_CLIPBOARD_EVENT,
    /* G4 (WM_GETMINMAXINFO): client to desktop, 16 bytes: minimum and maximum
     * track size of the client area, min-w, min-h, max-w, max-h in unscaled
     * pixels, each 0 (default) or 1..2048, max >= min when both are given.
     * PLACE and CONFIGURE state word: 0 normal, 1 minimised, 2 hidden,
     * 3 maximised (the desktop zooms the window; WM_SIZE SIZE_MAXIMIZED). */
    DESK_V3_LIMITS,
    /* G18: TRAY_ICON: action,id,NIF flags,callback,tip-length,UTF-8 tip;
     * optional 16x16 ARGB surface iff NIF_ICON. BALLOON: id,title-length,
     * text-length,timeout-ms(low16)|NIIF-kind(high16),title,text.
     * EVENT: id,callback,mouse-message,screen-x,screen-y.
     * FLASH: 4 bytes invert (0/1), 8 bytes invert/zero with a caption-state
     * reply, or 12 bytes FLASHW flags/count/timeout-ms. Extended RESULTs
     * carry the previous caption active state (0/1).
     * All use the authenticated window tuple. */
    DESK_V3_TRAY_ICON = 85, DESK_V3_TRAY_BALLOON = 86, DESK_V3_TRAY_EVENT = 90, DESK_V3_FLASH = 91,
    DESK_V3_HELP = 89, /* G15: server to client, empty payload */
    /* G16 SOUND (MessageBeep): client to desktop, 4 bytes: the toolkit sound
     * event (apps/desktop/sounds.h, below SOUND_EVENTS) the desktop plays through
     * its system-sound scheme (mute, volume and DOS-window rules apply). There is
     * no reply: like DAMAGE it only needs the window tuple of an open window. */
    DESK_V3_SOUND = 92,
    /* G19: desktop-owned Control Panel action request from a v3 client. */
    DESK_V3_LAUNCH = 93,
    /* fx-exeicons WINDOW_ICON: client to desktop, 4 bytes: size (16 or 32)
     * with one size x size ARGB8888 surface (straight alpha in the high byte),
     * or 0 without a surface to drop the window's icons. The icon the window
     * shows in its caption, taskbar button and Alt+Tab: WM_SETICON, else its
     * class icon, else its executable's first icon group.
     * fx-aboutui: size 32 | DESK_V3_ICON_ABOUT (0x120) with a 32 x 32 surface is a one-shot icon for the sender's next
     * ShellAbout request (the hIcon of ShellAboutA/W): it replaces nothing of the window's own icons and is dropped
     * by the next About request of any window. */
    DESK_V3_WINDOW_ICON = 97,
    /* Server snapshot, window/generation/request zero, no descriptors.
     * 8-byte payload: HIGHCONTRAST flags, shared high_contrast.h scheme index. */
    DESK_V3_CONTRAST = 98,
    /* fx-cursors CURSOR_FILE (WM-21): client to desktop, 12 bytes: cursor id
     * (1..4), file bytes (1..1 MiB), viewport (1..64 pixels), with one tightly
     * packed 256-wide surface holding the CUR/ANI file. 99-101 stay with
     * integration 12's v2 opcodes (DESK_DOS_POLICY/MODE, DESK_SET_WINDOW_FLAGS). */
    DESK_V3_CURSOR_FILE = 102,
    /* v2/v3 client to desktop: x,y,w,h in backing pixels, no fds.
     * All-zero rectangle hides the logical caret. Coordinates -32768..32767,
     * dimensions 1..2048. Existing connection/window authentication applies. */
    DESK_TEXT_CARET = 103,
    DESK_V3_SHELL_READY = 112, /* 104..111 belong to the shared v2 opcode space */
    /* Server to USER, authenticated window tuple, signed screen x/y (8 bytes).
     * Open the application's own system menu at its task button. */
    DESK_V3_SYSTEM_MENU = 116,
    /* Client to desktop: visible (0/1), signed screen x/y, outer w/h.
     * Composited preview only; no window placement or surface change. */
    DESK_V3_TRACK_OUTLINE = 117,
    /* fx-aboutui round 4: ShellAbout returns when the user closes the About window, as on Windows (a modal dialog).
     * Server to client, empty payload, window and generation zero (it concerns the connection, so it also serves a
     * ShellAbout with hWnd NULL); the header request field is the token of the DESK_LAUNCH "ciukiabout:" request it
     * answers. It follows that request's RESULT exactly once, when the About window that request opened or
     * retargeted closes for any reason: the user's OK or close button, Esc, the owner window closing, or another
     * program's About request taking the window over. 118 is DESK_SCROLL (v2/v3, another lane). */
    DESK_V3_ABOUT_CLOSED = 119
};
/* G12: shared settings, v2/v3; no fds. Request: key (0=query), value,
 * flags (SPIF_UPDATEINIFILE=1, SENDCHANGE=2). Snapshot: 21 legacy values or 34 with DESK_INPUT_ACCESS, then changed key and flags.
 * V3 optionally appends serial, part (0..3), and a quarter of the binary appearance.
 * All parts share a serial; all-zero bytes select defaults.
 * A key-0 query with DESK_INPUT_APPEARANCE opts the connection into this
 * extension. Other V3 clients keep the original snapshot extent.
 * The 352 appearance bytes use the canonical ap_encode layout:
 * item colour/gradient/text u32 and size/font/points/style u8, followed by
 * edge colours and dimensions (the canonical hex
 * appearance value decoded to octets). All-zero bytes select defaults.
 * The desktop publishes resident settings; message retrieval requires no disk.
 * Reply uses the request/window identity of the request; unsolicited snapshots
 * use request 0. Appended after main's existing clipboard and limits opcodes (80–82). */
#define DESK_INPUT_SETTINGS 83u
#define DESK_INPUT_STATE 84u
#define DESK_INPUT_LEGACY_VALUES 21u
#define DESK_INPUT_VALUES 37u
#define DESK_INPUT_V2_VALUES 34u
#define DESK_INPUT_ACCESS 8u /* query opt-in to accessibility values 22..34 */
#define DESK_INPUT_MOUSE 64u /* query opt-in to mouse ballistics values 35..37 */
#define DESK_INPUT_APPEARANCE 4u
#define DESK_INPUT_THREAD_LAYOUT 16u /* window-scoped session locale; never persisted */
/* fx-xprocwin round 4 (lead decision 1): desktop to client, on every part of an
 * appearance snapshot whose active title item stands for the skin's own caption
 * band (theme.c desk_win32_appearance returned DESK_WIN32_SKIN_CAPTION: the band
 * less the border and SM_CYBORDER). USER frames a captioned top-level window
 * with the band the desktop draws, the item plus the border item plus one at the
 * record's dpi (appearance.h ap_caption_frame), and the border item at that dpi.
 * fx-xprocwin round 6 (lead decision 4): every record's title item is iCaptionHeight and every band is drawn
 * as border + caption + 1, so the desktop sets the flag on every snapshot and USER no longer reads it. */
#define DESK_INPUT_SKIN_CAPTION 32u
#define DESK_APPEARANCE_PARTS 4u
#define DESK_APPEARANCE_PART_BYTES 88u
enum desk_input_key { DESK_INPUT_LAYOUT=1, DESK_INPUT_DELAY, DESK_INPUT_SPEED,
    DESK_INPUT_BLINK, DESK_INPUT_SWAP, DESK_INPUT_TRAILS, DESK_INPUT_WHEEL,
    DESK_INPUT_SCHEME, DESK_INPUT_MOUSE_SPEED, DESK_INPUT_DOUBLE_CLICK, DESK_INPUT_TOGGLE,
    DESK_INPUT_INSTALLED, DESK_INPUT_DEFAULT_LAYOUT, DESK_INPUT_INDICATOR,
    /* fx-bc-acc1: SPI_SETSHOWSOUNDS, SPI_SETSOUNDSENTRY (dwFlags, iWindowsEffect, iFSTextEffect) and
     * SPI_SETSERIALKEYS (dwFlags, port 1..4, iBaudRate) are system-wide and persist with SPIF_UPDATEINIFILE. */
    DESK_INPUT_SHOW_SOUNDS, DESK_INPUT_SENTRY, DESK_INPUT_SENTRY_EFFECT, DESK_INPUT_SENTRY_DOS,
    DESK_INPUT_SERIAL, DESK_INPUT_SERIAL_PORT, DESK_INPUT_SERIAL_BAUD,
    /* Atomic accessibility records: flags first, followed by their timings.
     * Extended SET carries additional contiguous values after the 12-byte prefix. */
    DESK_INPUT_STICKY, DESK_INPUT_FILTER, DESK_INPUT_FILTER_WAIT, DESK_INPUT_FILTER_DELAY,
    DESK_INPUT_FILTER_REPEAT, DESK_INPUT_FILTER_BOUNCE, DESK_INPUT_ACCESS_TOGGLE,
    DESK_INPUT_MOUSE_KEYS, DESK_INPUT_MOUSE_MAX, DESK_INPUT_MOUSE_TIME, DESK_INPUT_MOUSE_CTRL,
    DESK_INPUT_TIMEOUT, DESK_INPUT_TIMEOUT_MS,
    DESK_INPUT_MOUSE_THRESHOLD1, DESK_INPUT_MOUSE_THRESHOLD2, DESK_INPUT_MOUSE_ACCELERATION };
/* Active Accessibility broker (v3 connection scope, no descriptors).
 * SUBSCRIBE: enabled u32; PUBLISH/EVENT: event, hwnd, object, child, tid,
 * timestamp, pid. PUBLISH pid is ignored and authenticated by the server.
 * EVENT is delivered in publication order; callbacks run in the receiver's
 * registering thread when it retrieves messages, never in the emitter. */
#define DESK_ACCESS_SUBSCRIBE 113u
#define DESK_ACCESS_PUBLISH 114u
#define DESK_ACCESS_EVENT 115u
/* fx-t23logs X1: whether any connection subscribes (Windows calls WinEvent
 * hooks only when one is installed: Microsoft Learn, IsWinEventHookInstalled;
 * Wine 10.0 dlls/win32u/hook.c NtUserNotifyWinEvent returns before the
 * server request when is_hooked(WH_WINEVENT) is false). Server to client,
 * connection scope (window, generation and request 0), no descriptors,
 * payload: listening u32 (0 or 1). A minor-1 connection (DESK_V3_SESSION_MINOR)
 * hears the current state after HELLO and every change after it; a change
 * made by SUBSCRIBE is queued to every connection before that request's
 * RESULT, so it precedes any input or activation sent later. USER publishes
 * nothing while the last state heard is 0; a new connection publishes until
 * it hears one. Minor-0 connections never receive it. */
#define DESK_ACCESS_LISTENERS 130u
/* fx-xprocwin round 2: the Windows 98 foreground lock (desktop.h struct
 * desk_fg). Client to desktop, connection scope (window, generation 0), a
 * request token, no descriptors, 16 bytes: action, value, flags, hwnd.
 * Actions: 1 LSFW_LOCK and 2 LSFW_UNLOCK (LockSetForegroundWindow);
 * 3 AllowSetForegroundWindow, value = process ID or 0xffffffff (ASFW_ANY);
 * 4 SPI_SETFOREGROUNDLOCKTIMEOUT and 5 SPI_SETFOREGROUNDFLASHCOUNT, value =
 * milliseconds or count, flags = SPIF_UPDATEINIFILE (1) persists it;
 * 6 query; 7 SetForegroundWindow of another process's window, value = that
 * window's process ID, hwnd = the window: when the caller may set the
 * foreground, that process may activate it now (its thread performs the
 * activation), otherwise the window's taskbar button flashes.
 * fx-xprocwin round 3: 8 menu mode, value 1 when the program enters a menu
 * loop (its menu bar, the system menu or TrackPopupMenu), 0 when it leaves
 * it, hwnd = the menu's owner window: SetForegroundWindow's "No menus are
 * active" covers programs' own menus. MENU alone may carry token zero,
 * a one-way notice with no foreground snapshot or RESULT (du3_notify).
 * fx-hlreturn round 3: 9 may-activate query, hwnd = a window of the caller:
 * the answer DESK_V3_ACTIVATE would give for that window now, as if it were
 * shown (a hidden window is never activated, see that opcode), with none of
 * its effects (no focus change, taskbar flash, background move or record):
 * RESULT 0 or -EACCES. A window the desktop does not know is answered 0 and
 * its activation decides. DirectDraw asks it before it shows and activates
 * a hidden exclusive window (user32 input.c foreground_may and
 * w32_user_display_activate_may).
 * RESULT 0, -EACCES (the caller may not set the foreground, or does not hold
 * the lock it releases) or -EINVAL (no such process or window: Windows'
 * ERROR_INVALID_PARAMETER). Before the
 * RESULT of every request the desktop answers this opcode, desktop to
 * client, with the same token, window 0, 12 bytes: lock time-out ms, flash
 * count, flags (bit 0: the lock is held). */
#define DESK_V3_FOREGROUND 131u
#define DESK_V3_THREAD_INPUT 135u /* connection scope, ciuki_user_input, reply before RESULT */
#define DESK_V3_THREAD_EVENT 136u /* server to queue, ciuki_user_input_event, in channel order */
/* fx-w32resize: the move/size modal loop of a Win32 top-level window whose
 * frame the desktop tracks (Microsoft Learn WM_ENTERSIZEMOVE: "Sent one time
 * to a window after it enters the moving or sizing modal loop ... when the user
 * clicks the window's title bar or sizing border"; Wine 10.0 dlls/win32u/
 * defwnd.c sys_command_size_move). Authenticated window tuple, no descriptors,
 * request 0 (neither direction is answered).
 * Desktop to client, 12 bytes: phase (BEGIN or END), edge (0: a move, 1..8:
 * the WMSZ_ edge of a size), flags (FULL: the window follows the pointer,
 * "Show window contents while dragging"; KEYBOARD: started from the
 * keyboard; CANCELLED, END only: Esc put the window back). BEGIN precedes the
 * loop's first DESK_CONFIGURE; with FULL every later proposal of the loop is a
 * CONFIGURE, at most one unacknowledged at a time (newer pointer positions
 * replace the one waiting); END follows the last of them. Without FULL the
 * desktop draws the outline and END precedes the single final CONFIGURE, as
 * the final SetWindowPos follows WM_EXITSIZEMOVE.
 * Client to desktop, 8 bytes: phase ACK and the serial of the CONFIGURE the
 * client has applied, painted and published (one WM_SIZE and one paint per
 * step); an ACK of that serial or a later one lets the desktop send the next
 * proposal. Only windows that sent DESK_V3_WIN32_HWND get it. */
#define DESK_V3_SIZEMOVE 137u
#define DESK_SIZEMOVE_BEGIN 1u
#define DESK_SIZEMOVE_END 2u
#define DESK_SIZEMOVE_ACK 3u
#define DESK_SIZEMOVE_FULL 1u
#define DESK_SIZEMOVE_KEYBOARD 2u
#define DESK_SIZEMOVE_CANCELLED 4u
#define DESK_FG_LOCK 1u
#define DESK_FG_UNLOCK 2u
#define DESK_FG_ALLOW 3u
#define DESK_FG_SET_TIMEOUT 4u
#define DESK_FG_SET_FLASH 5u
#define DESK_FG_QUERY 6u
#define DESK_FG_FOR 7u
#define DESK_FG_MENU 8u
#define DESK_FG_MAY 9u
/* fx-xprocwin round 2: WindowFromPoint across processes. Only the desktop
 * knows how the windows of different processes are stacked (each USER's z
 * values are its own). Client to desktop, connection scope, a request token,
 * 8 bytes: signed screen x, y. Before the RESULT (0) the desktop answers this
 * opcode with the same token, window 0, 12 bytes: the HWND (DESK_V3_WIN32_HWND)
 * of the topmost visible window whose frame holds the point, its process ID,
 * 0; HWND 0 when the point is over the taskbar, the desktop or a window
 * without a Win32 identity.
 * fx-xprocwin round 3: the point is in Win32 screen units, a Win32 window is
 * hit in the rectangle its GetWindowRect reports (input.c
 * desk_win32_window_at). Round 4: USER frames a captioned top-level window
 * with the desktop's frame at the appearance's DPI (DESK_INPUT_SKIN_CAPTION,
 * appearance.h ap_caption_frame), so that rectangle is the desktop's frame.
 * fx-wormsmouse round 6: the desktop sends the same answer, with the WARP's
 * token, before the RESULT (0) of an accepted DESK_V3_WARP: the window at the
 * pointer's new position, found in the turn that applies the warp. USER
 * queues the warp's WM_MOUSEMOVE for that window, as Wine's set_cursor
 * request moves the cursor and picks the receiver in one operation.
 * fx-wormsmouse round 7: the request may carry 12 bytes: x, y and the HWND of
 * a window USER passed over at the point (disabled, HTTRANSPARENT, nothing of
 * its tree there); the answer is then the topmost window holding the point
 * below that one in the desktop's order (the shell's areas still answer 0), as
 * Wine 10.0 window_from_point walks the server's ordered list of the windows
 * at the point. A window the desktop does not know (gone): from the top. */
#define DESK_V3_WINDOW_AT 132u
/* fx-xprocwin round 5 (lead decision 1): a Win32 program's SystemParametersInfo write of a value the
 * desktop's appearance record holds (SPI_SETDRAGFULLWINDOWS 37, SPI_SETANIMATION 73, SPI_SETFONTSMOOTHING 75,
 * SPI_SETNONCLIENTMETRICS 42, SPI_SETMENUANIMATION 0x1003). Client to desktop, connection scope (window,
 * generation 0), a request token, no descriptors, DESK_APPEARANCE_SPI_BYTES: what the program changed
 * against the Win32 view USER answers, in that view's units (appearance_spi.h has the layout). The desktop
 * maps each value back to its own record (appearance_spi.h ap_spi_apply), draws it, sends the new record to
 * every program (DESK_INPUT_STATE) and, with SPIF_UPDATEINIFILE, saves it in desktop.cfg and the registry
 * copy; without the flag the change lasts for the session. SPIF_SENDCHANGE: the native windows and the other
 * Win32 programs hear DESK_SETTING_CHANGED(SPI, action). RESULT 0, -EPERM (no shell, session gate or a
 * power transition) or -EINVAL (the result is not a valid record). 133 is fx-mail's DESK_URL_OPEN. */
#define DESK_APPEARANCE_SPI 134u
#define DESK_APPEARANCE_SPI_BYTES 56u
#define DESK_NATIVE_TOPMOST 1u
#define DESK_NATIVE_TOPMOST_MENU 2u
#define DESK_NATIVE_FLAGS 3u
/* fx-extractprogress round 2: the Explorer model of a long file operation. The window that asked for it is no longer
 * shown (no frame, no taskbar button, not in Alt+Tab) while the dialogs it owns at the first level become top-level
 * windows of their own with a taskbar button each, so closing a folder window never hides or blocks an operation
 * that runs in its program (the progress dialog stays, with Cancel; the program ends when the operation has ended).
 * Own window only, valid with the band flags; clearing it restores the window. */
#define DESK_NATIVE_DETACHED 8u
#define DESK_NATIVE_VALID 11u
#define DESK_RESIZABLE 1u
/* CREATE opts in to the initial hidden-surface acknowledgement. */
#define DESK_CREATE_FIRST_PAINT 2u
#define DESK_CONFIGURE_COMMITTED 1u
/* Initial committed native surface is hidden/erased until its first DAMAGE. */
#define DESK_CONFIGURE_FIRST_PAINT 4u
/* fx-resize: a resize proposal (not COMMITTED) of a native window the desktop has maximised (SIZE_MAXIMIZED of
 * WM_SIZE). libdeskui hides the status bar's size grip while it is set, as comctl32 does for a WS_MAXIMIZE parent. */
#define DESK_CONFIGURE_MAXIMIZED 2u
#define DESK_CURSOR_API 1u
enum desk_cursor_shape {
    DESK_CURSOR_ARROW, DESK_CURSOR_BUSY, DESK_CURSOR_ARROW_BUSY,
    DESK_CURSOR_TEXT, DESK_CURSOR_FORBIDDEN, DESK_CURSOR_RESIZE_EW,
    DESK_CURSOR_RESIZE_NS, DESK_CURSOR_RESIZE_NWSE, DESK_CURSOR_RESIZE_NESW,
    DESK_CURSOR_MOVE, DESK_CURSOR_HAND, DESK_CURSOR_CROSSHAIR,
    DESK_CURSOR_PRECISION,
    DESK_CURSOR_PENCIL, DESK_CURSOR_BRUSH, DESK_CURSOR_FILL, DESK_CURSOR_PICK,
    DESK_CURSOR_ZOOM, DESK_CURSOR_ERASER,
    /* f2-99: append only; the existing native/v3 cursor IDs stay stable. */
    DESK_CURSOR_OPEN_HAND, DESK_CURSOR_CLOSED_HAND, DESK_CURSOR_HELP,
    /* fx-19: drag-and-drop feedback (IDropSource::GiveFeedback defaults);
     * no-drop uses DESK_CURSOR_FORBIDDEN. */
    DESK_CURSOR_DRAG_MOVE, DESK_CURSOR_DRAG_COPY, DESK_CURSOR_DRAG_LINK,
    DESK_CURSOR_COUNT
};
#define DESK_TITLE_MAX 63u
#define DESK_ARG_MAX 160u   /* LAUNCH argument: 12 + name + 4 + argument always fits one message.
                           * G15B: server-to-Help LAUNCH reuses its window;
                           * v3 client LAUNCH payload is u32 byte count + Help argument. */
enum desk_opcode {
    /* DAMAGE remains a rectangle in every version. A legacy producer with
     * no finer damage sends its full backing bounds; no new negotiation is
     * required for precise Win32, DOS-window or NetSurf updates. */
    DESK_HELLO = 1, DESK_CREATE_WINDOW, DESK_DAMAGE, DESK_MOVE, DESK_CLOSE,
    DESK_PING, DESK_CONFIGURE, DESK_KEY, DESK_MOTION, DESK_BUTTON,
    DESK_FOCUS, DESK_PONG, DESK_CLOSED, DESK_CLOSE_REQUEST,
    /* f2-33, version 2 only. WINDOW_INFO and TASK_RESULT flow desktop to
     * client; the other four flow client to desktop. */
    DESK_WINDOWS_QUERY, DESK_WINDOW_INFO, DESK_END_TASK, DESK_SWITCH_TO,
    DESK_LAUNCH, DESK_TASK_RESULT,
    /* Desktop shell, version 2 only, client to desktop: only /Programs/control
     * launched by the desktop may send it (others get TASK_RESULT EPERM). */
    DESK_SETTINGS,
    /* Legacy recovery (Volume Control), version 2, client to desktop: serial,
     * left, right (0..100), mute (0/1). The desktop applies it through its
     * delegated /dev/mixer control handle (F4) and answers TASK_RESULT.
     * G22B also accepts 28 bytes: append line (1..5) and recording (0/1).
     * The flag word is mute for playback, Select for recording. A 20-byte
     * request retains the original master semantics. */
    DESK_MIXER_SET,
    /* f2-36, version 2, client to desktop: uint32 length, then 1..63
     * printable ASCII bytes. Updates only the sending client's window. */
    DESK_SET_TITLE,
    DESK_SOUND, /* v2: uint32 event; toolkit menu and dialog events */
    DESK_FILE_DROP /* v2: copy flag, client-relative release x/y; Files only */,
    DESK_SYSTEM_QUERY, DESK_SYSTEM_INFO /* f1-25: explicit opt-in, v2 desktop performance sample */,
    /* f2-46: desktop-launched Terminal only, v2: serial, action (1 reboot, 2 off).
     * The client confirms first; desktop runs the existing close/flush/power path. */
    DESK_TERMINAL_POWER,
    /* f2-52: desktop-launched Graphics Demo only; query or one fixed sample.
     * No client coordinates, display grants or hardware commands. */
    DESK_GFX_QUERY, DESK_GFX_INFO, DESK_GFX_BENCH, DESK_GFX_RESULT,
    DESK_GFX_FRAME, DESK_GFX_PRESENTED, /* f2-59: bounded scene region and completion */
    DESK_DOS_FULLSCREEN /* desktop to DOS client, no payload */,
    DESK_SET_CURSOR, /* v2 client to desktop: uint32 shape, own client area only */
    /* v2 client to desktop, 8 bytes, no fds: uint32 disposition
     * (DESK_CLOSE_DECLINED, DESK_CLOSE_LATER, DESK_CLOSE_DOS_ACTIVE). G3:
     * no close deadline while the program answers PINGs (Windows 9x
     * WM_CLOSE); a program unresponsive for DESK_HUNG_NS gets the desktop's
     * "This program is not responding" dialog with End Task and Cancel. */
    DESK_CLOSE_ACK,
    DESK_GFX_QUERY_ENGINE, DESK_GFX_INFO_ENGINE, /* v1 generic engine payload, 256 bytes */
    DESK_JOYSTICK, DESK_JOYSTICK_RESULT /* v2 Control Panel broker, serial + 100-byte record (+ result on reply) */,
    /* fx-19 shell drag and drop (OLE DoDragDrop roles), version 2, no fds.
     * The data object is <personal directory>/files.drag (fm_drag_save); paths
     * never travel in messages. All u32 after the 4-byte header:
     * DRAG_BEGIN (desktop-launched Files to desktop): button (1 left,
     *   2 right), item count 1..4096; the desktop then owns the pointer.
     * DRAG_OVER (desktop to a Files target): serial, phase (0 enter/over or
     *   the 100 ms DragOver repeat, 1 leave), client x, y, keys (FM_KEY_*).
     * DRAG_STATUS (Files target to desktop): serial, effect (DROPEFFECT
     *   bits, one or none), allowed effects (mask).
     * DRAG_DROP (desktop to the Files target): serial, client x, y, effect.
     * DRAG_END (desktop to the Files source): effect performed (0 none).
     * ACCEPT_FILES (any v2 client to desktop): 0/1, DragAcceptFiles.
     * DROP_FILES (desktop to an accepting client): serial, client x, y;
     *   WM_DROPFILES, the v2 client reads the data object (du_drop_file).
     * G18 v3: ACCEPT_FILES has one 0/1 word; DROP_FILES has the three
     * words above plus one read-only 1024-wide XRGB surface grant containing
     * a u32 byte count and an independent X\n<type>/path\n snapshot. The
     * receiver owns the transferred descriptor until it copies the data. */
    DESK_DRAG_BEGIN, DESK_DRAG_OVER, DESK_DRAG_STATUS, DESK_DRAG_DROP, DESK_DRAG_END,
    DESK_ACCEPT_FILES, DESK_DROP_FILES,
    /* G3 end of session (WM_QUERYENDSESSION / WM_ENDSESSION), version 2,
     * no fds, all u32 after the 4-byte header:
     * QUERY_END_SESSION (desktop to client, 12 bytes): serial (nonzero),
     *   flags (DESK_ENDSESSION_*, the WM_QUERYENDSESSION lParam). The client
     *   answers once with SESSION_ANSWER; it may show its own save prompt
     *   first (answer ASKING, then AGREE or VETO when the user decides).
     *   A registered client that answers a PING sent after the query
     *   without answering it agrees, as DefWindowProc returns TRUE.
     * END_SESSION (desktop to client, 16 bytes): serial, ending (1: every
     *   program agreed, exit now without prompting; 0: the session goes
     *   on), flags. Sent only to clients that answered the query.
     * SESSION_ANSWER (client to desktop, 12 bytes): serial of the query,
     *   answer (DESK_SESSION_*). Serial 0 with AGREE, sent once after
     *   CREATE_WINDOW, registers the window for queries; the desktop never
     *   sends QUERY_END_SESSION or END_SESSION to an unregistered client
     *   (it agrees by default and gets CLOSE_REQUEST/CLOSED at the end). */
    DESK_QUERY_END_SESSION, DESK_END_SESSION, DESK_SESSION_ANSWER,
    /* G11B keeps main's allocated wire numbers; integration opcodes follow. */
    DESK_POWER_EVENT = 87,
    DESK_POWER_REPLY = 88,
    /* G5 one system clipboard owned by the desktop (Windows 98 clipboard
     * model; docs/design/system-clipboard.md), version 2, any client.
     * CLIPBOARD (client to desktop), u32 after the header: serial (nonzero,
     *   echoed), op (DESK_CLIP_QUERY..NAME), format, flags, byte count,
     *   owner token, name byte count, name (REGISTER only, 1..127 UTF-8).
     *   A PUT with bytes and without DELAYED carries one surface holding the
     *   bytes from offset 0 (desk_clip_dims); other requests carry none.
     * CLIPBOARD_EVENT (desktop to client): serial (0 unsolicited; WAIT:
     *   the waiting GET's), kind (DESK_CLIP_REPLY..WAIT), op answered
     *   (REPLY; WAIT: GET) or 0, signed
     *   result, format, byte count, sequence, owner token, item count,
     *   items: count u32 formats, or count name bytes for a NAME reply.
     *   A successful GET reply with bytes carries one read-only surface. */
    DESK_CLIPBOARD = 92, DESK_CLIPBOARD_EVENT = 93,
    DESK_DOS_CLIPBOARD = 94 /* v2 desktop to DOS window: u32 action 1 Mark, 2 Copy, 3 Paste, 4 toggle QuickEdit, 5 toggle Exclusive mode */,
    /* f7-14: the common present lease for native (v2) clients, with the v3
     * LEASE/LEASE_EVENT payloads after the 4-byte header (DESK_SHELL_VERSION).
     * LEASE (client to desktop, 20 bytes): action (0 release, 1 request),
     *   w, h, bpp. The focused window of the client is the lease window.
     * LEASE_EVENT (desktop to client, 76 bytes): the additive 72-byte v3
     *   event: state (0 refused/ended, 1 granted, 2 pending, 3 revoked),
     *   generation, w, h, bpp, token, fb-generation, mode, scale, source
     *   w/h/pitch/size/format, native w/h/bpp, signed error. The holder
     *   presents through W32_DISPLAY_FRAME or the render3d GPU copy with
     *   the token and fb-generation (ciuki_gl_present). */
    DESK_LEASE = 95, DESK_LEASE_EVENT = 96,
    /* fx-shell-gaps1: Files -> desktop, v2, no descriptors. Header followed
     * by u32 offset, total UTF-8 path bytes, folder (0 clear, 1 publish),
     * then 0..DESK_ARG_MAX raw bytes. Ordered chunks begin at offset zero;
     * only the complete canonical path is usable. Empty folder is Computer.
     * A clear has zero offset/total and no bytes.
     * FOLDER_OPEN uses the same chunks; the third word is a nonzero launch
     * serial. Opens a new Files window on the complete path, preserving the
     * sender's identity. Replies through TASK_RESULT (request LAUNCH). */
    DESK_FOLDER_PATH = 97, DESK_FOLDER_OPEN = 98,
    /* fx-pif DOS_POLICY (v2, a DOS window to the desktop, 20 bytes, no fds):
     * the program's Windows 98 PIF settings the desktop applies. u32 flags
     * (DESK_DOS_SAVER: the screen saver may start while the window has the
     * focus; DESK_DOS_EXCLUSIVE: Misc mouse "Exclusive mode", the pointer is
     * captured, clipped and hidden while it has the focus), the Windows
     * shortcut keys the desktop keeps (CIUKI_DOSVM_KEY_*; a cleared one is
     * routed to the window), the Program shortcut key (HOTKEYF virtual key |
     * modifiers << 8, 0 none: it switches to this window), and Run (0 normal,
     * 1 minimised, 2 maximised): before CREATE_WINDOW the window's first
     * state unless the launch named one; a later change minimises (1) or
     * places (2) the window once (the DOS Box states Minimised only after
     * typing its program's command). Sent before CREATE_WINDOW and after
     * every change. Only a desktop-launched DOS Box may send it. */
    DESK_DOS_POLICY = 99,
    /* fx-dosmode (DOS-9), version 2, client to desktop, no fds: the DOS Box
     * of a program whose MS-DOS mode is set asks for the MS-DOS mode session
     * instead of opening a window. u32 serial, u32 flags (DESK_DOS_MODE_WARN:
     * "Warn before entering MS-DOS mode"), u32 command bytes (1..96), the
     * printable ASCII command. Only a DOS Box the desktop launched may send
     * it (others get TASK_RESULT EPERM); the desktop warns, asks every program
     * (G3, a veto cancels) and performs the orderly physical-DOS restart.
     * v2.2 permits an empty command for the global prompt, and optionally
     * appends u32 original-profile-key length + ASCII bytes (1..96). The
     * profile identity is independent of the actual executable's FAT alias.
     * It may then append u32 explicit physical working-directory length +
     * ASCII bytes (1..96). The command and directory are physical DOS paths,
     * never DFV2 guest drive aliases, unless flags has DESK_DOS_MODE_GUEST
     * (fx-gap61 DOS-9): then they are the DOS window's own paths (C: the
     * user's CiukiDOS drive, D: this computer's C:), a program kept on the
     * CiukiDOS drive, which CiukiDOS mode serves as its own drive letter.
     * Earlier packet extents remain valid; older peers reject the longer
     * extent (and the new flag) instead of discarding them. */
    DESK_DOS_MODE = 100,
    /* Native v2, own window only, 8 bytes/no fds: DESK_NATIVE_* flags. */
    DESK_SET_WINDOW_FLAGS = 101,
    /* Control Panel capability query, serial plus touchpad record; no fds. 102/103 are the v3 cursor-file and text-caret opcodes in the same parse space. */
    DESK_TOUCHPAD_QUERY = 104, DESK_TOUCHPAD_RESULT = 105,
    /* fx-notify (docs/design/notifications.md): desktop notifications for
     * native clients, version 2, no fds; freedesktop Desktop Notifications
     * 1.2 semantics. All u32 after the 4-byte header.
     * NOTIFY (client to desktop, any window-owning client): serial (the
     *   client's own nonzero notification id), op (DESK_NOTIFY_*), then:
     *   HEAD: urgency (0 low, 1 normal, 2 critical), signed timeout ms (-1
     *     desktop default, 0 never, 1..600000), replaces (an earlier serial of
     *     this client, or 0), flags (DESK_NOTIFY_NOSOUND, _TRANSIENT), app
     *     bytes (0..31), icon bytes (0..47, a Tango name), category bytes
     *     (0..31), then the three UTF-8 strings. Starts a new draft.
     *   SUMMARY: bytes (1..63), UTF-8.
     *   BODY: offset, total (1..319), chunk bytes (1..DESK_NOTIFY_CHUNK),
     *     UTF-8 chunk; chunks arrive in order, line breaks allowed.
     *   ACTION: index (0..1), key bytes (1..23), label bytes (1..31), key, label.
     *   SHOW: no payload; posts the draft (Notify).
     *   CLOSE: no payload (CloseNotification of serial).
     * NOTIFY_EVENT (desktop to client): serial, kind (DESK_NOTIFY_ACTION_INVOKED
     *   or DESK_NOTIFY_CLOSED), value (ActionInvoked: action index, 255 for a
     *   click on the body; Closed: 1 expired, 2 dismissed, 3 closed by call,
     *   4 undefined), key bytes (0..23), key ("default" for the body). */
    DESK_NOTIFY = 106, DESK_NOTIFY_EVENT = 107,
    /* fx-owned-dialogs (docs/design/owned-windows.md): owned top-level
     * windows of a native (v2) client on its own channel, the Windows 98
     * DialogBox / MessageBox model (CreateWindowEx with an owner). Header
     * byte 3 of every v2 message names the window it concerns: 0 the
     * connection's main window, 1..DESK_OWNED_MAX an owned window.
     * OWNED_WINDOW (client to desktop, byte 3 = n, 12 or 20 bytes, no fds):
     *   owner (0 the main window, 1..DESK_OWNED_MAX an open owned window),
     *   style (DESK_V3_MODAL, DESK_V3_CONTEXTHELP, DESK_V3_POPUP for a
     *   frameless pop-up), optionally signed x, y: the window's top left in
     *   the owner's client coordinates (DialogBox template coordinates),
     *   instead of centring it on the owner. It reserves window n, which the
     *   client then creates with CREATE_WINDOW (byte 3 = n) and drives with
     *   DAMAGE, MOVE, SET_TITLE, SET_CURSOR, TEXT_CARET and CLOSE. The
     *   desktop sends that window's CONFIGURE, FOCUS, KEY, MOTION, BUTTON,
     *   PING, CLOSE_REQUEST, CLOSED and (DESK_V3_CONTEXTHELP) the empty
     *   DESK_V3_HELP of its "?" caption button with byte 3 = n. An owned window has no
     *   taskbar button, stays above its owner, is hidden while its owner is
     *   minimised, is centred on its owner in the work area when created,
     *   and closes with its owner; a modal one disables its owner (input to
     *   the owner activates it). A refused window gets CLOSED (byte 3 = n).
     * fx-owned-dialogs-2: the owner may be another owned window (a dialog of
     *   a dialog). DESK_OWNED_NOACTIVATE (with DESK_V3_POPUP) makes a pop-up
     *   that never takes the activation: menus, combo box lists, tooltips and
     *   What's This? text (Windows 98 shows them with SWP_NOACTIVATE; the
     *   owner keeps its active caption and the keyboard). A press on it is
     *   routed to it without activating it; a press anywhere outside it and
     *   outside its owner's client area sends it CLOSE_REQUEST (the menu
     *   loop's WM_CANCELMODE). The 28-byte form adds signed alt-x, alt-y:
     *   where the pop-up goes when it does not fit in the work area at x, y
     *   (a menu or list that opens upward or to the left, a tooltip above
     *   the pointer; TrackPopupMenuEx's exclusion rule); it is then clamped
     *   to the work area. Its CONFIGURE has 28 bytes: the v2.1 fields plus
     *   the signed x, y the desktop chose, in the owner's client coordinates.
     * fx-bc-ax8: style DESK_V3_TOOL (alone, or with DESK_V3_TOPMOST inherited
     *   from the owner) makes a persistent tool window: the WS_EX_TOOLWINDOW
     *   mini-frame of a floating control bar (MFC CMiniDockFrameWnd), small
     *   caption with Close only, never maximised. With x, y it opens there
     *   (the place where the bar was dropped, or its saved place). Its
     *   CONFIGURE has the 28-byte form too, and the desktop sends a committed
     *   CONFIGURE again when the user ends moving it, so that the program
     *   knows (and saves) where it is. */
    DESK_OWNED_WINDOW = 108,
    /* fx-bc-ax8 OWNED_CAPTION (desktop to client, byte 3 = n, empty): the
     * caption of owned tool window n was double-clicked (WM_NCLBUTTONDBLCLK
     * on HTCAPTION; a floating control bar docks again, CDockContext::
     * ToggleDocking). Tool windows are never maximised by it. */
    DESK_OWNED_CAPTION = 109,
    /* fx-bc-dospipe (AX-17): a DOS program in a native command line, as
     * Windows 98 COMMAND.COM runs one with the redirected standard handles of
     * its command line. Version 2, all u32 after the 4-byte header.
     * DOS_PIPE (the desktop-launched Terminal to desktop, three descriptors:
     *   the program's standard input (a pipe's read end), standard output and
     *   standard error (write ends)): serial (nonzero), flags (0), program
     *   bytes (1..DESK_ARG_MAX), argument bytes (0..DESK_DOS_PIPE_ARGS),
     *   directory bytes (0..DESK_DOS_PIPE_DIRECTORY), then the native absolute
     *   path of the .EXE or .COM, the DOS argument text (printable ASCII, no
     *   redirection or command separators) and the native working directory
     *   (empty: the program's folder). The desktop starts the DOS Box in its
     *   pipe mode with input and output as descriptors 0 and 1 and the error
     *   stream as descriptor 5, and answers TASK_RESULT(serial, DOS_PIPE, pid
     *   or -errno); after a pid it answers once more, when that DOS Box ends:
     *   TASK_RESULT(serial, DOS_PIPE_EXIT, status), the program's INT 21h/4Dh
     *   word (AL exit code, AH 0 normal, 1 Ctrl+C, 2 critical error, 3 TSR)
     *   or -errno when it did not run (-ENOENT, -ENOEXEC, -EINTR, -EIO).
     * DOS_PIPE_EXIT (that DOS Box to desktop, 8 bytes, no fds): s32 status,
     *   the same value; sent once, before the DOS Box closes. */
    DESK_DOS_PIPE = 110, DESK_DOS_PIPE_EXIT = 111,
    /* fx-dosfromwin: an MS-DOS program a Win32 or Win16 caller started, as
     * Windows 98 runs it in a VM window WINOLDAP stands for (Microsoft KB
     * Q83301). Sent only by the DOS agent (/System/Win32/dosagent.exe, the
     * process the caller waits on) over its Win32 desktop connection, v2 after
     * a v2 HELLO; other clients get -EPERM. Version 2, all u32 after the
     * 4-byte header: serial (nonzero), flags (DESK_DOS_RUN_*), show (the
     * caller's STARTUPINFO wShowWindow when STARTF_USESHOWWINDOW, else 1),
     * program bytes (1..DESK_ARG_MAX), argument bytes (0..DESK_DOS_PIPE_ARGS),
     * directory bytes (0..DESK_DOS_PIPE_DIRECTORY), then the program (an
     * absolute "X:\..." or native "/..." path of the .EXE, .COM, .BAT or
     * .PIF; with DESK_DOS_RUN_SHELL the interpreter's name), the DOS
     * argument text and the working directory (empty: the program's folder),
     * printable ASCII. With DESK_DOS_RUN_STDIO the message carries three
     * descriptors (standard input, output, error) and the DOS Box runs in
     * pipe mode, as for DOS_PIPE. Replies as for DOS_PIPE: TASK_RESULT(serial,
     * DOS_RUN, pid or -errno), then TASK_RESULT(serial, DOS_PIPE_EXIT, status)
     * when that DOS Box ends (the INT 21h/4Dh word, or -errno). */
    DESK_DOS_RUN = 112,
    /* fx-deskaccel round 2 SCROLL (client to desktop, v2 and v3, no fds, no
     * reply; DESK_SCROLL_BYTES after the header): the ScrollWindowEx/ScrollDC
     * hint, X11 CopyArea within one window. i32 x, y, w, h: a rectangle of
     * the sender's surface whose pixels now hold what the surface had at
     * (x - dx, y - dy); i32 dx, dy. The rectangle and its source lie inside
     * the surface, w and h are at least 1, |dx| and |dy| at most
     * DESK_SCROLL_MAX, (dx, dy) is not (0, 0); the desktop drops a client
     * that sends anything else. It is the damage of that rectangle (send no
     * DAMAGE for it) and tells the desktop to move the pixels it already
     * shows: rows the desktop proves equal to the surface are a screen-to-
     * screen copy, others are composed, so a stale or wrong hint costs time,
     * never pixels. Exposed parts outside the rectangle come with DAMAGE. */
    DESK_SCROLL = 118,
    /* fx-area-selftest AREATEST (v2 client to desktop, 24 bytes, no fds):
     * only the /Programs/areatest the desktop started for a trial request
     * (areatest_desk.c, docs/design/area-selftest.md); others get
     * AREATEST_RESULT -EPERM. u32 serial (nonzero), op (DESK_AT_*), a, b, c.
     * AREATEST_RESULT (desktop to that client, 20 + n bytes, no fds): serial,
     * op, signed result, byte count n (0..DESK_AT_PAYLOAD_MAX), n payload bytes
     * (u32 words or text, per op). 119 is DESK_V3_ABOUT_CLOSED (shared space). */
    DESK_AREATEST = 120, DESK_AREATEST_RESULT = 121,
    /* fx-gap61 w32r3 regional formats (v3, no window). REGIONAL (client to desktop, payload 52 bytes: u32
     * field index REG_* of sdk/libciuki/regional_model.h, then the value as 48 bytes, NUL padded): a Win32
     * program's SetLocaleInfo. The desktop that owns the profile's Settings\desktop.cfg checks the value
     * (reg_valid, reg_consistent), applies it to its resident settings, saves them (so its next save keeps
     * the value) and answers DESK_V3_RESULT(index=REGIONAL, 0 or -EINVAL / -EPERM). REGIONAL_CHANGED
     * (desktop to every v3 connection, payload u32 field index) follows each accepted change; USER32 posts
     * WM_SETTINGCHANGE with lParam "intl" to the process's top-level windows, as Windows does. */
    DESK_REGIONAL = 122, DESK_REGIONAL_CHANGED = 123,
    /* fx-gap61 w32r4 system-wide hot keys (v3, no window). HOTKEY (client to desktop, request token, 24 bytes):
     * u32 op (1 RegisterHotKey, 0 UnregisterHotKey), u32 window (the HWND, 0 for a thread hot key), u32 id,
     * u32 modifiers (MOD_ALT 1, MOD_CONTROL 2, MOD_SHIFT 4, MOD_WIN 8, MOD_NOREPEAT 0x4000), u32 virtual key
     * (1..254), u32 thread id. The desktop keeps one table for every connection (Wine 10.0 server/queue.c
     * register_hotkey): a key and modifier set another registration holds -> -EEXIST
     * (ERROR_HOTKEY_ALREADY_REGISTERED), the same window/id/thread -> replaced, unregister of an unknown one
     * -> -ENOENT (ERROR_HOTKEY_NOT_REGISTERED), table full -> -ENOMEM; answered with DESK_V3_RESULT(index=HOTKEY).
     * A connection's hot keys go with it. HOTKEY_PRESSED (desktop to the owning connection, 16 bytes): u32
     * window, u32 id, u32 lParam (modifiers | virtual key << 16), u32 thread id. A key press or autorepeat with
     * exactly those modifiers becomes the event instead of keyboard input (Wine queue_hotkey_message); the
     * release is delivered as usual; MOD_NOREPEAT drops autorepeats. Ctrl+Alt+Del is never a hot key. */
    DESK_HOTKEY = 124, DESK_HOTKEY_PRESSED = 125,
    /* fx-glwindow: hardware OpenGL in a window (the X.Org DRI1 drawable
     * model). v2, header then:
     * GPU_WINDOW (client to desktop, 28 bytes, no fds): u32 serial (nonzero),
     *   action (0 release; 1 request, or move/resize the region; 2 the client
     *   swapped its first frame on the GPU: the desktop publishes the visible
     *   boxes and stops presenting them from RAM), then x, y, width, height
     *   of the region in surface pixels (1; zero for 0 and 2). The region's
     *   surface pixels must be shown 1:1 (no scaled window).
     * GPU_WINDOW_EVENT (desktop to client, 32 bytes): u32 serial answered (0
     *   unsolicited: the region was withdrawn), state (0 refused or ended,
     *   1 granted), drawable handle, framebuffer generation, width, height,
     *   signed result. The client swaps with ciuki_gl_present_window
     *   (handle, generation); the kernel copies each frame only into the
     *   region's visible boxes, which the desktop republishes whenever the
     *   window moves, is covered, uncovered, minimised or restored. */
    DESK_GPU_WINDOW = 126, DESK_GPU_WINDOW_EVENT = 127,
    /* fx-sshchk round 5: WM_SETTINGCHANGE. SETTING_CHANGED (desktop to
     * program, no window, no fds, 12-byte payload): u32 section
     * (DESK_SETTING_*), u32 flags (DESK_SETTING_NOTIFY: a change, sent to
     * every v2 native window and v3 Win32 process; without it, the current
     * value, sent to each new native window), u32 value (SHELLSTATE: the
     * DESK_SHELLSTATE_* bits of the user's Folder Options, as the desktop
     * read them from HKCU\...\Explorer\Advanced, ShellState and
     * CabinetState; DESK_SHELLSTATE_KNOWN set when it could read them).
     * Files asks for the announcement with DESK_SETTINGS request
     * DESK_SETTINGS_SHELLSTATE after its Folder Options write the registry;
     * the desktop re-reads the store and, when the values changed, notifies.
     * libdeskui keeps the value for its Open/Save As and Browse For Folder
     * dialogs and counts the changes (du_setting_generation); USER32 posts
     * WM_SETTINGCHANGE (wParam 0, lParam the registry leaf "ShellState") to
     * the process's top-level windows, as ReactOS SHGetSetSettings
     * broadcasts after it writes the Explorer settings and as Microsoft's
     * WM_SETTINGCHANGE page describes ("the leaf node in the registry").
     * fx-sshchk round 6: also a v3 request from a Win32 program (windowless,
     * same 12 bytes, flags DESK_SETTING_NOTIFY, value 0) whose USER32
     * broadcast WM_SETTINGCHANGE for the section (HWND_BROADCAST, lParam
     * "ShellState" or the Explorer\Advanced key, or 0 with wParam 0): the
     * desktop re-reads the store and notifies the native windows only (the
     * Win32 top-level windows already had the broadcast); V3_RESULT 0, or
     * -EPERM without a shell, -EBUSY while a session query runs.
     * fx-sshchk round 7: one section per WM_SETTINGCHANGE topic a Win32
     * program can broadcast (Microsoft Learn, WM_SETTINGCHANGE; Environment
     * Variables), and WM_SYSCOLORCHANGE (SetSysColors), in both directions:
     * USER32 forwards the program's broadcast (request value: POLICY its
     * wParam, SPI the SystemParametersInfo action, else 0) and the desktop
     * tells the native windows; a change made on the native side (Regional
     * Settings, the wallpaper) reaches the Win32 windows as WM_SETTINGCHANGE
     * with the same topic. desk_setting_value_valid checks the value. */
    DESK_SETTING_CHANGED = 128,
    /* fx-sshchk round 8: SetSysColors for the whole session (Microsoft Learn,
     * SetSysColors: "sends a WM_SYSCOLORCHANGE message to all windows" and
     * "affects only the current session. The new colors are not saved when
     * the system terminates"; Wine 10.0 win32u/sysparams.c NtUserSetSysColors
     * writes them to the volatile registry key). v3, no window, no fds,
     * DESK_SYSCOLORS_BYTES payload: u32 set mask, u32 clear mask (bit n =
     * COLOR_* index n, 0..28; the masks are disjoint), then 29 u32 COLORREFs
     * (0x00BBGGRR) in index order, zero for an index not in the set mask.
     * Program to desktop: a request (V3_RESULT 0, or -EPERM without a shell,
     * during a session gate or a power transition). USER32 sets an index whose
     * new value differs from what the session showed before any SetSysColors
     * and clears one that returns to it, so a program that restores the colours
     * it read leaves no trace. The desktop keeps the resulting overlay for the
     * session only (never in desktop.cfg): it draws with it (frames, captions,
     * bars, the desktop colour), tells the native windows (DESK_SETTING_CHANGED
     * COLORS) and sends the overlay to every v3 connection. Desktop to program
     * (no request, clear mask 0): the whole overlay, sent after each change, to
     * each new v3 connection after HELLO and with every theme change; USER32
     * answers GetSysColor from it and, when it changed, sends WM_SYSCOLORCHANGE
     * to the process's top-level windows and repaints them. A durable change of
     * the appearance (Display Properties, a scheme, high contrast, a skin) or
     * the next session's settings end the overlay, as Display Properties
     * replaces every colour on Windows. */
    DESK_SYSCOLORS = 129,
    /* fx-mail round 3: Mail and News -> desktop, v2, no descriptors: a link the
     * user clicked in an HTML message, opened in the browser as Outlook Express
     * hands it to the default browser, of any length up to DESK_URL_OPEN_MAX
     * (a DESK_LAUNCH argument holds DESK_ARG_MAX bytes). Header followed by u32
     * offset, total URL bytes (1..DESK_URL_OPEN_MAX), launch serial (nonzero),
     * then 1..DESK_ARG_MAX printable ASCII bytes. Ordered chunks begin at
     * offset zero, as FOLDER_OPEN; only the complete URL is used, and only an
     * http or https URL with a host (apps/mail/attachment_open.h
     * mail_link_argument) starts NetSurf with it. Replies through TASK_RESULT
     * (request LAUNCH). Other programs get no reply.
     * fx-mail round 4: 133, not 130 (DESK_ACCESS_LISTENERS, fx-t23logs X1);
     * 131 DESK_V3_FOREGROUND and 132 DESK_V3_WINDOW_AT belong to fx-xprocwin.
     * tests/host/desk_opcode_unique.py fails when two opcodes share a number. */
    DESK_URL_OPEN = 133,
    /* fx-filesresident (docs/design/files-explorer-performance.md, round 7):
     * Files serves every folder window of the session from one resident
     * process, as Windows 98's single-instance Explorer does. The kernel
     * passes no message endpoint in a message (channel.c pipe_attachment),
     * so the process the desktop starts as the resident Files inherits its
     * host connection (DESK_FILES_HOST_FD) and DESK_FILES_SPARES window
     * channels (from DESK_FILES_SPARE_FD) and is told so by --host-fds.
     * The host connection carries only FOLDER_WINDOW, desktop to Files; the
     * desktop holds no client slot for it and learns the PID from the spawn.
     * FOLDER_WINDOW (desktop to the host connection, v2, no descriptors): a
     * new folder window on spare channel `spare`. Header followed by u32
     * offset, total argument bytes (0..DESK_FOLDER_WINDOW_MAX; 0: no
     * argument, My Computer, one chunk without bytes), launch serial
     * (nonzero, the same in every chunk), spare (0..DESK_FILES_SPARES-1,
     * the same in every chunk), then 0..DESK_ARG_MAX bytes: the program
     * arguments a spawned Files would have received after its name and
     * --channel-fd, each followed by one NUL. Ordered chunks begin at offset
     * zero, as FOLDER_OPEN. Files opens the window on that spare once the
     * arguments are complete, or closes the spare. A spare serves one
     * window. 134-137 are DESK_APPEARANCE_SPI and the fx-xprocwin v3 opcodes. */
    DESK_FOLDER_WINDOW = 140,
    /* Files-only canonical target, same chunks as FOLDER_OPEN. Opens the
     * parent with target selected. TASK_RESULT uses request LAUNCH. */
    DESK_FOLDER_SELECT = 141
};
#define DESK_FOLDER_WINDOW_MAX 2200u         /* two words of at most 1,039 path bytes, prefixes and NULs */
/* fx-filesresident: the resident Files inherits its host connection as DESK_FILES_HOST_FD and DESK_FILES_SPARES window
 * channels from DESK_FILES_SPARE_FD on (--host-fds=<host>,<first spare>,<count>). */
#define DESK_FILES_SPARES 8u
#define DESK_FILES_HOST_FD 4
#define DESK_FILES_SPARE_FD 5
#define DESK_URL_OPEN_MAX 2047u             /* the hosted view's URL limit (help_bridge.h CIUKI_HELP_URL_MAX) less its NUL */
#define DESK_SYSCOLORS_COUNT 29u            /* COLOR_SCROLLBAR (0) .. COLOR_GRADIENTINACTIVECAPTION (28) */
#define DESK_SYSCOLORS_MASK 0x1fffffffu
#define DESK_SYSCOLORS_BYTES 124u           /* set mask, clear mask, 29 COLORREFs */
#define DESK_SETTING_SHELLSTATE 1u   /* Folder Options (Explorer\Advanced, ShellState, CabinetState) */
#define DESK_SETTING_INTL 2u         /* fx-sshchk round 7: lParam "intl", the regional formats; value 0 */
#define DESK_SETTING_ENVIRONMENT 3u  /* lParam "Environment"; value 0. fx-sshchk round 8 (lead decision 2): a notification
                                      * only, as on Windows 98, whose environment comes from AUTOEXEC.BAT at start; no
                                      * registry environment store is re-read and new programs keep the session's block */
#define DESK_SETTING_POLICY 4u       /* lParam "Policy"; value wParam: 1 computer policy, 0 user policy. Round 8: a
                                      * notification only; CiukiOS keeps no policy cache to refresh */
#define DESK_SETTING_METRICS 5u      /* lParam "WindowMetrics" (Control Panel\Desktop\WindowMetrics); value 0 */
#define DESK_SETTING_COLORS 6u       /* WM_SYSCOLORCHANGE (a broadcast, the session's SetSysColors: DESK_SYSCOLORS); value 0 */
#define DESK_SETTING_SPI 7u          /* wParam a SystemParametersInfo action (1..0xFFFF), e.g. SPI_SETDESKWALLPAPER 20 */
#define DESK_SETTING_LAST 7u
#define DESK_SETTING_NOTIFY 1u
#define DESK_SPI_SETDESKWALLPAPER 20u
#define DESK_SPI_SETDESKPATTERN 21u
#define DESK_SHELLSTATE_SHOW_HIDDEN 0x01u
#define DESK_SHELLSTATE_HIDE_SYSTEM 0x02u
#define DESK_SHELLSTATE_HIDE_EXTENSIONS 0x04u
#define DESK_SHELLSTATE_ATTRIBUTES 0x08u
#define DESK_SHELLSTATE_SINGLE_CLICK 0x10u
#define DESK_SHELLSTATE_SEPARATE_WINDOWS 0x20u
#define DESK_SHELLSTATE_PLAIN_NTFS 0x40u
#define DESK_SHELLSTATE_KNOWN 0x80000000u
#define DESK_SHELLSTATE_VALUES 0x8000007fu
/* fx-sshchk round 7: the value a DESK_SETTING_CHANGED record may carry for its section. */
static inline int desk_setting_value_valid(unsigned section, unsigned value)
{
    switch (section) {
    case DESK_SETTING_SHELLSTATE: return !(value & ~DESK_SHELLSTATE_VALUES);
    case DESK_SETTING_POLICY: return value <= 1u;
    case DESK_SETTING_SPI: return value >= 1u && value <= 0xffffu;
    case DESK_SETTING_INTL: case DESK_SETTING_ENVIRONMENT: case DESK_SETTING_METRICS: case DESK_SETTING_COLORS: return !value;
    default: return 0;
    }
}
#define DESK_HOTKEYS 64u
#define DESK_REGIONAL_FIELDS 26u /* REG_FIELDS of sdk/libciuki/regional_model.h (checked in client.c) */
/* AREATEST operations (areatest_desk.c):
 * STATS: payload the compositor's cumulative counters as u64 pairs (low,
 *   high): frames, composite_ns, present_ns, accel_copies, lfb_bytes,
 *   damage_px, copy_bytes; result 0.
 * MENU: a = menu kind (0 the Start menu, else the SH_MENU_* kind a SUBMENU
 *   entry names), b = entry index; result = entries in that menu; payload
 *   "label\ticon\taction\targ\tflags\thash16\thash32\tclass" (hashes: FNV-1a
 *   of the pixels the menu draws, 0 without an icon; class "generic" when
 *   the picture is the default program icon, "document" for a file shown
 *   with its type's icon, else "own", fx-areafix1).
 * FRAMES: starts the frame-test script (selftest_frames.h); result 0, then
 *   one unsolicited AREATEST_RESULT (serial of the request, op FRAMES) with
 *   the script's figures in the compact form of apps/areatest/model.h
 *   at_frames_compact ("complete=C full=... move_bytes=...", fx-areafix1).
 * WINDOW: a = window id; payload u32 pid, first-frame ms after launch
 *   (UINT32_MAX none), ms since the last frame, frames received, flags
 *   (1 unresponsive, 2 minimized, 4 closing, 8 focused, 16 maximized,
 *   32 topmost, 64 blocked by a modal window, 128 hidden by its program:
 *   fx-q3tab, set with 2), then (fx-areashots)
 *   i32 x, y, w, h: the window's frame with its drop shadow in screen
 *   coordinates (desk_outer), the rectangle of its screenshot (36 bytes),
 *   then (fx-areafix1) ms since the last frame that was not a caret blink
 *   (caret_damage.h), caret blinks received, and ms the latest PING has
 *   waited for its PONG (0 when answered): 48 bytes, then (fx-areafix2)
 *   the number of unrelated windows shown above it that overlap it (not
 *   its process's, nor in its owner chain), the topmost one's window id and
 *   process: 60 bytes (a reader of the first 20, 36 or 48 still works).
 * KEY: a = CIUKI_CONSUMER_* volume/brightness action, pressed and released
 *   through the desktop's own handler; payload u32 volume, muted,
 *   brightness index before, the same after, mixer state; result 0 or -errno.
 * STANDBY: the Shut Down dialog's Stand by (want_standby 1); -ENOTSUP when
 *   the machine cannot stand by.
 * INPUT: a = CIUKI_INPUT_KEY, b = key code (1..767, the kernel's input
 *   codes), c = 1 press, 0 release, 2 repeat; or (fx-t23verify) a =
 *   CIUKI_INPUT_TEXT, b = the character (1..127) the kernel's keyboard path
 *   sends after a press (i8042.c key_emit), c = 0. The event goes through
 *   desk_input as a keyboard's would (the kernel's trusted secure attention
 *   is not reachable this way); a TEXT after a key the shell consumed is
 *   dropped there, as the keyboard's is.
 * MENU_SHOW (fx-areashots): a = depth (0..4) in the low byte, or 0xff to close,
 *   and the expected menu kind of the last level (the census named it) in the
 *   bits above (a >> 8); b = the SUBMENU entry indices of levels 0 and 1, c =
 *   those of levels 2 and 3 (16 bits each, the lower level in the low half).
 *   Opens the real Start menu and the chain of submenus down to that menu,
 *   for the screenshot; depth 0 is the Start menu alone; 0xff closes it.
 *   Result: the open levels, -ENOENT when the live menu differs from the
 *   census, -EINVAL for a bad depth or kind, -EBUSY while the machine powers
 *   down.
 * END_TASK_DIALOG (fx-q3stab): the shell's open End Task dialog, "This
 *   program is not responding" or the MS-DOS program warning (one at a
 *   time); a, b, c unused (0). Result 0, or -ENOENT when none is open.
 *   Payload DESK_AT_END_TASK_BYTES: u32 kind (DESK_AT_HANG_NOT_RESPONDING,
 *   DESK_AT_HANG_DOS), session (1: asked for the end of the session),
 *   process the dialog names, that program's window id (0 none), the
 *   dialog's window id (0: shown on the session-end card, no window),
 *   flags (DESK_AT_WINDOW_FOCUSED while the dialog holds the focus), the
 *   input code of the End Task (Yes) button's mnemonic letter in the
 *   current language (0 none or no window), then i32 x, y, w, h of that
 *   button in screen coordinates (0 without a window). That key pressed
 *   through INPUT while the dialog holds the focus is the button: the
 *   process is terminated, as Windows 98's End Task does.
 * DESKTOP (fx-t23verify): a = 0 the desktop's inline name editor: payload
 *   u32 flags (DESK_AT_DESKTOP_EDITING while the editor of a Desktop folder
 *   item is open, DESK_AT_DESKTOP_MENU while a desktop menu is open), then
 *   the Desktop folder's path, the name of the item being edited and the
 *   editor's text, each NUL-terminated (cut to fit DESK_AT_PAYLOAD_MAX);
 *   a = 1 opens the desktop background's own menu as Shift+F10 on the
 *   desktop does with nothing selected (the focus goes to the desktop and
 *   the icon selection is cleared first; nothing is drawn by the test).
 *   Result 0, -ENODEV without a shell or a Desktop folder, -EBUSY while the
 *   machine powers down or a desktop operation runs. */
enum { DESK_AT_STATS = 1, DESK_AT_MENU, DESK_AT_FRAMES, DESK_AT_WINDOW, DESK_AT_KEY, DESK_AT_STANDBY, DESK_AT_INPUT, DESK_AT_MENU_SHOW, DESK_AT_END_TASK_DIALOG,
       DESK_AT_DESKTOP, DESK_AT_POINTER, DESK_AT_TARGET, DESK_AT_OBSERVE, DESK_AT_RELOAD, DESK_AT_SCOPE,
       DESK_AT_TERMINATE, DESK_AT_LAST = DESK_AT_TERMINATE };
/* TERMINATE a=pid, b=c=0: forced cleanup of a self-test launch after its
 * quit failed. Uses the desktop's existing termination authority;
 * only authenticated selftest clients may request it. No window required. */
/* Private trial operations: POINTER a=0 move to pixels b,c; a=1/2 left/right
 * button b=0/1 (logical buttons, physical swap accounted for at injection).
 * TARGET a=at_pointer_target b=window c=client x | y<<16; returns i32 x,y.
 * OBSERVE b=window: read-only start/taskbar/tooltip/cursor/flash state (text).
 * All operations retain the selftest-client authorization gate. */
#define DESK_AT_DESKTOP_EDITING 1u
#define DESK_AT_DESKTOP_MENU 2u
#define DESK_AT_PAYLOAD_MAX DESK_ARG_MAX
#define DESK_AT_WINDOW_UNRESPONSIVE 1u
#define DESK_AT_WINDOW_MINIMIZED 2u
#define DESK_AT_WINDOW_CLOSING 4u
#define DESK_AT_WINDOW_FOCUSED 8u
#define DESK_AT_WINDOW_MAXIMIZED 16u
#define DESK_AT_WINDOW_TOPMOST 32u
#define DESK_AT_WINDOW_BLOCKED 64u
#define DESK_AT_WINDOW_HIDDEN 128u   /* fx-q3tab: hidden by its program (MINIMIZED is set too) */
/* fx-areafix item 3: the window is served by a resident host process that
 * outlives it (the session's resident Files, like a Windows 98 folder window
 * in Explorer's process): closing the window does not end that process. */
#define DESK_AT_WINDOW_RESIDENT 256u
/* fx-areafix item 5: INPUT's reply payload (one word): the event met a
 * sleeping display, woke it and reached no program; the desktop released
 * every held key and button (RESYNC). 0 delivered. */
#define DESK_AT_INPUT_CONSUMED 1u
#define DESK_AT_HANG_NOT_RESPONDING 1u
#define DESK_AT_HANG_DOS 2u
#define DESK_AT_END_TASK_BYTES 44u
#define DESK_SCROLL_BYTES 24u
#define DESK_SCROLL_MAX 32767
#define DESK_DOS_RUN_STDIO 1u   /* three descriptors: the caller's redirected standard handles */
#define DESK_DOS_RUN_SHELL 2u   /* the program is the command interpreter: run the DOS session's own */
#define DESK_DOS_RUN_FLAGS 3u
#define DESK_DOS_PIPE_ARGS 125u      /* the DOS command tail (PSP:80h) holds 126 bytes with its CR */
#define DESK_DOS_PIPE_DIRECTORY 96u
#define DESK_DOS_PIPE_FD 5           /* the DOS Box's descriptor for the requester's standard error */
#define DESK_OWNED_MAX 32u
#define DESK_OWNED_NOACTIVATE 64u
#define DESK_OWNED_STYLES (DESK_V3_POPUP|DESK_V3_TOOL|DESK_V3_MODAL|DESK_V3_CONTEXTHELP|DESK_OWNED_NOACTIVATE|DESK_V3_TIP)
/* An owned window's style shares c->v3_style with the v3 bits: no owned-only
 * bit may mean anything to the v3 frame code, and no v3 frame bit may be
 * accepted for an owned window (fx-sfix-r7). */
_Static_assert((DESK_OWNED_NOACTIVATE&DESK_V3_STYLES)==0u,"owned-window bits overlap the v3 style bits");
_Static_assert((DESK_OWNED_STYLES&(DESK_V3_POPUP_BITS|DESK_V3_DESKTOP|DESK_V3_TOPMOST))==0u,"owned styles carry no v3 frame bit");
#define DESK_NOTIFY_HEAD 1u
#define DESK_NOTIFY_SUMMARY 2u
#define DESK_NOTIFY_BODY 3u
#define DESK_NOTIFY_ACTION 4u
#define DESK_NOTIFY_SHOW 5u
#define DESK_NOTIFY_CLOSE 6u
#define DESK_NOTIFY_NOSOUND 1u
#define DESK_NOTIFY_TRANSIENT 2u
#define DESK_NOTIFY_FLAGS 3u
#define DESK_NOTIFY_CHUNK 160u
#define DESK_NOTIFY_ACTION_INVOKED 1u
#define DESK_NOTIFY_CLOSED 2u
#define DESK_NOTIFY_APP_MAX 31u
#define DESK_NOTIFY_ICON_MAX 47u
#define DESK_NOTIFY_CATEGORY_MAX 31u
#define DESK_NOTIFY_SUMMARY_MAX 63u
#define DESK_NOTIFY_BODY_MAX 319u
#define DESK_NOTIFY_KEY_MAX 23u
#define DESK_NOTIFY_LABEL_MAX 31u
#define DESK_NOTIFY_TIMEOUT_MAX 600000
#define DESK_DOS_SAVER 1u
#define DESK_DOS_EXCLUSIVE 2u
#define DESK_DOS_FLAGS 3u
#define DESK_DOS_MODE_WARN 1u
#define DESK_DOS_MODE_GUEST 2u /* fx-gap61 DOS-9: DOS-window paths */
enum desk_clip_op { DESK_CLIP_QUERY = 1, DESK_CLIP_EMPTY, DESK_CLIP_PUT, DESK_CLIP_CLOSE,
                    DESK_CLIP_GET, DESK_CLIP_WATCH, DESK_CLIP_REGISTER, DESK_CLIP_NAME, DESK_CLIP_OPEN, DESK_CLIP_RELEASE, DESK_CLIP_DISPLAY, DESK_CLIP_DISPLAY_REPLY };
/* fx-explorerperf round 4: WAIT (desktop to the requester of a GET that waits for an asynchronous render, below):
 * serial = that GET's, op GET, format; no reply limit of the requester's own from then on. */
enum desk_clip_kind { DESK_CLIP_REPLY = 1, DESK_CLIP_RENDER, DESK_CLIP_CHANGED, DESK_CLIP_DESTROY, DESK_CLIP_DISPLAY_EVENT, DESK_CLIP_WAIT };
#define DESK_CLIP_DELAYED 1u   /* PUT: SetClipboardData(format, NULL); owner only, no bytes */
#define DESK_CLIP_RENDERED 2u  /* PUT: the owner's answer to RENDER; zero bytes declines */
/* PUT, fx-explorerperf round 4: the owner's answer to RENDER that it renders this delayed format asynchronously (a
 * shell data object extracting files when asked, IDataObject::GetData). No bytes; owner only, no OPEN needed (as
 * RENDERED). A GET of the format then waits without DESK_CLIP_RENDER_NS until a RENDERED PUT gives the data, a
 * zero-byte RENDERED PUT declines it (the GET answers -ENOENT; round 6: the format stays listed, as Windows keeps it after a
 * WM_RENDERFORMAT that renders nothing, and the next GET asks the owner again) or the owner goes. */
#define DESK_CLIP_RENDERING 4u
#define DESK_CLIP_OWNER 1u     /* QUERY reply flags in byte count: the clipboard has an owner */
#define DESK_CLIP_MINE 2u      /* ... and it is the caller */
#define DESK_CLIP_NAME_MAX 127u
#define DESK_CLIP_LIST_MAX 48u
#define DESK_CLIP_FORMATS_MAX 32u              /* stored formats */
#define DESK_CLIP_NAMES_MAX 256u               /* registered formats */
#define DESK_CLIP_ITEM_MAX 16777216u           /* one format: the surface limit */
#define DESK_CLIP_BYTES_MAX 16777216u          /* all stored formats */
/* fx-explorerperf round 5 (lead decision 2: follow Windows): an owner that does not answer a RENDER (WM_RENDERFORMAT)
 * is waited for as long as Windows waits: "Thirty seconds is the longest the clipboard manager will wait for the
 * clipboard data to be rendered" (Raymond Chen, The Old New Thing, 2022-06-09, "How can I wait more than 30 seconds for
 * a delay-rendered clipboard format to become rendered?"). No limit once the owner answers RENDERING (round 4); a
 * runtime whose owner returns without rendering declines at once (a zero-byte RENDERED PUT), as GetClipboardData
 * returns then. A requester's own reply limit: DESK_CLIP_REPLY_NS for what the desktop answers at once,
 * DESK_CLIP_GET_REPLY_NS for a GET or DISPLAY, which may wait for the render. */
#define DESK_CLIP_RENDER_NS 30000000000ull
#define DESK_CLIP_REPLY_NS 3000000000ull
#define DESK_CLIP_GET_REPLY_NS (DESK_CLIP_RENDER_NS + DESK_CLIP_REPLY_NS)
/* Windows clipboard format ids (Winuser.h). */
#define DESK_CF_TEXT 1u
#define DESK_CF_BITMAP 2u
#define DESK_CF_METAFILEPICT 3u
#define DESK_CF_SYLK 4u
#define DESK_CF_DIF 5u
#define DESK_CF_TIFF 6u
#define DESK_CF_OEMTEXT 7u
#define DESK_CF_DIB 8u
#define DESK_CF_PALETTE 9u
#define DESK_CF_PENDATA 10u
#define DESK_CF_RIFF 11u
#define DESK_CF_WAVE 12u
#define DESK_CF_UNICODETEXT 13u
#define DESK_CF_ENHMETAFILE 14u
#define DESK_CF_HDROP 15u
#define DESK_CF_LOCALE 16u
#define DESK_CF_DIBV5 17u
#define DESK_CF_OWNERDISPLAY 0x80u
#define DESK_CF_DSPTEXT 0x81u
#define DESK_CF_PRIVATEFIRST 0x200u
#define DESK_CF_PRIVATELAST 0x2ffu
#define DESK_CF_REGISTERED 0xc000u
#define DESK_CLIP_PREFERRED_DROPEFFECT "Preferred DropEffect" /* l10n-ignore */
struct desk_clip_wire {
    uint32_t serial;
    uint32_t op;
    uint32_t kind;
    uint32_t format;
    uint32_t flags;
    uint32_t bytes;
    uint32_t token;
    uint32_t sequence;
    uint32_t count;
    int32_t result;
    union {   /* formats: QUERY reply; name: REGISTER request, NAME reply */
        uint32_t formats[DESK_CLIP_LIST_MAX];
        char name[DESK_CLIP_NAME_MAX + 1];
    };
};
#define DESK_ENDSESSION_CLOSEAPP 0x00000001u   /* lParam bits, as WinUser.h */
#define DESK_ENDSESSION_CRITICAL 0x40000000u
#define DESK_ENDSESSION_LOGOFF 0x80000000u
#define DESK_ENDSESSION_FLAGS 0xc0000001u
#define DESK_SESSION_VETO 0u      /* WM_QUERYENDSESSION returned FALSE (the user cancelled) */
#define DESK_SESSION_AGREE 1u     /* TRUE: data saved or discarded by the user */
#define DESK_SESSION_ASKING 2u    /* the program shows its own prompt; the session waits */
#define DESK_SESSION_DOS_ACTIVE 3u /* a DOS window whose program is running: "cannot shut down automatically" */
#define DESK_SESSION_ANSWERS 4u
/* CLOSE_ACK dispositions (v2): 0 declined (the user cancelled the program's
 * own prompt), 1 the program asks the user and closes later (no deadline
 * while it keeps answering PINGs), 2 a DOS window whose program is running
 * (the desktop shows the Windows 98 "cannot shut down this program
 * automatically" warning). V3 accepts 0 and 1 only. */
#define DESK_CLOSE_DECLINED 0u
#define DESK_CLOSE_LATER 1u
#define DESK_CLOSE_DOS_ACTIVE 2u
#define DESK_DRAG_FILE "/system/settings/files.drag"   /* profile-less sessions; else <personal directory>/files.drag (fx-settings-save-2) */
#define DESK_DRAG_ITEMS 4096u
#define DESK_SETTINGS_RELOAD 1u   /* re-read /system/settings/desktop.cfg and apply it */
#define DESK_SETTINGS_DISPLAY 3u /* VBE mode id in value[0]; value[1..2]=0; desktop persists after frame */
#define DESK_SETTINGS_MASTER 2u   /* set the master volume: left, right 0..100, mute 0/1 */
#define DESK_SETTINGS_SOUND_RELOAD 4u
#define DESK_SETTINGS_SOUND_TEST 5u /* values[0]: event index */
#define DESK_SETTINGS_AUDIO_TEST 6u /* full tone accepted: asynchronous TASK_RESULT */
#define DESK_WINDOW_UNRESPONSIVE 1u
#define DESK_WINDOW_MINIMIZED 2u
#define DESK_WINDOW_FOCUSED 4u
#define DESK_WINDOW_INTERNAL 8u
#define DESK_WINDOW_CLOSING 16u
/* fx-q3tab: the window is hidden by its program (ShowWindow SW_HIDE, or
 * created without WS_VISIBLE); MINIMIZED is set with it, as before, so a
 * reader that only asks "is it on the screen" is unchanged. A hidden window
 * has no taskbar button, is not in the Alt+Tab list and is never activated
 * by the desktop: SWITCH_TO answers -EACCES for it (Raymond Chen, "Which
 * windows appear in the Alt+Tab list?"; Wine 10.0 win32u/window.c
 * can_activate_window requires WS_VISIBLE). */
#define DESK_WINDOW_HIDDEN 32u
#define DESK_WINDOW_FLAGS 63u
struct desk_lease_tuple {
    uint32_t token, generation, mode, scale;
    struct ciuki_present_surface surface;
    uint32_t native_width, native_height, native_bpp;
};
struct desk_packet {
    struct ciuki_joystick_control joystick;
    struct desk_lease_tuple lease;
    unsigned opcode;
    uint32_t generation, owner, owner_generation, style, scale;
    int32_t x, y;
    uint32_t width, height, serial, focused;
    char title[DESK_TITLE_MAX + 1];   /* also WINDOW_INFO title and LAUNCH name */
    char argument[DESK_ARG_MAX + 1];  /* LAUNCH: optional single program argument (empty when absent) */
    char tooltip[128]; /* G18 tray tooltip (UTF-8 bytes) */
    struct ciuki_input_event event;
    uint32_t window_id, pid, flags, index, count, request;
    int32_t result;
    uint32_t values[3];               /* SETTINGS: left/right/mute or mode id/0/0 */
    uint32_t min_width, min_height, max_width, max_height, step_width, step_height;
    uint64_t performance[9]; /* frames, damage px, presents, LFB bytes, composite,
                             * present, input, max input lag (all ns), interval ns */
    struct ciuki_accel_info accelerator;
    struct ciuki_display_engine_info engine;
    uint32_t bpp;
    uint64_t benchmark[3]; /* destination bytes, elapsed ns, completed kernel ops */
    uint32_t source_w, source_h, damage_x, damage_y, damage_w, damage_h;
    uint32_t ui_x, ui_y, ui_w, ui_h;
    uint32_t resize_serial; /* optional GFX_FRAME replacement attachment */
    uint64_t completed_ns, next_frame_ns;
    uint32_t timing_serial,render_us,submit_us,wait_us; /* optional 84-byte FRAME */
    uint32_t input_settings[DESK_INPUT_VALUES];
    uint8_t appearance[DESK_APPEARANCE_PART_BYTES];
    uint32_t appearance_serial;
    uint32_t appearance_part;
    uint64_t convert_ns,copy_ns,slot_ns,refresh_ns; /* optional 64-byte PRESENTED */
    int attachment_fd; /* owned immutable DROP_FILES snapshot, -1 when absent */
    struct desk_clip_wire clip; /* G5 CLIPBOARD / CLIPBOARD_EVENT */
    int clipboard_fd; /* v3 GET reply only; receiver closes it */
    struct ciuki_touchpad_settings touchpad;
    char profile_key[97]; /* v2.2 DOS_MODE tail: original per-program identity */
    char startup_directory[97]; /* optional physical DOS_MODE Start in; DOS_PIPE: native working directory */
    /* fx-bc-dospipe DOS_PIPE reuses argument (native program path), tooltip
     * (DOS argument text) and startup_directory; result carries DOS_PIPE_EXIT. */
    struct ciuki_desktop_placement placement;
    uint32_t placement_version;
    uint32_t owned; /* fx-owned-dialogs: v2 header byte 3, the owned window (0 the main window) */
    uint32_t access_event[7];
    int32_t scroll_dx, scroll_dy; /* fx-deskaccel SCROLL: x, y, width, height carry its rectangle */
    struct ciuki_user_input thread_input;
};
int desk_utf8_valid(const uint8_t *, unsigned);
/* fx-notify: one native notification as DESK_NOTIFY messages (HEAD,
 * SUMMARY, BODY chunks, ACTIONs, SHOW) in out[], at most
 * DESK_NOTIFY_MESSAGES; returns the count, or -EINVAL when a field is out
 * of range. version: DESK_SHELL_VERSION for libdeskui clients. */
#define DESK_NOTIFY_MESSAGES 8u
struct desk_notify_request {
    uint32_t serial, replaces, urgency, flags;
    int32_t timeout_ms;
    const char *app, *icon, *category, *summary, *body;
    unsigned action_count;
    const char *action_key[2], *action_label[2];
};
int desk_notify_messages(const struct desk_notify_request *, struct ciuki_message out[DESK_NOTIFY_MESSAGES]);
void desk_v3_message(struct ciuki_message *, unsigned op, unsigned payload,
                     uint32_t request, uint32_t id, uint32_t generation);
uint32_t desk_get32(const uint8_t *p);
void desk_put32(uint8_t *p, uint32_t v);
void desk_message(struct ciuki_message *m, unsigned opcode, unsigned length);
int desk_launch_message(struct ciuki_message *m, uint32_t serial, const char *name, const char *argument);
void desk_event_message(struct ciuki_message *m, unsigned opcode,
                        const struct ciuki_input_event *e);
/* Surface info is required for CREATE and DAMAGE (the attachment on a swap). */
int desk_parse(const struct ciuki_message *m, int from_client,
               const struct ciuki_surface_info *surface, struct desk_packet *out);
int desk_surface_valid(const struct ciuki_surface_info *s);
/* G5: encode a clipboard request (client) or event (desktop) for protocol
 * version 2 or 3 (v3: window 0, generation 0, request token = serial for a
 * request); fd < 0 for none. Returns 0, or -EINVAL when desk_parse would
 * refuse the message. */
int desk_clip_message(struct ciuki_message *, unsigned version, int client,
                      const struct desk_clip_wire *, int fd);
/* Surface geometry carrying n clipboard bytes from offset 0. */
void desk_clip_dims(uint32_t n, uint32_t *width, uint32_t *height);
#endif
