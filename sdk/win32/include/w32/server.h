/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#ifndef W32_SERVER_H
#define W32_SERVER_H
#include <stdint.h>
#define W32R_VERSION 1u
#define W32R_NAME 1021u /* 255 UTF-8 scalars, plus NUL */
#define W32R_PATH 4096u
#define W32R_DATA 65536u
#define W32R_TEXT (4u * 1024u * 1024u)
#define W32R_MAX (W32R_DATA + W32R_PATH + W32R_NAME + 64u)
#define W32R_HKCR 0x80000000u
#define W32R_HKCU 0x80000001u
#define W32R_HKLM 0x80000002u
#define W32R_HKU 0x80000003u
#define W32R_HKCC 0x80000005u
#define W32R_HKDD 0x80000006u
enum w32r_op {
    W32R_OPEN = 1, W32R_CREATE, W32R_CLOSE, W32R_SET, W32R_QUERY,
    W32R_DELETE_KEY, W32R_DELETE_VALUE, W32R_ENUM_KEY, W32R_ENUM_VALUE,
    W32R_INFO, W32R_FLUSH, W32R_USERNAME,
    W32R_ATOM_ADD, W32R_ATOM_FIND, W32R_ATOM_DELETE, W32R_ATOM_NAME,
    W32R_WINDOW_ALLOC, W32R_WINDOW_SET, W32R_WINDOW_GET, W32R_WINDOW_ENUM,
    W32R_WINDOW_FREE, W32R_SHUTDOWN, W32R_COMPAT,
    W32R_PROFILE_ACQUIRE = 24, W32R_PROFILE_RELEASE,
    /* index=native PID (0=self). Reply key=PID, type/count=start tick low/high,
     * disposition=current native boot counter (0 when unavailable).
     * 1168 means absent/zombie; all other failures refuse lock recovery. */
    W32R_PROCESS_OWNER = 26,
    W32R_PRINT_NOTIFY = 27, /* empty request: ring this session's print worker */
    /* fx-xf5: RegLoadKey, RegUnLoadKey, RegSaveKey and RegReplaceKey over the
     * registry service (index = W32R_HIVE_*), Windows 9x CREG images
     * (libyal libcreg format). The service never opens a client-named path:
     * round 3, the calling process opens a hive file and its .LOG with its
     * own rights and hands the open files with LOAD/UNLOAD (kernel call
     * 101 CIUKI_SECURITY_SERVICE_FILE, slots 0 and 1); the service reads
     * and writes the hive through them. SAVE and REPLACE images travel
     * through a per-client stage. */
    W32R_HIVE = 28,
    W32R_PRINT_CONNECT = 29, /* fx-pointprint c19: the winspool relay (W32R_PC_* below) */
    /* fx-ndis round 13 (device co-installers): the SYSTEM REGISTRY
     * participant's capture session for ndhelper.exe, the isolated process
     * that runs an INF's CoInstallers32 DLLs. JOIN (index 1): data = the
     * 16-byte capture token the installing administrator's Device Manager
     * handed to the process; from then on this process's registry requests
     * read and write the capture's detached view (the live registry with
     * the device's Enum/Class keys and, after INSTALLDEVICE, the package's
     * own effects), never the live hives. PHASE (index 2): type = the DIF
     * code whose default handler runs now (DIF_REGISTER_COINSTALLERS,
     * DIF_INSTALLINTERFACES, DIF_INSTALLDEVICE, DIF_REMOVE). Errors are
     * Win32 codes: 5 refused (wrong token, user or state), 87 malformed,
     * 1 no capture session. Final-round merge (2026-12-19): 29 is
     * W32R_PRINT_CONNECT on main, so this request takes the next free 30. */
    W32R_DRIVER_CAPTURE = 30,
    /* Ephemeral clipboard, copied data; key=HWND, index=TID, type=format.
     * Reply key=owner or prior viewer, type=head viewer, disposition=old owner.
     * OPEN/CLOSE are authenticated PID+TID locks, never persisted. */
    W32R_CLIP_OPEN=0x100, W32R_CLIP_CLOSE, W32R_CLIP_EMPTY, W32R_CLIP_SET,
    W32R_CLIP_GET, W32R_CLIP_QUERY, W32R_CLIP_OWNER, W32R_CLIP_VIEWER,
    W32R_CLIP_CHAIN, W32R_WINDOW_CLASS,
    W32R_USER_CLEANUP, /* index=TID, or zero for all USER identities of the PID */
    /* fx-xprocwin: the window server's tree, as Wine 10.0 server/window.c
     * keeps it for every process (set_window_pos stores the rectangles,
     * get_window_children lists a parent's children with their class and
     * text). PLACE (owner only): data = 1..W32R_PLACE_MAX struct
     * w32r_window_place, applied all or none (87 malformed, 1400 unknown
     * window, 5 another process's window); never a checkpoint change.
     * CHILDREN: key = parent (0: the top-level windows, 0xfffffffd:
     * HWND_MESSAGE's), index = first entry wanted, flags bit 0: every
     * descendant, each child followed by its own (depth first, at most 64
     * levels; the order EnumChildWindows reports). Reply type = number of
     * children, count = entries in this reply; data = count entries of
     * struct w32r_window, title UTF-8 NUL, class name UTF-8 NUL (empty when
     * the class atom has no name). Top-level windows in directory order (as
     * WINDOW_ENUM); a parent's children topmost first, then by z, highest
     * first (USER's stacking order). 1400 when the parent is unknown. */
    W32R_WINDOW_PLACE, W32R_WINDOW_CHILDREN,
    /* f5-07B PROGMAN DDE server side (apps/w32srv/progman.c). The client
     * process's USER answers the DDE messages in-process and forwards the
     * conversation's effects here. OPEN: path=service, name=topic, reply key
     * is a durable non-reused conversation ID. EXECUTE/REQUEST/CLOSE use that
     * ID in index, authenticated to the caller PID. EXECUTE: path = the UTF-8 command string
     * ("[CreateGroup(x)][AddItem(...)]"), name = "", reply key = DDEACK bits
     * (0x8000 fAck) and type = commands executed. REQUEST: name = item
     * ("Groups", "PROGMAN" or a group name), reply data = CF_TEXT bytes with
     * a NUL. CLOSE ends that conversation; the focused group is shared. Typed
     * refusals: 87 malformed, 120 service absent, 8 bounds. */
    W32R_PROGMAN_EXECUTE = 0x140, W32R_PROGMAN_REQUEST, W32R_PROGMAN_CLOSE, W32R_PROGMAN_OPEN,
    W32R_ENDSESSION, W32R_CLIENT,
    /* f5-10C2 PE-to-native font bridge (docs/design/fonts-contract.md,
     * "PE-to-native font bridge"): w32srv rasterises with libfont (FreeType
     * 2.13.3, v35, grey). path = native face path in the system or install
     * store, name = "", key/access/flags zero. GLYPHS: index = em size in
     * 26.6 pixels (64..8192), type = glyph count (1..W32R_FONT_BATCH), data =
     * uint32 glyph indices; reply data = count records (struct w32r_glyph
     * then width*height coverage bytes), as many as fit W32R_DATA. CMAP:
     * index = first code point (multiple of 256, below 0x110000), no data;
     * reply data = 256 uint16 glyph indices (0 = missing). STATS: path "",
     * reply data = struct w32r_font_stats. Face replies carry the face's
     * resident bytes in key. Typed refusals: 13 not a store TrueType face
     * (CFF, collection, damaged directory), 50 unsupported em size, 8 face
     * larger than the shared budget, 5 path outside the stores, 2 missing. */
    W32R_FONT_GLYPHS = 0x180, W32R_FONT_CMAP, W32R_FONT_STATS
};
/* fx-pointprint continuation 19 (W32R_PRINT_CONNECT = 29) (docs/design/printing-point-and-print.md, "Winspool relay"): AddPrinterConnection and
     * AddPrinterDriver(Ex) reach the Point and Print installer through the session's desktop, which launches the Printers
     * program (the consent, the media prompts and the SYSTEM broker are its business). index selects the action; version,
     * key and the remaining words are zero unless stated, and a tail the action does not define is refused with 87.
     * Win32 client (any admitted process; its own requests only, 5 otherwise):
     *   CONNECT: path = "\\server\printer" (UTF-8, below 256 bytes; 1801 ERROR_INVALID_PRINTER_NAME when it is not one),
     *     name = "". Reply key = token, disposition = W32R_PC_QUEUED.
     *   DRIVER: path = the absolute directory of the driver's INF, name = the driver (model) name (1..63 bytes);
     *     flags bit 0 = AddPrinterDriverEx. Reply as CONNECT.
     *   STATUS: key = token. Reply disposition = W32R_PC_QUEUED, W32R_PC_LAUNCHED (the desktop took it) or
     *     W32R_PC_FINISHED, whose type is the Win32 result (0 installed); a finished request is released by this reply.
     *     87 unknown token.
     *   CANCEL: key = token: a queued request is removed, a launched one finishes as 1223 (ERROR_CANCELLED).
     * Desktop only (compat_writer_pid, else 5):
     *   TAKE: the oldest queued request; reply key = token, type = 1 CONNECT / 2 DRIVER, disposition = the client PID,
     *     data = path NUL name NUL; it is LAUNCHED. 259 (ERROR_NO_MORE_ITEMS) when none waits.
     *   DONE: key = token, type = the Win32 result; a launched request finishes (87 otherwise).
     *   POLL (continuation 21): key = token. Reply disposition = W32R_PC_LAUNCHED while the caller still waits for it, W32R_PC_FINISHED once the caller
     *     cancelled it or exited (the desktop then closes the Printers window it opened); 87 when the service no longer has the token (the caller
     *     collected its result or is gone: the same meaning). Not for a queued request (the desktop only polls what it took).
     * At most W32R_PC_MAX requests in all and W32R_PC_PER_CLIENT per client (170 ERROR_BUSY); a client's exit drops its
     * requests. */
