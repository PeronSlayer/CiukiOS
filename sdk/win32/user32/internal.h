/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef U32_INTERNAL_H
#define U32_INTERNAL_H
#include "../../../apps/libdeskui/v3.h"
#include <w32/server.h>
#include <w32/teb_thread.h>
#include <w32/user_surface.h>
/* Private display format query for GDI: width, height, bpp and three RGB masks. */
BOOL W32API w32_user_display_format(DWORD *);
#include "../../../apps/desktop/appearance.h"
void u32_appearance_load(const char *);
/* fx-xprocwin round 4 (lead decision 1): the desktop's record with its DESK_INPUT_SKIN_CAPTION flag. */
void u32_appearance_load_caption(const char *, BOOL skin_caption);
/* The frame of a captioned top-level window, as the desktop draws it at the scheme's dpi (appearance.h
 * ap_caption_frame); 3 and 24 without an appearance. Changes reach the windows through U32_REFRAME. */
void u32_caption_frame(int *border, int *band);
/* fx-xprocwin round 5: the record's dpi that frame was computed at (96 without a record). */
int u32_caption_dpi(void);
void u32_contrast_load(DWORD,unsigned,BOOL);
BOOL u32_clip_call(UINT, HWND, UINT, DWORD, const void *, DWORD, struct w32r_reply *, void *, DWORD);
void u32_clip_event(const struct desk_packet *);
BOOL u32_clip_rpc(struct desk_clip_wire *,const void *,struct desk_clip_wire *,void **);
void u32_clip_display_event(const struct desk_packet *);
int u32_clip_display_send(HWND,UINT,WPARAM,LPARAM,LRESULT *);
BOOL u32_clip_display_blit(HDC,const void *,DWORD,const RECT *);
BOOL u32_clip_rendering(void);
BOOL u32_clip_has_delayed(void);
BOOL u32_clip_handle_format(UINT);
void u32_clip_handle_free(UINT,HANDLE);
void *u32_clip_handle_pack(UINT,HANDLE,DWORD *);
HANDLE u32_clip_handle_unpack(UINT,const uint8_t *,DWORD);
HANDLE u32_clip_handle_synth(UINT,UINT,const uint8_t *,DWORD);
void u32_clip_abandon(DWORD);
void u32_clip_rpc_cleanup(DWORD);
void u32_frame_clip_cleanup(DWORD);
void u32_clip_render_all(HWND, BOOL);
/* fx-bc-w32q round 4: windows per process, top-level and child. Windows 98
 * keeps window structures in USER's 32-bit heap and programs keep hundreds
 * of top-level windows; 512 holds the desktop's 256-window minimum with as
 * many children. Each entry is about 3 KiB (1.5 MiB per process). */
#define U32_WINDOWS 512
#define U32_MESSAGE ((HWND)(intptr_t)-3) /* HWND_MESSAGE, no desktop surface */
/* fx-inst-engines: the Windows class table holds thousands of classes (atoms 0xC000-0xFFFF); the
 * Unreal Tournament setup alone registers one per WWindow subclass and asserted when a 65th failed. */
#define U32_CLASSES 512
#define U32_THREADS 64
#define U32_TIMERS 128
#define U32_RECTS 64
#define U32_DESTROY 0x7fffffffu /* private, same-process sent request */
/* fx-wormsauto: private, cross-process notify: activate this top-level
 * window for SetForegroundWindow called in another process (Wine 10.0
 * WM_WINE_SETACTIVEWINDOW). */
#define U32_FOREGROUND 0x7ffffffeu
LRESULT u32_foreground_request(HWND h);
void u32_foreground_state(const struct desk_packet *p); /* fx-xprocwin round 2 */
BOOL u32_foreground_spi(UINT action, void *value, UINT flags);
void u32_window_at_answer(const struct desk_packet *p); /* fx-xprocwin round 2: WindowFromPoint */
void u32_menu_mode(BOOL on, HWND owner); /* fx-xprocwin round 3: DESK_FG_MENU, never waits */
/* fx-xprocwin: private, cross-process requests to a window's thread (Wine
 * 10.0 WM_WINE_SHOWWINDOW, WM_WINE_ENABLEWINDOW, WM_WINE_SETWINDOWLONG);
 * no pointer, so a notify carries them as well (foreign.c). */
#define U32_SHOWWINDOW 0x7ffffffdu
#define U32_ENABLE 0x7ffffffcu
#define U32_SETLONG 0x7ffffffbu
#define U32_GETLONG 0x7ffffffau /* fx-xprocwin round 2: GWL_USERDATA and the extra bytes */
#define U32_FOREIGN_REQUEST(m) ((m) >= U32_GETLONG && (m) <= U32_SHOWWINDOW)
/* fx-xprocwin round 4: private, same-process notify: the caption frame changed
 * (u32_caption_frame); the window keeps its rectangle, as the desktop keeps its
 * frame, and its client area follows (SetWindowPos SWP_FRAMECHANGED).
 * fx-xprocwin round 5: wParam the old frame (border | band << 16), lParam 1
 * when the text size (dpi) changed: the window keeps its client area and the
 * frame grows or shrinks around it (system.c caption_frame_refresh). */
