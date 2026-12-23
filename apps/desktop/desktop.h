/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_APP_DESKTOP_H
#define CIUKI_APP_DESKTOP_H
/* fx-animfluid round 5: a RAM copy moves each 32-bit pixel twice (read and
 * written): copy_bytes counts both, as the window image's copies always did
 * (8 a pixel, 12 a blended one). Plain copies counted 4 until round 4, half
 * of the T23's measured 13.4 ns a pixel (window-animations.md 13.2). */
#define DESK_COPY_BYTES_PX 8u
#include "protocol.h"
#include "animation_trace.h"
#include "theme.h"
struct ciuki_pointer_track;   /* fx-t31-ui: kernel ABI record (ciuki/abi.h) */
#include "start-orb.h"
/* Generated geometry remains the 96 dpi source of truth. fx-startbar: the
 * two shell bars have their own heights; there is no shared DESK_BAR, so
 * every placement names the bar it keeps clear of. DESK_TOPBAR is the top
 * bar (Start tab, tray and clock); DESK_TASKBAR_H the bottom taskbar's
 * minimum (desk_taskbar() gives its configured box on any edge). */
#define DESK_TOPBAR desk_scale(DESK_TOPBAR_BASE)
#define DESK_TASKBAR_H desk_scale(DESK_TASKBAR_BASE)
#define DESK_BARS (DESK_TOPBAR+DESK_TASKBAR_H)
#include "shell_link.h"
#include "startup.h"
#include "access.h"
#include "serialkeys.h"
#include "../libdeskui/mailbox.h"
#include "caret_damage.h"
#include <stddef.h>
struct ciuki_present_drawable;
struct ciuki_w32_display_args;
struct ciuki_w32_native_identity;
#define DESK_CLIENTS ((int)DESK_CLIENT_SLOTS)
/* fx-bc-w32q round 4: launches in flight have their own table (one bit per
 * job in the launcher's 64-bit masks), independent of the window slots. */
#define DESK_LAUNCH_JOBS 64u
/* fx-bc-w32q round 4: the client table holds at most this many descriptors
 * (connection channels, and the surfaces of DOS windows, which the desktop
 * presents directly). Every other window surface is closed once mapped: the
 * mapping keeps its own reference (src/kernel/proc/surface.c), as POSIX
 * mmap does after close. CIUKI_OPEN_MAX (128) minus these 96 leaves 32
 * descriptors for the desktop's own devices, logs, mixer and launch pipes.
 * The last DESK_TASKMAN_DESCRIPTORS stay for the Task Manager connection
 * the desktop launches on Ctrl+Alt+Del. */
#define DESK_CLIENT_DESCRIPTORS 96
/* fx-filesresident: the resident Files' spare window channels (protocol.h DESK_FILES_SPARES) count here too. */
#define DESK_TASKMAN_DESCRIPTORS 2
/* T23 trial c42f556e (docs/validation/t23-win32-hang-shutdown-2026-10-25.md):
 * program connections and program windows never take the last
 * DESK_SYSTEM_SLOTS client slots, so the desktop's own system dialogs ("This
 * program is not responding", Shut Down, the shutdown progress and message
 * boxes) can always open, however many windows the programs create. */
#define DESK_SYSTEM_SLOTS 4
/* The client table is partitioned by tier (Codex reviews of 63c964019 and
 * bc9881f62, P2-5/P2-6 and finding 6): each slot records the tier it was
 * taken at and every tier has its own quota, so admission never depends on
 * the order in which the others filled up. Programs (connections, windows,
 * ordinary built-in windows and message boxes) share DESK_CLIENTS -
 * DESK_SYSTEM_SLOTS; the Task Manager the desktop itself launched on
 * Ctrl+Alt+Del has one slot; the modal prompt of a program being closed or
 * asked to end the session has one; the system dialogs (End Task, Shut
 * Down, the shutdown progress, a message while a session or shutdown runs)
 * have two. Task Manager, the prompt, End Task and Shut Down therefore
 * always coexist. A Task Manager or a prompt takes a program slot while one
 * is free, so its own slot stays for the pressure point. */
enum { DESK_SLOT_PROGRAM, DESK_SLOT_TASKMAN, DESK_SLOT_PROMPT, DESK_SLOT_SYSTEM, DESK_SLOT_TIERS };
#define DESK_SLOT_QUOTA_TASKMAN 1
#define DESK_SLOT_QUOTA_PROMPT 1
#define DESK_SLOT_QUOTA_SYSTEM 2
#define DESK_DAMAGE_MAX 32
struct desk_dirty_row { int32_t left, right; };   /* visible-span painter (compositor.c) */
#define DESK_TX_MAX 64
#define DESK_V3_OVER_MAX 64              /* f2-91: v3 transport overflow behind a full tx ring (lazily allocated) */
#define DESK_V3_SILENT_NS 5000000000ull  /* f2-91: a v3 client silent this long with 128 pending is dropped, fx-ghl: only when no input waits in its overflow (control messages only) */
#define DESK_BORDER DESK_FRAME_BORDER   /* theme.h: one frame geometry for windows and dialogs */
#define DESK_TITLE DESK_FRAME_TITLE
#define DESK_RESIZE_MARGIN 7
/* fx-resize round 2: the status-bar size grip of a sizable libdeskui window (widgets.c DU_GRIP, 13 px in the
 * client's bottom-right corner); desk_resize_hit sizes the window from all of it. */
#define DESK_CLIENT_GRIP 13
#define DESK_EDGE_LEFT 1u
#define DESK_EDGE_RIGHT 2u
#define DESK_EDGE_TOP 4u
#define DESK_EDGE_BOTTOM 8u
/* The Ciuki (Start) button at the left end of the top bar; the Start menu
 * drops from it. Task buttons start DESK_TASK_X from the taskbar's left edge. */
#define DESK_TASK_X 4
#define DESK_BACKGROUND 0x375564u
#define DESK_PORTRAIT_SIZE 256
#define DESK_MENU_MAX 64   /* the integrated image's /Programs holds 39 programs; 32 hid Task Manager, Terminal, Image Viewer and WordPad */
#define DESK_MENU_ROW 28
#define DESK_CLOSE_NS 2000000000ull
/* App scenarios (runtime-selected in the post-fault interaction stage): the
 * launched program gets --test=<its name> and reports ordered checkpoint
 * PINGs whose serials are base+n. */
#define DESK_APP_FILES 1
#define DESK_APP_NOTE 2
#define DESK_APP_CONTROL 3          /* /Programs/control: may send DESK_SETTINGS */
#define DESK_APP_TERMINAL 5         /* launcher-authorized terminal requests */
#define DESK_APP_IDE 4              /* /Programs/ciukide: project LAUNCH only */
#define DESK_APP_QUICKVIEW 6        /* /Programs/quickview: Open File for Editing only */
#define DESK_FILES_CHECKPOINT 0xf2310000u
#define DESK_FILES_CHECKPOINTS 5
#define DESK_NOTE_CHECKPOINT 0xf2320000u
#define DESK_NOTE_CHECKPOINTS 3
#define DESK_APP_CHECKPOINT(kind) ((kind)==DESK_APP_NOTE ? DESK_NOTE_CHECKPOINT : DESK_FILES_CHECKPOINT)
#define DESK_APP_CHECKPOINTS(kind) ((kind)==DESK_APP_NOTE ? DESK_NOTE_CHECKPOINTS : DESK_FILES_CHECKPOINTS)
struct desk_box { int32_t x, y, w, h; };
/* fx-deskselect: a short list of boxes (the background's in-place repaints,
 * the off-screen copy's boxes still to write); a box that overlaps or
 * touches one in the list joins it, and a full list merges into its last. */
#define DESK_DIRTY_BOXES 4u
void desk_box_list_add(struct desk_box *list, unsigned *count, struct desk_box b);
#define DESK_OUTLINE_W 3
#include "shell.h"
#include "sounds.h"
#define DESK_SOUND_PENDING 1
struct desk_damage { unsigned count; struct desk_box boxes[DESK_DAMAGE_MAX]; };
/* Per completed/attempted frame, plus totals for the 2 s hardware sample. */
struct desk_frame_stats {
    uint64_t frames, damage_px, scene_px, presents, lfb_bytes;
    uint64_t composite_ns, present_ns, input_ns, input_lag_ns;
    uint64_t painter_slots; /* sparse client-slot checks in composition/presentation */
    uint64_t completed, frame_ns, frame_p95_ns, frame_max_ns, overruns, dropped;
    /* f2-92: 2D engine requests that succeeded (fills, copies including
     * offscreen-cache copies, writes = cache uploads), engine requests that
     * fell back to software, and rows served from the offscreen caches. */
    uint64_t accel_fills, accel_copies, accel_writes, accel_fallback, cache_rows;
    uint64_t copy_bytes, compare_px; /* clipped RAM copies (bytes read plus bytes written) and pixel equality proofs */
    uint64_t direct_px; /* fx-doswin3 round 3: presented straight from a DOS window's surface */
    /* fx-doswin: frames with a visible DOS window whose damage was composed,
     * by the first reason direct_client refused (frame state, pointer,
     * damage outside that one window, window geometry). */
    uint64_t direct_refused_frame, direct_refused_cursor, direct_refused_damage, direct_refused_geometry;
    uint64_t cache_check_px; /* fx-t23desk: client pixels the offscreen-cache check converted/compared */
    uint64_t scroll_hinted; /* fx-deskaccel: frames whose scroll copy came from a DESK_SCROLL hint */
    /* fx-deskaccel round 4: flip-frame boxes the batched MONO/INVERT/KEYED
     * path composed, and those it left to the plain path (page 1 without
     * the native opcodes it needs). */
    uint64_t flip_batch, flip_batch_refused;
    /* fx-deskmotion: the present stage split (move copy with its beam wait,
     * the exposure, other damage, the queued engine stream) and the WRITE
     * payload the kernel replays with the CPU (WRITE not native). */
    uint64_t move_ns, expose_ns, damage_ns, flush_ns, replay_bytes;
    /* fx-deskmotion2: the engine's move copy runs while the frame is
     * composed (EXA markers): the CPU time the frame then still waited for
     * it (WaitMarker), and the copies queued that way. */
    uint64_t marker_wait_ns, marked_copies;
};
/* f2-92: an unchanged surface kept in engine-only video memory below the
 * scanout (CIUKI_ACCEL_OFFSCREEN rows): the wallpaper/icon background, or a
 * window's content. Video memory equals `shadow` (or the shell background
 * at `serial`) once every row is uploaded; a scanout row is copied from it
 * only after an exact comparison with the composed RAM frame. */
/* fx-deskopen: DESK_VRAM_HOLD, the scene a hold composes off screen (its
 * rows are uploaded as they are composed, so the commit is an engine copy). */
enum { DESK_VRAM_NONE, DESK_VRAM_BACKGROUND, DESK_VRAM_WINDOW, DESK_VRAM_HOLD };
/* fx-deskaccel round 2 (lead decision 2026-11-19): the wallpaper plus three
 * window caches; the EXA off-screen manager places and evicts them. */
#define DESK_VRAM_ENTRIES 4
struct desk_vram_entry {
    int kind, client, valid;
    uint32_t row, width, height, uploaded, serial;
    uint32_t *shadow;
    uint64_t dirty_ns, order;
    /* fx-t23desk (window entries): the client box to compare with the
     * shadow (rows check_first..check_end, columns check_left..check_right;
     * marked where the window is repainted, never polled), shadow rows not
     * yet in video memory, and the client surface the shadow was taken from. */
    uint32_t check_first, check_end, check_left, check_right, stale_first, stale_end;
    const uint32_t *source;
    /* fx-deskselect (the background entry): boxes an icon repaint changed
     * that the engine has not written again; vram_lookup serves none of them. */
    struct desk_box stale_box[DESK_DIRTY_BOXES]; unsigned stale_boxes;
};
#define DESK_LATENCY_BUCKETS 256
#define DESK_DOS_HOTKEYS 32u
#define DESK_LINKS_SCAN 1u
#define DESK_LINKS_GAMES 2u
#define DESK_FRAME_NS 16666667ull /* VBE does not expose measured refresh; conservative 60 Hz */
/* fx-deskselect: the input a drain handles before it returns to the turn's
 * frame (the rest stays queued; the next turn does not sleep): half a frame. */
#define DESK_INPUT_DRAIN_NS (DESK_FRAME_NS/2u)
/* fx-q3msg: while a program holds the full-screen lease (v3_lease_state 1)
 * the desktop composes nothing; its own turns are input, client messages
 * and these cadences: power, saver and services every 2 s, PINGs of the
 * other windows every 5 s (T23 Quake III: 25-30 turns/s, 30-90 ms/s). */
#define DESK_LEASE_TURN_NS 2000000000ull
#define DESK_LEASE_PING_NS 5000000000ull
/* fx-deskmotion: window zoom animation (minimise/restore, maximise/restore,
 * open, close, sheets): 200 ms (AnimateWindow's typical duration, NSWindow's
 * 0.20 s resize time, Compiz's zoom), two caption bands (the leading one and
 * a trail). Outlines with thin edges, and a third element, cost the T23
 * profile several times more (docs/design/window-animations.md). */
#define DESK_ANIM_NS 200000000ull
/* fx-deskopen round 2 (owner 2026-11-20: About opened slowly): the shell's
 * own windows (About, Run, messages, ...) and dialogs (owned windows,
 * Win32 WS_DLGFRAME windows) zoom in 120 ms; programs keep DESK_ANIM_NS. */
#define DESK_ANIM_DIALOG_NS 120000000ull
/* fx-animhw: the longest a zoom waits at its end for the slices of its
 * hold (compositor.c hold_fit) before the rest is composed at once. */
#define DESK_ANIM_EXTEND_NS 250000000ull
#define DESK_ANIM_TRAIL 2
/* Image scaling, blending and row present (ps/pixel). upd13c's live path
 * costs about 78-93 ns/pixel; the earlier traffic-only estimate omitted
 * scalar work. See fx-animhw2 validation. Keep the 90 ns floor even after
 * a cheap opaque or small cached frame; learn slower paths at run time. */
#define DESK_SPRITE_RATE_PS 90000ull
#define DESK_SPRITE_FRAME_NS (DESK_FRAME_NS*15u/16u)
/* Every CPU path reserves a quarter refresh for native turn work, poll
 * rounding and device bursts. A nominally uncapped path needs that margin
 * too. GPU openings keep 15/16; 32-bit closes also reserve uncovered rows. */
#define DESK_SPRITE_CPU_FRAME_NS (DESK_FRAME_NS*12u/16u)
/* Bilinear upscaling keeps the former 32 ns/pixel surcharge over the new
 * plain seed, and its own live learner. This surcharge is an estimate. */
#define DESK_SPRITE_FILTER_RATE_PS 122000ull
/* fx-animfluid round 4: in a ring hold (compositor.c present_ring), a pixel the image
 * uncovers costs the CPU its RAM copy from the staged scene (8 bytes at 1.67 ns on the
 * T23) plus a share of the engine copy's request; the engine copies it from the
 * off-screen rows (about 10 ns a pixel) while the CPU draws the image. */
#define DESK_RING_PS 16000ull
/* The opacity of the image along the motion (1/4096 of its time): a close or
 * minimise is opaque until DESK_SPRITE_FADE_OUT, then fades to nothing at its
 * end; an open or restore from the taskbar is fully opaque from
 * DESK_SPRITE_FADE_IN. */
#define DESK_SPRITE_FADE_OUT 2048
#define DESK_SPRITE_FADE_IN 1638
#define DESK_TIP_GHOSTS 2
enum { DESK_ANIM_ZOOM=1, DESK_ANIM_OPEN, DESK_ANIM_CLOSE, DESK_ANIM_SHEET, DESK_ANIM_MINIMISE, DESK_ANIM_RESTORE, DESK_ANIM_MAXIMISE };
#define DESK_SMALL_FRAME_NS 33333333ull  /* f2-95: 30 fps for continuous small damage */
/* fx-claude-fluid: an input stamp older than this against the turn clock is
 * not the click that started a launch (launch_program, desktop.c). */
#define DESK_LAUNCH_CLICK_NS 10000000000ull
/* fx-fsload: after this many consecutive refused frames (a full-screen DOS
 * VM owns the adapter) the retry waits DESK_REFUSED_NS instead of a frame. */
#define DESK_REFUSED_FRAMES 8u
#define DESK_REFUSED_NS 100000000ull
/* fx-picfreeze: a present refused for a reason other than another owner
 * (EBUSY), a caught signal (EINTR) or a retry (EAGAIN) checks the display
 * grant and the desktop's own output surface at most this often, and the
 * display watchdog (desk_display_watchdog) recovers a display that kept
 * refusing for DESK_DISPLAY_WATCHDOG_NS while the desktop still owns it. */
#define DESK_PRESENT_PROBE_NS 250000000ull
#define DESK_DISPLAY_WATCHDOG_NS 3000000000ull
/* fx-picfreeze round 3: after a refused engine frame the next frames are
 * CPU frames for DESK_ENGINE_QUIET_NS, doubled for every consecutive
 * refusal up to DESK_ENGINE_QUIET_MAX_NS; DESK_ENGINE_OP_BATCH names a
 * refused CIUKI_ACCEL_BATCH (engine_op). */