#define W32R_PC_CONNECT 1u
#define W32R_PC_DRIVER 2u
#define W32R_PC_STATUS 3u
#define W32R_PC_CANCEL 4u
#define W32R_PC_TAKE 5u
#define W32R_PC_DONE 6u
#define W32R_PC_POLL 7u      /* continuation 21: desktop only, is the caller of a taken request still waiting */
#define W32R_PC_QUEUED 1u
#define W32R_PC_LAUNCHED 2u
#define W32R_PC_FINISHED 3u
#define W32R_PC_EX 1u        /* DRIVER flags: AddPrinterDriverEx */
#define W32R_PC_MAX 8u
#define W32R_PC_PER_CLIENT 2u
#define W32R_PC_PATH 256u    /* bytes with the NUL, as CP_PATH */
#define W32R_PC_NAME 64u
/* ENDSESSION: desktop BEGIN(index=1,flags=EWX), STATUS(4), RESET(5).
 * BEGIN may include <=128 little-endian HWND/PID pairs in compositor order;
 * the broker validates ownership and appends unranked hidden windows.
 * USER POLL(2,index is action, type=TID), REPLY(3,key=HWND,type=TID,
 * flags=query answer). reply POLL: key=HWND,type=message,count=wParam,
 * disposition=lParam. STATUS: key=0 pending,1 accepted,2 vetoed,3 held,
 * 4 vetoed with WM_ENDSESSION(FALSE) still in delivery (HOLD only).
 * Notifications are serialized, delivered on the owning UI thread. */