#define U32_REFRAME 0x7ffffff9u
LRESULT u32_reframe(HWND h, WPARAM old_frame, LPARAM keep_client);
HWND u32_set_active(HWND h, BOOL flash); /* fx-xprocwin round 4: SetActiveWindow is u32_set_active(h, 0) */
struct u32_window;
BOOL u32_dcs_movable(struct u32_window *root);
void u32_dcs_retarget(struct u32_window *root);
#define U32_PTR(x) ((DWORD)(uintptr_t)(x))
struct u32_region {
  RECT r[U32_RECTS];
  UINT n;
};
struct u32_class {
  ATOM atom;
  WNDCLASSEXA c;
  char name[256];
  uint8_t *extra;
  UINT refs;
  BOOL unicode;   /* f5-20B: class procedure registered with RegisterClass(Ex)W */
  WCHAR *wmenu;   /* f5-20B: lpszMenuName as given to RegisterClass(Ex)W */
  char *amenu;    /* f5-20B: its code-page copy, owned by the class */
};
struct u32_prop {
  struct u32_prop *next;
  char *name;
  HANDLE value;
  ATOM atom;
};
struct u32_window {
  /* fx-bc-w32q round 3: the client area a child window's last
   * WM_NCCALCSIZE answered, as insets from its window rectangle (kept until
   * the next one, as Windows keeps the client rectangle). Zero nc_custom
   * (before the first answer, and top-level windows): the style decides. */
  BOOL nc_custom;
  RECT nc_inset;
  /* fx-wormsplay: a top-level dialog created hidden (dialog.c): the tick it
   * was created (0 once shown), its ShowWindow calls with a show command,
   * whether one found WS_VISIBLE already set, and whether the stay-hidden
   * record was written. */
  DWORD hidden_since;
  UINT show_calls;
  BOOL show_skipped, hidden_reported;
  /* fx-wormsmatch: WM_PAINT dispatched in a row that left the window still
   * to paint, since when (messages.c paint_unvalidated). */
  UINT paint_repeats;
  DWORD paint_repeat_since;
  HWND handle, parent, owner;
  HANDLE imm_context;
  BOOL imm_assigned; /* explicit NULL association disables the default */
  DWORD tid, pid, style, exstyle, id;
  DWORD help_id; /* G15: SetWindowContextHelpId, reported in HELPINFO.dwContextId */
  WNDPROC proc;
  HINSTANCE instance;
  intptr_t userdata;
  struct u32_class *cls;
  uint8_t *extra;
  char title[256];
  RECT rect;
  UINT z;
  const struct u32_region *paint_old_visible;
  uint32_t wire, generation, serial, ping;
  uint32_t limits[4]; /* G4: WM_GETMINMAXINFO track sizes the desktop was told (client pixels) */
  struct u32_surface surface;
  /* Private live paint backing; SURFACE remains the desktop's completed picture. */
  struct u32_surface paint_surface;
  BOOL paint_buffered; /* keep the publication rule across lease release and later show */
  BOOL paint_first_show; /* one initial desktop frame, then ordinary windowed publication */
  DWORD paint_first_show_at; /* absolute first-show bound; drawing never renews it */
  BOOL paint_first_busy; /* the first paint crossed its bound and has not drained yet */
  struct u32_region update, damage;
  /* fx-hltrain: the bounding box (surface coordinates) of everything drawn
   * on this root's surface since the surface was made; empty: nothing yet
   * (a fresh kernel surface is zero, black). The lease composition shows a
   * top-level window only inside it (display.c u32_display_drawn). */
  RECT drawn;
  /* fx-deskaccel round 2: a scroll of the root surface not yet published
   * (DESK_SCROLL, sent by the flush before this window's DAMAGE batch):
   * scroll_dest (root-surface coordinates) holds what was at
   * scroll_dest - (scroll_dx, scroll_dy). */
  BOOL scroll_pending;
  /* fx-hlmenu4: a top-level window's publication held since this tick
   * (paint.c paint_hold), 0 when not held. */
  struct ciuki_w32_paint paint_metrics;
  DWORD paint_exposed_at, paint_published_at, paint_metric_depth, paint_metric_epoch;
  uint64_t paint_read_start;
  BOOL paint_measuring;
  struct u32_region paint_present_pending; /* this page's queued lease damage, screen coordinates */
  DWORD paint_stage_epoch, paint_desktop_epoch;
  DWORD paint_hold_at;
  DWORD paint_progress_at; /* last new paint damage in a held tree; polling never renews it */
  BOOL paint_hold_timed_out; /* an individual stall occurred in this update; telemetry only */
  DWORD paint_wait_at; /* this window is painting, or is its thread's next queued paint */
  DWORD paint_wait_progress_at; /* new pixels from this window alone renew its bound */
  DWORD paint_write_at; /* atomic GDI producer tick; consumed under USER, never at DC release */
  DWORD paint_wait_paused_at; /* queued behind an open paint on this GUI thread */
  DWORD paint_build_since; /* fx-hlreturn, on the root: the first erase outside WM_PAINT since its tree was complete */
  DWORD paint_build_seen; /* the paint_build_since this window was last erased under */
  DWORD paint_build_at; /* when it was last erased again under the same one, or 0 */
  UINT paint_callback_depth; /* synchronous PAINT/ERASE/DRAWITEM, including after EndPaint */
  BOOL paint_show_pending; /* outer placement owns only the diagnostic scope */
  BOOL paint_show_ready; /* initial regions installed or a real paint has started */
  UINT paint_batch_depth;
  DWORD paint_batch_at; /* first layout in a nested refresh */
  DWORD paint_show_at; /* diagnostic scope start, separate from the eligible-paint clock */
  RECT scroll_dest;
  int scroll_dx, scroll_dy;
  struct u32_prop *props;
  BOOL destroying, creating, redraw, internal_paint;
  UINT erase; /* fx-hlrun: U32_ERASE_PENDING or U32_ERASE_DELAYED */
  UINT dcs;
  int pixel_format;
  struct dd_lease lease;
  HWND lease_carrier; /* borrowed grant: release the actual carrier synchronously */
  DWORD lease_w, lease_h, lease_bpp;
  BOOL lease_wanted;
  BOOL lease_pending; /* mode RPC in flight: no GDI publication through the previous tuple */
  BOOL lease_cds; /* explicit CDS drawable membership survives moves and regrants */
  /* fx-alttab: DirectDraw's cooperative level had DDSCL_NOWINDOWCHANGES:
   * the window's lease requests carry DESK_V3_LEASE_KEEP_WINDOW, so the
   * desktop never minimises it on deactivation. */
  BOOL lease_keep;
  /* fx-glwindow: the GPU window region of this top-level window's surface
   * (DESK_GPU_WINDOW_EVENT): granted, the kernel drawable handle and its
   * framebuffer generation, the region in surface pixels. */
  BOOL gl_granted;
  DWORD gl_handle, gl_generation;
  LONG gl_x, gl_y, gl_w, gl_h;
  BOOL lease_failed; /* permanent driver failure: GL uses composition */
  BOOL synced;       /* fx-claude-w32ui: the directory holds a record of this window */
  struct w32r_window synced_record; /* ... with these fields and title (u32_sync_window */
  char synced_title[256];           /* skips an unchanged one, compared by bytes) */
  BOOL sync_deferred; /* fx-w32first: a change waits for the end of the creation (u32_sync_flush) */
  BOOL destroy_request; /* U32_DESTROY is honoured only when USER sent it */
  BOOL closing;         /* q3exec3: DESK_CLOSE sent; nothing else names the window */
  BOOL desktop_close;   /* G3: a desktop CLOSE_REQUEST posted WM_SYSCOMMAND SC_CLOSE (T23 c42f556e; it
                         * was WM_CLOSE); a window that survives its dispatch (the user cancelled the
                         * program's prompt, or it ignored SC_CLOSE) declines with CLOSE_ACK 0 */
  BOOL flash;
  BOOL modal_prompt;    /* review 4, finding 6: created as a modal dialog (U32_EX_MODAL_PROMPT), known before its CREATE packet */
  /* fx-filedlg: the desktop focuses a top-level window when it is created,
   * also a hidden one; Windows activates it only when it is shown (or on an
   * explicit SetActiveWindow). 1 or 2 (2: the application is active) is a
   * desktop focus kept until then; focus_requested marks the explicit call. */
  BOOL focus_pending, focus_requested;
  DWORD focus_other_tid;
  HWND last_active; /* fx-xprocwin round 2: GetLastActivePopup (Wine server/window.c last_active) */
  /* f5-10C classic state: control/dialog records, menus, scroll bars. */
  void *control, *dialog;
  void *rich; /* native Rich Edit state; Wine classes keep their own state */
  HANDLE menu, system_menu;
  BOOL unicode; /* f5-20B: the window procedure takes Unicode messages */
  HANDLE rgn;   /* f5-20B: SetWindowRgn region, owned by USER (window coordinates) */
  HICON icon_big, icon_small; /* fx-exeicons: WM_SETICON */
  /* fx-mdi: child windows keep their own minimized/maximized geometry
   * (top-level windows are zoomed by the desktop). NORMAL is the restored
   * rectangle in parent client coordinates while WS_MINIMIZE or WS_MAXIMIZE
   * is set; RESTORE_MAX restores a minimized window to maximized
   * (WPF_RESTORETOMAXIMIZED). NC_ACTIVE is the caption state of the last
   * WM_NCACTIVATE (child captions are drawn by USER). MDI is the MDICLIENT
   * record of an MDI client window (mdi.c). */
  RECT normal;
  BOOL restore_max, nc_active;
  BOOL need_size; /* WM_SIZE/WM_MOVE still due at the first show (WIN_NEED_SIZE) */
  /* fx-w32resize: the desktop's move/size loop of this top-level window
   * (DESK_V3_SIZEMOVE BEGIN to END): its WMSZ_ edge (0 a move), its
   * DESK_SIZEMOVE_* flags, the move/size window it replaced in
   * GetGUIThreadInfo, and the loop's record (steps applied, WM_SIZING or
   * WM_MOVING answers that changed the rectangle, the slowest step).
   * resize_keep: the caller of u32_resize invalidates what the resize exposed
   * itself (set_pos), so the surface keeps its bits. */
  BOOL desk_sizemove, resize_keep;
  UINT sizemove_edge, sizemove_flags;
  HWND sizemove_outer;
  UINT sm_steps, sm_adjusted, sm_step_max_ms;
  DWORD sm_begin;
  void *mdi;
  /* fx-winpos: the client rectangle (parent client coordinates, screen
   * coordinates for a top-level window) the window was last told about,
   * which SWP_NOCLIENTSIZE/SWP_NOCLIENTMOVE compare against (Wine keeps it
   * as the window's client rect); PLACING counts the desktop placements in
   * progress whose DESK_CONFIGURE answer belongs to the current
   * SetWindowPos; MMI is the WM_GETMINMAXINFO answer and its defaults of
   * the SetWindowPos in progress (MMI_ROUND), reused by its placement;
   * ROUNDS counts the calls in progress (u32_set_window_pos saves and
   * restores the answer around a nested call). */
  RECT client;
  UINT placing, rounds;
  /* fx-b4inst: a placement of this window is being prepared and DESK_V3_PLACE has not left yet (u32_place, while
   * its DESK_V3_LIMITS is answered). A DESK_CONFIGURE taken in that interval is older than what the program has
   * just decided: its state and rectangle are not adopted (u32_configure). */
  UINT place_unsent;
  /* fx-hlreturn round 6: DirectDraw shows this hidden window for the display
   * mode it asks for next (w32_user_display_show_mode); the PLACE that shows
   * it carries DESK_V3_PLACE_MODE, so the desktop composes it only with its
   * mode. Round 7 (review r6, finding 3): set for the whole hold, so every
   * shown PLACE carries the bit (states 0 and 3); it ends with the mode's
   * answer (display.c display_lease), a hiding PLACE (desktop.c u32_place), or
   * USER's end, a shown PLACE without the bit (display.c mode_show_end:
   * SetDisplayMode's return, an idle message wait).
   * place_mode_tick: when it began (u32_ticks), for the end's record. */
  BOOL place_mode;
  DWORD place_mode_tick;
  BOOL mmi_round;
  MINMAXINFO mmi, mmi_default;
  /* Last WM_GETMINMAXINFO answer/defaults. Move-only placements reuse it
   * until the next sizing query; a corrective creation placement cannot
   * consume it before the first show. */
  BOOL mmi_known;
  MINMAXINFO mmi_last, mmi_last_default;
  BOOL redraw_hid; /* fx-bc-w32q round 5: WM_SETREDRAW FALSE cleared WS_VISIBLE */
  /* fx-bc-w32q round 6: the non-client part of the update region (Wine 10.0
   * server/window.c PAINT_NONCLIENT): WM_NCPAINT is due from BeginPaint,
   * the erase-now path or DispatchMessage. NC_UPDATE keeps the shape of
   * damage outside the client update region, in window coordinates. */
  BOOL nc_pending;
  struct u32_region nc_update; /* window coordinates, preserves disjoint damage */
  const struct u32_region *frame_clip; /* scoped default NC paint clip, screen coordinates */
  struct u32_scroll_state {
    int minimum, maximum, position, track;
    UINT page, disabled;
  } scroll[3];
};
struct u32_send_frame {
  struct u32_send_frame *prev;
  DWORD token;
  void *data;
  DWORD bytes;
  BOOL replied;
};
struct u32_pending_event {
  struct u32_pending_event *next;
  struct desk_packet packet;
};
/* fx-bksp round 2: one key down USER queued (WM_KEYDOWN, WM_SYSKEYDOWN or
 * the VK_PACKET of SendInput Unicode), as the queue holds it, with its
 * sequence number, its retrieval order (0 while queued) and whether
 * TranslateMessage ran for it. */