#define DESK_ENGINE_QUIET_NS 250000000ull
#define DESK_ENGINE_QUIET_MAX_NS 4000000000ull
#define DESK_ENGINE_OP_BATCH 0x100u
/* fx-t26 review: retry of a contended UI mailbox, within one frame. */
#define DESK_MAILBOX_RETRY_NS (DESK_FRAME_NS/2)
#define DESK_INPUT_ACTIVE_NS 250000000ull /* f2-95: input this recent keeps the display rate */
#define DESK_POINTER_RETRY_NS 1000000000ull /* f2-96: software pointer offered back to the engine */
struct desk_gfx_stats {
    uint32_t serial,app_serial,render_us,submit_us,wait_us;
    uint32_t width,height,source_w,source_h,view_w,view_h;
    uint64_t convert_ns,copy_ns,slot_ns;
};
struct desk_client {
    unsigned web_slot; /* 1..CFG_WEB_ITEMS, assigned at Web CREATE only */
    int channel, surface, hello, window, unresponsive, ping_pending, ping_queued, resync_pending;
    /* fx-idlework: the desktop queued something for this window since its
     * last PING. Windows 98 calls a thread hung only while it leaves input
     * unprocessed (IsHungAppWindow: not waiting for input for 5 s); an idle
     * window is not pinged, so it and the desktop both stay asleep. */
    int ping_owed;
    int configure_pending, focus_pending, close_pending;
    int commit_pending, resizable, zoomed;
    unsigned cursor, native_flags;
    /* V3 child slots share the transport's fd but never receive/close it. */
    unsigned v3_peer, v3_id, v3_generation, v3_style, v3_scale;
    int v3_input_access;
    int v3_input_mouse;
    int v3_appearance; /* negotiated resident appearance snapshots */
    unsigned access_events; /* authenticated connection subscription */
    unsigned access_owed;   /* fx-t23logs X1: DESK_ACCESS_LISTENERS not kept by a full transport; desk_flush sends it */
    uint32_t gl_present_request; /* result waits for completed compositor frame */
    unsigned play_dirty,play_drawn; /* selected observer only, no per-frame output */
    /* fx-deskaccel round 2: a DESK_SCROLL since the last frame (1), several
     * that do not combine (-1), none (0); rectangle in surface coordinates. */
    int scroll_hint;
    struct desk_box scroll_dest;
    int32_t scroll_dx, scroll_dy;
    uint32_t v3_win32_tid; /* copied WIN32_HWND identity; activation counterpart */
    unsigned input_layout; /* session locale + 1; zero inherits the user default */
    uint32_t v3_win32_hwnd; /* f5-07B: copied identity for session z-order */
    unsigned v3_failed, v3_last[DESK_CLIENTS], v3_pointer;
    unsigned channel_invalid;   /* poll said POLLNVAL: the number is not ours to close */
    /* Transport roots: ordered overflow behind tx, busy marks and silence
     * clock. fx-inputlat also retains native key/focus typeahead here. */
    struct ciuki_message *v3_over; unsigned v3_over_head, v3_over_count, v3_over_lost;
    /* fx-t23logs D1 (Windows IsHungAppWindow): v3_busy, the transport's
     * backlog overflowed; v3_hung, it then read nothing for DESK_HUNG_NS
     * (v3_progress_ns, or v3_live_ns when a full-screen lease ended later),
     * and only that marks its windows "Not responding". */
    int v3_busy, v3_busy_mark, v3_hung;
    uint64_t v3_live_ns;
    /* fx-gamekeys: an autorepeat was folded into this window's unread one, so
     * its TEXT is in that count too (key_folded); on a transport, the window
     * (slot + 1) whose key edge a full queue could not keep, owed a RESYNC.
     * fx-ghl: key_resync_owed marks any further window of the transport
     * owed one, key_resync_others says the transport has such windows. */
    unsigned key_folded, key_resync_slot, key_resync_owed, key_resync_others;
    uint64_t v3_progress_ns;
    struct desk_box v3_clip;
    int32_t v3_visibility;
    unsigned v3_cursor, v3_cursor_valid;
    /* fx-gamecursor: order of this client's last DESK_SET_CURSOR (desktop's
     * cursor_serial), 0 none; a native client's only while it holds a lease. */
    uint32_t cursor_serial;
    uint32_t v3_lease_w, v3_lease_h, v3_lease_bpp, v3_lease_wanted, v3_lease_mode;
    uint32_t v3_cds_borrower;
    uint32_t v3_lease_cds; /* request origin: 0 ordinary, 1 independent CDS, 2 carrier */
    /* fx-alttab: the granted request carried DESK_V3_LEASE_KEEP_WINDOW
     * (DDSCL_NOWINDOWCHANGES): deactivation never minimises this program.
     * v3_lease_minimized: the deactivation minimised this window; the next
     * grant to its application restores it (desk_v3_reactivate). */
    uint32_t v3_lease_keep, v3_lease_minimized;
    struct desk_pointer_image *v3_cursor_image[4];
    /* fx-bc-w32q round 4: the per-slot buffers below are allocated when a
     * window first uses them (cursor bitmaps, window icons, as the cursor
     * images and the v3 overflow already were) and freed with the slot. */
    uint32_t (*v3_cursor_pixels)[1024];   /* [4][1024] once a cursor bitmap arrived */
    uint8_t v3_hot_x[4], v3_hot_y[4];
    /* fx-exeicons DESK_V3_WINDOW_ICON: the window's own icon (straight
     * ARGB); mask bit 0 16 px, bit 1 32 px, bit 2 the 16 px one is derived.
     * One allocation: v3_icon32 follows the 256 words of v3_icon16. */
    uint32_t *v3_icon16, *v3_icon32;
    unsigned v3_icon_mask;
    uint32_t owner_id;           /* shell modal owner, stable across slot reuse */
    /* fx-owned-dialogs: owned_sub is the v2 owned window number (protocol.h
     * DESK_OWNED_WINDOW, header byte 3) of a slot that shares its anchor's
     * channel (v3_peer); owner_hidden: hidden because an owner in its chain
     * is minimised (Windows: owned windows are hidden with their owner);
     * alert_flashes/alert_ns: caption flashes left after a click on the
     * disabled owner of this modal window, and the next toggle. */
    unsigned owned_sub;
    /* fx-turncost: on an anchor, an owned window (owned_sub) holds a state
     * reply its full ring could not take (owned_queue); desk_flush scans
     * the client table for them only then, not on every flush. */
    int owned_owed;
    int owner_hidden;
    /* fx-extractprogress round 2: a first-level dialog of a detached window (DESK_NATIVE_DETACHED) is a top-level
     * window with a task button; owner_root stops at it. */
    int promoted;
    int owned_at;                 /* the window asked for owned_x/y in its owner's client area */
    int32_t owned_x, owned_y;
    int32_t owned_alt_x, owned_alt_y;   /* fx-owned-dialogs-2: a pop-up's place when x/y does not fit */
    unsigned alert_flashes;
    uint64_t alert_ns;
    uint32_t v3_limits[4];       /* G4: WM_GETMINMAXINFO track sizes (min w/h, max w/h), 0 default */
    void *console_view; /* private desktop-owned Win32 console presentation */
    int minimized, internal, closing, program;   /* internal: DESK_INTERNAL_* kind; program: 1 Files, 2 CiukNote, 3 Control Panel */
    int collapsed;                /* retained shade state, independent of maximize */
    char folder_path[FM_PATH];    /* completed Files identity, never the caption */
    char folder_pending[FM_PATH]; /* ordered identity/open request assembly */
    unsigned folder_bytes, folder_total, folder_opcode, folder_serial;
    int folder_valid;
    uint32_t launch_env;          /* fx-filesresident: the launch environment's signature (desktop.c launch_bind) */
    int32_t shade_height;
    int taskman;                  /* f2-33: launched /Programs/tasks; may send task requests */
    int sysapp;                   /* G30: launched sysinfo/sysmon/schedtask/resmeter; window list and argument-free catalogue launches */
    int selftest;                 /* fx-area-selftest: the /Programs/areatest started for a trial request (areatest_desk.c) */
    uint64_t last_damage_ns;      /* fx-area-selftest: its latest frame (AREATEST WINDOW) */
    uint32_t damages;             /* fx-area-selftest: frames received */
    /* fx-areafix1 (caret_damage.h): the latest frame that was not a caret
     * blink, the blinks counted apart, the blink tracker, and this damage's
     * verdict (client_frame_ready). */
    uint64_t content_damage_ns;
    uint32_t caret_damages;
    struct desk_caret_track caret_track;
    int damage_caret;
    int gfxdemo;                  /* launch-bound graphics diagnostics authority */
    int dosbox;                   /* launch-bound DOS full-screen menu */
    /* fx-pif DOS_POLICY of a DOS window (protocol.h): dos_policy once one
     * arrived; flags DESK_DOS_*, the Windows shortcut keys the desktop keeps,
     * the window's shortcut key (HOTKEYF), its program key for switching. */
    int dos_policy;
    uint32_t dos_flags, dos_keys, dos_hotkey, dos_run;
    int mixer;                    /* launched Volume Control or Music Player; may send MIXER_SET */
    int awaiting_frame;           /* launched graphical program that has not sent its first DAMAGE yet */
    int launch_frame_pending;    /* first DAMAGE accepted, awaiting successful desktop present */
    int launch_feedback_remote; /* Win32 feedback is owned by the kernel */
    int w32_client;             /* fx-dosfromwin: accepted through the kernel's Win32 desktop service */
    uint64_t launch_input_ns;     /* original click, retained through first-frame presentation */
    uint64_t launched_ns;         /* its launch time (desktop.c: the gate scenarios' input hold) */
    uint64_t window_ns, damage_ns; /* fx-15: its first CREATE_WINDOW and first frame (first-frame record) */
    int animated;                 /* fx-deskmotion: it zoomed (or unrolled) open, so it zooms closed */
    /* fx-deskopen: a launched native window is not in the scene before its
     * first DAMAGE (desk_client_pending); after DESK_OPEN_PLACEHOLDER_NS
     * without one it shows its complete placeholder (frame and erased client
     * area). shown_ns: when its first complete frame reached the screen;
     * partial: a frame of it was presented before its first DAMAGE. */
    int placeholder, launch_zoomed;   /* launch_zoomed: its launch zoomed from the click (desk_animate_launch) */
    /* fx-hlreturn round 6: shown by DirectDraw for its display mode
     * (DESK_V3_PLACE_MODE): out of the scene and of hit testing until this
     * time, or until the hold ends earlier (client.c mode_show_end); 0 none. */
    uint64_t mode_show_until;
    /* fx-animfluid round 2: where its launch was clicked (the icon or menu row under the
     * pointer) and when: its first window grows out of that box (desk_animate_open). */
    struct desk_box launch_source;
    uint64_t launch_source_ns;
    uint64_t shown_ns, zoom_end_ns;   /* zoom_end_ns: its open or launch zoom ended (or 0) */
    unsigned partial;
    int shown_image;              /* fx-animfluid round 5: first shown as its open motion's image (first-show image=1) */
    int v3_shown;                 /* fx-deskmotion2: a Win32 window shown since its last hide (v3_place) */
    uint64_t tip_in_ns;           /* fx-followups1: a tooltip window fading in since this time (0: opaque) */
    unsigned tip_step;            /* the last fade step damaged (client.c desk_tip_tick) */
    int spawn_pending;            /* fx-8: slot reserved while the launcher worker creates its process */
    int accept_files;             /* fx-19: DragAcceptFiles (DESK_ACCEPT_FILES) */
    /* fx-notify: the native notification being assembled from DESK_NOTIFY
     * messages (HEAD .. SHOW); notify_serial 0 when none. */
    struct nc_spec notify_draft;
    uint32_t notify_serial, notify_body;
    int flash;                    /* G18: visual inversion, never activation */
    /* fx-instfocus: a window shown without the activation (a background
     * service notice, a late AutoPlay or logon window) asks for attention
     * on its taskbar button only, as Windows does when it refuses a
     * foreground switch (FlashWindowEx FLASHW_TRAY, uCount =
     * SPI_GETFOREGROUNDFLASHCOUNT, then the button stays highlighted): its
     * caption keeps the inactive colours. notice_flash_ns: the next toggle,
     * UINT64_MAX once the button is steady, 0 when activated; tray_flash:
     * the button's highlight; notice_flashes: toggles left. */
    uint64_t notice_flash_ns;
    int tray_flash;
    unsigned notice_flashes;
    /* Extended FlashWindowEx: desktop-owned transitions, independent of
     * the application's pump and foreground-refusal attention. */
    unsigned flash_flags;
    int flash_caption, flash_tray;
    uint64_t flash_next_ns, flash_period_ns, flash_toggles;
    int initial_show;             /* shortcut Run state, consumed on CREATE */
    unsigned launch_origin;      /* retained through asynchronous presentation */
    int launch_origin_pending;   /* Win32 PID result has not been published yet */
    uint64_t fg_grant_ns;        /* fx-xprocwin round 2: launched for the user at this time (struct desk_fg grants) */
    /* fx-xprocwin round 3: on a connection's anchor slot, the Win32 menu the
     * program is tracking (DESK_FG_MENU: its owner window, 0 none). */
    uint32_t fg_menu_hwnd;
    /* G3: session_aware: the window registered for QUERY_END_SESSION;
     * session_end: 1 send END_SESSION(1) at the end of the session, 2 the
     * Win32 broker delivered WM_ENDSESSION (no close message); close_sent_ns:
     * when the pending close request was sent (hung-program detection). */
    int session_aware, session_end;
    uint32_t session_serial; /* query serial echoed by this window's END_SESSION */
    int power_aware, power_pending, power_granted;
    uint32_t power_serial;
    uint64_t close_sent_ns;
    /* T23 c42f556e, Windows HungAppTimeout after End Task: when End Task
     * asked this program to close (0: no End Task pending); a window of the
     * program still open DESK_HUNG_NS later gets "This program is not
     * responding" whether or not it answers PINGs. close_later: the program
     * answered CLOSE_ACK LATER and is showing its own prompt. */
    uint64_t end_task_ns;
    uint64_t hang_retry_ns;       /* Wait/Cancel starts a fresh HungAppTimeout */
    int close_later;
    int slot_tier;   /* DESK_SLOT_*: the tier this slot was taken at (quota accounting) */
    uint32_t pid, serial, version, window_id;
    uint32_t minor, resize_serial, applied_serial;
    int first_paint_optin; /* native CREATE accepts the hidden-surface acknowledgement */
    /* fx-w32resize: a Win32 window's move/size loop the desktop tracks
     * (DESK_V3_SIZEMOVE). v3_sizemove: the loop runs and its proposals are
     * paced; v3_cfg_*: the last CONFIGURE sent (serial, unscaled content
     * size), v3_cfg_inflight its serial while unacknowledged, v3_cfg_owed a
     * newer proposal waiting for that ACK; sm_*: the loop's record. */
    int v3_sizemove, v3_cfg_owed;
    uint32_t v3_cfg_serial, v3_cfg_w, v3_cfg_h, v3_cfg_inflight;
    uint32_t sm_edge, sm_flags, sm_proposals, sm_sent, sm_held, sm_coalesced, sm_acked, sm_late_resizes;
    uint64_t sm_begin_ns, sm_sent_ns, sm_lag_max_ns;
    uint32_t min_width, min_height, max_width, max_height, step_width, step_height;
    uint64_t ping_sent_ns, next_ping_ns, order;
    uint64_t task_order; /* stable creation order; activation changes only order */
    uint64_t rx_empty_ns; /* transport root: this receive turn's EAGAIN, zero if incomplete */
    int rx_tracked;       /* real receive turns, versus direct protocol fixtures */
    struct ciuki_surface_info info;
    const uint32_t *pixels;
    struct desk_box frame;
    struct desk_box text_caret; uint64_t text_caret_stamp;
    struct desk_box restore;
    struct desk_box gfx_box; /* scene source shares this origin in the client surface */
    uint32_t gfx_width, gfx_height, gfx_serial;
    int gfx_pending;
    int gfx_reply_pending, gfx_result;
    uint64_t gfx_completed_ns, gfx_next_ns;
    int gfx_timing;
    struct desk_gfx_stats gfx_stats;
    /* fx-glwindow DESK_GPU_WINDOW: the window's GPU-owned region. gpu_state
     * 0 none, 1 granted (the kernel drawable exists with no boxes: the
     * desktop still presents the region from RAM), 2 presenting (the client
     * swaps on the GPU; the published boxes are never presented from RAM).
     * gpu_box is in surface pixels; gpu_published the last record sent to
     * the kernel (allocated while granted). */
    int gpu_state;
    struct desk_box gpu_box;
    uint32_t gpu_handle, gpu_generation;
    struct ciuki_present_drawable *gpu_published;
    char title[DESK_TITLE_MAX + 1];
    char application[64];        /* launch-bound program identity, never supplied by a client */
    char application_path[DESK_ARG_MAX + 1]; /* native launch path, including subfolders */
    char image[64];              /* fx-notify: the launched module's file name (Win32 EXE), set by the desktop */
    /* Transmit ring of a connection slot (DESK_TX_MAX messages), taken
     * from the desktop's tx_pool at its first queued message; window slots
     * of a V3 or owned window queue on their connection's ring. */
    struct ciuki_message *tx;
    unsigned tx_head, tx_count;
    struct desk_task_snapshot *task_snapshot; /* bounded WINDOW_INFO stream, freed with the connection */
};
static inline int desk_web_client(const struct desk_client *c)
{ return c->version==DESK_V3_VERSION && (c->v3_style&DESK_V3_DESKTOP); }
static inline int desk_layer_above(const struct desk_client *a,const struct desk_client *b)
{ return desk_web_client(a)!=desk_web_client(b) ? !desk_web_client(a) : a->order>b->order; }
static inline int desk_can_zoom(const struct desk_client *c)
{ return (c->resizable && !(c->v3_style&DESK_V3_NOMAXBOX)) || (c->dosbox && c->minor==DESK_PLACEMENT_MINOR); }
/* lead 2026-12-10: a Win32 window without WS_MINIMIZEBOX has no minimise button (native windows: v3_style 0). */
static inline int desk_can_minimize(const struct desk_client *c) { return !(c->v3_style&DESK_V3_NOMINBOX); }
static inline int desk_task_visible(const struct desk_client *c)
{
    /* fx-owned-dialogs: the shell buttons unowned windows only (Win32, native
     * dialog windows and the shell's own message boxes owned by a program). */
    if (c->window && c->promoted && c->owned_sub) return 1;   /* fx-extractprogress round 2 */
    if (c->native_flags&DESK_NATIVE_DETACHED) return 0;
    return c->window && !desk_web_client(c) && !c->owner_id && !c->owned_sub && (c->version!=DESK_V3_VERSION ||
        ((c->v3_style&3)!=DESK_V3_TOOL && !(c->v3_style&DESK_V3_NOTASK) && c->minimized!=2));
}
/* fx-acc10: a client the liveness PING covers. desk_tick sends PINGs and
 * desktop_pause_ns takes PING deadlines from exactly this set; a hidden
 * window (minimized==2) has neither, as fx-q3shortcut decided. */
/* fx-owned-dialogs-2: an owned pop-up that never takes the activation
 * (menus, combo lists, tooltips; protocol.h DESK_OWNED_NOACTIVATE). */
static inline int desk_noactivate(const struct desk_client *c)
{ return c->window && (c->owned_sub || (c->v3_peer && c->owner_id)) && (c->v3_style&DESK_OWNED_NOACTIVATE); }
struct desktop;
int desk_ping_tracked(const struct desktop *, const struct desk_client *);
int desk_fault_held(const struct desktop *, uint32_t pid);   /* fx-hlnew */
uint64_t desk_ping_due(const struct desktop *, const struct desk_client *);   /* fx-q3msg */
uint64_t desk_busy_deadline(const struct desktop *, const struct desk_client *);   /* fx-t23logs D1: UINT64_MAX when none */
struct desk_ops {
    int (*send)(int, const struct ciuki_message *, uint32_t);
    /* Production supplies all callbacks; isolated host models may omit
     * unused ones. Without info, present recovery only records the refusal. */
    int (*info)(int, struct ciuki_surface_info *);
    void *(*map)(int, int);
    int (*unmap)(void *, size_t);
    int (*close)(int);
    int (*present)(int, int, const struct ciuki_rect *);
};
struct desk_program { char name[64], path[DESK_ARG_MAX + 1]; };
int desk_program_insert(struct desk_program *, unsigned *, const char *, const uint8_t *, size_t);
/* fx-8: who asked for a launch, so that a launch completing on the launcher
 * worker reports its result the way the synchronous call did (Windows 9x
 * shell: ShellExecute returns at once, a failure is reported later). */
/* fx-sshfix L6: DESK_LAUNCH_BRIDGE, a LAUNCH of the same-user console bridge
 * (console_bridge_desktop.c); serial is the bridge's token, the outcome goes
 * back to the SSH client (desk_console_bridge_completed). */
enum { DESK_LAUNCH_SHELL, DESK_LAUNCH_RUN, DESK_LAUNCH_GAME, DESK_LAUNCH_AUTOPLAY, DESK_LAUNCH_CLIENT, DESK_LAUNCH_SCHEDULE, DESK_LAUNCH_STARTUP,
       DESK_LAUNCH_BRIDGE, DESK_LAUNCH_LOGON, DESK_LAUNCH_SELFTEST,
       DESK_LAUNCH_PRINTCONN /* Printers started for a Win32 AddPrinterConnection (printconn.c). */ };
/* fx-xprocwin round 3: or'ed into the origin a queued launch gives the Win32
 * launcher (desk_w32_launch_origin strips it): the program that asked for
 * the launch could not set the foreground, so the process started for it
 * gets no foreground right (SetForegroundWindow: "The calling process was
 * started by the foreground process"). */
#define DESK_LAUNCH_NO_FOREGROUND 0x100u
struct desk_launch_request {
    unsigned origin;
    char label[48];
    /* DESK_LAUNCH_CLIENT: the TASK_RESULT owed to this requester, which is
     * matched again by slot, channel and PID before the late reply. */
    int client, channel, recent;
    int embedded_media; /* internal ownership of a validated temporary launch argument */
    int fg_grant;       /* fx-xprocwin round 2: decided when requested; the started process may take the foreground */
    int fg_denied;      /* fx-xprocwin round 3: the requester could not set the foreground (decided before a queued launch) */
    uint32_t pid, serial, opcode;
    char argument[DESK_ARG_MAX + 1];
    char run_command[DESK_RUN_MAX]; /* internal async Run completion, never on the wire */
};
struct desk_child { uint32_t pid; uint64_t close_ns; int term_sent, close_deferred, pending;
    /* fx-bc-dospipe: a DOS Box started by DOS_PIPE owes its requester (slot,
     * channel and PID matched again) TASK_RESULT(serial, DOS_PIPE_EXIT) when
     * it ends: the status it reported, else -EIO. */
    int pipe, pipe_client, pipe_channel, pipe_reported;
    uint32_t pipe_requester, pipe_serial;
    int32_t pipe_status; };
#define DESK_POWER_CLOSE_NS 3000000000ull
#define DESK_POWER_RETRY_NS 250000000ull
#define DESK_POWER_BUSY_NS 5000000000ull
/* Windows WaitToKillAppTimeout (20000 ms): how long a program may take to
 * end after WM_ENDSESSION before the End Task dialog; CiukiOS never ends a
 * Win32 program automatically while its WM_ENDSESSION may still be running
 * (Codex review P1-2): past this bound the user is asked ("Some programs are
 * still running", Force). */
#define DESK_WAIT_TO_KILL_NS 20000000000ull
/* An orderly call 73 that has not returned (a disk operation that does not
 * finish, review P1-1) for this long is reported as busy, and Force then
 * offers the forced restart or power off. The kernel bounds each shutdown
 * preflight wait to 5 s (storage_shutdown_wait_ms). */
#define DESK_POWER_CALL_NS 15000000000ull
/* Every live process the kernel can hold (CIUKI_PROCESS_MAX), so no storage
 * holder is left out of the power sequence (review P2-4). */
#define DESK_POWER_TARGETS 64
enum { DESK_POWER_IDLE, DESK_POWER_CLOSING, DESK_POWER_RETRY,
       DESK_POWER_BUSY, DESK_POWER_FORCE, DESK_POWER_DONE };
struct desk_power_target {
    uint32_t pid;
    int owned, terminated, gone;
    int w32;   /* a Win32 broker process: its WM_ENDSESSION completion governs the automatic SIGTERM */
    char name[DESK_TITLE_MAX + 1];
};
struct desk_power_sequence {
    int state, action, window, previous_focus, prepared;
    unsigned count;
    uint64_t close_deadline, busy_deadline, next_try;
    struct desk_power_target targets[DESK_POWER_TARGETS];
    /* Win32 end of session (review P1-2): w32_asked when the broker COMMIT
     * delivered WM_ENDSESSION(TRUE); w32_ended when its STATUS reported every
     * delivery done (the programs may then be ended, as Windows does after
     * WM_ENDSESSION returns); neither: the Win32 programs were never asked
     * (broker unavailable) and only the user's Force may end them. */
    int w32_asked, w32_ended, w32_unknown;
    uint64_t w32_commit_ns, w32_next_status;
    int w32_list_error;         /* the last W32R_SHUTDOWN_LIST failure (review P2-4), 0 none */
    int w32_list_retry;         /* the list is fetched again on the next tick */
    int w32_listed;             /* the list succeeded at least once (the Win32 inventory is known) */
    int targets_overflow;       /* a live process could not be entered in the table (review 2, finding 8) */
    uint64_t flush_deadline;
    int session_flushed;
    int flush_error;            /* lifecycle flush refusal; dirty state/session retained */
    int last_error;             /* the last refusal of the power call (EBUSY, EAGAIN) named by the busy dialog */
    uint32_t serial;            /* this sequence's request serial: a worker result from another is discarded */
    /* An orderly call 73 running on another thread (review P1-1). */
    uint64_t call_started_ns;
    int call_stuck;
    int worker_inflight;        /* review 3, finding 2: the worker has not returned (a timeout never clears it) */
    /* Review 3, finding 1: the desktop's own readiness checks (sound tail,
     * settings/wallpaper/folder/media workers) are bounded by the same
     * DESK_POWER_CALL_NS; past it the busy dialog offers Force, which
     * bypasses them (forced power keeps their resources). */
    uint64_t aux_started_ns;
    int aux_stuck;
    /* Force already ended the programs once (SIGKILL); the next Force is the
     * forced restart or power off (CIUKI_POWER_FORCE_*). */
    int forced, force_power;
    int auto_ended;   /* fx-endsession round 2: AutoEndTasks ended the Win32 programs at WaitToKillAppTimeout, once */
    int stopped;                /* fx-sessionend: DONE with devices stopped ("safe to turn off") */
    char text[400];
};
/* G4: the taskbar's window arrangement with its Undo (client.c). Windows 98
 * keeps the previous positions of the windows an arrangement moved, so that
 * the menu offers Undo Cascade, Undo Tile or Undo Minimize All until the
 * next arrangement. Windows are identified by window_id (stable across
 * slot reuse); windows that closed meanwhile are skipped by the undo. */