#define W32R_SESSION_BEGIN 1u
#define W32R_SESSION_POLL 2u
#define W32R_SESSION_REPLY 3u
#define W32R_SESSION_STATUS 4u
#define W32R_SESSION_RESET 5u
/* G3 (the desktop's Shut Down, Restart, Log Off): BEGIN with flags |
 * HOLD has no 10 s deadline and, once every window agreed, holds (STATUS
 * key 3) until COMMIT (WM_ENDSESSION TRUE to the queried windows, then key
 * 1) or CANCEL (FALSE to those that agreed, then key 2; CANCEL also stops a
 * running query). While a query runs, STATUS also returns the window in
 * turn: count = its PID, type = HWND, disposition = 1 once its USER thread
 * fetched the message (POLL). Both are desktop-only (compat_writer_pid). */
#define W32R_SESSION_CANCEL 6u
#define W32R_SESSION_COMMIT 7u
#define W32R_SESSION_HOLD 0x100u
/* fx-endsession (HOLD sessions). STATUS key 4: a window answered FALSE, or
 * the desktop cancelled; the session is not ended and this is known at once
 * ("the system stops sending WM_QUERYENDSESSION messages as soon as one
 * application returns zero"), while WM_ENDSESSION(FALSE) is still being
 * delivered to the windows already asked (key 2 once that is done; a window
 * that does not take it within the 5 s HungAppTimeout is passed over). With
 * key 2 or 4, count/type name the window that answered FALSE (both zero
 * after the desktop's CANCEL). While a query runs, disposition is a bit
 * mask: FETCHED once the window's USER thread took the message (POLL),
 * UNREACHABLE while the kernel refuses to notify that thread (it is not a
 * reachable USER thread; tried again every 250 ms). An unreachable or
 * unfetched window is never an answer: the desktop finds it not responding
 * after the HungAppTimeout. */