#define U32_KEY_LOG 32
struct u32_key_record {
  HWND hwnd;
  UINT message;
  WPARAM wparam;
  LPARAM lparam;
  DWORD time;
  UINT seq;
  UINT removed;
  BOOL translated;
};
struct u32_input_state {
  HWND focus, active;
  DWORD focus_tid;
  /* fx-xprocwin round 3: the active window SetActiveWindow made while the
   * program could not take the foreground (u32_activate_background): its
   * caption stays inactive until the desktop activates the program. */
  HWND active_background;
  uint8_t keys[256];
};
struct u32_thread {
  BOOL input_registered, input_busy, input_attempted;
  /* fx-q3fps30: the desktop's last answer or notification for this thread
   * said that no other thread shares its input (CIUKI_USER_INPUT_PRIVATE).
   * The local record is then the thread's whole input state: reads and
   * key-state updates stay in the process (u32_shared_input). */
  BOOL input_private;
  DWORD input_target;
  DWORD input_token;
  struct ciuki_user_input input_reply;
  /* fx-wormsplay: PeekMessage(NULL, PM_NOREMOVE) idle checks of this thread
   * (MFC's MLF_SHOWONIDLE test), how many found a message, the last four
   * messages found, and when the hidden dialogs were last examined. */
  UINT idle_checks, idle_found, idle_last[4];
  DWORD idle_examined;
  BOOL dde_active; /* synchronous DDE modal transaction on this task */
  BOOL session_active;
  /* fx-deskfocus round 3: WM_ACTIVATEAPP is per thread (Wine 10.0
   * win32u/input.c set_active_window: old_thread != new_thread), and a
   * capture a background thread input asked for waits in its thread
   * (input.c u32_capture_of). */
  BOOL app_active;
  HWND app_unshown; /* fx-hlreturn round 2: the hidden window that made it active, which the desktop does not know */
  HWND dormant_capture;
  /* fx-hostred2c: the window this thread asked the window manager to
   * activate while that request waits, and the deactivation held for that
   * activation with its event's words (input.c u32_activate_thread); round
   * 2: also one the window manager started inside this thread, held until
   * the end of the pump that read it (u32_activate_drained). */
  HWND transfer_target, transfer_leaving;
  BOOL transfer_active;
  DWORD transfer_tid;
  BOOL session_deferred;
  DWORD id;
  HANDLE imm_default;
  struct u32_input_state own_input, *input;
  struct u32_input_state pending_input;
  UINT input_pending;
  HCURSOR cursor;
  int cursor_count;
  HWND cursor_window; /* current WM_SETCURSOR input owner */
  MSG last;
  struct u32_send_frame *send;
  struct u32_child_outline *child_outline;
  struct u32_pending_event *events, *events_tail;
  void *hook_frame;
  UINT event_count;
  UINT key_folded; /* fx-gamekeys: the tail autorepeat absorbed one; its TEXT too */
  /* win16fix: >0 while this thread waits inside a desktop request
   * (desktop.c u32_wire_token); its mouse input is held until it returns. */
  UINT request_wait;
  UINT winevent_depth;
  MSG *text;
  /* fx-bksp round 2: the sequence number of the key down each pending
   * character belongs to (u32_key_posted); TranslateMessage moves exactly
   * that key's characters. */
  UINT *text_seq;
  UINT text_count, text_capacity, dead_accent, dead_layout, key_scan, keyboard_layout;
  /* fx-bksp: the last key down made its character itself (a control or
   * keypad key, USER's TranslateMessage character); its TEXT is ignored. */
  BOOL key_typed;
  HWND key_window;
  DWORD key_time, key_lparam;
  /* fx-cxkeys: grow to retain every unread key down; only records known
   * to have been retrieved can be reclaimed (input.c). Keep the current
   * key's TEXT identity, retrieval order, and the last returned MSG and its
   * identity for TranslateMessage. */
  struct u32_key_record *key_log;
  UINT key_log_count, key_log_capacity, key_seq, key_seq_next, key_removed_next, last_key_seq;
  MSG last_key;
  LPARAM message_extra; /* fx-gap61 w32r4: Get/SetMessageExtraInfo (w32r4_ports.c) */
  /* fx-q3msg: this thread's record in the queue status page (index + 1),
   * and Wine's guard: a PeekMessage at least every 3 s makes every call. */
  UINT queue_slot;
  BOOL queue_bypass;
  DWORD queue_checked;
};
struct u32_timer {
  DWORD tid;
  HWND hwnd;
  uintptr_t id;
  DWORD period, due;
  TIMERPROC proc;
  BOOL system; /* f5-20B: SetSystemTimer, delivered as WM_SYSTIMER */
};
struct u32_dc {
  HDC dc;
  HWND hwnd, root;
  BOOL paint;
  RECT painted;
  HRGN clip_region; /* GetDCEx ownership, released with the DC */
};
struct u32_backend {
  int32_t (*call)(void *, DWORD);
  DWORD (*gate)(DWORD, DWORD, DWORD, DWORD);
  DWORD (*rpc)(const void *, DWORD, void *, DWORD, DWORD *);
  DWORD (*tid)(void), (*pid)(void), (*ticks)(void);
  BOOL (*surface)(UINT, UINT, struct u32_surface *);
  void (*drop_surface)(struct u32_surface *);
  void (*pause)(DWORD);
  /* fx-bc-w32q round 4 (optional): close the surface's descriptor and keep
   * its mapping, once the desktop holds the surface (CREATE, RESIZE). A
   * mapping keeps its own reference (kernel surface.c), so a process's
   * windows do not hold one descriptor each (CIUKI_OPEN_MAX is 128). */
  void (*release_descriptor)(struct u32_surface *);
  /* fx-hlplay (optional): give the rest of the quantum to another ready
   * thread (W32_S_YIELD, as SwitchToThread). */
  void (*yield)(void);
  /* fx-q3msg (optional): the process's read-only queue status page (abi.h
   * CIUKI_W32_QUEUE_STATUS), or NULL; without it every call is made. */
  const volatile struct ciuki_w32_queue_status *(*queue_status)(void);
};
extern struct u32_backend u32_backend;
extern struct u32_window u32_windows[U32_WINDOWS];
/* fx-scperf round 2: one past the highest u32_windows slot ever handed out
 * (windows.c takes the lowest free slot). The loops an empty PeekMessage
 * runs stop there: each of the 512 slots is a 4.4 KB record (2.2 MB, one
 * cache line and one TLB entry per slot), and StarCraft's loop (trial
 * upd12r) spent 200-440 ms a second in about five such scans per call.
 * u32_window_end_refresh: for host fixtures that fill slots directly. */
extern UINT u32_window_end;
void u32_window_end_refresh(void);
/* fx-hlfps (runtime.c): u32_window finds a slot through a handle index;
 * CreateWindowEx adds the slot once its handle is set (raising the end),
 * u32_destroy drops it before the slot is cleared; the end is never lowered
 * (fx-hlfpsmerge, runtime.c). The live bits are the slots that hold a
 * window (bit i % 32 of word i / 32), u32_window_serial changes with them.
 * u32_window_next(i): the first such slot at or after i below the end, or
 * U32_WINDOWS when there is none: a loop over the windows touches only their
 * records (each slot is 5.7 KB on i686), not the free slots between them.
 * Host fixtures that link display.c with their own window table define the
 * bits all set, which visits every slot below their end as before. */