enum { DESK_ARRANGE_NONE, DESK_ARRANGE_CASCADE, DESK_ARRANGE_TILE_H, DESK_ARRANGE_TILE_V, DESK_ARRANGE_MINIMIZE_ALL };
struct desk_arrange_saved {
    uint32_t window_id;
    struct desk_box frame, restore;
    int32_t shade_height;
    uint8_t minimized, zoomed, collapsed;
};
struct desk_arrange_undo {
    int kind;                       /* DESK_ARRANGE_*: the operation Undo reverses, or none */
    unsigned count;
    uint32_t focus_id;              /* window_id that was active before the operation */
    struct desk_arrange_saved windows[DESK_CLIENTS];
};
/* G3 end of session (docs/design/desktop-shell.md, "End of session"):
 * Windows 9x WM_QUERYENDSESSION / WM_ENDSESSION. Shut Down, Restart and Log
 * Off ask every program in turn, topmost window first; a program may show
 * its own prompt and the session waits for the user with no deadline while
 * the program answers PINGs. A program unresponsive for DESK_HUNG_NS (the
 * Windows 9x HungAppTimeout, 5000 ms) gets "This program is not responding"
 * with End Task and Cancel; a running DOS program gets the Windows 98
 * "cannot shut down this program automatically" warning. Any veto, No or
 * Cancel ends the session with every program still running; only when all
 * agreed does desk_power_begin run the fx-5 power sequence. */
#define DESK_HUNG_NS 5000000000ull
/* fx-endsession round 2: HKCU\Control Panel\Desktop AutoEndTasks,
 * HungAppTimeout and WaitToKillAppTimeout as last read from the user's hive
 * (desktop.c endtask_registry.inc: at logon and when an end of session
 * begins); until then the Windows defaults (AutoEndTasks 0, DESK_HUNG_NS,
 * DESK_WAIT_TO_KILL_NS). */
#include "endtask_values.h"
_Static_assert(DESK_HUNG_NS==(uint64_t)DESK_ENDTASK_HUNG_DEFAULT_MS*1000000ull &&
               DESK_WAIT_TO_KILL_NS==(uint64_t)DESK_ENDTASK_WAIT_DEFAULT_MS*1000000ull,
               "one default per timeout");   /* l10n-ignore: build check */
/* fx-endtask: while a dialog opened on behalf of a process is shown (not
 * responding, MS-DOS warning, Win32 crash), how often the desktop checks that
 * the process still exists and still has a visible window. */
#define DESK_OWNER_CHECK_NS 500000000ull
/* fx-endtask: notice flag of a Win32 crash dialog whose process the kernel
 * holds at the fault until Close (diagnostics.c w32_report_call: the faulting
 * thread waits for diag_crash_closed); the dialog closes if that process is
 * ended otherwise. Native and Win16 fault notices report an ended program. */
#define DESK_FAULT_HELD 0x80000000u
#define DESK_SESSION_POLL_NS 20000000ull  /* Win32 broker status cadence */
enum { DESK_SESSION_IDLE, DESK_SESSION_QUERY };
#define DESK_DIALOG_DISPLAY_RECOVERY 4
/* fx-testerlogs: "Shut down failed" with OK and Collect logs for CiukiOS. */
#define DESK_DIALOG_SHUTDOWN_FAILED 5
/* fx-peimage round 2: the system's "insert the disk" prompt (kernel
 * W32_REPORT_HARD_ERROR, Windows 9x volume tracking / NT {No Disk}): Retry
 * and Cancel; v3_restart_flags holds the prompt's id. Closing it is Cancel. */
#define DESK_DIALOG_HARD_ERROR 6
enum { DESK_PART_WINDOW, DESK_PART_LEGACY, DESK_PART_WIN32 };
enum { DESK_PART_WAITING, DESK_PART_QUERIED, DESK_PART_ASKING, DESK_PART_AGREED, DESK_PART_GONE };
struct desk_session_part {
    int kind, state, answered;
    uint32_t window_id, pid, serial, ping; /* ping: first PING serial sent after the query */
    uint64_t sent_ns;
};
/* Win32 broker seam (w32srv W32R_ENDSESSION; the values are W32R_SESSION_*). */
#define DESK_W32_SESSION_BEGIN 1u
#define DESK_W32_SESSION_STATUS 4u
#define DESK_W32_SESSION_RESET 5u
#define DESK_W32_SESSION_CANCEL 6u
#define DESK_W32_SESSION_COMMIT 7u
#define DESK_W32_SESSION_HOLD 0x100u   /* BEGIN flag: wait for COMMIT/CANCEL after the queries */
#define DESK_EWX_LOGOFF 0u
#define DESK_EWX_SHUTDOWN 1u
#define DESK_EWX_REBOOT 2u
#define DESK_EWX_POWEROFF 8u
/* fx-endsession: REFUSING is a refusal known at once (WM_ENDSESSION(FALSE)
 * still in delivery; VETOED once that is done); with either, pid/hwnd name
 * the window that answered FALSE (0: none known). While a query runs,
 * delivered is a bit mask: DESK_W32_FETCHED once the window's thread took
 * the message, DESK_W32_UNREACHABLE while that thread cannot be notified at
 * all. Neither an unfetched nor an unreachable window is ever an answer: it
 * is not responding after DESK_HUNG_NS. */
enum { DESK_W32_PENDING, DESK_W32_ENDED, DESK_W32_VETOED, DESK_W32_HELD, DESK_W32_REFUSING };
#define DESK_W32_FETCHED 1u
#define DESK_W32_UNREACHABLE 2u
struct desk_w32_status { uint32_t state, pid, hwnd, delivered; };
/* G11 (docs/design/power-policy.md): WM_POWERBROADCAST through the same
 * broker (W32R_ENDSESSION indices W32R_POWER_*). STATUS state: 0 running,
 * 1 delivered, 2 denied (BROADCAST_QUERY_DENY); pid = windows that granted. */
#define DESK_W32_POWER_BEGIN 8u
#define DESK_W32_POWER_STATUS 9u
#define DESK_W32_POWER_RESET 10u
#define DESK_POWER_QUERY_NS 20000000000ull   /* PBT_APMQUERYSUSPEND: ~20 s, then agreement */
#define DESK_PBT_QUEUE 4
enum { DESK_STANDBY_IDLE, DESK_STANDBY_QUERY, DESK_STANDBY_SUSPEND };
struct desk_pbt { uint32_t event, lparam; };
struct desk_power_broadcast {
    struct desk_pbt queue[DESK_PBT_QUEUE];
    unsigned count;
    uint32_t serial;
    int w32_running;
    uint32_t sequence_done;
    int sequence_denied;
    int running, denied;            /* denied: the last finished query */
    struct desk_pbt current, done;  /* done: the last finished broadcast (event + 1, 0 none) */
    uint64_t started_ns;
    int standby, standby_lparam, hibernate;    /* DESK_STANDBY_* */
    unsigned broadcasts, standbys;
    int standby_error;
    int resume_pending;
    uint64_t resume_input_ns;
    /* fx-sshfix round 2: a remote request runs the sequence (the system power
     * request or the same-user console bridge): lParam 0, the resume lock
     * whatever the preference; system_serial: the kernel's request to report
     * (call 73 SYSTEM DONE), 0 for the bridge. fx-sshfix round 3: forced
     * (SHUTDOWN /H /F, /STANDBY /F): no PBT_APMQUERYSUSPEND, programs get
     * PBT_APMSUSPEND only (Windows' forced suspend). */
    int remote, forced;
    uint32_t system_serial;
};
/* The broker may be stalled or busy (an ExitWindowsEx restart owns it): its
 * BEGIN/STATUS errors are retried for this long, then the Win32 programs are
 * "unknown" (never agreed, review P1-3): their windows are closed as any
 * other and only the user's Force ends them. */
#define DESK_SESSION_BROKER_NS 5000000000ull
/* Review 2, finding 1: a process End Task killed during the Win32 turn that
 * the broker still reports after this long (a thread in a kernel wait keeps
 * it alive and its broker connection open) is not waited for any more: the
 * Win32 part becomes unknown and the power sequence, with Force, follows. */
#define DESK_KILL_WAIT_NS 5000000000ull
struct desk_session {
    int state, action;
    unsigned count, at;
    uint32_t flags, serial;
    struct desk_session_part parts[DESK_CLIENTS + 1];
    uint32_t w32_pid, w32_hwnd, w32_delivered;
    uint64_t w32_since, w32_next;
    /* Review P2-7: window_id watermark when the query was fetched; a newer
     * window of that process is its prompt (DialogBox/MessageBox), waited for
     * without a deadline while it answers. Without one the query is bounded
     * by DESK_WAIT_TO_KILL_NS, then the End Task dialog asks the user. */
    uint32_t w32_mark, w32_poll_mark;   /* poll_mark: the watermark at the previous STATUS poll */
    uint64_t w32_error_since;   /* first broker error of the current retry window, 0 none */
    int w32_unknown;            /* the broker never answered: Win32 programs not asked */
    int w32_committed;          /* COMMIT delivered WM_ENDSESSION(TRUE) (read by desk_power_begin) */
    int w32_commit_pending;     /* all agreed; the queued Commit is the closing boundary */
    uint32_t w32_killed_pid;    /* End Task killed this process during the Win32 turn (finding 1) */
    uint64_t w32_killed_ns;
    int escalated;              /* review 3, finding 6: the user asked for the End Task dialog; it stays until answered */
    int force;   /* G11 alarm "Force": a program that stops responding is ended */
    /* fx-endsession: nobody is at the machine to answer (the system's own
     * end of session, desktop.c system_end_service; kernel proc/power_end.c
     * ends what is left after its grace). A program that is not responding
     * is ended without the End Task dialog waiting, and one still holding
     * its query DESK_WAIT_TO_KILL_NS after it took it is ended too, prompt
     * or not (Windows AutoEndTasks = 1 / EWX_FORCEIFHUNG: "forces hung
     * applications to close and does not display the dialog box"). */
    int unattended;
    uint32_t w32_unreachable;   /* the window in turn cannot be notified (recorded once per turn) */
};
/* The "This program is not responding" (End Task, Cancel) and DOS warning
 * (Yes, No) dialogs: one at a time, for a window close, End Task or the session. */
enum { DESK_HANG_NONE, DESK_HANG_NOT_RESPONDING, DESK_HANG_DOS };
struct desk_end_task {
    int kind, window, session;
    uint32_t pid, target;          /* target: the program's window id, 0 for a Win32 broker target */
    char name[DESK_TITLE_MAX + 1];
};
/* G25 accessibility glue state (access_desktop.c); the engine is struct access (access.h). */
#define DESK_ACCESS_SOURCE 0xACC0u  /* input event source of MouseKeys pointer events: not scaled by the mouse speed */
struct desk_access {
    struct access eng;
    int started;
    unsigned shown_bits;            /* tray indicator state last painted */
    int shown_visible;
    int flash_active; struct desk_box flash; uint64_t flash_until;
    /* Magnifier (docs/design/accessibility.md): the panel and what it shows */
    int mag_shown, mag_pending;
    struct access_mag_box mag_panel, mag_source;
    int mag_mx, mag_my, mag_hw; unsigned mag_shape, mag_level, mag_invert;
    uint64_t mouse_stamp, focus_stamp, tracking_serial; int track_mx,track_my; int focus_cx, focus_cy; uint32_t focus_window;
    int mag_side;
    /* fx-bc-acc1 AC-6: SerialKeys (serialkeys_desktop.c); sk_fd is valid once sk_ready. */
    struct serialkeys sk;
    int sk_ready, sk_fd, sk_logged;
    uint32_t sk_port, sk_baud, sk_setting_baud;
    uint64_t sk_retry_ns;
};
/* DOS-9: close the session, commit physical-DOS startup and a loader
 * one-shot, then use the ordinary flush/unmount/quiesce/reboot path.
 * No resident DOS VM owns storage after this boundary. */
#define DESK_ACTION_DOSMODE 4
enum { DESK_DOSMODE_IDLE, DESK_DOSMODE_CONFIRM, DESK_DOSMODE_PENDING, DESK_DOSMODE_ACTIVE, DESK_DOSMODE_RETURNING };
struct desk_dosmode {
    int prepared;
    int state, client, failed;   /* client: slot + 1 of the session's DOS Box, 0 none */
    uint32_t pid;
    uint64_t since;
    unsigned sessions;
    char command[97];            /* empty: Restart in MS-DOS mode (the prompt) */
    char profile_key[97];
    char directory[97];          /* explicit physical Start in, empty: profile */
    int guest;                   /* fx-gap61: command/directory are DOS-window paths */
};
struct desk_render_cache;
struct desk_clipboard;
struct ciuki_input_lease;
/* fx-xprocwin round 2: the Windows 98 foreground lock (Microsoft Learn,
 * SetForegroundWindow, LockSetForegroundWindow, AllowSetForegroundWindow and
 * SystemParametersInfo SPI_GET/SETFOREGROUNDLOCKTIMEOUT and
 * SPI_GET/SETFOREGROUNDFLASHCOUNT; Windows 2000 Registry Reference,
 * ForegroundLockTimeout 200000 ms and ForegroundFlashCount 3). The desktop
 * owns the foreground, so it decides every activation a program asks for.
 * pid 0 is the desktop itself (its shell, menus and internal windows). */
#define DESK_FG_GRANTS 16u
#define DESK_FG_ANY 0xffffffffu          /* ASFW_ANY */
#define DESK_FG_LOCK_TIMEOUT_MS 200000u  /* ForegroundLockTimeout default */
#define DESK_FG_ANCESTORS 8u
struct desk_fg {
    uint32_t input_pid;      /* the process the last key or button press went to (0 the desktop) */
    uint64_t input_ns;       /* when (0: no press since the desktop started) */
    uint32_t lock_pid;       /* LockSetForegroundWindow(LSFW_LOCK) caller, 0 none */
    uint32_t allow_pid;      /* AllowSetForegroundWindow target or DESK_FG_ANY, 0 none */
    uint32_t allow_from_pid; /* explicit delegation by the exclusive owner is its own handoff */
    uint64_t allow_ns;
    uint32_t timeout_ms;     /* SPI_SETFOREGROUNDLOCKTIMEOUT */
    uint32_t flash_count;    /* SPI_SETFOREGROUNDFLASHCOUNT */
    /* Processes started by the foreground process: a launch the user asked
     * the desktop for (Start menu, Run, Games, a shortcut, a foreground
     * program's request, the console bridge's START). Each keeps the right
     * until the user presses a key or button aimed at another process. */
    struct { uint32_t pid; uint64_t ns; } grants[DESK_FG_GRANTS];
    unsigned next_grant;
    uint32_t refused, admitted;   /* diagnostics */
    /* fx-xprocwin round 3: HKCU\\Control Panel\\Desktop mirror of the two SPI
     * values (desktop.c fg_registry_service): DESK_FG_REG_* bits still to be
     * written, and whether the logon read still has to run. */
    unsigned registry_dirty;
    int registry_logon;
};
#define DESK_FG_REG_TIMEOUT 1u
#define DESK_FG_REG_FLASH 2u
/* fx-xprocwin round 2: one kernel snapshot about PID (desktop.c). Windows
 * gives a process started by the foreground process its right when it is
 * created; the creator may have ended since (an AutoPlay menu that starts
 * Setup and exits), its child then belongs to the supervisor (pid 1). */
struct desk_fg_chain {
    uint32_t up[DESK_FG_ANCESTORS];   /* parent, grandparent, ... */
    unsigned count;
    uint64_t orphan_age_ns;           /* the chain ends at a process whose creator has ended: its age, else UINT64_MAX */
    int input_alive;                  /* the process of the last press still runs */
};
/* fx-followups8 (fx-m64true review R4): how often and how soon the desktop asks the display service to switch the
 * monitor off again after a busy refusal: attempt n (1-based) waits 1 s << (n-1), so 1, 2, 4 and 8 seconds. */
#define DESK_MONITOR_RETRIES 4u
static inline uint64_t desk_monitor_backoff_ns(unsigned attempt) { return 1000000000ull << (attempt-1u); }
struct desktop {
    struct desk_workload_trace *workload_trace; /* null until explicitly armed */
    struct desk_thread_inputs *thread_inputs;
    int console_dirty;
    /* fx-notify: the background print spooler's notification channel
     * (desktop end; spool_channel_open says it is valid). */
    int spool_channel, spool_channel_open;
    /* fx-updatedist: the Automatic Updates agent's (/Programs/update --agent) notification channel, the same way. */
    int update_channel, update_channel_open;
    struct desk_startup_gate startup;
    struct desk_clipboard *clipboard;
    void (*wake)(void *);
    void *wake_ctx;
    unsigned mailbox_retry; /* UI-only debt: retry a contended mailbox next turn */
    unsigned pointer_reload_pending;
    uint64_t drain_ns;  /* direct protocol fixtures only; live receive turns track each transport */
    unsigned receive_next; /* resume a frame-limited IPC pass fairly */
    unsigned games_removed;
    int (*install_program)(struct desktop *,const char *);
    int (*cancel_link)(struct desktop *);
    void (*repair_link)(struct desktop *,int);
    int (*open_path)(struct desktop *,const char *); /* G8, shared with Files and G9 */
    int (*mail_send)(struct desktop *,const char *); /* fx-gap61 axr3: File > Send of Paint and WordPad: absolute path of the one attachment; 0 queued, -errno */
    struct desk_ops ops;
    int display, input, output, focus, drag;
    /* fx-instfocus: the window that received the last key press recorded by
     * "[desktop] keys" (one record per change of the keyboard's recipient). */
    uint32_t key_record_window;
    int v3_pointer_window; /* slot + 1, zero means no capture/clip */
    unsigned v3_cursor_id, v3_cursor_slot, v3_cursor_hidden;
    uint32_t v3_lease_window, v3_lease_generation, v3_lease_state, v3_lease_pid;
    unsigned v3_lease_composed; /* desktop presents in the held CDS mode */
    uint64_t v3_mode_hold_until; /* black, still fenced; never extended by polling */
    unsigned v3_mode_released; /* explicit release/destruction, no tuple to resume */
    unsigned v3_mode_black_pending; /* admitted frame must finish before the clear */
    unsigned v3_mode_hold_spent; /* a hide hold expired into composition: no new hold until the drawable shows or the mode changes */
    uint32_t v3_transition_sets;
    unsigned v3_lease_cds; /* CDS policy survives the one-time focus handoff */
    int (*v3_present_pause)(struct desktop *, int pause);
    uint32_t v3_lease_drawable; /* actual window after the private CDS handoff */
    uint32_t v3_lease_carrier; /* window id, cleared after the single drawable handoff */
    uint32_t v3_lease_w, v3_lease_h, v3_lease_bpp;
    struct desk_lease_tuple v3_lease_tuple;
    uint32_t v3_lease_preferred_mode;
    int v3_lease_error, v3_reactivate_pending;
    int (*display_recovery)(struct ciuki_display_recovery *);
    int (*display_retry)(struct ciuki_display_recovery *);
    uint32_t display_recovery_serial, display_recovery_state;
    uint64_t display_recovery_after;
    uint64_t v3_lease_started, v3_restore_started, v3_restore_presents;
    unsigned v3_restoring, v3_restore_reported;
    unsigned v3_revoke_attempts; /* state 2: timed retry; state 3: restore refused */
    unsigned v3_revoke_failures; /* hard failures; preparation refusals do not consume this budget */
    /* fx-wormsupd12u: the revoke in progress is the holder's own release
     * while its application keeps the focus (a mode change, RestoreDisplayMode):
     * its capture, relative and hidden pointer stay with it (client.c). */
    unsigned v3_revoke_keep_pointer;
    uint64_t v3_revoke_after;
    uint32_t v3_restore_watchdog_ms, v3_restore_watchdog_pending, v3_restore_watchdog_reported;
    void (*v3_lease_poll)(struct desktop *);
    /* f5-08 adapter: choose/set mode + delegate atomically; revoke synchronously
     * and restore/repaint desktop before returning. No grant/fb mapping to peer. */
    int (*v3_lease)(struct desktop *, uint32_t pid, int acquire,
                    uint32_t w, uint32_t h, uint32_t bpp, uint32_t generation);
    int (*v3_restart)(struct desktop *, uint32_t pid, uint32_t flags);
    /* fx-glwindow: the kernel drawable call (W32_DISPLAY_DRAWABLE; NULL: no
     * GPU window regions, DESK_GPU_WINDOW is refused). gpu_windows counts
     * clients with gpu_state; flips and RAM presents respect their boxes. */
    /* record: the update's geometry (NULL for a destroy); the transport
     * names it by address. Returns 0 or negative errno; token and count
     * (stamp) are written back into the args. */
    int (*drawable)(struct desktop *, struct ciuki_w32_display_args *, struct ciuki_present_drawable *);
    unsigned gpu_windows;
    uint64_t gpu_publishes, gpu_publish_errors;
    uint32_t v3_dialog_pid, v3_restart_flags;
    int v3_dialog_kind; /* 1 crash, 2 restart, 3 launch refusal, 4 display recovery */
    int v3_details_open;
    char v3_details[640];
    int (*v3_fault_close)(uint32_t);
    int (*v3_hard_error)(uint32_t id, uint32_t response); /* fx-peimage round 2: W32_REPORT_ANSWER */
    uint32_t width, height, *pixels;
    uint32_t completion_row; /* fair service of coalesced outside repaint */
    int completion_slicing; /* drain retained completion repaint within frame budgets */
    uint64_t completion_ns, completion_px; /* fx-animhw2 round 6: this episode's measured outside repaint */
    int completion_dear;   /* fx-ptdesk: a debt frame measured over twice the kept rate; cheaper samples replace it */
    /* fx-animhw2 round 7: the debt of ended holds (an abandoned box, the rest
     * of a prepared commit, what a completing hold kept back). It stays in
     * `damage` between frames, so every reader sees it as pending; this list
     * says which part of the damage is rationed (round 8: whoever requests
     * those rows again; repaint outside it is composed whole). */
    struct desk_damage completion_owed;
    int completion_paid; /* this frame's share of the debt is admitted */
    /* fx-animoff: a lost screen is being repainted as debt (compositor.c
     * completion_repair_begin): 1 while its rows are owed, 2 in the frame
     * that began it (that frame's screen is lost by definition). */
    int completion_repair;
    /* fx-restoreframe: when this desktop last got the output back from a
     * display lease (v3_revoke; 0: never lost; the monitor back on and the
     * display out of recovery text are output_unowned_ns). A frame's latency (frame_ns, frame_max_us) starts
     * no earlier: an input made while another program held the screen is not
     * one desktop frame (compositor.c, redraw_frame's end). */
    uint64_t output_regained_ns;
    /* fx-restoreframe: the time the frames above could not draw because the
     * desktop did not own the output (set on each such refusal). */
    uint64_t output_unowned_ns;
    /* fx-animhw2 round 8, one frame only (compositor.c completion_copy_share):
     * rows of the debt admitted at the destination of this frame's window
     * copy (the copy leaves them out, the move composes them), and the rows
     * as they were before they were planned around that copy (owed again
     * as they were when the frame makes no copy after all). */
    struct desk_damage completion_landed, completion_carry;
    /* fx-animhw2 round 8: damage added since this desktop's window copy was
     * planned (desk_copy_planned), until the frame makes the copy. */
    struct desk_damage copy_changed;
    /* fx-animhw2 round 9: what a pixel carried by a window copy cost the
     * frames that made one (the copy itself and the present of what it
     * moved; picoseconds, 0 until one is measured). The debt's share of a
     * copy frame is sized with it (compositor.c completion_pay). */
    uint64_t copy_ps;
    /* Trusted/system scenes use the ordinary compositor and presenter with
     * their own toolkit content, without starting a shell or client server. */
    void (*system_paint)(struct desktop *, struct desk_box);
    void *system_context;
    int (*pointer_position)(struct desktop *, int publish);
    int pointer_resync;
    /* fx-t31-ui: the pointer state the kernel's motion-time hardware pointer
     * follows (INPUT_POINTER_TRACK); input_sequence is the last kernel input
     * event the position includes; pointer_published the last state sent. */
    int (*pointer_track)(struct desktop *, const struct ciuki_pointer_track *);
    uint32_t input_sequence;
    uint32_t pointer_published[26];   /* a struct ciuki_pointer_track (104 bytes; map and acceleration fields) */
    unsigned pointer_track_errors;
    /* fx-dinputdirect: while a full-screen lease holder has the pointer
     * captured, the kernel routes the mouse to it (INPUT_LEASE_ROUTE);
     * fx-scperf round 3: also while its focused window covers the leased
     * screen (COVER). lease_route_published is the last state sent (a struct
     * ciuki_input_lease, 84 bytes), its ARM flag set while routed. */
    int (*lease_route)(struct desktop *, struct ciuki_input_lease *);
    uint32_t lease_route_published[24];
    unsigned lease_route_errors, lease_route_arms;
    int lease_route_last_error; /* fx-hlplay: the kernel's last refusal (negative errno) */
    uint64_t lease_route_retry_ns;    /* q3vid: a refused arm is asked again from this time */
    uint32_t lease_route_generation;  /* q3vid: the lease generation the route was armed for */
    /* fx-gamecursor: the leased program's pointer (compositor.c
     * desk_lease_pointer_tick). cursor_serial orders DESK_SET_CURSOR
     * requests, cursor_images counts installed client cursor images. The
     * lease pointer is the hardware cursor on the lease's framebuffer
     * generation: loaded/shown/key/x/y what the kernel was last told, the
     * counters the bounded per-lease record. */
    uint32_t cursor_serial, cursor_images;
    int pointer_absolute;   /* an absolute (tablet) position arrived: scaled to the desktop, not the leased mode */
    struct desk_lease_pointer {
        uint32_t generation, pid, key, images;
        int loaded, shown, tracked, unsupported, visibility, hidden;
        int32_t x, y, hot_x, hot_y;
        struct desk_box clip;
        unsigned shows, hides, shapes, moves, errors, refused;
        int last_error;
        uint64_t retry_ns;
        /* fx-gamecursor2: colour shapes (CIUKI_ACCEL_CURSOR_ARGB), the
         * animation of the current image on the lease's own clock, and the
         * desktop space's map onto the leased mode for the tracker. */
        int colour, colour_refused;
        unsigned frame, colours, frames;
        const struct desk_pointer_image *anim;
        uint64_t anim_started_ns, next_ns;
        int32_t map_x, map_y, origin_x, origin_y, divisor, scale;
        /* fx-hlmenu4: the holder's pointer is to be shown this turn (the
         * tracker is armed before the SET/MOVE that shows it). */
        int wanted;
        /* fx-hlmenu4 round 4: the kernel answered -ESTALE (a kept pointer
         * did not reach the screen): send the shape again in this turn;
         * resends counts them (errors= and last_error=-116 show it too). */
        int resend;
        unsigned resends;
    } lease_pointer;
    const uint32_t *portrait;
    uint64_t saver_idle, saver_frame, saver_poll;
    unsigned saver_active, saver_kind, saver_sequence, saver_reported;
    unsigned saver_preview;
    int monitor_off, monitor_failed, saver_external_running, saver_display_inhibited;
    unsigned monitor_retries;      /* fx-followups8: busy refusals of the monitor power-off since the last input */
    uint64_t monitor_retry_ns;     /* fx-followups8: no new attempt before this time (back-off) */
    int (*screen_control)(struct ciuki_screen_control *);
    int (*monitor_power)(int);
    /* fx-idlework2: the kernel's change readiness replaces the timed polls
     * of an idle session. Each: -1 not yet known, 1 the kernel reports the
     * change (poll POLLIN), 0 refused (older kernel, no node): the former
     * cadence applies. session_events: /dev/session (screen-saver policy and
     * inhibition, power, backlight; session_seen the serials last read);
     * net_events: /dev/net; media_events_on: the /dev/media watch;
     * links_watched: 1 while every shortcut root has an armed directory
     * watch (CIUKI_DIR_WATCH), so the 60 s rescan is not needed.
     * saver_suppressed_seen: the saver was suppressed at the last tick (its
     * idle time restarts when the suppression ends). */
    int session_events, net_events, media_events_on, links_watched;
    uint32_t session_seen[3];
    int saver_suppressed_seen;