#define W32R_SESSION_REFUSING 4u
#define W32R_SESSION_FETCHED 1u
#define W32R_SESSION_UNREACHABLE 2u
/* G11 WM_POWERBROADCAST (docs/design/power-policy.md), desktop only:
 * POWER_BEGIN (type = PBT_* event, flags = lParam) sends it to every
 * top-level window of a live client in turn, on the owning USER thread
 * through the same POLL/REPLY (reply POLL: key = HWND, type = 0x0218,
 * count = wParam, disposition = lParam; REPLY flags 0 = BROADCAST_QUERY_DENY,
 * 1 otherwise). A query (PBT_APMQUERYSUSPEND/STANDBY) stops at the first
 * denial. An end of session is always served first. POWER_STATUS: key 0
 * running, 1 delivered, 2 denied; count = windows that granted. One
 * broadcast at a time (1115 while one runs); POWER_RESET frees it. */
#define W32R_POWER_BEGIN 8u
#define W32R_POWER_STATUS 9u
#define W32R_POWER_RESET 10u
#define W32R_POWERBROADCAST 0x0218u
#define W32R_FONT_BATCH 64u
/* f5-07B end-session and virtual restart (W32R_SHUTDOWN; index selects the
 * action; key and data_bytes are zero, access is ignored).
 * REQUEST (any client): flags = EWX_* bits (0..0x1f), type = delay in seconds
 * (InitiateSystemShutdown; zero for ExitWindowsEx without a window), path =
 * message text or ""; one pending request per service (1115 when one is
 * pending). ABORT (any client): clears a pending request that is not yet due
 * (1116 if none). The remaining actions need the authenticated desktop
 * (compat_writer_pid, else 5):
 * POLL consumes a due request: reply key = requesting PID, type = flags,
 * data = message with NUL (data_bytes != 0: consumed), count = milliseconds
 * until due when nothing was consumed; with flags = 1 (the desktop's boot
 * check only: it stats WININIT.INI) disposition = 1 when restart work is
 * pending (see STATUS). LIST: reply count = number of authenticated clients,
 * data = that many little-endian PIDs, for the processes the desktop must
 * close. STATUS: key = restart phase (W32R_RESTART_*), disposition = 1 when
 * work is pending: a journalled restart interrupted earlier, a
 * C:\WINDOWS\WININIT.INI, or RunServicesOnce/RunOnce entries. BEGIN (flags =
 * EWX bits, zero at boot): commits the hives, journals the restart in
 * C:\WINDOWS\CIUKIRST.LOG and starts the incremental WININIT.INI [rename]
 * pass (one line per service tick, then WININIT.BAK); repeating BEGIN while a
 * restart is running or resumed is accepted. NEXT: 170 (busy) while the
 * WININIT pass runs; then deletes and returns (data = UTF-8 command with NUL,
 * type = queue 0 RunServicesOnce / 1 HKLM RunOnce / 2 HKCU RunOnce, key =
 * entries handed out) the next entry in registry order, 259 when none remain.
 * END: 170 until NEXT has returned 259; commits the hives and removes the
 * journal. */