void u32_window_index_add(struct u32_window *);
void u32_window_index_drop(struct u32_window *);
extern uint32_t u32_window_live[U32_WINDOWS / 32];
extern UINT u32_window_serial;
static inline UINT u32_window_next(UINT i) {
  UINT end = u32_window_end < U32_WINDOWS ? u32_window_end : U32_WINDOWS;
  while (i < end) {
    uint32_t bits = u32_window_live[i / 32] >> (i % 32);
    if (bits) {
      i += (UINT)__builtin_ctz(bits);
      return i < end ? i : U32_WINDOWS;
    }
    i = (i | 31u) + 1;
  }
  return U32_WINDOWS;
}
/* U32_WINDOWS ends the loop (fx-hlfpsmerge, review r1: the bound is the
 * table's, so a fixture's end above U32_WINDOWS cannot index past it). */
#define U32_EACH_WINDOW(i) for (UINT i = u32_window_next(0); i < U32_WINDOWS; i = u32_window_next(i + 1))
extern struct u32_class u32_classes[U32_CLASSES];
extern struct u32_timer u32_timers[U32_TIMERS];
extern const struct u32_gdi *u32_gdi;
HDC u32_window_dc(struct u32_window *, const struct u32_surface *, POINT,
                  const RECT *, UINT, const RECT *, UINT);
BOOL u32_gdi_tracks_writes(void);
BOOL u32_gdi_transaction(BOOL (*)(void *), void *);
typedef int (W32API *u32_resident_call)(void *, unsigned, const RECT *, const void *, const POINT *, DWORD);
BOOL u32_gdi_resident_surface(const struct u32_surface *, u32_resident_call, void *);
extern struct du3_connection u32_desktop;
void u32_shell_changed(DWORD pid);
extern HWND u32_capture, u32_foreground;
/* fx-hlreturn round 4 (review r3, finding 1): the claimed foreground. While
 * DirectDraw's exclusive level has activated a hidden window that the
 * desktop's foreground policy allowed (input.c w32_user_display_activate_app,
 * DESK_FG_MAY), the program sees that window as the foreground window, as on
 * Windows, where SetCooperativeLevel's activation makes it the foreground
 * window at once: GetForegroundWindow, SetForegroundWindow of that window and
 * DirectInput's foreground check (CiukiUserInputSnapshot) name it. The desktop
 * focuses no hidden window, so u32_foreground stays the desktop's word, which
 * USER's own decisions (lease composition, pointer, capture) and DirectDraw's
 * activation policy (w32_user_display_foreground) keep reading. The claim ends
 * at the desktop's first activation of any window of the process, at the
 * refusal of the activation SetDisplayMode asks for, at the end of the level,
 * when the thread activates another window or when the window goes. */
extern HWND u32_claimed;
static inline HWND u32_foreground_seen(void) { return u32_claimed ? u32_claimed : u32_foreground; }
extern POINT u32_pointer;
extern UINT u32_screen_w, u32_screen_h, u32_layout;
void u32_lock(void);
void u32_unlock(int *);
UINT u32_suspend(void);
/* fx-turncost: how many times u32_suspend released the USER lock (another
 * thread may have changed windows or timers since a given value). */
extern UINT u32_suspends;
void u32_resume(UINT);
const struct u32_wait_hooks *u32_block_begin(void); /* f5-19b P2: around blocking waits only */
void u32_block_end(const struct u32_wait_hooks *);
DWORD u32_tid(void);
/* fx-safedisc round 7: the uncontended USER lock in the caller.
 *
 * SafeDisc 2.x disassembles every named export of KERNEL32, USER32 and
 * GDI32 and fails when 60 % or more of them call within their first eight
 * instructions (Wine bugs 10273, 27349). Every USER export opened with a
 * call to u32_lock (65 % of USER32's exports, fx-safedisc round 6). The
 * guard now takes a free lock or a recursion in the caller, with the same
 * rules as u32_lock's first two steps: the owner word equal to the calling
 * thread (TEB.ClientId.UniqueThread, what u32_backend.tid returns in a
 * process, runtime.c current_tid) adds one level; a free word (0) taken by
 * a compare-and-swap starts at depth 1. Anything else (another owner, a
 * pending handoff U32_HANDOFF, a lost race) calls u32_lock, which
 * re-runs both steps before it waits, so a contended or
 * handed-off acquisition behaves exactly as before. The release is
 * u32_unlock's: the outermost level stores 0, or hands the lock to a
 * waiter in u32_lock_release (fx-hlblack3) when one is counted.
 * Host models that link stand-in u32_lock/u32_unlock keep the calls; the
 * production host tests opt in with W32_LOCK_INLINE. */
extern volatile DWORD u32_lock_owner, u32_lock_waiters;
extern UINT u32_lock_depth;
extern UINT u32_deferred_count; /* value-only diagnostics, protected by USER */
extern BOOL u32_output_pending;
extern BOOL u32_presentation_pending;
extern volatile DWORD u32_presenter_tid;
extern volatile DWORD u32_drawing_pending;
void u32_presentation_drawn(void); /* post-GDI, without USER: notify its current holder/worker */
static inline BOOL u32_is_presenter(void) {
  return __atomic_load_n(&u32_presenter_tid,__ATOMIC_ACQUIRE)==u32_tid();
}
void u32_presentation_arm(DWORD delay); /* under USER: wake the independent presenter after release */
void u32_presentation_start(void); /* no USER/GDI lock */
DWORD u32_presentation_due(void); /* under USER; relative milliseconds, INFINITE if idle */
BOOL u32_gdi_defer_output(void(W32API *)(const void *),const void *,DWORD);
BOOL u32_defer_line(const char *);
BOOL u32_gdi_diagnostic(const char *,const char *);
void u32_notice(const char *event,const char *detail);
void u32_ui_record(const struct ciuki_w32_ui_diagnostic *);
void u32_paint_report_pending(void);
void u32_defer_first_show(HWND, DWORD tid, DWORD start, DWORD end, BOOL visible);
void u32_lock_release(void);
#if !defined(W32_HOST_MODEL) || defined(W32_LOCK_INLINE)
static inline __attribute__((always_inline)) DWORD u32_self(void) {
#ifdef W32_HOST_MODEL
  return u32_tid();
#else
  return w32_teb_thread_id(); /* TEB.ClientId.UniqueThread (w32/teb_thread.h) */
#endif
}
static inline __attribute__((always_inline)) void u32_enter(void) {
  DWORD tid = u32_self(), held = __atomic_load_n(&u32_lock_owner, __ATOMIC_ACQUIRE);
  if (held == tid) {
    u32_lock_depth++;
    return;
  }
  if (__builtin_expect(!held && __sync_bool_compare_and_swap(&u32_lock_owner, 0, tid), 1)) {
    u32_lock_depth = 1;
    return;
  }
  u32_lock();
}
static inline __attribute__((always_inline)) void u32_leave(int *unused) {
  (void)unused;
  if (--u32_lock_depth)
    return;
  if (__builtin_expect(u32_deferred_count || u32_output_pending || u32_presentation_pending ||
                       __atomic_load_n(&u32_drawing_pending,__ATOMIC_ACQUIRE) ||
                       __atomic_load_n(&u32_lock_waiters, __ATOMIC_ACQUIRE) != 0, 0))
    u32_lock_release();
  else
    __atomic_store_n(&u32_lock_owner, 0, __ATOMIC_RELEASE);
}
#define U32_GUARD                                                              \
  int u32_guard __attribute__((cleanup(u32_leave))) = (u32_enter(), 0)
#else
#define U32_GUARD                                                              \
  int u32_guard __attribute__((cleanup(u32_unlock))) = (u32_lock(), 0)
#endif
void u32_gdi_ensure(void);
void u32_set_backend(const struct u32_backend *);
/* fx-q3msg: queue status page and records (messages.c); NULL means "make
 * the call". u32_queue_record is the calling thread's, outside the 3 s guard. */
const volatile struct ciuki_w32_queue_status *u32_queue_page(void);
const volatile struct ciuki_w32_queue_thread *u32_queue_record(void);
const volatile struct ciuki_w32_queue_thread *u32_queue_record_for(DWORD tid);
void *u32_alloc(DWORD);
void u32_free(void *);
BOOL u32_fail(DWORD);
DWORD u32_tid(void);
DWORD u32_pid(void);
DWORD u32_ticks(void);
/* fx-bc-w32q: raise a WinEvent USER generates (winevent.c). */
void u32_winevent(DWORD event, HWND h, LONG object);
void u32_winevent_receive(const uint32_t *event);
void u32_winevent_dispatch(void);
void u32_winevent_reconnect(void);
void u32_winevent_listeners(int listening); /* fx-t23logs X1: DESK_ACCESS_LISTENERS 0/1, -1 a new connection */
void u32_winevent_cleanup(DWORD tid);
DWORD u32_progman_rpc_wait(UINT,DWORD,const char *,const char *,struct w32r_reply *,void *,DWORD,DWORD,const char *);