    /* Shell icons (desktop.c: libdeskui's Tango store, icon_map.c keys such as
     * "program:files"); NULL draws none. */
    const uint32_t *(*icon)(const char *object, unsigned size);
    int32_t mouse_x, mouse_y, drag_x, drag_y;
    unsigned resize_edges;
    struct desk_box resize_start;
    struct desk_box geometry_preview;
    int geometry_outline;
    int v3_outline_window; /* slot + 1; cleared on disconnect */
    struct desk_box v3_outline;
    int keyboard_geometry;       /* 1 move, 2 size; drag identifies the window */
    int v3_sizemove_slot;        /* fx-w32resize: slot + 1 of the Win32 window in a move/size loop */
    int geometry_zoomed;
    struct desk_box geometry_restore;
    unsigned cascade;
    unsigned usb_wheel_records;
    unsigned v3_stale_updates;   /* q3exec2/3: stale per-window messages refused alone (first 8 logged) */
    unsigned access_listening;   /* fx-t23logs X1: some v3 connection subscribes to WinEvents (last state told, DESK_ACCESS_LISTENERS) */
    /* fx-deskmotion: zoom rects (docs/design/window-animations.md): a
     * trail of DESK_ANIM_TRAIL outlines from `from` to `to` over
     * DESK_ANIM_NS, one position per frame. box is the leading outline. */
    struct {
        struct desk_box from, to, box, trail[DESK_ANIM_TRAIL];
        uint64_t started, duration, frames;
        unsigned step, count;
        int active, kind;   /* kind: DESK_ANIM_* */
        /* The record of the last animation (desk_animation_line): its frames,
         * counted while it runs and for the frame that clears its last band. */
        struct { int kind, closing, ready; uint64_t start_ns, end_ns, frames, frame_max_ns, composite_ns, present_ns,
                 scene_px, engine_ops, replay_bytes;
                 /* fx-deskopen: held (the scene after it was held off the screen),
                  * over_window (an opening zoom over its window already on the
                  * screen: never, by construction; the self-test checks it),
                  * commit_ns (the frame that put the held change on the screen). */
                 int held, over_window; uint64_t commit_ns;
                 /* fx-animhw: what the composite and present stages do not
                  * show: hold_ns (the off-screen slices and their upload to
                  * video memory, compositor.c hold_frame), gap_max_ns (the
                  * longest wait between two frames: the desktop not
                  * scheduled, or not due), cpu_ns (the process's CPU time
                  * over the record, 0 without CLOCK_PROCESS_CPUTIME_ID),
                  * extend_ns (the zoom held at its end for the last slices). */
                 uint64_t hold_ns, gap_max_ns, cpu_ns, cpu_start_ns, extend_ns;
                 uint64_t interval_max_ns; /* completed redraw interval, includes work and turn gaps */
                 /* Largest individual synchronous adapter/IPC calls while a
                  * motion/hold is active. call_op: 0=CPU present, 1+CIUKI_ACCEL_*,
                  * 65536=command query, 65537=batch, 65538=fence release. */
                 uint64_t call_max_ns, receive_max_ns;
                 unsigned call_op, receive_type;
                 /* The longest completed frame's own calls and traffic,
                  * correlated by its monotonic start (not motion maxima). */
                 uint64_t frame_call_ns, frame_cpu_ns;
                 unsigned frame_call_op;
                 uint64_t worst_begin_ns, worst_cpu_ns, worst_call_ns;
                 uint64_t worst_scene_px, worst_copy_bytes, worst_lfb_bytes;
                 unsigned worst_call_op;
                 /* fx-animfluid round 2: the planned duration, the largest image drawn in
                  * one frame (pixels), the scale cap (permille of the full-size end, 1000:
                  * none) and the refreshes the image waited for its staging. */
                 uint64_t duration_ns, sprite_px_max; unsigned cap_permille, held_frames;
                 /* fx-animfluid round 4: a ring hold (desk_hold_ring): the largest part
                  * of the box one frame showed by engine copies from the off-screen
                  * rows, those rows (0: no ring hold). */
                 uint64_t ring_px_max; unsigned ring_rows;
                 /* fx-anim3d (anim3d.c): frames whose image the 3D engine drew, the
                  * longest of them (draw and box copy, ns), its largest image (pixels),
                  * the device's opening and the strips' upload (ns), the 3D rate the
                  * choice was made with (ps a pixel, 0: none measured), and why the 3D
                  * engine did or did not carry the motion (enum desk_gpu_reason). */
                 uint64_t gpu_frames, gpu_ns_max, gpu_px_max, tex_upload_ns, gpu_rate_ps; unsigned gpu_reason;
                 /* fx-anim3d round 2: the click's turn (the motion's start was asked)
                  * and the end of the first frame that showed the image moved
                  * (desk_animation_line start_us: the lead's "starts moving within
                  * ~30 ms of the click"). */
                 uint64_t click_ns, moved_ns;
                 /* the 3D motion's predicted start from the click (anim3d.c, 0: none) */
                 uint64_t gpu_start_ns;
                 /* fx-anim3d round 3: 3D frames whose copy stayed queued (asynchronous),
                  * the longest finish of one (ns), the resident strips the motion found
                  * loaded of its total, and the scene behind staged ahead in idle turns
                  * (pixels of the hold's box, compositor.c prestage). */
                 uint64_t gpu_async, gpu_wait_ns_max, prestaged_px; unsigned resident_strips, resident_total;
                 /* fx-anim3d round 4: engine fills of the image box's front plane (a cold motion) */
                 unsigned gpu_clears;
                 /* fx-animsmooth: each frame's time attributed (desk_animation_line):
                  * the frames' own wall time (busy), the staging of the scene behind
                  * or of the window's new place inside frames (stage, also its
                  * longest), the image's scaling and present (sprite), the waits for
                  * the retrace, the beam and engine markers (wait), frames longer
                  * than a refresh (late), and the longest frame's split. boosted: the
                  * compositor's frame boost was granted (desktop.c frame_boost);
                  * click_ns..first frame: the click's turn (prep). */
                 uint64_t busy_ns, stage_ns, stage_max_ns, sprite_ns, sprite_max_ns, wait_ns, prep_ns;
                 uint64_t worst_composite_ns, worst_present_ns, worst_stage_ns, worst_sprite_ns, worst_wait_ns;
                 unsigned late, boosted;
                 /* fx-uiperf: the click's turn split (animate-time prep_split_us):
                  * from the click to the start's entry (click), the engine's timing
                  * and 3D device (timing), the hold's frozen rows (hold), the image
                  * (take), its CPU cover or prefill (cover), the opening's prestage
                  * seed (seed); the rest of prep_us is the preparation's slices. */
                 uint64_t prep_click_ns, prep_timing_ns, prep_hold_ns, prep_take_ns, prep_cover_ns, prep_seed_ns; } stats;
        /* fx-deskopen (docs/design/window-animations.md section 9): the
         * hold. While it is active the screen keeps, inside box, the pixels
         * it showed when the hold began (under) with the bands over them;
         * the scene after the change is composed off screen into next
         * (todo: its rows still to compose, a bounded slice a frame), and
         * the frame that commits it puts it on the screen in one present. at_end:
         * commit when the bands arrive (open, restore, maximise: the window
         * is never on the screen before its zoom ends); otherwise as soon as
         * it is composed (close, minimise: the bands run over the old
         * window, which goes in one frame). bands: band rows damaged inside
         * box (their only change there). client: the window a launch zoom
         * or an open belongs to (-1). */
        struct desk_hold {
            int active, at_end, mute;
            /* fx-animfluid round 2: a close or minimise whose window image
             * (the sprite) shrinks over the scene after it: inside box the
             * scene shows `next` wherever it is staged and the frozen image
             * only where it is not (always under the opaque sprite: the
             * animation waits for the staging, compositor.c sprite_gate);
             * committed when the animation ends, not as soon as staged. */
            int sprite;
            /* Stage the held scene before starting visible playback. 2:
             * this frame finished preparation; 3: ready for the first
             * motion sample, still showing the frozen scene. */
            int preparing;
            /* fx-uiperf round 2 (lead decision D1, 2026-12-09): the motion
             * began at its click from its snapshot, as Windows 98's
             * AnimateWindow and minimise/restore animation do, and this hold
             * stages its scene in the playback frames (never `preparing`). */
            int playback_staged;
            /* fx-animfluid round 4 (lead decision of 2026-11-21 21:41): a close or
             * minimise whose box is above the image's frame budget. Its staged scene
             * also goes to off-screen video memory as it is staged (hold_upload, a
             * write-combined CPU copy in the kernel: CIUKI_ACCEL_CAP_OFFSCREEN_WC)
             * and what the image uncovers reaches the screen as engine copies from
             * there (present_ring), so a frame's CPU work is the image plus a RAM
             * copy of the uncovered pixels, not their row present. */
            int ring;
            void *revealed;         /* fx-animfluid: pixman region of box the screen shows as `next` */
            int rows_commit;        /* fx-animfluid: an image motion's hold: no off-screen rows, the commit as row presents */
            int committed;          /* on the screen this frame; released after its present */
            int vram_slot;          /* > 0: d->vram[vram_slot] is DESK_VRAM_HOLD */
            uint8_t *clean;         /* per box row: video memory equals next */
            struct desk_box box;
            struct desk_box window_frame; /* geometry used for the prepared image */
            /* fx-deskopen round 2: the part of box a drag released (a close
             * or minimise: the dragged window's old and new places, their
             * bounding box). It is composed live, as the scene outside the
             * box; the rest stays frozen until the commit, so the drag never
             * waits for the box (w 0: nothing released). */
            struct desk_box live;
            uint32_t *under, *next;
            size_t next_bytes;      /* fx-animsmooth: next's size (a screen's: the motions' buffer pool) */
            struct desk_damage todo, bands;
            /* fx-animfluid round 2: with partial (a restore whose hold covers the path
             * from the taskbar button) only these boxes and the damage noted during the
             * hold are presented at the commit: elsewhere the screen shows the frozen
             * image, which is the scene after it there. */
            struct desk_damage changed;
            int partial;
            /* fx-anim3d round 2 (lead decision 2026-11-22 item 7): an open, restore or
             * maximise of a maximised window through the 3D engine. gpu_cover: the
             * window's frame inside box, which the 3D engine's last frame shows whole
             * (w 0: none); gpu_shown: the part of it no window or bar covers, which
             * `next` holds from the window's image (desk_hold_gpu_cover) instead of
             * staging it and which the commit does not present; gpu_changed: damage
             * noted inside gpu_cover during the hold (staged and presented). */
            struct desk_box gpu_cover;
            struct desk_damage gpu_shown, gpu_changed;
            int gpu_armed;   /* the first frame's reconcile is done: damage from now on is a change */
            /* fx-animsmooth: the same for an open or a sheet on the CPU path
             * (desk_hold_cpu_cover): the image the CPU draws is the window drawn
             * alone at its frame, its last frame exact (client.c), so `next`
             * takes it and the commit presents only the rest of the box. */
            int cpu_cover;
            /* fx-animsmooth: a capped open's `next` took the window from its image
             * (desk_hold_prefill: gpu_shown holds that part; the commit presents the
             * whole box); 2 while hold_note notes the rest */
            int prefill;
            /* fx-hostred (lead decision D1: the click's turn is the program's own
             * work plus at most one refresh): with a clock the prefill copies
             * nothing in the click's turn. gpu_shown stays in todo and the
             * playback slices copy it from the image (hold_stage: the parts not
             * in gpu_changed, while the image is the one taken at fill_frame),
             * composing it as any scene part once the image is gone. */
            int fill_defer;
            struct desk_box fill_frame;
            struct desk_damage upload; /* image rows queued for an opening hold's cache */
            uint64_t cover_style;   /* fx-animsmooth: the window's frame style key its image was drawn with */
            uint64_t began_ns, staged_px, frozen_px, commits;
            /* fx-animhw: the time the slices take on this machine (wall
             * clock: preemption included), and the rest of an animation
             * frame, so each frame composes only what fits in a refresh
             * (compositor.c hold_fit). stage_ns/rate_px: measured slices;
             * frame_stage_ns: this frame's; other_ns: the frames' other
             * work, smoothed. */
            uint64_t stage_ns, rate_px, frame_stage_ns, other_ns;
            int finishing, finish_y, finish_x; /* published raster prefix, including partial rows */
            /* fx-animhw2 round 6: what a prepared scene could not stage in
             * its commit frame; repainted after it as budgeted damage. */
            struct desk_damage late;
            /* Owned by the completion dispatch (compositor.c hold_frame)
             * until it ends, whatever motion starts meanwhile. */
            int completing;
            uint64_t stage_deadline_ns; /* finite staging stops between row bands */
            uint64_t outside_px; /* outside work paired with the measured other_ns */
        } hold;
        int client, launch;   /* launch: a launch zoom (desk_animate_launch) waiting for its window */
        /* fx-animfluid round 2 (lead decision 2026-11-21, docs/design/window-animations.md
         * section 12): the window's own image replaces the caption bands. img is the
         * window's frame box (img_w x img_h, no shadow) as the screen shows it at the
         * full-size end of the motion; half is that box filtered to half size during
         * preparation (half_pending/half_rows own the incomplete reduction).
         * box (above) is where the
         * image is drawn now, alpha its opacity (0..256); shown is the box composed with
         * the last frame (its pixels are damaged when the image moves). slide: a sheet,
         * whose image slides out of the owner's title bar (clipped at edge.y), unscaled.
         * prev_box/prev_alpha/prev_started: the last frame's place, kept so that a frame
         * whose reveal is not staged yet stays there (compositor.c sprite_gate). cap: the
         * largest scale (1/4096) whose image fits the frame budget (4096: none). */
        struct desk_sprite {
            uint32_t *img, *half, *half_pending;
            int img_w, img_h, half_w, half_h, slide, alpha, prev_alpha;
            int half_rows;
            int32_t edge_y;
            struct desk_box shown, prev_box, prev_shown;
            uint64_t prev_age;
            uint64_t px, px_max;
        } sprite;
        /* fx-animfluid round 2: the part of the path drawn (e_lo..e_hi in 1/4096,
         * desk_sprite_budget_px), the age of the last placement, a sheet's frame and
         * direction, a restore that starts at the taskbar button (it fades in). */
        int e_lo, e_hi, sheet_out, from_button;
        int final_cpu;   /* fx-animsmooth: an open's exact last frame on the CPU path was drawn */
        uint64_t last_age;
        struct desk_box sheet_frame;
    } animation;
    /* fx-followups1: tooltips fade out (docs/design/window-animations.md section 8): the pixels a
     * tooltip left, blended away over the new screen, from the RAM frame at the moment it goes. */
    struct desk_tip_ghost { struct desk_box box; uint32_t *pixels; uint64_t start_ns; unsigned step; } tip_ghost[DESK_TIP_GHOSTS];
    /* fx-animfluid round 2 (lead decision 2026-11-21, item 1): the hand-off from LOGON's
     * screen. A LOGON session's desktop composes its first frame concealed; when the console
     * comes to it (activation, unlock) the screen still shows LOGON_UI's last frame, and the
     * desktop presents its frame in rising strips over DESK_REVEAL_NS (rows top..height are the
     * desktop, the rows above still LOGON's) instead of in one cut. armed: the next frames are
     * a reveal (desk_reveal_arm: session start, a lock or secure screen this desktop asked
     * for); start_ns: its first frame on the screen; withheld: the damage above the strip,
     * presented by the later frames. The record "[desktop] reveal" (desk_reveal_line). */
    struct desk_reveal {
        int armed, ready, top;
        uint64_t start_ns, last_ns, end_ns, frames, frame_max_ns, interval_max_ns, refused;
        struct desk_damage withheld;
        /* fx-animfluid round 5: frames refused while concealed compose their damage into
         * the RAM frame (desk_reveal_concealed): precomposed, the RAM frame is the scene
         * and the activation presents it (present_damage) instead of composing it again;
         * withheld_present: that present damage above the strip. precompose_px/ns: the
         * work done while concealed (the record's precomposed_px= and precompose_ms=). */
        int precomposed;
        struct desk_damage withheld_present;
        uint64_t precompose_px, precompose_ns;
    } reveal;
    uint8_t keys[513];
    /* fx-gamekeys: autorepeats folded into an unread one, unread key records
     * a full transport gave up for a key edge, RESYNCs owed for a lost edge,
     * key-ups synthesised for the focus (release), since boot and at the
     * start of the current full-screen lease. */
    struct desk_gamekeys { uint64_t folded, evicted, resynced, released, owed; } gamekeys, gamekeys_base;   /* owed: fx-q3keys */
    uint32_t buttons, routed_buttons;
    uint32_t routed_popup;   /* fx-owned-dialogs-2: the no-activate pop-up that took the held buttons (window id) */
    uint64_t order, now_ns, clock_second, presents, inputs, received, replied;
    uint64_t confirm_inputs;   /* fx-followups8: real hardware key and button presses (display_default.h desk_dd_confirms) */
    void (*input_pending)(void); /* independent desktop stall observer */
    struct desk_damage damage;
    struct desk_damage present_damage;
    struct desk_render_cache *render_cache;
    int render_cache_prepared;
    uint64_t chrome_rebuilds;
    int frame_valid, scanout_valid;
    int restore_cpu_frame; /* a changed display lease needs one full CPU present */
    /* fx-animhw2 round 10: this display generation has not had its first
     * complete frame. That frame's whole-output rectangle is one present
     * call of the RAM frame, whatever would cut it (compositor.c
     * present_box): the kernel takes a desktop frame only so. */
    int generation_frame;
    struct desk_damage move_damage;
    /* fx-doswin3 round 3: screen boxes presented straight from an unobscured
     * DOS window's surface (compositor.c direct_present), whose RAM frame
     * pixels are older than the scanout until recomposed (desk_redraw,
     * desk_direct_settle); direct_settling: that recomposition's frame. */
    struct desk_damage direct_stale;
    int direct_settling;
    /* fx-2: the stacking the composed frame shows (window id per slot, 0
     * when hidden, and its order). desk_stack_damage reconciles it: a
     * changed relative order invalidates the pair's overlap. */
    uint32_t stack_window[DESK_CLIENTS]; uint64_t stack_order[DESK_CLIENTS];
    uint64_t stack_bar_order;
    /* fx-15: what the last composed frame showed of every window, task
     * button and shell popup (desk_scene_reconcile): a change of any of
     * them, through whatever path, invalidates the old and the new pixels
     * before the next frame (Windows 9x: ShowWindow/SetWindowPos/
     * SetWindowText/activation invalidate what they change). */
    struct desk_shown {
        uint32_t window_id; int shown; struct desk_box outer;
        const uint32_t *icon; unsigned buttons, hot, pressed; int active, alert, collapsed, maximized;
        char title[DESK_TITLE_MAX + 1];
    } shown[DESK_CLIENTS];
    struct desk_task_shown { struct desk_box box; const void *icon; unsigned flags; char title[DESK_TITLE_MAX + 1]; } task_shown[DESK_CLIENTS];   /* icon: shell.c task_icon_key */
    struct desk_box popup_shown[SH_OVERLAYS];
    struct desk_box tip_shown; uint32_t tip_shown_hash;
    struct desk_box outline_shown; int outline_icon, about_windows;
    struct desk_box band_shown;  /* fx-15b: the rubber band as last composed (zero: none) */
    struct { int x, y; uint64_t until; } pointer_trail[7];
    unsigned pointer_trail_count;
    unsigned layout_alt, layout_shift, layout_ctrl, layout_right_alt, layout_chord, text_dead;
    unsigned layout_blocked, layout_shell;
    uint8_t layout_keys[0x201]; /* physical edges, including keys consumed by the shell */
    unsigned text_scan, text_caps, text_routed;
    uint32_t input_saved[DESK_INPUT_VALUES];
    unsigned mouse_registry_dirty; /* explicit durable writes during the logon read */
    uint64_t input_volatile_mask;
    unsigned input_change_key,input_change_flags;
    unsigned shell_caret_hidden;uint64_t shell_caret_next;
    uint32_t cursor_under[64*64]; struct desk_box cursor_box;
    int cursor_valid, cursor_dirty;
    unsigned cursor_shape, cursor_loaded;
    struct desk_pointer_image *pointer_roles[CFG_POINTER_ROLES];
    struct desk_pointer_worker *pointer_worker;
    char pointer_paths[CFG_POINTER_ROLES][CFG_PATH_MAX];
    const struct desk_pointer_image *pointer_animation;
    unsigned pointer_frame;
    int pointer_scheme_loaded;
    uint64_t pointer_started, pointer_next;
    unsigned lfb_bytes_per_pixel;
    uint64_t next_frame_ns;
    uint64_t frame_service_ns; /* last service lead before renderer entry, capped at 1/4 refresh */
    int frame_service_valid;
    unsigned refused_frames; /* fx-fsload: consecutive frames the display refused */
    /* fx-picfreeze (compositor.c present_error/desk_present_recover):
     * present_error: errno of the last refused present (0 after a
     * completed frame); frame_error: errno of the last frame that did not
     * complete; failing_since_ns: start of the current run of incomplete
     * frames (0: the last frame completed); probe_ns: the next grant/
     * output check allowed; watchdog_ns: the next watchdog recovery
     * allowed; output_recreated/recover_failures/watchdog_runs: counters
     * of the records. output_create: ciuki_surface_create (NULL: the
     * output surface is never re-created, host models). */
    int present_error, frame_error;
    uint64_t failing_since_ns, probe_ns, watchdog_ns;
    /* fx-gldemo2 (compositor.c engine_busy_frame, engine_busy_refused):
     * engine_busy: this frame found the engine held by another claim (the
     * OFFSCREEN answer EBUSY: a windowed 3D client's, fbdev accel_inflight)
     * and is a CPU frame (restore_cpu_frame, the one CPU frame path, shared
     * with fx-picfreeze's engine_recover below); busy_*: the engine-busy
     * record's counters since busy_logged_ns. The frame's engine error is
     * fx-picfreeze's engine_error below. */
    int engine_busy;
    unsigned busy_frames, busy_refusals, busy_runs;
    uint64_t busy_logged_ns, busy_since_ns;
    unsigned output_recreated, recover_failures, watchdog_runs;
    int recover_logged;   /* the current run of incomplete frames has its check record */
    int (*output_create)(uint32_t, uint32_t, uint32_t);
    /* fx-picfreeze round 3 (compositor.c engine_note/engine_recover): the
     * display engine's requests (DISPLAY_ACCEL, BATCH) answer -errno and
     * leave errno alone, so a frame refused there used to report whatever
     * errno an earlier call left (upd12q: errno=9 three times, no present
     * refused). engine_error/engine_op/engine_record: the last refused
     * drawing request of this frame (errno, CIUKI_ACCEL_* operation or
     * DESK_ENGINE_OP_BATCH, the refused batch record's opcode + 1, 0 none);
     * engine_refused: this frame's engine path failed (engine_failed or an
     * admission refusal); engine_quiet_ns: frames before it are CPU frames
     * (restore_cpu_frame); engine_streak: consecutive refused engine frames
     * (the quiet window doubles); engine_recovered/engine_resets: records;
     * engine_frame_failed: the last frame failed in the engine path and was
     * recorded as engine-recover (desktop.c prints no `present failed`). */
    int engine_error, engine_refused, engine_frame_failed;
    uint32_t engine_op, engine_record;
    uint64_t engine_quiet_ns;
    unsigned engine_streak, engine_recovered, engine_resets;
    uint64_t last_frame_ns, last_input_ns; /* f2-95: last completed frame's start, last input */
    struct desk_gfx_stats gfx_sample; /* most recently completed demo frame */
    uint64_t pending_input_ns, pending_input_lag_ns, frame_input_ns;
    /* fx-deskselect: desk_drain_input coalesces a run of queued pointer
     * moves (the position follows every one, the shell and the programs see
     * the last: Windows' WM_MOUSEMOVE) and returns after DESK_INPUT_DRAIN_NS
     * so a frame follows; motion_follows is set by the drain for the event
     * it hands over. The counters are reported by the input-drain record. */
    uint8_t motion_follows;
    struct desk_drain_stats {
        uint64_t events, coalesced, cut, max_ns, slow_ns;
        int32_t slow_type, slow_code;
    } drain;
    uint64_t latency_buckets[DESK_LATENCY_BUCKETS];
    uint64_t (*time_ns)(void);
    uint64_t (*cpu_ns)(void);   /* fx-animhw: the process's CPU time (desktop.c), NULL in host models */
    /* fx-animsmooth: the compositor thread's frame boost (abi.h CIUKI_PRIORITY_FRAME:
     * the high level for the next ms milliseconds, 0 ends it); 0 granted, a
     * negative errno refused. NULL in host models. */
    int (*frame_boost)(unsigned ms);
#define DESK_HAS_FRAME_BOOST 1   /* (host replays of older code test for it) */
    uint64_t frame_boost_ns;   /* when the boost was last asked for (0: not running) */
    int frame_boost_state;     /* 1 granted, -1 refused (not asked again this session), 0 never asked */
    struct desk_frame_stats frame_stats, stats;
    struct desk_frame_stats sample; uint64_t sample_ns, sample_begin_ns;
    /* fx-endtask: d->stats is the current 2 s sample window (desk_stats_sample
     * zeroes it); stats_sum adds every finished window, so desk_stats_total
     * gives counters that never go backwards (trial d44cde08: a difference of
     * two d->stats reads across a sample boundary read 2^64-18 frames). */
    struct desk_frame_stats stats_sum;
    /* fx-t23desk: one window drag or menu session, from its first frame to
     * its end (desk_interaction_line publishes it once, for trial logs). */
    struct desk_interaction {
        int kind; uint64_t start_ns, end_ns, last_end_ns, frames, composite_ns, present_ns, frame_max_ns,
            interval_max_ns, input_lag_max_ns, requests, engine_ops, lfb_bytes, scene_px;
        uint64_t move_ns, expose_ns, damage_ns, flush_ns, replay_bytes, lag_sum_ns;   /* fx-deskmotion */
        uint64_t marker_wait_ns, marked_copies;   /* fx-deskmotion2 */
    } interaction;
    struct desk_client clients[DESK_CLIENTS];
    /* fx-bc-w32q round 4: the connections' transmit rings. A connection
     * holds at least one of the table's DESK_CLIENT_DESCRIPTORS, so this
     * pool serves every connection; window slots queue on their
     * connection's ring. A ring is taken at the first queued message and
     * returned with the slot, never allocated after the first frame. */
    struct ciuki_message tx_pool[DESK_CLIENT_DESCRIPTORS][DESK_TX_MAX];
    uint8_t tx_pool_used[DESK_CLIENT_DESCRIPTORS];
    int shell, menu_open, menu_focus, about, action, shell_test, shell_stage;
    uint32_t shell_pid, shell_keys;
    /* f2-31/f2-32 app scenarios (app_test is DESK_APP_FILES or DESK_APP_NOTE):
     * the program's checkpoints are PINGs with serial DESK_APP_CHECKPOINT+n. */
    int app_test, app_checkpoint, app_reported, app_done;
    /* G14 (recovery.c): --safe and --shell=terminal from the supervisor. */
    int safe_mode, terminal_shell;
    uint32_t app_pid;
    const char *launch_cwd;     /* snapshotted into the individual spawn job */
    /* fx-bc-dospipe: the next launch's descriptors 0, 1 and DESK_DOS_PIPE_FD
     * (DOS_PIPE's attachments). The launch takes them into its job, which
     * closes them after the spawn; launch_pipe_on clears when taken. */
    int launch_pipe[3], launch_pipe_on;
    const char *launch_arg;      /* single argument for the next launch (LAUNCH from Files) */
    int (*launch)(struct desktop *, const struct desk_program *);
    uint64_t launch_click_ns;
    uint64_t launch_link_until, launch_run_until, launch_remote_until;
    unsigned launch_remote_count;
    void (*launch_presented)(struct desktop *, uint32_t pid);
    /* fx-8: launch_async: spawns run on the launcher worker (never in gate
     * scenarios); launch_request: the next launch's origin, reset after it;
     * launch_deferred: the last launch returned 0 and completes later. */
    int launch_async, launch_deferred;
    int help_starting;
    char help_pending[DESK_ARG_MAX+1];
    /* fx-filesresident: the session's resident Files: files_host_on while the desktop holds its end of the host
     * connection (files_host_fd; send only, no client slot), its PID (0 until the spawn reports it), its launch
     * environment's signature, the last FOLDER_WINDOW serial, and the desktop's ends of the spare window channels the
     * process inherited (bit k of files_spare_free: files_spare[k] is open and unused). desktop.c launch_files_host
     * routes folder windows there; launch_files_host_spawn starts it; desk_files_host_close forgets it. */
    int files_host_on, files_host_fd;
    uint32_t files_host_pid, files_host_serial, files_host_env;
    int files_spare[DESK_FILES_SPARES];
    uint32_t files_spare_free;
    int launch_files_host;        /* the launch being prepared starts the resident Files (launch_prepare adds --host-fds) */
    int launch_files_prestart;    /* fx-uiperf round 2 (D2): ... at session idle, without a window (--host-only, no window channel) */
    int launch_files_private;     /* the launch comes from a window in the area self-test's scope: its own process */
    uint32_t help_users[DESK_CLIENTS];
    struct desk_launch_request launch_request;
    /* fx-mail round 3: DESK_URL_OPEN assembly (one sender at a time: the client slot, its PID and serial). */
    char url_pending[DESK_URL_OPEN_MAX + 1]; unsigned url_bytes, url_total, url_serial; int url_client; uint32_t url_pid;
    /* Win32 launch binding; pid 0 queries the origin-recording launches in
     * flight (AutoPlay and, fx-areafix item 2, every PE launch). */
    unsigned (*launch_pid_origin)(struct desktop *, uint32_t pid);
    /* fx-areafix item 2: 1 while PID's launch origin may still be published
     * (a transport accepted before its launcher recorded it waits). */
    int (*launch_pid_pending)(struct desktop *, uint32_t pid);
    /* fx-xprocwin round 2: when a Win32 launch of a granting origin recorded
     * PID (monotonic ns), 0 when none; and what one kernel snapshot says of
     * PID (0, or -ESRCH when PID is gone). */
    uint64_t (*launch_pid_granted)(struct desktop *, uint32_t pid);
    int (*process_chain)(struct desktop *, uint32_t pid, uint32_t input_pid, struct desk_fg_chain *);
    struct desk_fg fg;
    struct desk_endtask endtask;   /* fx-endsession round 2 */
    int (*launch_mark)(uint32_t event, ciuki_pid_t pid, uint64_t click_us);
    /* fx-15: a launched program's first frame reached the screen (quiet
     * boots too): click, process, window, first frame and present times. */
    void (*first_frame)(struct desktop *, const struct desk_client *, uint64_t presented_ns);
    void (*play_frame)(struct desktop *, uint32_t pid, uint32_t sources); /* 1=2D, 2=GL */
    int (*terminate)(uint32_t, int);
    uint64_t realtime_second;
    int realtime_source;
    /* G1: the system time zone (syscall 97): local = realtime_second +
     * local_offset; tz_env is the TZ handed to launched programs. */
    int32_t local_offset;
    uint32_t time_flags, time_generation;
    char tz_env[8 + CIUKI_TIME_RULE_MAX];
    char build_identity[65], version[65], notice[64];
    struct desk_link_entry *v3_links;
    unsigned v3_link_count;
    /* fx-pif: stored MS-DOS programs with a PIF "Shortcut key" (the links
     * worker scans the DOS Box profiles); the key starts the program. */
    struct desk_dos_hotkey { uint32_t hotkey; char command[97], name[16]; } dos_hotkeys[DESK_DOS_HOTKEYS];
    unsigned dos_hotkey_count;
    /* fx-gap61 w32r4: Win32 RegisterHotKey registrations of every connection (DESK_HOTKEY); anchor is the
     * owning connection's slot + 1, 0 for a free entry. */
    struct desk_win32_hotkey { int anchor; uint32_t window, id, modifiers, vk, tid; } win32_hotkeys[DESK_HOTKEYS];
    /* fx-sshchk round 5: the user's Folder Options as the desktop last read
     * them (DESK_SHELLSTATE_* bits, DESK_SHELLSTATE_KNOWN once read), sent in
     * DESK_SETTING_CHANGED; shell_state_announce: a program reported a change
     * (client.c DESK_ANNOUNCE_ALL from Files, DESK_ANNOUNCE_NATIVE from a
     * Win32 program's WM_SETTINGCHANGE broadcast, fx-sshchk round 6). */
    uint32_t shell_state;
    int shell_state_announce;
    /* fx-sshchk round 7: a Win32 program broadcast an appearance topic
     * (WindowMetrics, WM_SYSCOLORCHANGE, an appearance SPI action): the
     * theme poll re-reads desktop.cfg at its next turn, not 2 s later. */
    int theme_reread;
    /* fx-sshchk round 8: the session's SetSysColors overlay (DESK_SYSCOLORS):
     * syscolor_mask bit n set = COLOR_* index n drawn with syscolor[n]
     * (COLORREF), never saved; syscolor_base is the durable appearance it was
     * made on (desk_appearance_use ends the overlay when that changes). */
    uint32_t syscolor_mask, syscolor[DESK_SYSCOLORS_COUNT];
    int syscolor_announce;   /* send the overlay at the next theme change even when empty (it changed or ended) */
    /* fx-syscolor: the durable scheme may have changed (desk_theme_changed): the desktop's worker reflects it in
     * HKCU\Control Panel\Colors and Desktop\WindowMetrics (scheme_registry.h) when it differs from the copy written. */
    int scheme_registry_dirty;
    /* fx-xprocwin round 5 (lead decision 1): a Win32 program's SystemParametersInfo appearance write without
     * SPIF_UPDATEINIFILE (DESK_APPEARANCE_SPI) is the session's: while `active`, this is the appearance as
     * desktop.cfg and the registry copy keep it (desk_preferences_persistent, the theme poll). A write with the
     * flag applies to both; a durable change read from desktop.cfg ends the session's. */
    struct desk_spi_durable { struct appearance appearance; uint32_t desktop_color; int appearance_set, active; } spi_durable;
    /* fx-xprocwin round 5 (lead decision 2): the frame metrics (DESK_FRAME_BORDER/TITLE) and the appearance's
     * dpi the windows were last framed with (client.c desk_frames_follow); known once set. */
    int frame_border, frame_title, frame_dpi, frame_known;
    struct desk_syscolor_base {
        struct appearance appearance; uint32_t desktop_color, contrast; int appearance_set;
        char theme[32], scheme[ACC_SCHEME_MAX];
    } syscolor_base;
    int launch_show;              /* scoped by the shortcut launcher */
    int launch_console;           /* fx-areafix-life2: the shortcut's "Close on exit" (DESK_LINK_CONSOLE_*), scoped likewise */
    int (*drop_snapshot)(struct desktop *); /* private read-only drag surface */
    uint64_t v3_links_next;
    /* f2-95: DESK_LINKS_SCAN asks the shortcut worker for a scan at the next
     * snapshot, DESK_LINKS_GAMES also for the bundled-games query. Without a
     * request the worker rescans every 10 s, never on every 2 s snapshot. */
    unsigned v3_links_force;
    /* Enumerate a fresh bounded snapshot; read source again before launch. */
    int (*v3_links_list)(struct desktop *, struct desk_link_entry *, unsigned);
    int (*v3_link_read)(struct desktop *, const char *, struct desk_launch_record *);
    int (*v3_link_save)(struct desktop *, const struct desk_file_item *, const struct desk_launch_record *);
    const uint32_t *(*v3_link_icon)(struct desktop *, const char *, unsigned);
    int (*v3_launch)(struct desktop *, const struct desk_launch_record *);
    struct desk_program programs[DESK_MENU_MAX];
    unsigned program_count;
    int pictures_exists;        /* runtime stat of the owner's /Documents/Pictures */
    struct desk_child children[DESK_CLIENTS];
    /* f2-33: task-manager extension and its runtime-selected gate scenario. */
    uint32_t next_window_id, self_pid;
    uint64_t next_task_order;
    int authority_fd, tasks_test, tasks_stage, tasks_checkpoint;
    uint32_t tasks_pid, tasks_demo_pid, tasks_demo_window;
    /* Desktop shell (shell.h): settings, menus, icons, tray, built-in windows. */
    int mixer_fd;                /* delegated /dev/mixer control handle (CIUKI_MIXER_FD) or -1 */
    int media_fd, network_fd, mixer_observer_fd; /* lifetime O_CLOEXEC observers, or -1 */
    const char *launch_argv[CIUKI_ARGV_MAX];  /* Run dialog: extra arguments for the next launch */
    const struct fm_vfs *autoplay_fs;
    int (*autoplay_preference)(struct desktop *, const char *id, const char *label, int action);
    void (*media_sound)(struct desktop *, int connected);
    struct desk_shell sh;
    uint64_t resources_next_ns;     /* G30: next Resource Meter sample (resources.c) */
    uint64_t pccard_next_ns;        /* fx-cardbus: next call 107 QUERY (pccard.c); UINT64_MAX: no sockets, never again */
    struct desk_schedsvc *schedsvc; /* G30: scheduled tasks service (schedsvc.c), or NULL */
    struct desk_access acc;
    struct desk_power_sequence power;
    struct desk_session session;   /* G3: the end-of-session queries before power */
    struct desk_dosmode dosmode;   /* fx-dosmode: the MS-DOS mode session */
    /* fx-dosmode: Windows 98's "Disable single-mode MS-DOS applications"
     * policy (NoRealMode), applied to Guest: no Restart in MS-DOS mode and
     * no per-program MS-DOS mode. Set from the kernel credential. */
    int dosmode_restricted;
    int (*dosmode_cancel)(struct desktop *);
    struct desk_end_task end_task;
    /* fx-t23logs (trial boot 58, End Task on Half-Life): the process End Task
     * is terminating. Until its last window is gone, closing the dialog or
     * its windows never gives the focus (and a full-screen lease, with two
     * display mode changes) back to it (desk_next_window skips it). */
    uint32_t end_task_ending;
    uint64_t owner_check_ns;   /* fx-endtask: next process check for end_task / the crash dialog (0: none due) */
    unsigned slots_refused;   /* T23 c42f556e: client/window requests refused to keep DESK_SYSTEM_SLOTS */
    /* G3: the Win32 end-session broker; NULL or an error: no Win32 programs to ask. */
    int (*w32_session)(struct desktop *, unsigned action, uint32_t flags, struct desk_w32_status *);
    /* G11: WM_POWERBROADCAST (action DESK_W32_POWER_*, event = PBT_*), and
     * call 73 STANDBY (0 or -1 with errno). NULL: none. */
    int (*w32_power)(struct desktop *, unsigned action, uint32_t event, uint32_t lparam, struct desk_w32_status *);
    int (*power_standby)(void);
    int (*power_hibernate)(void);
    int (*power_cancel_standby)(void);
    /* fx-sshfix round 2: call 73 SYSTEM (CLAIM, DONE): 0 or -errno. NULL: none. */
    int (*power_system)(struct desktop *, struct ciuki_power_system *);
    struct desk_power_broadcast pbt;
    /* Shutdown syscall seams; elapsed time is d->now_ns. alive: 0 gone,
     * 1 still present, -1 unknown (never infer exit from an IPC disconnect). */
    void (*sound_event)(struct desktop *, unsigned event);
    /* sound_request: 0/-errno, or DESK_SOUND_PENDING for a deferred reply. */
    int (*sound_request)(struct desktop *, int client, unsigned request, unsigned event, uint32_t serial);
    int (*sound_shutdown)(struct desktop *); /* 1 complete, 0 still within the 2 s allowance */
    void (*sound_cancel)(struct desktop *);
    void (*sound_tone)(struct desktop *, unsigned tone);   /* G25: a synthesised accessibility tone (access.h ACC_TONE_*) */
    /* 0: done (a real success never returns); -1 with errno. EINPROGRESS: the
     * call runs on another thread, ask again next tick (review P1-1); EAGAIN:
     * the desktop's own work (a worker, no thread) refused it for now. The
     * worker tags its result with power.serial (review 2, finding 3). */
    int (*power_request)(struct desktop *, int action);
    int (*power_state)(void); /* query capabilities and irreversible progress */
    void (*power_maintenance)(int ending); /* nonblocking optional-maintenance fence */
    void (*power_prepare)(struct desktop *);
    int (*session_flush)(struct desktop *); /* 0 committed, negative errno: retry before ending the session */
    void (*logoff)(struct desktop *); /* G32: called after G3 has closed the session */
    /* --- sec-user-03 (begin): desktop of a session the trusted LOGON service
     * launched (SESSION_LAUNCH labels present). No desktop-owned logon gate:
     * Lock goes to LOGON (SESSION_LOCK), Log Off/Shut Down end the session
     * after G3's query/veto and LOGON collects it; a secure-menu choice made
     * on the Ctrl+Alt+Del screen is fetched (SESSION_EVENT) after the
     * activation's RESYNC. session_lock: 0 locking, LGN_STATUS_NO_PASSWORD
     * (set-password guidance), other -errno. */
    int logon_session, logon_query;
    int (*session_lock)(struct desktop *);
    /* --- sec-user-03 (end) --- */
    /* --- sec-user-04: SESSION_EVENT notices to LOGON (logon_proto.h
     * LGN_NOTICE_*): PASSWORD (own password set), SAVER (protected saver
     * dismissal) and STANDBY (password-on-resume armed before Stand by or at
     * an unarmed resume); *flags gets LGN_EVENT_* (BLANK: no lock possible,
     * LOCKED: the trusted gate is up). 0 or -errno. resume_arming/until:
     * the Stand by sequence waits (bounded) for the gate before sleeping. */
    int (*session_secure)(struct desktop *, unsigned notice, unsigned *flags);
    int resume_arming;
    uint64_t resume_arm_until;
    /* --- end sec-user-04 --- */
    int (*power_alive)(struct desktop *, uint32_t pid);
    /* T23 c42f556e: the live Win32 processes (w32srv's authenticated
     * clients), including those whose desktop connection ended or that have
     * no window: the power sequence closes and, after its deadline, ends
     * them with the programs it launched. Fills pids, returns the count. */
    int (*power_w32_pids)(struct desktop *, uint32_t *pids, unsigned cap);   /* count, or -errno (review P2-4) */
    /* fx-area-shell: a process's module name (the kernel process list) for a
     * windowless program in the shutdown list, as Windows 98's Close Program
     * names it; 0 or -errno. NULL: the generic name. */
    int (*process_name)(struct desktop *, uint32_t pid, char *out, size_t size);
    /* Review P1-1: the forced end of a shutdown that cannot finish
     * (CIUKI_POWER_FORCE_REBOOT / FORCE_OFF), after the user's second Force;
     * NULL on hosts without it. Returns like power_request. */
    int (*power_force_request)(int action);
    /* Volume Control requests (DESK_MIXER_SET): applied with the delegated mixer
     * control handle; NULL on hosts without one. 0 or -errno. */
    int (*touchpad_query)(struct desktop *, struct ciuki_touchpad_settings *);
    int (*joystick_control)(struct desktop *, struct ciuki_joystick_control *);
    int (*mixer_set)(struct desktop *, uint32_t left, uint32_t right, uint32_t mute);
    int (*mixer_line)(struct desktop *, const struct ciuki_mixer_line *);
    int mixer_async, mixer_reply_active, mixer_reply_client;
    uint32_t mixer_reply_pid, mixer_reply_serial, mixer_reply_request;
    /* Title-bar double-click (maximize and restore). */
    uint64_t title_click_ns; int title_click_window; int32_t title_click_x, title_click_y;
    /* G4: the caption icon's double click closes (WM-11); the taskbar's Undo record. */
    uint64_t icon_click_ns; int icon_click_window;
    struct desk_arrange_undo arrange;
    struct { uint32_t owner_pid,owner_window; int owner_slot; unsigned count;
        uint32_t windows[8]; struct desk_arrange_undo saved;
    } areatest_scope;
    /* Title buttons (desk_title_code): under the pointer, and pressed with the left button. */
    int title_hot, title_down;
    uint32_t display_counter;
    uint32_t display_requested_rate;
    uint16_t display_mode, display_pending;
    uint16_t display_start_mode; /* saved startup request awaiting a complete frame */
    uint8_t display_start_default; /* fx-m64true: display_start_mode is the driver's preferred default, not a saved choice */
    /* fx-m64true round 2: the preferred default's outcome for its durable
     * record (display_default.h): 1 a complete frame showed it, -1 the
     * kernel's fallback replaced it; 0 nothing to settle. */
    int8_t display_default_outcome;
    /* fx-hlquit round 2: the size the session's window geometry, icons and
     * shell layout were made for, kept while a temporary mode is in force
     * (a full-screen program's lease or a DOS full-screen session: Windows'
     * ChangeDisplaySettings without CDS_UPDATEREGISTRY, a DirectDraw
     * exclusive mode). 0x0 when the composition surface is that size.
     * desk_display_resize. */
    uint32_t layout_w, layout_h;
    int (*display_set)(struct desktop *, uint16_t);
    int display_reply_client; uint32_t display_reply_pid, display_reply_serial;
    uint16_t display_reply_mode; int display_reply_preview;
    /* Optional privileged presenter; NULL retains ordinary surface presents. */
    int (*accel)(int, const struct ciuki_accel_request *);
    int (*accel_info)(int, uint32_t, struct ciuki_accel_info *);
    int (*engine_info)(int, uint32_t, struct ciuki_display_engine_info *);
    int (*commands)(int, uint32_t, struct ciuki_command_info *);
    int (*batch)(int, const void *, uint32_t, struct ciuki_batch_reply *);
    int (*fence)(int, uint64_t, uint16_t, uint32_t, struct ciuki_batch_reply *);
    uint32_t command_caps, colour_cursor_width, colour_cursor_height;
    uint64_t recovering_fence;
    int hw_colour_cursor;
    uint32_t command_native, command_video_row;
    struct ciuki_batch_record frame_commands[64];
    unsigned frame_command_count, frame_command_samples;
    int frame_queueing, frame_command_video;
    int command_video_valid;
    struct ciuki_framebuffer_info command_format;
    struct desk_box command_old_box;
    uint32_t *command_old_pixels;
    int (*display_info)(int, struct ciuki_framebuffer_info *);
    int (*gfx_benchmark)(struct desktop *, unsigned, uint64_t result[3]);
    uint64_t gfx_next_bench_ns;
    uint32_t accel_generation, accel_caps;
    /* hw_cursor: the hardware cursor is loaded and owns the pointer.
     * f2-96: hw_cursor_shown: the hardware cursor may be visible (SHOW 1
     * succeeded and no CURSOR_SET, SHOW 0, engine loss or new generation
     * hid it since). The software pointer is drawn only when both are 0,
     * so the two are never on screen together. Busy/stale answers keep the
     * owner and retry next frame; other errors hide the hardware cursor and
     * fall back to software; a software pointer is offered back to the
     * engine at most once per DESK_POINTER_RETRY_NS. */
    int hw_cursor, hw_cursor_shown;
    uint64_t hw_cursor_retry_ns;
    unsigned hw_cursor_retries, hw_cursor_fallbacks;
    int32_t cursor_x, cursor_y;
    /* Clean moves copy pixels visible at both endpoints; other exposure is damage. */
    int copy_pending, copy_client;
    /* fx-deskmotion2: EXA markers (abi.h CIUKI_ACCEL_COPY_MARK/WAIT_MARKER).
     * accel_markers: 0 not known yet, 1 the kernel returned a marker, -1 it
     * completed the copy itself (an older kernel or another driver): never
     * an early copy then. copy_marking: screen_copy queues marked copies;
     * frame_marker: the last marker not waited for; marker_start_ns and
     * marker_px time the engine when the wait finds it still copying. */
    int accel_markers, copy_marking;
    uint32_t frame_marker;
    uint64_t marker_start_ns, marker_px;
    struct ciuki_rect copy_rect;
    /* f2-92: offscreen rows [vram_first, vram_end), their surface caches,
     * the next window stability check and an engine lost while in use. */
    uint32_t vram_first, vram_end, vram_queries, vram_failures, vram_epoch;
    struct desk_vram_entry vram[DESK_VRAM_ENTRIES];
    uint64_t vram_check_ns, vram_query_ns;
    int accel_lost;
    /* fx-deskaccel: accel_backend.c state (lazy RAM frame, EXA off-screen
     * manager); NULL when that file is not linked. */
    struct desk_accel_state *accel_state;
    /* fx-deskaccel round 3: page flipping (compositor.c flip_*). flip_page:
     * first row of page 1, an off-screen area (0: none); flip_front: page 1
     * is shown; flip_frame: the frame being composed goes to the page not
     * shown; flip_rows: the row offset its screen writes take (page 1 as
     * that page, 0 for page 0); flip_raw: a copy whose rows are absolute;
     * flip_written: what this flip frame wrote; flip_behind: where the page
     * not shown differs from the shown one (the whole screen when unknown);
     * flip_land_ns/flip_release_ns: idle return to page 0 / page release. */
    uint32_t flip_page;
    int32_t flip_rows;
    int flip_front, flip_frame, flip_raw;
    struct desk_damage flip_written, flip_behind;
    uint64_t flip_land_ns, flip_release_ns;
};
/* fx-fsload/fx-t26: the display has refused DESK_REFUSED_FRAMES frames in a
 * row (a full-screen VM owns the adapter). Windows 98 draws nothing then;
 * background polls wait until display_poll sees the display change hands. */