#define W32R_SHUTDOWN_STATUS 1u
#define W32R_SHUTDOWN_BEGIN 2u
#define W32R_SHUTDOWN_NEXT 3u
#define W32R_SHUTDOWN_END 4u
#define W32R_SHUTDOWN_REQUEST 5u
#define W32R_SHUTDOWN_POLL 6u
#define W32R_SHUTDOWN_ABORT 7u
#define W32R_SHUTDOWN_LIST 8u
#define W32R_RESTART_IDLE 0u
#define W32R_RESTART_WININIT 1u
#define W32R_RESTART_RUNONCE 2u
#define W32R_SESSION_MESSAGE 256u /* InitiateSystemShutdown message bytes, with NUL */
/* fx-xf5 W32R_HIVE actions (index). Errors are Win32 codes.
 * STAGE: type = file bytes (1..W32R_HIVE_MAX), access = offset of data in
 *   it (0 starts a new stage, then contiguous parts); reply count = bytes
 *   staged. One stage per client, at most W32R_HIVE_STAGES clients at once.
 * LOAD (round 3): key = HKLM or HKU, path = one new subkey name, data = the
 *   file's full path (UTF-8, NUL; recorded, never opened), type 0; the hive
 *   file, opened for reading and writing, handed in slot 0 and its log in
 *   slot 1 (optional). 183 name in use, 32 file already loaded, 1009 not a
 *   CREG hive, 5 refused (HKLM: administrators only; the file not
 *   writable), 87 no file handed, 4 no descriptor left, 120 no file
 *   transport.
 * UNLOAD: key = HKLM or HKU, path = the loaded subkey, type 0. flags 0:
 *   the service writes a changed hive through its files and unloads it
 *   (1016 when the write fails: it stays loaded). Reply disposition 0:
 *   unloaded; W32R_HIVE_REOPEN (round 3): a hive restored after a restart
 *   of the service has no files: data = the recorded path; open it and its
 *   log and send UNLOAD flags 1 with them handed as for LOAD.
 *   5 open handles or refused, 87 not a loaded hive, 2 no such key.
 * SAVE: key = any key; reply count = bytes of the staged CREG image of its
 *   branch (that hive's keys only).
 * READ: access = offset; reply data = the next stage bytes (at most
 *   W32R_DATA), count = image bytes. The last part releases the stage.
 * REPLACE: key, path = RegReplaceKey's key and subkey. flags 0: reply
 *   disposition = W32R_HIVE_SYSTEM (the machine hive, applied by the
 *   service at its next start) or W32R_HIVE_FILE (a loaded hive; data = its
 *   recorded path); 87 for a user profile hive (Microsoft KB 214775) or a
 *   volatile root. flags 1: the staged bytes are the new hive (type =
 *   their size): validated, and for the machine hive kept for the next
 *   start. flags 2 (loaded hive only): data = the path now backing the
 *   loaded hive (the backup file the caller renamed it to). */
#define W32R_HIVE_STAGE 1u
#define W32R_HIVE_LOAD 2u
#define W32R_HIVE_UNLOAD 3u
#define W32R_HIVE_SAVE 4u
#define W32R_HIVE_READ 5u
#define W32R_HIVE_REPLACE 6u
#define W32R_HIVE_SYSTEM 1u
#define W32R_HIVE_FILE 2u
#define W32R_HIVE_REOPEN 2u /* round 3: UNLOAD reply disposition, hand the files again */
#define W32R_HIVE_SLOTS 2u  /* round 3: handed files, slot 0 the hive, slot 1 its log */
#define W32R_HIVE_MAX (4u * 1024u * 1024u) /* WINREG_FILE_MAX */
#define W32R_HIVE_STAGES 4u
#define W32R_CAPTURE_JOIN 1u   /* fx-ndis round 13 */
#define W32R_CAPTURE_PHASE 2u
/* fx-ndis round 33: the component whose notify object runs from now on
 * (data: its 16-byte NetCfg instance GUID; no data: the run's own). */