BOOL u32_input_attached(DWORD, DWORD);
BOOL u32_shared_input(struct u32_thread *, UINT, DWORD, UINT);
extern unsigned u32_input_local_reads, u32_input_local_keys, u32_input_round_trips; /* fx-q3fps30 */
/* fx-q3load: bring the thread's input record (focus, active window, key
 * state) up to date before a read. FALSE when no desktop answer was taken
 * (the thread is alone in its group, or is not registered): the caller uses
 * its own record. TRUE: input_reply holds the desktop's answer. */
BOOL u32_input_current(struct u32_thread *);
#ifdef W32_HOST_MODEL
/* Host fixtures only: the behaviour before fx-q3load (a request per input
 * read, hidden frames painted, whole-text EDIT layout), to measure it. */
extern BOOL u32_before_q3load;
#endif
void u32_shared_input_answer(const struct ciuki_user_input *,DWORD);
void u32_shared_input_set(struct u32_thread *, UINT);
void u32_input_detach(DWORD);
struct u32_thread *u32_thread(void);
struct u32_thread *u32_thread_for(DWORD);
struct u32_thread *u32_existing_thread(DWORD);
struct u32_thread *u32_thread_slot(UINT); /* fx-wormsmouse round 3 */
/* fx-gamecursor (icons.c): the display count USER applies (one lower for
 * the thread of an exclusive DirectInput mouse window), and a republication. */
int u32_cursor_count(const struct u32_thread *);
void u32_cursor_publish(void);
void u32_keyboard_reset(void);
void u32_keyboard_prune(UINT);
static inline UINT u32_thread_layout(const struct u32_thread *t) {
  return t && t->keyboard_layout ? t->keyboard_layout-1 : u32_layout;
}
struct u32_window *u32_window(HWND);
struct u32_window *u32_root(struct u32_window *);
struct u32_class *u32_class(const char *, HINSTANCE);
BOOL u32_directory(UINT, HWND, DWORD, DWORD, DWORD, const char *, const void *,
                   DWORD, struct w32r_reply *, void *, DWORD);
BOOL u32_directory_utf8(UINT, HWND, DWORD, DWORD, DWORD, const char *, const void *,
                   DWORD, struct w32r_reply *, void *, DWORD);
BOOL u32_directory_window(HWND, struct w32r_window *, char *);
BOOL u32_sync_window(struct u32_window *);
/* fx-w32first: deferred directory updates during window creation. */
extern UINT u32_sync_deferred;
BOOL u32_sync_begin(void);
void u32_sync_end(BOOL held);
BOOL u32_sync_flush(void);
void u32_sync_forget(struct u32_window *);
/* fx-xprocwin: the window geometry another process reads from w32srv
 * (runtime.c): marked by every placement, published in one
 * W32R_WINDOW_PLACE request before a message to another thread or a reply,
 * and at the idle point once still (u32_geometry_due: ms until it is due,
 * 0xffffffff when nothing waits; a due publication is made there). */
void u32_geometry_touch(void);
extern UINT u32_geometry_lazy; /* >0 inside a desktop event: its placements wait for the idle point */
BOOL u32_geometry_flush(void);
BOOL u32_geometry_publish(void); /* everything waiting, now */
DWORD u32_geometry_due(void);
LRESULT u32_invoke(HWND, UINT, WPARAM, LPARAM);
BOOL u32_dde_raw_message(HWND,WPARAM,LPARAM,LRESULT *);
int u32_dde_wire_send(HWND,UINT,WPARAM,LPARAM,BOOL,UINT,LRESULT *);
BOOL u32_dde_wire_receive(HWND,WPARAM,LPARAM,LRESULT *);
LRESULT u32_hooks(int, int, WPARAM, LPARAM);
BOOL u32_hook_set(int kind); /* fx-hlrun */
BOOL u32_queue(DWORD, HWND, UINT, WPARAM, LPARAM, UINT, DWORD, POINT);
BOOL u32_message(struct ciuki_w32_message_args *);
BOOL u32_sent(void);
void u32_pump(void);
void u32_caret_sync(void);
void u32_caret_input(void);
void u32_flush(void);
void u32_flush_now(void); /* fx-claude-w32ui: publish paced damage before blocking */
BOOL u32_paint_ready(void);
BOOL u32_paint_tree_ready(struct u32_window *, DWORD);
void u32_paint_hidden(struct u32_window *);
void u32_paint_callback(HWND, BOOL);
void u32_paint_show_ready(struct u32_window *);
void u32_paint_show_done(HWND *);
DWORD u32_paint_hold_due(void); /* fx-hlmenu4 round 4: ms until a lease paint hold runs out, or 0xffffffff */
BOOL u32_held_drawn(void); /* fx-hlplay: a held window DC drew (gdi_bridge.c) */
void u32_display_drawn(struct u32_window *root, RECT r); /* fx-hltrain: display.c */
BOOL u32_try_lock(void); /* fx-hlplay: USER lock only if free; u32_unlock releases */
void u32_pump_without_session(void); /* fx-hlplay: u32_pump minus the session poll */
void u32_yield(void); /* fx-hlplay: give up the processor, USER lock released */
BOOL u32_peek(MSG *, HWND, UINT, UINT, UINT); /* fx-hlplay: PeekMessage without its yield (USER loops) */
/* fx-gap61 w32r4: SendMessageCallback results of the calling thread (w32r4_ports.c). */
BOOL u32_callbacks_pending(void);
UINT u32_callbacks_dispatch(void);
void u32_callbacks_cleanup(DWORD tid);
/* fx-gap61 w32r4: RegisterHotKey (w32r4_hotkey.c). */
void u32_hotkey_pressed(const struct desk_packet *);
void u32_hotkeys_cleanup(HWND window, DWORD tid);
BOOL u32_connect(void);
BOOL u32_connected(void); /* fx-xprocwin round 2 */
void u32_input_snapshot(const uint32_t *);
UINT u32_input_value(UINT);
BOOL u32_input_setting(UINT, UINT, UINT);
void u32_regional_changed(void);   /* fx-gap61 w32r3: WM_SETTINGCHANGE "intl" */
void u32_setting_changed(UINT section, UINT value);   /* fx-sshchk round 5/7: DESK_SETTING_CHANGED -> WM_SETTINGCHANGE topic */
UINT u32_setting_section(UINT m, WPARAM wp, const char *text, UINT *value);   /* fx-sshchk round 7: the topic a broadcast names */
/* fx-sshchk round 6: HWND_BROADCAST across processes (messages.c). each is
 * called for every top-level window the broadcast reaches. */
struct u32_broadcast_call {
  UINT m;
  WPARAM wp;
  LPARAM lp;
  BOOL wide;
  UINT flags, ms;
  void *context;
  void (*each)(HWND, const struct u32_broadcast_call *);
};
BOOL u32_is_broadcast(HWND);
BOOL u32_broadcast(const struct u32_broadcast_call *);
BOOL u32_broadcast_foreign_skip(UINT m, WPARAM wp);
BOOL u32_sync_only_message(UINT m, WPARAM wp);   /* fx-sshchk round 7: ERROR_MESSAGE_SYNC_ONLY for the async calls */
BOOL u32_post_system(HWND, UINT, WPARAM, LPARAM);
void u32_sys_brushes_refresh(void);   /* fx-syscolor: classic.c, after any colour change */
DWORD u32_syscolor_current(int);      /* fx-syscolor: system.c, GetSysColor without the snapshot refresh */
void u32_syscolors_load(const struct desk_packet *);   /* fx-sshchk round 8: the session's SetSysColors overlay */   /* fx-sshchk round 7: USER's own notifications */
BOOL u32_notify_system(HWND, UINT, WPARAM, LPARAM);
HWND *u32_broadcast_targets(UINT *count);   /* windows.c; free with u32_free */
void u32_broadcast_native(UINT m, WPARAM wp, LPARAM lp, BOOL wide);   /* system.c */
BOOL u32_string_copy(UINT m, LPARAM lp, uint8_t **buffer, DWORD *bytes);
void u32_layout_publish(struct u32_thread *, BOOL process);
void u32_input_refresh(void);
void u32_caret_preferences(void);
BOOL u32_wire(struct u32_window *, UINT, const void *, UINT, int);
BOOL u32_wire_token(struct u32_window *, UINT, const void *, UINT, int, DWORD *token); /* also returns the request token */
int u32_about_register(DWORD token);   /* fx-aboutui round 4: 1 already closed, 0 waiting, -1 no room */
BOOL u32_about_closed(DWORD token);
void u32_about_release(DWORD token);
BOOL u32_about_wire(HICON icon, const void *payload, UINT n, DWORD *token); /* ShellAbout with hWnd NULL: the icon rides the request */
BOOL u32_window_icon(struct u32_window *); /* fx-exeicons: DESK_V3_WINDOW_ICON */
BOOL u32_about_icon(struct u32_window *,HICON); /* fx-aboutui: the hIcon of ShellAbout, one-shot */
BOOL u32_create_wire(struct u32_window *);
BOOL u32_place(struct u32_window *);
BOOL u32_order_wire(struct u32_window *, HWND, HWND, UINT);
void u32_restack(struct u32_window *, HWND);
/* SetWindowPos hWndInsertAfter sentinels never name a window. */
#define U32_ORDER_SENTINEL(h) ((h) == HWND_TOP || (h) == HWND_BOTTOM || (h) == HWND_TOPMOST || (h) == HWND_NOTOPMOST)
enum { U32_TEARDOWN, U32_NORMAL, U32_VICTIM };
extern BOOL u32_exiting;
BOOL u32_destroy(struct u32_window *, UINT);
void u32_ui_log(struct u32_window *, UINT, UINT, UINT, const char *);
void u32_dialog_log(struct u32_window *, BOOL, UINT);
const char *u32_static_text(struct u32_window *);
/* q3exec4: a child window is painted only while it and its ancestors are
 * visible (a hidden control draws nothing into its parent's surface). */