static inline int desk_display_refused(const struct desktop *d)
{ return d->refused_frames>=DESK_REFUSED_FRAMES; }
/* Event-order stamps also distinguish changes within one clock tick. */
static inline void desk_track_sources(struct desktop *d)
{
    struct desk_access *x=&d->acc;
    if (d->focus>=0 && d->clients[d->focus].window) {
        const struct desk_client *c=&d->clients[d->focus];struct desk_box f=c->frame;
        int fx=f.x+f.w/2,fy=f.y+f.h/2;
        if (fx!=x->focus_cx || fy!=x->focus_cy || c->window_id!=x->focus_window) {
            x->focus_cx=fx;x->focus_cy=fy;x->focus_window=c->window_id;
            x->focus_stamp=++x->tracking_serial;
        }
    }
    if (d->mouse_x!=x->track_mx || d->mouse_y!=x->track_my) {
        x->track_mx=d->mouse_x;x->track_my=d->mouse_y;
        x->mouse_stamp=++x->tracking_serial;
    }
}
/* Win98's meter is a battery gauge: no battery bay (desktop PC, QEMU), no
 * icon. fx-powerdisp: a portable whose bays are all empty (running on AC
 * with the battery removed) keeps the icon while "Show power meter on
 * taskbar" is set: the gauge then shows the plug and an empty body.
 * Inline so the tray geometry (compositor.c) and the painter share one rule. */