#define W32R_CAPTURE_OWNER 3u
#define W32R_CAPTURE_TOKEN 16u
/* OPEN/CREATE reply type: the key lies in a RegLoadKey hive. ntdll must not
 * keep such a handle open after the program closes it (its read-only handle
 * cache), or the hive could never be unloaded. */
#define W32R_KEY_LOADED 1u
/* Win32 orientation: top is the distance from the baseline up to the first
 * coverage row (GLYPHMETRICS.gmptGlyphOrigin.y, FreeType bitmap_top). */
struct w32r_glyph { uint32_t glyph; uint16_t width, height; int16_t left, top; int32_t advance; };
struct w32r_font_stats {
    uint32_t version, faces, open_faces, face_bytes, face_peak, budget;
    uint32_t requests, glyphs, cmap_pages, opens, evictions, refusals;
};
/* No pointers on the wire. Request tail = path NUL, name NUL, data bytes.
 * Strings are UTF-8; value bytes are canonical UTF-16LE for string types.
 * action-specific words: index, type, access, flags. Reply tail = name NUL,
 * data; counts are bytes, excluding name NUL. Authenticated PID is supplied
 * by the accepted channel, never by this record. A deleted key handle gives
 * ERROR_KEY_DELETED (1018) until closed. Handles are private to one PID. */
struct w32r_request {
    uint32_t version, op, key, index, type, access, flags;
    uint32_t path_bytes, name_bytes, data_bytes;
};
struct w32r_reply {
    uint32_t version, error, key, disposition, type;
    uint32_t count, max_name, max_data, name_bytes, data_bytes;
};
/* WINDOW_SET data is this fixed record followed by title UTF-8 NUL.
 * Only the owning PID can set/free; ENUM index visits top-level windows
 * (flags bit 0 includes children); WINDOW_CLASS returns UTF-8 class name.
 * HWND generations and atom identities are checkpointed before publication.
 * Atom index selects 0=global or 1=process-local; key carries an atom ID.
 * Names compare case-insensitively; atoms 1..0xbfff are integer atoms. */
struct w32r_window {
    uint32_t hwnd;
    uint32_t pid;
    uint32_t tid;
    uint32_t parent;
    uint32_t class_atom;
    uint32_t flags;
    /* fx-wormsauto: the owner window (GW_OWNER), 0 for none. Published with
     * the other fields so another process's GetWindow(GW_OWNER) answers as
     * Windows does; the directory checkpoint keeps only the first 24 bytes
     * (owners of a previous session are stale). */
    uint32_t owner;
    /* fx-xprocwin: what another process's USER reads (Wine 10.0
     * win32u/window.c get_window_long_size, get_window_rect and
     * get_client_rect ask the server for a window of another process).
     * exstyle, id and instance are GWL_EXSTYLE, GWL_ID and GWL_HINSTANCE;
     * state bit 0 (W32R_WINDOW_UNICODE) is IsWindowUnicode. The window and
     * client rectangles are in the parent's client coordinates (screen
     * coordinates for a top-level window); z orders siblings (higher is
     * nearer the top). The checkpoint keeps only the first 24 bytes. */
    uint32_t exstyle;
    uint32_t id;
    uint32_t instance;
    uint32_t state;
    int32_t window_left;
    int32_t window_top;
    int32_t window_right;
    int32_t window_bottom;
    int32_t client_left;
    int32_t client_top;
    int32_t client_right;
    int32_t client_bottom;
    uint32_t z;
};
#define W32R_WINDOW_UNICODE 1u
/* fx-xprocwin round 2: state bits 16..31 are the window's extra bytes
 * (its class's cbWndExtra, at most 4096): another process's GetWindowLong
 * and SetWindowLong of an extra-byte offset are checked against it before
 * the window's thread is asked for the value (Wine 10.0 win32u/window.c
 * get_window_long_size reads the server's copy; CiukiOS keeps the bytes in
 * the owning USER). */
#define W32R_WINDOW_EXTRA_SHIFT 16u
/* fx-xprocwin: one entry of W32R_WINDOW_PLACE, the geometry fields of the
 * window's record (same meaning as in struct w32r_window). */