BOOL u32_paintable(struct u32_window *);
void u32_child_hidden(struct u32_window *, RECT, BOOL redraw);
void u32_child_shown(struct u32_window *);
HANDLE u32_dib_bitmap(const void *, DWORD);
void u32_palette_deliver(void);
HWND u32_dc_window(HDC);
void u32_hooks_cleanup(DWORD);
void u32_desktop_cleanup(DWORD);
void u32_clipboard_cleanup(DWORD);
void u32_icons_cleanup(void);
BOOL u32_tray_pixels(HICON,struct u32_surface *);
/* WM-21: an owned cursor from a CUR/ANI file (LR_LOADFROMFILE), 0..64 px. */
HCURSOR u32_cursor_file(const char *, int cx, int cy, UINT flags);
/* fx-rtfm round 3: LoadImage(IMAGE_ICON/IMAGE_CURSOR, LR_LOADFROMFILE) of an .ico/.cur/.ani file (icons.c). */
HANDLE u32_image_file(const char *, int cx, int cy, UINT flags, BOOL cursor);
void u32_drop_files(struct u32_window *,int,int,int);
int u32_startup_show(const struct u32_window *,int);
void u32_startup_reset(void);
void u32_display_event(struct u32_window *, const struct desk_packet *);
void u32_display_cache(void);
void u32_dialog_hidden_check(struct u32_thread *t); /* fx-wormsplay */
void u32_handle_retired(HWND h);     /* fx-wormsplay: a handle this process destroyed */
BOOL u32_handle_is_retired(HWND h);
extern UINT u32_directory_rpcs; /* fx-xprocwin round 7: w32srv requests made (runtime.c) */
BOOL u32_display_leased(void); /* fx-wormsplay: a top-level window of this process holds a full-screen lease */
extern UINT u32_paint_holds, u32_paint_hold_expired, u32_paint_hold_max_ms; /* fx-hlmenu4: paint.c paint_hold */
/* fx-wormsmouse: SetCursorPos on the desktop's path queues the mouse move at the new position (desktop.c);
 * round 4: FROM is the cursor before the warp, where the events pending from before it start. Round 5:
 * called at the warp's RESULT (u32_warp_result) with ROOT, the receiver the desktop named (0: none here). */
void u32_pointer_warp_event(POINT from, POINT screen, struct u32_window *root);
/* fx-wormsmouse round 3: USER's private mark on a pending input packet (flags is
 * not decoded for DESK_MOTION, DESK_BUTTON, DESK_KEY or DESK_V3_RELATIVE_EVENT): the
 * desktop sent it before a SetCursorPos. Round 4: every input packet is marked
 * (the warp's move goes after the marked ones), and a marked button or wheel
 * packet carries its message position in the packet's x, y (not decoded for
 * input packets either). */
#define U32_INPUT_BEFORE_WARP 0x80000000u
/* fx-wormsmouse round 5 (input.c): the warp takes effect at its RESULT (desktop.c event_dispatch); the
 * WindowFromPoint and SetCursorPos records of a thread that ends (round 6: a warp the desktop may still
 * apply stays until its RESULT); this process's top-level window on top at a point (shallow, no message
 * sent). */
void u32_warp_result(const struct desk_packet *p);
void u32_window_at_cleanup(DWORD tid);
struct u32_window *u32_pointer_top(POINT screen);
/* fx-wormsmatch: nothing of W's top-level window can be seen (covered by
 * this process's windows above it, or off the leased screen): no WM_PAINT. */
BOOL u32_display_obscured(struct u32_window *w);
void u32_display_foreground(void); /* fx-ddrawtop round 2: u32_foreground changed (lease composition order) */
/* fx-ddrawtop round 4: the foreground lease peer the desktop shows above the top-level windows whose stacking
 * serial is at most *ABOVE (display.c compose_peer), or 0. Round 5: a topmost
 * peer is not lifted. */
const struct u32_window *u32_display_peer(UINT *above);
/* fx-hlreturn round 3: W rose with PEER (owned by its tree, composed above
 * it); then a window covers W when its composition key is higher. */
BOOL u32_display_risen(const struct u32_window *w, const struct u32_window *peer, UINT above);
/* fx-hlreturn round 3: one pass computes every top-level window's composition
 * key (display.c); u32_display_key reads it inside the pass. Round 4 (review
 * r3, finding 4): a pass is scoped to the block that opens it, as U32_GUARD
 * scopes the lock: U32_KEY_PASS(name, open) opens one when OPEN is nonzero
 * (NAME.peer and NAME.above are compose_peer's answer) and the block's end
 * closes it, whatever way it is left. Passes nest; the outermost computes. */
struct u32_key_pass {
  const struct u32_window *peer;
  UINT above;
  BOOL open;
};
struct u32_key_pass u32_display_keys_begin(BOOL open);
void u32_display_keys_end(struct u32_key_pass *pass);
#define U32_KEY_PASS(name, open)                                                                   \
  struct u32_key_pass name __attribute__((cleanup(u32_display_keys_end))) = u32_display_keys_begin(open)
uint64_t u32_display_key(const struct u32_window *w);
void u32_paint_scan(BOOL begin); /* fx-wormsmatch: a paint scan in progress (display.c memo) */
BOOL u32_paint_scanning(void); /* fx-hlfps: whether a paint scan is in progress */
/* fx-wormsmatch: a mouse button message queued (time: the event's) and
 * removed by the program: the click-delay record (input.c). */
void u32_click_queued(HWND h, UINT message, DWORD time);
void u32_click_retrieved(const MSG *m);
/* fx-hlplay-gl: a GL window may take the full-screen lease (display.c). */
BOOL u32_gl_lease_eligible(struct u32_window *, LONG client_width, LONG client_height);
void u32_display_gdi_damage(struct u32_window *, RECT); /* fx-hlvideo */
void u32_display_gdi_present(void);
DWORD u32_display_gdi_due(void); /* fx-hlfix: ms until due presenter work, or 0xffffffff */
/* fx-hlreturn round 7 (review r6, finding 3): the calling thread is about to
 * block in its message wait (MsgWaitForMultipleObjectsEx with input in its
 * mask): a window of it held for its display mode (place_mode) and with no
 * mode request at the desktop now enters the desktop's scene. TRUE when a
 * PLACE was sent (the wait loop pumps again before it blocks). */
BOOL u32_display_mode_idle(DWORD mask);
/* fx-hlplay round 2: the RGB565 primary surface of a 16-bit lease
 * (display.c). target: the surface ROOT's DCs draw on; primary: ROOT draws
 * on the screen copy; release: before writing or replacing ROOT's surface. */
const struct u32_surface *u32_display_target(struct u32_window *root);
BOOL u32_display_primary(const struct u32_window *root);
void u32_paint_page_begin(struct u32_window *);
void u32_paint_page_invalidate(HWND, DWORD);
void u32_paint_page_end(struct u32_window *, BOOL);
void u32_paint_page_desktop(struct u32_window *);
BOOL u32_display_desktop_composing(void);
DWORD u32_paint_page_message(HWND, UINT, DWORD, BOOL, DWORD);
void u32_paint_page_hold(struct u32_window *, DWORD);
uint64_t u32_display_read_bytes(void);
void u32_debug_line(const char *line); /* area3d round 2 diagnostics */
BOOL u32_display_primary_release(struct u32_window *root);
BOOL u32_display_publish(struct u32_window *root);
BOOL u32_display_gpu_handoff(void);
BOOL u32_resize(struct u32_window *);
void u32_clipboard_owned_clear(void);
void u32_clipboard_changed(DWORD);
void u32_event(const struct desk_packet *);
void u32_event_release(const struct desk_packet *);
void u32_input(struct u32_window *, const struct ciuki_input_event *);
/* fx-wormsmouse round 4: an event from before a SetCursorPos, with its message position (input.c). */
void u32_input_at(struct u32_window *, const struct ciuki_input_event *, const POINT *history);
UINT u32_key_posted(struct u32_thread *, HWND, UINT, WPARAM, LPARAM, DWORD);
BOOL u32_key_reserve(struct u32_thread *);
BOOL u32_text_reserve(struct u32_thread *, UINT);
void u32_text_remove(struct u32_thread *, UINT);
void u32_key_clear(struct u32_thread *);
struct u32_key_record *u32_key_record(struct u32_thread *, UINT);
UINT u32_key_retrieved(struct u32_thread *, const MSG *, BOOL);
UINT u32_key_lookup(struct u32_thread *, const MSG *);
void u32_text_push(struct u32_thread *, MSG, UINT);
extern UINT u32_input_depth;   /* an input event is being turned into messages: no wire round trip (desktop channel pump) inside */
void u32_clear_input(void);
void u32_clear_thread_input(void);
UINT u32_scan_vk(UINT, UINT);
UINT u32_dik(UINT);
DWORD u32_key_lparam(UINT, BOOL, BOOL, BOOL);
void u32_key_state(uint8_t *, UINT, UINT, BOOL, BOOL);
void u32_input_notify(HWND, const struct ciuki_input_event *, UINT);
void u32_input_reset(void);
void u32_input_focus(void);
void u32_input_window_destroyed(HWND);
BOOL u32_input_pointer(HWND, BOOL);
extern HWND u32_input_exclusive;
void u32_settings(void);
void u32_appearance_snapshot(const struct desk_packet *);
BOOL u32_saver_command(UINT, int);
extern UINT u32_pointer_changing;
/* fx-hlperf: a DESK_V3_POINTER_STATE (window wire id, flags) read from the
 * channel; the next pointer request goes to the desktop even when it repeats
 * the last one (input.c pointer_wire). */