static inline int desk_shell_power_shown(const struct desktop *d)
{
    const struct ciuki_power_status *p=&d->sh.power_status;
    if (p->version != CIUKI_POWER_VERSION || d->sh.power_meter_hidden) return 0;
    return p->battery_count > 0 && p->battery_count <= CIUKI_POWER_BATTERIES;
}
/* fx-cardbus round 2: Windows 98 shows the PC Card icon while a card is in
 * a socket and "Show control on taskbar" is set. Inline for the same reason. */
static inline int desk_shell_pccard_shown(const struct desktop *d)
{
    if (d->sh.pccard_hidden || !d->sh.pccard.valid) return 0;
    for (unsigned i=0;i<d->sh.pccard.count && i<CIUKI_PCCARD_SOCKETS;i++) if (d->sh.pccard.socket[i].card) return 1;
    return 0;
}
/* Worker publication only; never inspect live shell state from a worker. */
static inline void desk_wake(struct desktop *d)
{ if (d && d->wake) d->wake(d->wake_ctx); }

/* f2-33 tasks scenario stages: 1 Tasks launched from the menu, 2 its window,
 * 3 demo launched through LAUNCH, 4 demo window, 5 End Task requested,
 * 6 demo reaped with status 0, 7 Tasks reported the PID gone and the
 * desktop's own process list confirmed it (desktop.c). */
#define DESK_TASKS_DONE 7
int desk_intersect(struct desk_box a, struct desk_box b, struct desk_box *out);
struct desk_box desk_frame(uint32_t w, uint32_t h, int32_t x, int32_t y);
struct desk_box desk_content(const struct desk_client *c);
struct desk_box desk_close_box(const struct desk_client *c);
struct desk_box desk_caption_icon_box(const struct desktop *, const struct desk_client *c);   /* zero when the theme draws none */
struct desk_box desk_help_box(const struct desk_client *c);   /* G15: empty without DESK_V3_CONTEXTHELP */
void desk_context_help(struct desktop *, int index);          /* G15: HELP to a v3 client */
struct desk_box desk_min_box(const struct desk_client *c);
struct desk_box desk_shade_box(const struct desk_client *c);   /* zoom; zero box when too narrow */
struct desk_box desk_outer(const struct desk_client *c);       /* frame plus drop shadow */
void desk_collapse(struct desktop *, int index);                /* toggle windowshade */
void desk_theme_changed(struct desktop *);                       /* repaint after desk_theme_use */
struct desk_box desk_taskbar(const struct desktop *);
struct desk_box desk_work_area(const struct desktop *);
int desk_taskbar_front(const struct desktop *);
#define DESK_TOOLBAR_SLOTS 32
enum { DESK_TOOLBAR_ITEM, DESK_TOOLBAR_FOLDER, DESK_TOOLBAR_ADDRESS, DESK_TOOLBAR_OVERFLOW };
struct desk_toolbar_slot { struct desk_box box; int kind,arg; };
int desk_toolbar_slots(const struct desktop *,struct desk_toolbar_slot *);
int desk_toolbar_extent(const struct desktop *);
struct desk_box desk_start_button(const struct desktop *);       /* top bar, left end */
struct desk_box desk_start_bounds(const struct desktop *);       /* includes soft shadow */
int desk_start_contains(const struct desktop *, int32_t, int32_t);
int desk_shell_chrome_intersects(const struct desktop *, struct desk_box);
int desk_title_code(const struct desktop *, int32_t x, int32_t y);   /* title button under (x, y): index*4+k+1, or 0 */
struct desk_box desk_title_code_box(const struct desktop *, int code);
int desk_task_pages(const struct desktop *,int *capacity,int *page);
struct desk_box desk_task_pager(const struct desktop *,int direction);
struct desk_box desk_task_button(const struct desktop *, int index);
void desk_task_buttons(const struct desktop *, struct desk_box out[DESK_CLIENTS]);   /* fx-uiperf round 2: every desk_task_button at once */
struct desk_box desk_quick_launch_button(const struct desktop *);
struct desk_box desk_menu_box(const struct desktop *);
int32_t desk_menu_row(const struct desktop *);
int desk_contains(struct desk_box, int32_t, int32_t);
int desk_hit(const struct desktop *, int32_t, int32_t);
void desk_bind_application(struct desk_client *,const struct desk_program *);
int desk_w32_accept_client(struct desktop *,uint32_t,int,const struct ciuki_w32_native_identity *);
int desk_program_add(struct desktop *, const char *name, const uint8_t *elf, size_t);
int desk_program_graphical(const char *name);
int desk_program_console(const char *name);   /* fx-areafix1: started in the Terminal (shell.c) */
int desk_ide_launch(struct desktop *, const char *path);
const char *desk_program_label(const char *name);
const char *desk_program_description(const char *name);   /* catalog.h application record, or NULL */
const char *desk_app_program(int kind);          /* "files" / "ciuknote" */
int desk_program_kind(const char *name);
int desk_document_takes_file(const char *name, const char *path);   /* fx-bc-acc1: catalog.h desk_document_types (.acw -> control) */
int desk_catalog_takes_file(const char *name);   /* catalog.h accessories that open a file argument */         /* 1 Files, 2 CiukNote, else 0 */
void desk_shell_enable(struct desktop *);
void desk_minimize(struct desktop *, int index);
/* G4: Windows 98 taskbar arrangements (client.c). Each acts on the windows that
 * have a task button, are not minimised, owned, built-in dialogs or topmost
 * (cascade and tile), inside the work area between the two bars; the result
 * is the number of windows moved. desk_arrange_undo reverses the last one. */
int desk_arrangeable(const struct desktop *, int index);
int desk_dialog_window(const struct desk_client *);   /* fx-area-shell: a shell dialog box: Close only, never minimised */
int desk_minimizable(const struct desktop *, int index);   /* has a task button, is shown and not owned */
int desk_arrange(struct desktop *, int kind);   /* DESK_ARRANGE_CASCADE, _TILE_H, _TILE_V */
int desk_minimize_all(struct desktop *);        /* Win+M, Minimize All Windows */
void desk_desktop_lower(struct desktop *);
int desk_show_desktop(struct desktop *);        /* Win+D: minimise all, again restores */
int desk_arrange_undo_kind(const struct desktop *);   /* DESK_ARRANGE_* the Undo item reverses, 0 none */
int desk_arrange_undo(struct desktop *);        /* Shift+Win+M, Undo Cascade/Tile/Minimize All */
void desk_request_close(struct desktop *, int index);
int desk_web_paint(struct desktop *, struct desk_box clip);
int desk_web_icon_hit(const struct desktop *, int x, int y);
/* T23 c42f556e: a close the user asked for (title button, Alt+F4, the
 * caption icon, the task button's Close). Asked again while the window is
 * still "Closing..." and not showing its own prompt, it opens "This program
 * is not responding" at once (as a second End Task does). */
void desk_user_close(struct desktop *, int index);
int desk_free_slots(const struct desktop *);   /* client slots held by no client and no built-in window */
int desk_client_descriptors(const struct desktop *);   /* descriptors the client table holds (DESK_CLIENT_DESCRIPTORS) */
int desk_slot_available(const struct desktop *, int tier);   /* DESK_SLOT_*: a slot may be taken at this tier */
int desk_slot_occupancy(const struct desktop *, int tier);   /* slots held at this tier */
/* A connection admitted at DESK_SLOT_TASKMAN (the desktop's own launch of Task Manager) or DESK_SLOT_PROGRAM. */
int desk_add_client_tier(struct desktop *, int fd, int tier);
int desk_power_cancelable(const struct desktop *);   /* 0 while call 73 runs: it cannot be taken back (review 2, finding 3) */
void desk_close_timeouts(struct desktop *);
void desk_child_exited(struct desktop *, uint32_t pid, int status);
void desk_client_invalid(struct desktop *, int slot);   /* POLLNVAL on a client channel */
/* fx-endsession round 2: the user's HungAppTimeout, WaitToKillAppTimeout and
 * AutoEndTasks (struct desk_endtask), the Windows defaults until read. They
 * bound the end of session, End Task and a window's close; the 5 s after
 * which a program that takes no message is marked "not responding"
 * (desk_busy_deadline, the PING rule) is Windows' fixed five seconds
 * (IsHungAppWindow) and does not follow the registry. */
static inline uint64_t desk_hung_ns(const struct desktop *d) { return desk_endtask_hung_ns(&d->endtask); }
static inline uint64_t desk_wait_to_kill_ns(const struct desktop *d) { return desk_endtask_wait_ns(&d->endtask); }
static inline int desk_auto_end(const struct desktop *d) { return desk_endtask_auto(&d->endtask); }
void desk_session_begin(struct desktop *, int action);   /* 1 restart, 2 shut down, 3 log off, 4 MS-DOS mode (fx-dosmode) */
/* fx-dosmode: command empty for Restart in MS-DOS mode, else a DOS Box
 * command; warn: "Warn before entering MS-DOS mode". 0, -EACCES (restricted,
 * the user is told), -EBUSY, -EINVAL, -ENOENT (no /Programs/dosbox). */
int desk_dosmode_request(struct desktop *, const char *command, int warn);
int desk_dosmode_request_profile(struct desktop *, const char *, int, const char *);
int desk_dosmode_request_startup(struct desktop *, const char *, int, const char *, const char *);
/* fx-gap61 DOS-9: guest=1 when command/directory are DOS-window paths. */
int desk_dosmode_request_guest(struct desktop *, const char *, int, const char *, const char *, int guest);
void desk_dosmode_confirm(struct desktop *, int yes);   /* the warning's Yes/No */
int desk_dosmode_available(const struct desktop *);     /* Shut Down lists Restart in MS-DOS mode */
void desk_dosmode_tick(struct desktop *);
/* G11: queue a WM_POWERBROADCAST to every Win32 window (coalesces status
 * changes); desk_power_policy_tick drives the queue, the Stand by sequence
 * and the idle standby timer (shell.c, from desk_shell_tick). */