struct w32r_window_place {
    uint32_t hwnd;
    int32_t window_left;
    int32_t window_top;
    int32_t window_right;
    int32_t window_bottom;
    int32_t client_left;
    int32_t client_top;
    int32_t client_right;
    int32_t client_bottom;
    uint32_t z;
};
#define W32R_PLACE_MAX (W32R_DATA / 40u)
/* fx-xprocwin round 7: the most reply data the window directory gives to
 * OP (apps/w32srv/directory.c wr_directory_call): a window record and its
 * title (titles are under W32R_NAME bytes, wr_name), a class atom's name,
 * or no data. USER asks for that much instead of W32R_MAX (a lookup of
 * another process's window was a 70 KiB reply buffer, fx-wormsplay), and
 * w32srv checks the same bound before it answers. Any other directory
 * operation keeps W32R_DATA + W32R_NAME. */
#define W32R_WINDOW_REPLY_MAX ((uint32_t)sizeof(struct w32r_window) + W32R_NAME)
static inline uint32_t w32r_directory_reply_max(uint32_t op)
{
    switch (op) {
    case W32R_WINDOW_GET: case W32R_WINDOW_ENUM: return W32R_WINDOW_REPLY_MAX;
    case W32R_WINDOW_CLASS: return W32R_NAME;
    case W32R_WINDOW_ALLOC: case W32R_WINDOW_SET: case W32R_WINDOW_FREE: return 0;
    default: return W32R_DATA + W32R_NAME;
    }
}
/* One native message, exactly 256 bytes. Stop-and-wait fragments avoid
 * exhausting the 64-message kernel queue. Each client has one in-flight
 * transaction. BEGIN resets a prior partial transaction; READ pulls replies.
 * No mutation is retried automatically after an ambiguous disconnect. */
#define W32R_BEGIN 1u
#define W32R_WRITE 2u
#define W32R_READ 3u
/* Optional diagnostic prelude: offset is the caller TID, never authority.
 * fx-w32first: a client announces it once per connection and calling thread
 * (the server keeps it across transactions), not before every request. */
#define W32R_CALLER 4u
/* fx-w32first: packet version of a client that takes the reply inline. The
 * server answers every packet with the version it was sent. When the BEGIN
 * or WRITE fragment that completes a version-2 request is answered, that
 * answer also carries the first min(total, 232) reply bytes in `bytes`;
 * READ continues at that offset, and a reply that fit is already released.
 * A small RPC is then one send and one receive, as a Wine server call is one
 * write and one read (Wine 10.0 dlls/ntdll/unix/server.c send_request and
 * wait_reply). Version-1 clients (native tools) keep the READ exchange. */
#define W32R_PACKET_INLINE 2u
struct w32r_packet {
    uint32_t version, id, kind, total, offset, error;
    uint8_t bytes[232];
};
_Static_assert(sizeof(struct w32r_request) == 40, "registry request");
_Static_assert(sizeof(struct w32r_reply) == 40, "registry reply");
_Static_assert(sizeof(struct w32r_packet) == 256, "registry packet");
_Static_assert(sizeof(struct w32r_glyph) == 16, "font glyph record");
_Static_assert(sizeof(struct w32r_window) == 80, "window directory record");
_Static_assert(sizeof(struct w32r_window_place) == 40, "window placement record");
_Static_assert(sizeof(struct w32r_font_stats) == 48, "font statistics");
/* Frozen f5-04 service record, repeated without kernel-private declarations.
 * CIUKI_SYS_W32=96, operation=0x200. REGISTER=1 CONNECT=2 ACCEPT=3.
 * The production kernel layout is checked against this prefix by host tests. */
struct w32r_service {
    uint32_t version, size, operation, reserved;
    uint32_t action, service, pid, endpoint, result, error;
};
_Static_assert(sizeof(struct w32r_service) == 40, "service record");
/* Process-wide serialized transport shared by USER, kernel32 and advapi32.
 * ntdll holds FastPebLock across every fragment, including response reads. */
uint32_t w32_server_exchange(const void *,uint32_t,void *,uint32_t,uint32_t *);
/* fx-exitproc: ExitProcess's loader-lock step and in-flight abandonment. */
int w32_server_exit_lock(void);
void w32_server_exit_abandon(void);
#endif