void u32_pointer_state_seen(DWORD wire, DWORD flags);
/* fx-deskfocus: the desktop released or reduced a window's pointer state itself;
 * the clip, relative and exclusive records follow (input.c). */
void u32_pointer_state_lost(struct u32_window *, DWORD flags);
HWND u32_capture_of(struct u32_thread *);   /* fx-deskfocus round 3 */
void u32_app_inactive(HWND);
void u32_activate(struct u32_window *, BOOL, BOOL);
void u32_activate_background(struct u32_window *); /* fx-xprocwin round 3: SetActiveWindow without the foreground */
void u32_activate_thread(struct u32_window *, BOOL, BOOL, DWORD);
void u32_activate_drained(struct u32_thread *); /* fx-hostred2c round 2: the end of a pump's drain */
POINT u32_origin(struct u32_window *);
void u32_frame(DWORD, DWORD, int *, int *);
UINT u32_style(struct u32_window *);
BOOL u32_frameless_popup(DWORD style, DWORD ex); /* fx-bc-w32q round 5: a captionless pop-up */
int u32_popup_border(DWORD style, DWORD ex);     /* fx-bc-w32q round 6: its frame width, or -1 */
struct u32_window *u32_wire_owner(struct u32_window *); /* the owner the desktop is told, or NULL */
/* Internal creation argument (never an application style bit): the dialog
 * being created is modal. CreateWindowExA records it on the window and
 * strips it before anything else sees the extended style. */
#define U32_EX_MODAL_PROMPT 0x40000000u
BOOL u32_dialog_modal(struct u32_window *);
BOOL u32_dialog_ended(HWND); /* fx-gamesquit: EndDialog was called */
void u32_region_add(struct u32_region *, RECT);
void u32_region_coalesce(struct u32_region *r, UINT max); /* fx-uiperf */
void u32_region_sub(struct u32_region *, RECT);
BOOL u32_region_sub_exact(struct u32_region *, RECT);
void u32_damage(struct u32_window *, RECT);
void u32_scroll_damage(struct u32_window *, RECT, int, int); /* fx-deskaccel: DESK_SCROLL */
UINT u32_mark(void); /* fx-turncost: returns this thread's QS_PAINT|QS_TIMER as scanned */
BOOL u32_modal_peek(MSG *,UINT);
BOOL u32_rect_intersect(RECT *, RECT, RECT);
BOOL u32_pointer_message(UINT);
int u32_ansi(unsigned);
unsigned u32_scalar(uint8_t);
/* f5-10C classic hooks (classic.c, scroll.c, dialog.c, menu.c). */
void u32_controls_register(void);
int u32_dialog_long(HWND, int, LONG *, BOOL);
void u32_classic_destroy(HWND);
void u32_rich_cleanup(HWND,BOOL);
void u32_property_sheet_cleanup(HWND,BOOL);
void u32_property_sheet_process_cleanup(void);
BOOL u32_property_sheet_key(HWND,MSG *);
LRESULT u32_classic_default(HWND, UINT, WPARAM, LPARAM, BOOL *);
/* G15 help (classic.c): WM_HELP for F1, the Help button and What's This? */
BOOL u32_help_mode(void);              /* SC_CONTEXTHELP mode is on */
void u32_help_end(void);               /* Esc, or after a click */
void u32_help_click(HWND, POINT);      /* a click in that mode: WM_HELP for the control */
LRESULT u32_help_send(HWND target, HWND item, int control, POINT screen);
void u32_nonclient(struct u32_window *, int *, int *, int *);
void u32_nonclient_size(struct u32_window *, LONG, LONG, int *, int *, int *);
void u32_client_insets(struct u32_window *, RECT *);
void u32_nc_result(struct u32_window *, const RECT *window, const RECT *client);
POINT u32_surface_origin(struct u32_window *);
void u32_surface_size(struct u32_window *, UINT *, UINT *);
/* fx-inst-engines: the surface extent before the 1-pixel minimum (0 or less: an empty client area). */
void u32_surface_extent(struct u32_window *, int *, int *);
void u32_destroy_paint(struct u32_window *);
void u32_paint_frame(HWND);
void u32_paint_frame_region(HWND, HRGN);
void u32_caret_paint(HWND, HDC);
UINT u32_hit_test(HWND, POINT);
void u32_dispatch_after(const MSG *); /* fx-sfix-r7: DispatchMessageA/W after the procedure */
void u32_invalidate_children(struct u32_window *, RECT, BOOL);
/* fx-hlrun: background erase states and the erase-now path (paint.c). */
#define U32_ERASE_PENDING 1u
#define U32_ERASE_DELAYED 2u
void u32_erase_window(HWND);
void u32_erase_now(HWND, UINT rdw_flags);
/* fx-bc-w32q round 6: WM_NCPAINT (paint.c). */
void u32_nc_invalidate(struct u32_window *, const RECT *window_box);
void u32_invalidate_frame(HWND);
void u32_send_ncpaint(HWND);
BOOL u32_needs_paint(const struct u32_window *);
HANDLE W32API LoadMenuA(HINSTANCE, const char *);
/* f5-20B Unicode layer (unicode.c), Microsoft Layer for Unicode model: the
 * ANSI core stays authoritative and Unicode callers are converted through
 * the active code page (1252). u32_convert translates one message between
 * its ANSI and Unicode forms around `call`; to_wide means the message is in
 * ANSI form and `call` expects Unicode. */
typedef LRESULT (*u32_caller)(void *, HWND, UINT, WPARAM, LPARAM);
LRESULT u32_convert(BOOL to_wide, u32_caller call, void *context, HWND h,
                    UINT m, WPARAM wp, LPARAM lp);
LRESULT u32_call_proc(WNDPROC proc, BOOL proc_wide, BOOL msg_wide, HWND h,
                      UINT m, WPARAM wp, LPARAM lp);
LRESULT u32_invoke_w(HWND, UINT, WPARAM, LPARAM);
uintptr_t u32_proc_handle(WNDPROC proc, BOOL proc_wide, BOOL caller_wide);
WNDPROC u32_proc_decode(uintptr_t value, BOOL caller_wide, BOOL *wide);
UINT u32_wlen(const WCHAR *);
char *u32_narrow(const WCHAR *);         /* NULL and atoms pass through */
WCHAR *u32_widen(const char *);          /* NULL and atoms pass through */
void u32_text_free(const void *);        /* frees u32_narrow/u32_widen results */
UINT u32_to_ansi(char *out, UINT cap, const WCHAR *in, int n);
UINT u32_to_wide(WCHAR *out, UINT cap, const char *in, int n);
#define U32_ATOM(p) ((uintptr_t)(p) < 0x10000u)
/* f5-20B: GetDesktopWindow. The desktop is drawn by the native desktop, so
 * this handle names the screen: its rectangle is the screen, its DC is a
 * measurement DC and windows created with it as parent are top-level. */
#define U32_DESKTOP ((HWND)(uintptr_t)0x00010010u)
void u32_window_region_free(struct u32_window *);
BOOL W32API IsMenu(HANDLE);
DWORD u32_progman_rpc(UINT,DWORD,const char *,const char *,struct w32r_reply *,void *,DWORD);
void u32_progman_ansi(char *);
BOOL u32_progman_message(HWND,UINT,WPARAM,LPARAM,LRESULT *);
void u32_progman_cleanup(DWORD);
void u32_session_pump(void);
UINT u32_utf8(char *, UINT, const char *);
/* fx-mdi: window-manager services of child windows (windows.c, paint.c,
 * childframe.c) and the MDI hooks of window creation and destruction
 * (mdi.c). */