void desk_power_reply(struct desktop *, int client, uint32_t serial, uint32_t answer);
void desk_power_broadcast(struct desktop *, uint32_t event, uint32_t lparam);
void desk_power_policy_tick(struct desktop *);
void desk_session_tick(struct desktop *);
void desk_session_cancel(struct desktop *);
uint64_t desk_session_deadline(const struct desktop *);  /* next session/hung-close turn, 0 none */
int desk_session_busy(const struct desktop *);             /* a session query or the power sequence runs */
/* fx-sessionend: what the session-end card shows. The power sequence: the
 * targets closed (*done) of the returned total and the first one still
 * running. The G3 query: the participant in turn (*at of *count), its
 * name, and whether it shows its own prompt (a "save changes?" question the
 * user must see: the card steps aside while it is open). */
int desk_power_progress(struct desktop *, unsigned *done, const char **waiting);
int desk_session_progress(struct desktop *, unsigned *at, unsigned *count, const char **name, int *prompt);
void desk_end_task_open(struct desktop *, int kind, int session, uint32_t pid, uint32_t target, const char *name);
int desk_pid_visible_window(const struct desktop *, uint32_t pid);   /* fx-endtask */
void desk_end_task_choice(struct desktop *, int end);       /* 1 End Task / Yes, 0 Cancel / No */
void desk_power_begin(struct desktop *, int action);
void desk_power_tick(struct desktop *);
void desk_power_cancel(struct desktop *);
void desk_power_force(struct desktop *);
int desk_power_input(struct desktop *, const struct ciuki_input_event *);
void desk_about(struct desktop *);
/* fx-aboutui: a program's About in the same window (Windows 98 ShellAbout). `argument` is "" (CiukiOS) or "name[\ntext]"
 * (about_facts.h); `client` supplies the icon. 0, or -EINVAL for a malformed argument. */
int desk_about_program(struct desktop *, int client, const char *argument);
/* The same, with the About window owned (modal to) the client's window only when `owned`. */
int desk_about_owned(struct desktop *, int client, int owned, const char *argument);
int desk_about_argument_valid(const char *argument);
/* fx-aboutui round 4: the v3 ShellAbout request `token` of connection `peer` (anchor slot) waits for the About window to close;
 * desk_about_closed tells it (DESK_V3_ABOUT_CLOSED) when the window goes, for any reason, and forgets it. */
void desk_about_wait(struct desktop *, int peer, uint32_t token);
void desk_about_closed(struct desktop *);
void desk_task_windows(struct desktop *, int index, uint32_t serial);
int desk_task_end(struct desktop *, uint32_t window_id, uint32_t pid);
int desk_task_switch(struct desktop *, uint32_t window_id);
int desk_help_argument(const char *argument);   /* G15: LAUNCH help from any client */
/* Launch results: a PID, -errno, or 0 when d->launch_async queued the spawn
 * (fx-8); desk_launch_completed reports the late result to its origin. */
int desk_task_launch(struct desktop *, const char *name, const char *argument);
/* fx-filesresident: forget the resident Files (its host connection and unused spare channels close; its open windows
 * stay). Weak for the harnesses that link client.c without desktop.c. desk_files_spares_close closes the spares. */
void desk_files_host_retire(struct desktop *, const char *why) __attribute__((weak));
void desk_files_host_close(struct desktop *);
void desk_close_folder_parents(struct desktop *, int);
/* G14 startup recovery (recovery.c; weak where host tests link without it). */
void desk_recovery_init(struct desktop *, int safe, int terminal);
void desk_recovery_start(struct desktop *);
void desk_recovery_tick(struct desktop *);
void desk_recovery_paint(struct desktop *, struct desk_box clip);
int desk_recovery_win(struct desktop *);
int desk_recovery_startup_allowed(const struct desktop *);
void desk_launch_origin(struct desktop *, unsigned origin, const char *label);
int desk_autoplay_present_blocked(const struct desktop *, const struct desk_client *);
void desk_background(struct desktop *, int index);
void desk_logon_launched(struct desktop *,const struct desk_launch_request *,const char *,int) __attribute__((weak));
void desk_logon_exited(struct desktop *,uint32_t,int) __attribute__((weak));
void desk_launch_completed(struct desktop *, const struct desk_launch_request *, const char *name, int result);
/* fx-bc-dospipe: the DOS Box of a DOS_PIPE request started as pid in
 * children[child]; and the native-path launch of that DOS Box in pipe mode
 * (win32_launch.c: DOS aliases, drive mapping; -errno). */
void desk_dos_pipe_started(struct desktop *, int child, const struct desk_launch_request *, uint32_t pid);
int desk_dos_pipe_launch(struct desktop *, const char *program, const char *arguments, const char *directory) __attribute__((weak));
/* fx-dosfromwin: the DOS Box of a DOS_RUN request (win32_launch.c): the
 * program (or, with DESK_DOS_RUN_SHELL, the session's interpreter), its
 * arguments and directory with the same FAT aliases and drive mapping as a
 * shortcut, a .PIF's program and settings, the caller's show state, and pipe
 * mode when d->launch_pipe_on holds the caller's descriptors (-errno). */
int desk_dos_run_launch(struct desktop *, uint32_t flags, int pipe, const char *program, const char *arguments,
                        const char *directory) __attribute__((weak));
unsigned desk_dos_run_show(uint32_t show) __attribute__((weak));
/* Launch with several arguments after the desktop's own (Programs > Games: /Programs/dosbox). */
int desk_task_launch_args(struct desktop *, const char *name, const char *const *args, unsigned count);
/* Programs > Games entry index; kernel NULL keeps the game's saved setting. */
int desk_launch_game(struct desktop *, int index, const char *kernel);
void desk_game_properties(struct desktop *,unsigned game);
void desk_game_data_result(struct desktop *,unsigned game,unsigned op,int error,const struct ciuki_dosvm_command *);
int desk_shell_click(struct desktop *);
void desk_route_text(struct desktop *, unsigned);
void desk_route_key(struct desktop *, int code, int value);
void desk_shell_draw(struct desktop *, struct desk_box);
void desk_damage_add(struct desk_damage *, struct desk_box, uint32_t, uint32_t);
void desk_damage_outline(struct desk_damage *, struct desk_box, uint32_t, uint32_t);   /* fx-deskurgent: the 3 px ring of an outline */
/* fx-bc-ux1 (WM-22): a desktop-launched native window before its first
 * DAMAGE: the compositor erases its client area instead of showing the
 * surface (kernel-fed Win32 windows keep their own feedback). */
static inline int desk_client_erased(const struct desk_client *c)
{ return c->window && c->awaiting_frame && !c->launch_feedback_remote && !c->internal; }
/* fx-deskopen: a launched program's window (native, or a Win32 window the
 * kernel feeds) stays out of the scene until its first frame (or its
 * placeholder time): a window is never visible half drawn. */
static inline int desk_client_pending(const struct desk_client *c)
{ return c->window && c->awaiting_frame && !c->internal && !c->placeholder; }
int desk_client_damage(struct desktop *, int, struct desk_box);
void desk_client_scroll_hint(struct desktop *, int, struct desk_box, int32_t, int32_t); /* fx-deskaccel */
void desk_stack_damage(struct desktop *);
void desk_scene_reconcile(struct desktop *); /* fx-15: before every frame decision and in desk_redraw */
void desk_caption_damage(struct desktop *, int);
unsigned desk_shell_occluders(const struct desktop *, struct desk_box *); /* SH_OVERLAYS slots */
/* G25: SoundSentry and ShowSounds follow every desktop sound (access_desktop.c; weak: tests may omit it). */
/* G25 accessibility glue (access_desktop.c). Hosts that omit it get NULL from the weak references. */
void desk_access_tick(struct desktop *);                   /* every service turn: SlowKeys, hot-key holds, MouseKeys, time-out, flash */
uint64_t desk_access_wake(const struct desktop *, uint64_t now_ns);   /* next deadline, 0 none */
void desk_access_settings_changed(struct desktop *);       /* desktop.cfg was reloaded or edited */
void desk_access_sound_cue(struct desktop *, unsigned event) __attribute__((weak));
void desk_access_program_sound(struct desktop *, const struct ciuki_sound_event *) __attribute__((weak));
int desk_sound_report(struct desktop *, const struct ciuki_sound_event *) __attribute__((weak));
static inline void desk_sound(struct desktop *d, unsigned e)
{ if (d->sound_event) d->sound_event(d,e); if (desk_access_sound_cue) desk_access_sound_cue(d,e); }
void desk_init(struct desktop *, const struct desk_ops *, uint32_t, uint32_t);
int desk_v3_receive(struct desktop *, int, const struct ciuki_message *);
void desk_v3_revoke(struct desktop *);
int desk_v3_mode_hold(struct desktop *, int released);
void desk_lease_pointer_retire(struct desktop *);
void desk_display_recovery_poll(struct desktop *);
int desk_display_retry(struct desktop *);
void desk_v3_pointer_release(struct desktop *);
int desk_pointer_shared_with_focus(const struct desktop *);   /* fx-deskfocus round 2 */
void desk_pointer_sharing_changed(struct desktop *, int was_shared);
int desk_pointer_input_foreground(const struct desktop *, int);   /* fx-deskfocus round 3 */
int desk_pointer_same_input(const struct desktop *, int, int);
void desk_pointer_wake(struct desktop *);
int desk_same_app_thread(const struct desktop *, int, int);
void desk_v3_restack(struct desktop *);
void desk_v3_present_update(struct desktop *);
int desk_v3_gdi_screen(const struct desktop *);
int ciuki_win32_presenter_pause(struct desktop *, int);
void desk_native_flags(struct desktop *, int, unsigned);
void desk_taskbar_raise(struct desktop *);
static inline int desk_scene_visible(const struct desktop *d,const struct desk_client *c)
{ return c->window && !c->minimized && !(c->native_flags&DESK_NATIVE_DETACHED) && !desk_client_pending(c) && !c->mode_show_until && (!d->sh.desktop_raised || (c->v3_style&DESK_V3_TOPMOST) || (c->native_flags&DESK_NATIVE_TOPMOST)); }
/* fx-hlreturn round 6: the next end of a DESK_V3_PLACE_MODE hold
 * (UINT64_MAX none), for the loop's wait; desk_animation_tick ends it. */
uint64_t desk_mode_show_deadline(const struct desktop *);
int desk_taskbar_above(const struct desktop *, int);
void desk_v3_reactivate(struct desktop *, int);
/* fx-alttab: activation left application PID: minimise its full-screen
 * windows if it still holds or wants a full-screen lease (client.c). */
void desk_v3_lease_minimize(struct desktop *, uint32_t pid);
void desk_v3_lease_restore(struct desktop *, uint32_t pid);
int desk_lease_same_app(const struct desktop *, int, uint32_t);
void desk_v3_lease_failed(struct desktop *, int error);
void desk_v3_restore_frame(struct desktop *,uint64_t now_ns);
/* fx-restoreframe (compositor.c): the desktop owns the output again at
 * now_ns (a display lease ended): the frame latency restarts there and the
 * restore-frame record begins, `input_ns` being the oldest input the next
 * frame would have been measured from (0: none). */
void desk_output_regained(struct desktop *, uint64_t now_ns, uint64_t input_ns);
/* fx-restoreframe: 1 while the screen is coming back to the desktop (a lease
 * being revoked, its restore frame not yet presented, or the repair of the
 * lost screen still owing rows): background work that can wait (the
 * shortcut worker's scans) is held until the desktop is whole again, as
 * Windows repaints every window on WM_DISPLAYCHANGE before idle work. */
int desk_display_returning(const struct desktop *);
int desk_v3_restore_watchdog(struct desktop *,uint32_t now_ms,char *,size_t);
int desk_v3_mode(const struct ciuki_display_info *, unsigned w, unsigned h, unsigned bpp);
int desk_v3_dialog_accept(struct desktop *);
struct ciuki_w32_fault;
void desk_w32_fault_dialog(struct desktop *, const struct ciuki_w32_fault *);
/* fx-peimage round 2: answer the open DESK_DIALOG_HARD_ERROR prompt (Retry
 * when retry, else Cancel) and forget it. */
void desk_hard_error_answer(struct desktop *, int retry);
void desk_links_refresh(struct desktop *);
void desk_shell_icon_cells(struct desktop *, int (*xy)[2], unsigned count);   /* fx-deskicons: nearest free icon cells */
int desk_link_launch(struct desktop *, unsigned);
void desk_dos_pointer(struct desktop *);   /* fx-pif: a DOS window's exclusive mouse */
int desk_ignore_sigpipe(void);
int desk_add_client(struct desktop *, int channel);
void desk_drop_client(struct desktop *, int index);
void desk_access_listeners(struct desktop *);   /* fx-t23logs X1: tell every v3 connection when the WinEvent subscribers come or go */
int desk_program_last_window(const struct desktop *, int index); /* fx-w32first */
void desk_receive(struct desktop *, int index, const struct ciuki_message *);
/* fx-q3perf4: what the desktop serves while a full-screen present lease is
 * held (Windows 98: an exclusive DirectX/GL application owns the display and
 * the shell is idle). Messages from the lease holder by opcode, from other
 * clients, and input events, per 2 s sample; zero when no lease was held. */
void desk_lease_input(const struct desktop *) __attribute__((weak));
int desk_lease_record_line(char *, size_t, uint64_t window_ns, const char *route) __attribute__((weak));
/* fx-scperf round 3: the desktop's own turns while the screen is leased
 * (desktop.c counts them, desk_lease_record_line reports and resets them):
 * turns and their busy time, what woke each (input: keys, the mouse when
 * the kernel route is off; ipc: a client channel; timer: a deadline; other:
 * completions and watches), client receives made and skipped, and frames
 * not composed. */
#define DESK_LEASE_WAKE_KINDS 9
struct desk_lease_turns {
    unsigned turns, wake_input, wake_ipc, wake_timer, wake_other, receives, skipped, renders_skipped;
    uint64_t busy_ns;
    /* fx-q3fps30: what an "other" wake was (the first that applies): a
     * worker's completion, the mixer, media, Win32 listen, spooler, session,
     * network and shortcut-folder watches, or none of them. Reported on a
     * line of its own ("[desktop] lease-wakes") when any occurred. */
    unsigned other[DESK_LEASE_WAKE_KINDS];
};
enum { DESK_LEASE_WAKE_COMPLETION, DESK_LEASE_WAKE_MIXER, DESK_LEASE_WAKE_MEDIA, DESK_LEASE_WAKE_LISTEN,
       DESK_LEASE_WAKE_SPOOL, DESK_LEASE_WAKE_SESSION, DESK_LEASE_WAKE_NET, DESK_LEASE_WAKE_LINKS, DESK_LEASE_WAKE_MISC };
extern struct desk_lease_turns desk_lease_turns;
void desk_lease_frame_skipped(struct desktop *);   /* compositor.c */
void desk_lease_compose_record(struct desktop *, int begin);   /* compositor.c, fx-hlblack3 */
/* fx-leasecompose: a composition over a paused lease that has presented
 * nothing for this long is recorded while it is still open, and again while
 * it stays so. */
#define DESK_COMPOSE_STALL_NS 500000000ull
#define DESK_COMPOSE_STALL_AGAIN_NS 2000000000ull
#define DESK_COMPOSE_STALL_RECORDS 8u
int desk_lease_compose_stall_line(struct desktop *, char *line, size_t size);   /* compositor.c */
void desk_receive_turn(struct desktop *, int index,
    int (*receive)(int, struct ciuki_message *, uint32_t));
/* fx-scperf round 3: a client's receive is skipped while the screen is
 * leased when poll() found its channel without input or hang-up (polled_ns:
 * the time before that poll, when it was already empty) and its last
 * receive turn reached EAGAIN; that poll is its drain proof. Flushes its
 * transmit queue; 1 when skipped. */
int desk_receive_skip(struct desktop *, int index, uint64_t polled_ns);
void desk_queue(struct desktop *, int index, const struct ciuki_message *);
void desk_gamekeys_lease(struct desktop *, int begin, uint32_t pid);   /* fx-gamekeys: key line per full-screen lease */
int desk_client_button_pending(const struct desktop *, int index);   /* fx-phantomclick: a button message not yet on the channel */
void desk_flush(struct desktop *, int index);
void desk_heartbeat(struct desktop *, uint64_t now_ns);
/* fx-turncost: heartbeat work that cannot wait for its period (desktop.c
 * turn_due.h): a lease being returned, a reactivation or restore, a
 * session, MS-DOS mode or shutdown sequence, an animation, a shell-less or
 * gate desktop. O(1), no client-table scan. */
int desk_heartbeat_owed(const struct desktop *);
void desk_focus(struct desktop *, int index);
int desk_modal_target(const struct desktop *, int index);
/* fx-owned-dialogs: the slot of v2 owned window n of anchor slot a, or -1;
 * an owned window's initial place (centred on its owner, in the work area);
 * hide (minimised owner) or show again the windows owned by slot i. */
int desk_owned_slot(const struct desktop *, int anchor, unsigned n);
struct desk_box desk_owned_place(const struct desktop *, int index);
void desk_owned_show(struct desktop *, int index, int show);
void desk_owned_moved(struct desktop *, int index);   /* fx-bc-ax8: tool window moved: CONFIGURE with its place */
void desk_owned_caption(struct desktop *, int index); /* fx-bc-ax8: tool window caption double-click */
/* Windows 98: a click on a window disabled by its modal dialog beeps and
 * flashes the dialog's caption (WM_SETCURSOR HTERROR, FlashWindow). */
void desk_modal_alert(struct desktop *, int modal);
void desk_modal_alert_tick(struct desktop *);
void desk_flash_stop(struct desktop *, int index);
uint64_t desk_modal_alert_deadline(const struct desktop *);
#define DESK_ALERT_FLASH_NS 70000000ull
/* fx-instfocus: the taskbar attention of a window shown without the
 * activation. Windows 98/2000 default ForegroundFlashCount = 3 (Microsoft
 * Learn, SystemParametersInfo SPI_GETFOREGROUNDFLASHCOUNT): three
 * highlights, 500 ms apart (the desktop's former notice cadence), then the
 * button stays highlighted until the user activates the window. */
#define DESK_NOTICE_FLASH_COUNT 3u
#define DESK_NOTICE_FLASH_NS 500000000ull
void desk_notice_attention(struct desktop *, int index);   /* shown below the foreground: start the taskbar attention */
/* fx-xprocwin round 2: the foreground lock (client.c). */
int desk_fg_allowed(struct desktop *, uint32_t pid);       /* PID may take the foreground now */
uint32_t desk_fg_exclusive_pid(const struct desktop *);    /* display lease or DOS fullscreen owner, 0 none */
int desk_fg_admit(struct desktop *, int index, const char *why); /* allowed, else its taskbar button flashes */
void desk_fg_press(struct desktop *, int index);           /* a key or button press went to slot index (-1 the desktop) */
void desk_fg_grant(struct desktop *, uint32_t pid);        /* started by the foreground process */
int desk_fg_launch_grants(const struct desktop *);         /* the pending launch request grants the foreground */
int desk_fg_request_grants(struct desktop *);               /* ... deciding a program's request by its sender */
int desk_fg_client_may(struct desktop *, int index);       /* fx-xprocwin round 3: slot index's program may set the foreground */
int desk_fg_menus_active(const struct desktop *, uint32_t pid); /* round 3: a menu PID does not own is active */
int desk_win32_window_at(const struct desktop *, int32_t x, int32_t y, uint32_t below); /* round 3: WindowFromPoint's window, or -1; fx-wormsmouse round 7: below BELOW's (0: from the top) */
int desk_fg_request(struct desktop *, int index, uint32_t action, uint32_t value, uint32_t flags, uint32_t hwnd);
void desk_notice_attention_tick(struct desktop *, int index); /* the shell's turn: advance it when due */
/* The task (root owner) of slot i is active: i or a window it owns has the focus. */
int desk_task_active(const struct desktop *, int index);
/* fx-owned-dialogs-2: the slot of window id (or -1); the no-activate pop-ups
 * a press at (x, y) on slot hit dismisses (CLOSE_REQUEST); the window that
 * receives held buttons (a pop-up pressed without activation, or the focus). */
int desk_window_slot(const struct desktop *, uint32_t id);
void desk_popups_dismiss(struct desktop *, int hit, int32_t x, int32_t y);
int desk_routed_target(const struct desktop *);
/* fx-acc1: "[desktop] window pid= window= owner= modal= state= title=" once
 * per title or visibility change of a program window (v3), also in quiet
 * boots (input.c). state: shown, minimized, hidden or closed. */
void desk_window_record(const struct desktop *, int index, const char *state);
const char *desk_window_state(const struct desktop *, int index);
int desk_next_window(const struct desktop *, int excluded, uint32_t pid, const char *application);
void desk_preferences_changed(struct desktop *);
void desk_setting_changed(struct desktop *, unsigned section);   /* fx-sshchk round 5: a program changed a shared setting */
void desk_setting_announce(struct desktop *, unsigned section, uint32_t value, int native_only);   /* fx-sshchk round 7: other WM_SETTINGCHANGE topics */
void desk_appearance_use(struct desktop *);              /* fx-sshchk round 8: the durable appearance with the session's SetSysColors overlay */
uint32_t desk_background_colour(const struct desktop *); /* fx-sshchk round 8: the desktop colour, COLOR_DESKTOP of the overlay first */
void desk_syscolors_end(struct desktop *);               /* fx-sshchk round 8: a new session: no overlay */
void desk_syscolors_check(struct desktop *);             /* fx-sshchk round 8: end the overlay after a durable appearance change */
void desk_syscolors_base(const struct desktop *, struct desk_syscolor_base *);
void desk_shell_state_read(struct desktop *, uint32_t values);   /* fx-sshchk round 5: the folder poll read the Folder Options */
void desk_layout_cancel(struct desktop *);
unsigned desk_layout_for(const struct desktop *, int);
void desk_layout_select(struct desktop *, int, unsigned);
void desk_layout_reload(struct desktop *, int previous_default);
void desk_preferences_persistent(const struct desktop *, struct ciuki_settings *);
/* fx-xprocwin round 5: the appearance as desktop.cfg keeps it (the session's SystemParametersInfo writes left
 * out), for the theme poll's comparison; and the end of the session's writes once a durable one was read. */
void desk_spi_durable_view(const struct desktop *, struct appearance *, int *appearance_set, uint32_t *desktop_color);
void desk_spi_durable_end(struct desktop *);
/* fx-xprocwin round 5 (lead decision 2): after an appearance change (desk_theme_changed), a changed text size
 * (dpi) keeps every window's content and grows or shrinks its frame around it. */
void desk_frames_follow(struct desktop *);
void desk_cursor_update(struct desktop *);
int desk_launch_starting(const struct desktop *);   /* fx-deskspin: AppStarting feedback (input.c) */
void desk_geometry_begin(struct desktop *, int index, int size);
void desk_geometry_end(struct desktop *, int cancel);
void desk_animate(struct desktop *, struct desk_box from, struct desk_box to);
void desk_animate_kind(struct desktop *, struct desk_box from, struct desk_box to, int kind);   /* fx-deskmotion */
/* fx-deskmotion: one "[desktop] animate" record per finished animation. */
int desk_animation_line(struct desktop *, char *line, size_t size);
int desk_animation_time_line(struct desktop *, char *line, size_t size);   /* fx-animsmooth: after desk_animation_line */
int desk_animation_worst_line(struct desktop *, char *line, size_t size);
/* fx-deskmotion: window animations are on (Display Properties > Effects,
 * not in Safe Mode). */
int desk_animations_enabled(const struct desktop *);
/* fx-deskmotion: the caption band of an interpolated rectangle: as tall as
 * a title bar (an eighth of the rectangle when that is less, never under 4
 * rows). */
static inline struct desk_box desk_animation_band(struct desk_box b)
{
    int band=b.h/8;
    if (band>DESK_TITLE) band=DESK_TITLE;
    if (band<4) band=b.h<4 ? b.h : 4;
    return (struct desk_box){b.x,b.y,b.w,band};
}
/* Element k (0 leading) of a running animation, 0 when there is none: a
 * caption band, filled dark with its last row light (compositor.c). */
int desk_animation_outline(const struct desktop *, unsigned k, struct desk_box *band, uint32_t *dark, uint32_t *light);
void desk_animate_open(struct desktop *, int index);    /* zoom from the centre, or a sheet from the owner */
void desk_animate_close(struct desktop *, int index);
int64_t desk_animation_ease(int64_t t);   /* smoothstep in 1/4096 units */
void desk_animation_tick(struct desktop *);
uint64_t desk_animation_wake(struct desktop *, uint64_t now);
void desk_animation_boost(struct desktop *);   /* fx-animsmooth: the compositor's frame boost while a motion runs */
/* fx-followups1: tooltip fades (client.c; the blend is compositor.c). desk_tip_in: a tooltip window
 * appeared; desk_tip_out: it is going (hidden or closed), keeping its pixels to fade out;
 * desk_tip_ghost_box: the same for a box of the RAM frame (the shell's own tooltip). desk_tip_alpha:
 * 256 opaque .. 1; desk_tip_ghost_alpha: 255 .. 1 for an active ghost. desk_tip_deadline: the next
 * step's time, 0 when nothing fades. */
void desk_tip_in(struct desktop *, int index);
void desk_tip_out(struct desktop *, int index);
void desk_tip_ghost_box(struct desktop *, struct desk_box);
void desk_tip_tick(struct desktop *);
unsigned desk_tip_alpha(const struct desktop *, const struct desk_client *);
unsigned desk_tip_in_step(const struct desktop *, uint64_t start);    /* compositor.c: 1..SH_TIP_FADE_STEPS */
unsigned desk_tip_out_step(const struct desktop *, uint64_t start);   /* 1..SH_TIP_OUT_STEPS */
unsigned desk_tip_ghost_alpha(const struct desktop *, unsigned slot);
uint64_t desk_tip_deadline(const struct desktop *);
int desk_tip_active(const struct desktop *);
void desk_animation_finish(struct desktop *);   /* fx-deskmotion2: end the running animation at once */
void desk_animation_imageless(struct desktop *);   /* fx-anim3d: the motion goes on without its image */
/* fx-animfluid round 2: the window image (compositor.c). desk_sprite_take: the image of
 * window i (from_screen: the pixels the screen shows; else the window drawn alone);
 * desk_sprite_damage: its old and new places after a move; desk_sprite_cover: the box an
 * opaque image covers now; desk_hold_begin_sprite: the hold of a close or minimise with
 * its image. client.c: desk_animation_hold_back keeps the last frame's place for this
 * refresh (the staging was late); desk_animation_place_next: the place at the next
 * refresh (0 when the motion ends before). */
int desk_sprite_take(struct desktop *, int index, int from_screen);
int desk_sprite_take_screen(struct desktop *, struct desk_box);
void desk_sprite_damage_clear(struct desktop *);
void desk_damage_cut_box(struct desktop *, struct desk_box);
void desk_sprite_drop(struct desktop *);
void desk_sprite_prepare(struct desktop *);
void desk_sprite_damage(struct desktop *);
int desk_sprite_active(const struct desktop *);
int desk_sprite_cover(const struct desktop *, struct desk_box *);
int desk_hold_begin_sprite(struct desktop *, struct desk_box box);
/* fx-animfluid round 4: the running close or minimise is a ring hold; and the largest image
 * (pixels) whose first moving frame fits DESK_SPRITE_FRAME_NS beside the box's other pixels
 * shown by engine copies (0: not a ring hold, or none fits). client.c animation_cap. */
int desk_hold_ring(const struct desktop *);
uint64_t desk_ring_first_px(const struct desktop *);
int desk_hold_begin_rows(struct desktop *, struct desk_box box, uint64_t commit_px);
void desk_hold_plain(struct desktop *);
/* fx-animfluid round 2: the reveal of the desktop's frame after LOGON's screen (compositor.c). */
#define DESK_REVEAL_NS 216666667ull
void desk_reveal_arm(struct desktop *);
int desk_reveal_line(struct desktop *, char *line, size_t size);
/* fx-animfluid round 5: a frame refused because the console is concealed (lock, secure
 * screen, the session before LOGON activates it): arms the reveal and composes the
 * damage into the RAM frame; 1 when the RAM frame is the scene (present it, do not
 * compose it again, at the activation). */
int desk_reveal_concealed(struct desktop *);
int desk_reveal_presentable(const struct desktop *);
void desk_animation_hold_back(struct desktop *);
int desk_animation_place_next(const struct desktop *, struct desk_box *box, int *alpha);
int desk_animation_place_ahead(const struct desktop *, unsigned refreshes, struct desk_box *box, int *alpha);   /* fx-uiperf round 2 */
int desk_hold_first_wait(struct desktop *) __attribute__((weak));   /* fx-uiperf round 2: compositor.c */
/* fx-uiperf round 3: compositor.c, 1 while the completion debt holds rows a D1 playback frame kept back. */
int desk_completion_playback_debt(const struct desktop *);
uint64_t desk_sprite_budget_px(const struct desktop *);
uint64_t desk_sprite_cap_px(const struct desktop *, int filtered);   /* fx-animsmooth: a capped path's largest image */
uint64_t desk_sprite_stage_ps(void);   /* fx-anim3d round 2: a sprite hold's first staging rate (ps a pixel) */
/* fx-anim3d round 2: an at-end hold whose motion the 3D engine carries: the
 * window's image fills `next` over the visible part of its frame (client),
 * which is then neither staged nor presented by the commit (desktop.h
 * desk_hold gpu_cover). 1: done. */
int desk_hold_gpu_cover(struct desktop *, int client, struct desk_box frame);
int desk_hold_cpu_cover(struct desktop *, int client);   /* fx-animsmooth: an open's or sheet's CPU image as its held scene */
int desk_hold_prefill(struct desktop *, int client);   /* fx-animsmooth: a capped open's held scene takes its window from the image */
void desk_hold_gpu_uncover(struct desktop *);   /* fx-anim3d round 2: the 3D path lost: the commit presents all */
/* fx-anim3d round 3 (compositor.c prestage): the hold of a close or minimise of
 * this window takes the scene staged ahead behind it (the pixels taken, 0:
 * none); the window's own damage (its removal, deactivation, minimise) is no
 * change of the scene behind it inside its frame (-1 ends the attribution). */
uint64_t desk_hold_adopt_prestage(struct desktop *, int client) __attribute__((weak));
int desk_hold_close_prepared(struct desktop *, int client) __attribute__((weak));
uint64_t desk_prestage_px(const struct desktop *, int client, struct desk_box box) __attribute__((weak));
void desk_damage_owner(struct desktop *, int client) __attribute__((weak));
/* fx-animfluid round 3: the same for a filtered (upscaled) image. */
uint64_t desk_sprite_budget_filtered_px(const struct desktop *);
/* fx-deskmotion2 (kept for the oracles): copy the rows an animation still
 * holds from `shown` into `frame`. fx-deskopen: the hold is part of the
 * scene (desk_composite composes it), so nothing is held apart; returns 0. */
uint64_t desk_animation_held_restore(const struct desktop *, uint32_t *frame, const uint32_t *shown);
/* fx-deskopen: the hold (compositor.c). desk_hold_begin freezes box on the
 * screen (1) or refuses (0: RAM not the screen there, no memory, magnifier);
 * the frames commit it (hold_frame: the rest composed off screen, the box
 * presented at once). desk_hold_commit, outside a frame, ends it: the box is
 * composed with the next frame (the RAM frame is never written between
 * frames). */
int desk_hold_begin(struct desktop *, struct desk_box box, int at_end);
void desk_hold_commit(struct desktop *);
int desk_hold_pending(const struct desktop *d);   /* fx-animhw */
void desk_hold_seed_prestage(struct desktop *, int client);
void desk_present_now(struct desktop *, struct desk_box);   /* fx-anim3d: composed and presented at once */
void desk_hold_drop(struct desktop *);
void desk_hold_release(struct desktop *, struct desk_box);   /* fx-deskopen round 2: a moved window's places */
/* fx-animhw2 round 8: the pixels of `box` that are completion debt (rows an
 * interrupted motion still owes; pending in `damage`, and no change of what
 * a window shows). Never more than the box. */
uint64_t desk_completion_owed_px(const struct desktop *, struct desk_box box);
/* fx-animhw2 round 9: a hold marked partial just now (client.c
 * desk_minimize, a restore out of the taskbar button) takes the repaint
 * already pending inside its box (damage, completion debt) for a change
 * its commit presents. */
void desk_hold_changed_pending(struct desktop *);
/* fx-animhw2 round 9: a change that was to move and cannot (its hold was
 * refused: another hold's frozen image is under it, a window is dragged,
 * no image size fits) is shown at once; its box is completion debt, paid
 * in slices within the refresh like an abandoned hold's box, not composed
 * in one frame. Nothing is owed without a clock or on a lost screen. */
void desk_completion_owe(struct desktop *, struct desk_box box);
/* fx-animoff: the same in Windows' paint order: the frame of window `only`
 * (or of every window inside `box`: DESK_OWE_EVERY_FRAME; none:
 * DESK_OWE_NO_FRAMES) is composed with the change (WM_NCPAINT) and only
 * the rest is debt, paid from the box's top (WM_PAINT); `except` is a
 * window that leaves the screen with the change (-1: none). */
#define DESK_OWE_EVERY_FRAME (-1)
#define DESK_OWE_NO_FRAMES (-2)
void desk_completion_owe_framed(struct desktop *, struct desk_box box, int only, int except);
/* fx-animhw2 round 8: a window copy was planned just now (client.c
 * desk_move); whether damage was added inside `box` since. */
void desk_copy_planned(struct desktop *);
int desk_copy_changed(const struct desktop *, struct desk_box box);
/* fx-deskopen: a launch zoom from the click, before the program's window
 * exists (desktop.c launch_program); the window takes it over. */
void desk_animate_launch(struct desktop *, int index, struct desk_box source);
void desk_animation_reframe(struct desktop *);
void desk_animation_retarget(struct desktop *, struct desk_box to);
/* fx-deskopen: launched native window still before its first frame. */
#define DESK_OPEN_PLACEHOLDER_NS 3000000000ull
/* fx-hlreturn round 6: the longest DESK_V3_PLACE_MODE hold. DirectDraw asks
 * for the mode right after the show and its activation; on the T23 trial
 * (boot 187, Half-Life on round 3) that interval was 0.9 s with another game
 * running. A program that never asks gets its window composed after this, as
 * without the hold.
 * Round 7 (review r6, finding 3): only a safety limit. The hold normally ends
 * with the request: the mode answered (lease_request, the reactivation) or
 * refused, the activation refused, the window hidden, or USER's end (a shown
 * PLACE without the bit) when SetDisplayMode returns without an answer or
 * the program's thread blocks idle in its message loop
 * (user32 display.c). The 2 s bound could expire on a slower 1998 PC (or under
 * paging) between the show and the request, and the window then stood at its
 * old size on the old desktop again; the activation in between runs the
 * program's own handlers. 10 s is the kernel's lease timeout: a granted mode
 * whose program presents no first frame within 10 s is revoked
 * (src/kernel/core/display_present.c first_frame_deadline). */
#define DESK_MODE_SHOW_NS 10000000000ull
void desk_move(struct desktop *, int index, int32_t x, int32_t y);
void desk_resize(struct desktop *, int index, struct desk_box frame);
/* fx-w32resize: the frame desk_resize would give the window (limits, steps,
 * work area, the tracked edge's opposite side kept) without applying it: the
 * outline of a size drag without "Show window contents while dragging". */
struct desk_box desk_resize_proposal(struct desktop *, int index, struct desk_box frame);
/* fx-w32resize: a Win32 window's move/size loop (DESK_V3_SIZEMOVE). begin:
 * edge 0 moves, 1..8 is the WMSZ_ edge; flags DESK_SIZEMOVE_*. end: sends the
 * waiting proposal (full drag accepted) and DESK_SIZEMOVE_END; the caller
 * places the window after it when the outline was shown or the loop was
 * cancelled. No effect on other windows. */
void desk_sizemove_begin(struct desktop *, int index, unsigned edge, unsigned flags);
void desk_sizemove_end(struct desktop *, int index, int cancelled, int outline);
void desk_sizemove_sweep(struct desktop *);
/* DESK_EDGE_* bits to the WMSZ_ edge (1 left ... 8 bottom right). */
unsigned desk_wmsz_edge(unsigned edges);
enum { DESK_DISPLAY_NO_FRAME, DESK_DISPLAY_COMPLETE_FRAME, DESK_DISPLAY_PREVIEW_FRAME };
void desk_display_start_recover(struct desktop *);
int desk_display_frame_commit(struct desktop *, int redraw_result);
void desk_display_relayout(struct desktop *, uint32_t width, uint32_t height);
/* fx-hlquit round 2: adopt a new display size. A permanent change re-lays
 * out the session (desk_display_relayout); a temporary one (temporary != 0)
 * resizes only the composition surface and keeps every window, restore
 * rectangle and icon where it was; the return to the session's size ends it.
 * Returns how the size was adopted. */
enum { DESK_DISPLAY_RELAID, DESK_DISPLAY_TEMPORARY, DESK_DISPLAY_RESTORED };
int desk_display_resize(struct desktop *, uint32_t width, uint32_t height, int temporary);
/* A temporary mode is in force: a program holds the display (any lease
 * state) or a DOS session is full screen. */
int desk_display_temporary(const struct desktop *);
void desk_zoom(struct desktop *, int index);
unsigned desk_resize_hit(const struct desk_client *, int32_t x, int32_t y);
/* A captionless WS_POPUP|WS_THICKFRAME window is sized by dragging its
 * frame, as DefWindowProc's WM_NCHITTEST answers
 * HTLEFT..HTBOTTOMRIGHT there (Wine 10.0 dlls/win32u/defwnd.c
 * handle_nc_hit_test: the sizing border, corners SM_CXSIZE long). */
#define DESK_POPUP_CORNER 18
static inline int desk_popup_sizing(const struct desk_client *c)
{ return c->version==DESK_V3_VERSION && !c->owned_sub && ((c->v3_style&DESK_V3_FRAME_EXACT) ?
    ((c->v3_style&3u)==DESK_V3_POPUP && (c->v3_style&DESK_V3_SIZING)) : desk_popup_border(c->v3_style)==4); }
void desk_saver_config(struct desktop *);
void desk_saver_tick(struct desktop *);
uint64_t desk_saver_deadline(const struct desktop *, uint64_t now);   /* fx-idlework2 */
int desk_saver_start(struct desktop *, unsigned kind);
int desk_saver_input(struct desktop *, const struct ciuki_input_event *);
/* fx-areafix item 1: activity of the area self-test's driver. Its requests
 * stand for the user's actions (Windows counts focus changes and input as
 * activity): the idle timer restarts, and a sleeping monitor or a running
 * saver is woken without an input event, so no key the run sends is eaten
 * as the wake. 1 when it woke the display, 0, or the wake's -errno. */
int desk_saver_display_required(struct desktop *);
void desk_input(struct desktop *, const struct ciuki_input_event *);
/* fx-t23desk: the record of a finished drag/menu interaction, or 0. */
int desk_interaction_line(struct desktop *, char *line, size_t size);
void desk_input_unfiltered(struct desktop *, const struct ciuki_input_event *);   /* G25: after the accessibility filters */
void desk_input_replay(struct desktop *, const struct ciuki_input_event *);   /* fx-menuhold: a held keyboard event, through the whole input path */
int desk_drain_input(struct desktop *, int (*read_events)(int, struct ciuki_input_event *, uint32_t));
/* fx-deskselect: the events of one read batch, in order, motion runs coalesced (desk_drain_input). */
void desk_input_batch(struct desktop *, const struct ciuki_input_event *, int count);
int desk_drain_line(struct desktop *, char *line, size_t size);   /* the input-drain record, or 0 */
void desk_composite(struct desktop *, struct desk_box);
void desk_accel_reset(struct desktop *, uint32_t generation);
/* f2-92: one bounded offscreen-cache maintenance step (upload or check);
 * 1 when work remains. Call between frames. */
int desk_accel_cache_step(struct desktop *, uint64_t now);
void desk_pointer_release(struct desktop *);
void desk_pointer_reload(struct desktop *);
int desk_pointer_pending(struct desktop *); /* 1 queued/completed, 2 decoding */
void desk_pointer_tick(struct desktop *);
void desk_lease_route_tick(struct desktop *); /* fx-dinputdirect, input.c */
/* q3vid (input.c): the leased mode's screen in desktop coordinates while a
 * full-screen lease is active (0 without one), and the pointer kept in it. */
int desk_lease_screen(const struct desktop *, struct desk_box *);
void desk_lease_pointer_confine(struct desktop *);
/* fx-gamecursor: the leased program's pointer on the leased screen (each
 * frame turn; records and resets when the lease ends). */
void desk_lease_pointer_tick(struct desktop *);
void desk_lease_pointer_turn(struct desktop *);   /* fx-gamecursor2: tick and tracker, every loop turn of a lease */
const char *desk_lease_route_state(const struct desktop *); /* fx-hlplay: "armed" or why not (input.c) */
int desk_pointer_install(struct desktop *, int slot, unsigned id, const void *, unsigned bytes, unsigned size);
void desk_cursor_motion(struct desktop *);
int desk_pointer_sync(struct desktop *);
void desk_text(struct desktop *, struct desk_box, int32_t, int32_t,
               const char *, int, uint32_t);
int desk_redraw(struct desktop *);
/* fx-picfreeze (compositor.c): check the display grant and the output
 * surface after a hard present error and re-create a lost output surface
 * (1: re-created, 0: nothing to do or owned elsewhere, <0: failed); the
 * watchdog for a display that keeps refusing while it is still the
 * desktop's (1: it acted). Both write one record line into `line` when
 * non-NULL (empty when nothing happened). */
int desk_present_recover(struct desktop *, int error, uint64_t now, char *line, size_t size);
int desk_display_watchdog(struct desktop *, uint64_t now, char *line, size_t size);
void desk_render_release(struct desktop *);
int desk_frame_due(const struct desktop *, uint64_t now);
int desk_small_damage(const struct desktop *, uint64_t now);
uint64_t desk_frame_time(const struct desktop *, uint64_t now);
void desk_gfx_complete(struct desktop *, int index, int result, uint64_t completed, uint64_t next);
/* fx-glwindow (compositor.c): publish client i's visible GPU boxes to the
 * kernel when they changed (force: always); 0 or negative errno. publish_all
 * runs before every frame's presentation; release destroys the drawable,
 * returns the region to RAM composition and damages it. */
int desk_gpu_publish(struct desktop *, int index, int force);
void desk_gpu_publish_all(struct desktop *);
void desk_gpu_release(struct desktop *, int index, const char *why);
/* client.c: an unsolicited GPU_WINDOW_EVENT with the new framebuffer
 * generation after a mode change. compositor.c carries a weak no-op
 * definition for programs that link the toolkit without client.c (no weak
 * undefined symbol in shipped ELFs, sdk/tests/check_sdk.py). */
void desk_gpu_window_regenerated(struct desktop *, int index);
/* win32_presenter.c: the production W32_DISPLAY_DRAWABLE transport. */
int desk_drawable_kernel(struct desktop *, struct ciuki_w32_display_args *, struct ciuki_present_drawable *);
void desk_direct_settle(struct desktop *) __attribute__((weak));
int desk_dos_direct_line(const struct desk_frame_stats *, char *, size_t); /* fx-doswin */
void desk_stats_sample(struct desktop *);
/* fx-endtask: the counters since the desktop started (finished sample windows
 * plus the current one); frame_p95_ns and frame_max_ns are the largest seen.
 * Every difference of two frame-counter reads uses this, never d->stats. */
void desk_stats_total(const struct desktop *, struct desk_frame_stats *);
void desk_display_reply(struct desktop *, int result);
void desk_mixer_reply(struct desktop *, int result);
uint64_t desk_launch_wait(const struct desktop *, uint64_t now); /* ns; short startup polling only */
int desk_load_portrait(uint32_t *pixels);
#endif