void u32_parent_notify(struct u32_window *, UINT event, LPARAM);
void u32_size_messages(struct u32_window *, BOOL creation);
/* fx-winpos: the window-position core (windows.c). Internal SetWindowPos
 * flags that Windows also reports in WINDOWPOS.flags (Wine 10.0
 * include/ntuser.h): the client area kept its size/place, the window
 * changed its minimized/maximized state. U32_POS_DESKTOP: the desktop
 * already placed the window (a user move/size or zoom), it is told again
 * only if the window changed the proposal; U32_POS_NOWIRE: the desktop
 * already shows the window as it is (creation). */
#define SWP_NOCLIENTSIZE 0x0800u
#define SWP_NOCLIENTMOVE 0x1000u
#define SWP_STATECHANGED 0x8000u
#define U32_POS_DESKTOP 1u
#define U32_POS_NOWIRE 2u
BOOL u32_set_window_pos(WINDOWPOS *, UINT mode);
RECT u32_client_in_parent(struct u32_window *);
void u32_minmax(struct u32_window *, MINMAXINFO *result, MINMAXINFO *defaults);
void u32_configure(struct u32_window *, const struct desk_packet *);
void u32_mouse_notify(const MSG *);
void u32_child_moved(struct u32_window *, RECT before);
RECT u32_child_icon_slot(struct u32_window *);
void u32_child_caption(struct u32_window *, HDC, RECT inside);
UINT u32_child_hit(struct u32_window *, POINT screen);
LRESULT u32_child_nc_mouse(HWND, UINT, WPARAM, LPARAM, BOOL *handled);
void u32_child_track(HWND, UINT command, LPARAM);
/* fx-w32resize (windows.c): DESK_V3_SIZEMOVE BEGIN/END of a desktop-tracked
 * move/size loop; the per-step paint and ACK after a CONFIGURE of the loop. */
extern HWND u32_move_size_window;
void u32_sizemove_event(struct u32_window *, const struct desk_packet *);
void u32_sizemove_step(struct u32_window *, uint32_t serial);
BOOL u32_limits_update(struct u32_window *);
/* fx-w32resize (paint.c): what a plain resize of a top-level window exposes
 * (Windows keeps the old client bits at the top left unless the class has
 * CS_HREDRAW/CS_VREDRAW for the dimension that changed). */
void u32_invalidate_resized(struct u32_window *, RECT old_window, RECT old_client);
/* Batch only the affected roots across application callbacks. A callback
 * can destroy its window, pump another tree or enter a modal loop. */
static inline HWND u32_batch_begin(struct u32_window *w) {
  struct u32_window *root=u32_root(w);
  if (!root) return 0;
  if (!root->paint_batch_depth++) root->paint_batch_at=u32_ticks();
  return root->handle;
}
static inline void u32_batch_end(HWND h) {
  struct u32_window *w=u32_window(h);
  if (w && w->paint_batch_depth) w->paint_batch_depth--;
}
/* Non-dispatching storage changes still exclude all presenters. */
extern UINT u32_flush_hold;
struct u32_child_outline *u32_child_outline_suspend(void);
void u32_child_outline_resume(struct u32_child_outline **);
void u32_menu_cancel(HWND);
HICON u32_window_small_icon(struct u32_window *);
void u32_menu_system(HWND, const POINT *at);
#define U32_CHILD_CAPTION 18 /* caption band of a child window with WS_CAPTION */
#define U32_CHILD_FRAME 3    /* sizing border of a child window with WS_THICKFRAME */
struct u32_mdi_create {
  MDICREATESTRUCTA cs; /* lpCreateParams of the child's WM_NCCREATE/WM_CREATE */
  HWND client;
};
BOOL u32_mdi_prepare(struct u32_mdi_create *, HWND client, DWORD *style, int *x, int *y,
                     int *cx, int *cy, HANDLE *id, void **param,
                     const char *klass, const char *title, HINSTANCE);
void u32_mdi_created(HWND child, HWND client);
void u32_mdi_destroyed(HWND);
LRESULT W32API u32_mdi_client_proc(HWND, UINT, WPARAM, LPARAM);
#define U32_MDI_CLASS "MDICLIENT"
/* fx-xprocwin (foreign.c): another process's windows, from the window
 * server (w32srv's directory) and through requests to their threads. */
HWND u32_hwnd_of(uint32_t);                 /* a directory handle, sentinels sign-extended */
UINT u32_utf8_ansi(char *, UINT, const char *);
BOOL u32_foreign(HWND, struct w32r_window *); /* not this process's, and in the directory */
BOOL u32_foreign_origin(HWND, POINT *);     /* any window's client origin on the screen */
BOOL u32_foreign_rects(HWND, RECT *window, RECT *client, struct w32r_window *);
#define U32_TREE_PAGES 64u
#define U32_TREE_DESCENDANTS 1u
struct u32_tree_item {
  struct w32r_window v;
  const char *title, *klass; /* UTF-8, inside the tree's pages */
};
struct u32_tree {
  UINT count, pages;
  struct u32_tree_item *items;
  uint8_t *page[U32_TREE_PAGES];
};
BOOL u32_tree_read(HWND parent, UINT flags, struct u32_tree *);
void u32_tree_free(struct u32_tree *);
void u32_tree_local_order(struct u32_tree *, const HWND *local, UINT n);
const char *u32_tree_title(const struct u32_tree_item *, char *buffer, UINT cap);
const char *u32_tree_class(const struct u32_tree_item *, char *buffer, UINT cap);
UINT u32_children_local(HWND parent, HWND *out); /* windows.c: this process's, stacking order */
BOOL u32_foreign_set_window_pos(HWND, HWND after, int x, int y, int cx, int cy, UINT flags);
HWND u32_foreign_child_at(HWND parent, POINT p, UINT skip); /* fx-xprocwin round 3: ChildWindowFromPointEx */
BOOL u32_winpos_request(HWND, LPARAM, LRESULT *);
#define U32_LONG_OWNER (-1)                  /* fx-xprocwin round 2: the window's thread answers */
int u32_foreign_long_index(const struct w32r_window *, int); /* 0 record, U32_LONG_OWNER, or the error */
LONG u32_foreign_long(const struct w32r_window *, int);
HWND u32_foreign_window_at(HWND top, POINT p);  /* fx-xprocwin round 2 */
uintptr_t u32_foreign_class_long(HWND h, const struct w32r_window *v, int index);
int u32_foreign_class_index(int index);
HWND u32_foreign_last_active(HWND h, const struct w32r_window *record);
BOOL u32_foreign_owner_long(HWND h, int index, UINT kind, uintptr_t *value);
#define U32_GETLONG_WINDOW 0u /* U32_GETLONG lParam: GetWindowLong, */
#define U32_GETLONG_CLASS 1u  /* GetClassLong */
#define U32_OWNER_WAIT_MS 500u /* the longest another process's owner thread is waited for */
LRESULT u32_foreign_request(HWND, UINT, WPARAM, LPARAM);
BOOL u32_show_window(HWND, int, BOOL startup); /* windows.c ShowWindow; startup: STARTUPINFO applies */
BOOL u32_send_detached_from(HWND, const COPYDATASTRUCT *, HWND);
BOOL u32_send_detached(HWND, const COPYDATASTRUCT *); /* w32r4_ports.c: a send nobody waits for */
/* fx-glwindow (paint.c): the GL window's GPU region. */
int32_t W32API w32_user_gl_window(DWORD dc, DWORD action, DWORD *out);
/* Wine 10.0 server/window.c expose_window uses the OLD visible region,
 * not the child's bounding rectangle. Only WS_CLIPSIBLINGS excludes higher
 * opaque siblings: an unclipped child can draw over them. Keep exact pieces; overflow conservatively
 * repaints, rather than losing a real exposure. */
static inline struct u32_region u32_child_old_visible(struct u32_window *w, RECT old) {
  struct u32_region exposed={0};
  struct u32_window *p=u32_window(w->parent);
  RECT client;
  if (!p || !IsWindowVisible(p->handle)) return exposed;
  GetClientRect(p->handle,&client);
  if (!IntersectRect(&old,&old,&client)) return exposed;
  exposed.n=1;exposed.r[0]=old;
  if (!(w->style&WS_CLIPSIBLINGS)) return exposed;
  for (UINT i=0;i<u32_window_end;i++) {
    struct u32_window *s=&u32_windows[i];
    if (!s->handle || s==w || s->parent!=w->parent || s->z<=w->z ||
        !(s->style&WS_VISIBLE) || (s->exstyle&0x20u /* WS_EX_TRANSPARENT */)) continue;
    struct u32_region next=exposed;
    if (u32_region_sub_exact(&next,s->rect)) exposed=next;
  }
  return exposed;
}
#endif
