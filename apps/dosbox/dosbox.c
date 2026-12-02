/* /Programs/dosbox: one CiukiDOS virtual machine in one desktop window (f3-02).
 * A native desktop client of the Ciuki VMM, not the third-party DOSBox
 * emulator. The kernel owns the VM and renders its frame into our surface;
 * this process forwards window focus and input, reports damage and closes
 * the VM with the window. Its death terminates the VM through the
 * supervisor. Protocol: apps/desktop/protocol.h (v2 close requests).
 * Usage: dosbox [--channel-fd=N] [--name=TITLE] [--network=off|ipx] [--dos-mode] [COMMAND...]: the optional
 * command (its words joined by spaces) is typed at the DOS prompt once the
 * VM is running and the window has the focus (autorun.h; Programs > Games).
 * --dos-mode and a program whose MS-DOS mode is set request the desktop
 * to close the session and reboot into physical CiukiDOS (DESK_DOS_MODE).
 * SPDX-License-Identifier: MIT */
#include "autorun.h"
#include "l10n.h"
#include "startup.h"
#include "params.h"
#include "pipe.h"
#include <strings.h>
#include <ciuki/dosvm.h>
#include <ciuki/channel.h>
#include <ciuki/surface.h>
#include "../desktop/protocol.h"
#include "../desktop/personal_dir.h"
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "loading.h"
#include "settings.h"
#include "network_settings.h"
#include "clipboard.h"
#include "pif.h"
#include "l10n.h"
#include "textfont.h"
#include "../libdeskui/job.h"

static struct dosbox_window window;
static unsigned desktop_blink_ms=530;
static int dos_channel=-1;   /* fx-pif: the desktop channel, for DOS_POLICY */
/* fx-bc-dospipe: pipe mode (--pipe, desktop DOS_PIPE): the status that ends
 * it (INT 21h/4Dh word or -errno) and its report to the desktop. */
static int pipe_mode;
static int areatest_mode;
static int32_t pipe_status=-EINTR;   /* closed before the command ended */
/* fx-dosfromwin: waited mode (--waited, desktop DOS_RUN): a Win32 or Win16
 * caller waits on the DOS agent for this program. The DOS Box reports the
 * program's INT 21h/4Dh word (DOS_PIPE_EXIT, as pipe mode) when it closes
 * and honours "Close on exit" at once, as Windows 98 does (Resource Kit ch.
 * 25); a program that ended with "Close on exit" off keeps the window
 * titled "Finished - <name>" until the user closes it, and the caller waits
 * until then. Without --pipe the program has its window and keyboard. */
static int waited_mode;
/* fx-pif: Run as this launch applies it (the profile's Run takes effect at
 * the next launch). Minimised waits for the typed program: the VM takes
 * typed keys only with the window's focus, so the window minimises once the
 * program's command is in (Windows 98 runs a minimised program at once). */
static uint32_t launch_run, policy_run;
static unsigned autorun_count;

static void command(struct ciuki_dosvm_command *c, uint32_t id, uint32_t generation)
{
    memset(c, 0, sizeof(*c));
    c->version = CIUKI_DOSVM_VERSION; c->size = sizeof(*c);
    c->id = id; c->generation = generation;
}
static int send_packet(int fd, struct ciuki_message *m)
{
    m->data[0] = DESK_SHELL_VERSION;
    m->data[2] = DESK_PLACEMENT_MINOR;
    if (m->data[1]==DESK_DAMAGE && m->length==20) m->length=24;
    if (m->data[1]==DESK_CREATE_WINDOW) {
        unsigned n=m->length;
        m->length+=28; /* fixed backing, v2.1 resize policy all zero */
        if (window.profile.restore_settings && window.profile.placement_valid && !window.properties) {
            m->length+=24;
            desk_put32(m->data+n+28,CIUKI_DESKTOP_PLACEMENT_VERSION);
            const struct ciuki_desktop_placement *p=&window.profile.placement;
            desk_put32(m->data+n+32,(uint32_t)p->x);desk_put32(m->data+n+36,(uint32_t)p->y);
            desk_put32(m->data+n+40,(uint32_t)p->normal_x);desk_put32(m->data+n+44,(uint32_t)p->normal_y);
            /* As with Program Run minimized, type the program first. The
             * existing policy transition then minimizes it without losing
             * a maximized normal-position record or requiring user focus. */
            desk_put32(m->data+n+48,autorun_count ? p->show&~CIUKI_DESKTOP_MINIMIZED : p->show);
        }
    }
    int e;
    do { e = ciuki_channel_send(fd, m, 0); } while (e < 0 && errno == EINTR);
    return e;
}
/* fx-pif: the PIF settings the desktop applies to this window (protocol.h
 * DESK_DOS_POLICY): screen saver, exclusive mouse, the Windows shortcut keys
 * it keeps, the shortcut key and Run. */
static int send_policy(int fd, const struct dosbox_profile *p)
{
    struct ciuki_message m;
    desk_message(&m, DESK_DOS_POLICY, 20);
    desk_put32(m.data + 4, (p->screen_saver ? DESK_DOS_SAVER : 0u) | (p->mouse_exclusive ? DESK_DOS_EXCLUSIVE : 0u));
    desk_put32(m.data + 8, p->windows_keys); desk_put32(m.data + 12, p->hotkey); desk_put32(m.data + 16, policy_run);
    return send_packet(fd, &m);
}
static void pipe_report(int channel)
{
    if (!pipe_mode && !waited_mode) return;
    struct ciuki_message m; desk_message(&m,DESK_DOS_PIPE_EXIT,8); desk_put32(m.data+4,(uint32_t)pipe_status);
    (void)send_packet(channel,&m);
    if (pipe_mode && pipe_status<0) {   /* the requester's standard error: why the program did not run */
        char text[160];
        int n=snprintf(text,sizeof(text),_("CiukiDOS: %s\n"),pipe_status==-ENOENT ? _("Bad command or file name") : ciuki_strerror(-pipe_status));
        if (n>0) (void)!write(DESK_DOS_PIPE_FD,text,(size_t)n<sizeof(text) ? (size_t)n : sizeof(text)-1);
    }
    fprintf(stderr,"dosbox: pipe ended status=%d\n",(int)pipe_status);
}
/* G3 end of session: SESSION_ANSWER (serial 0 AGREE registers the window). */
static int session_answer(int channel, uint32_t serial, uint32_t answer)
{
    struct ciuki_message m;
    desk_message(&m, DESK_SESSION_ANSWER, 12);
    desk_put32(m.data + 4, serial); desk_put32(m.data + 8, answer);
    return send_packet(channel, &m);
}
/* A VM whose program runs (not at an idle DOS prompt, not stopped) cannot
 * be shut down automatically (Windows 98 warns; the user decides). */
static int dos_program_active(uint32_t id, uint32_t generation)
{
    if (!id) return 0;
    struct ciuki_dosvm_command c;
    command(&c, id, generation);
    if (ciuki_dosvm(CIUKI_DOSVM_STATUS, &c)) return 0;   /* gone: nothing to lose */
    return c.state != CIUKI_DOSVM_STOPPED && !(c.changed & CIUKI_DOSVM_SHELL_READY);
}
static uint64_t now_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
/* Each line waits for the actual empty shell input loop, rather than fixed
 * 400/800 ms sleeps. Keep the existing bounded key-event pace. */
#define AUTORUN_EVENTS_PER_TICK 1u
static struct dosbox_key autorun[DOSBOX_PROFILE_KEYS+DOSBOX_DOSMODE_KEYS];
static unsigned autorun_next;
static struct dosbox_startup startup;
static unsigned startup_command_at;
static char startup_guest_directory[68];
static uint64_t autorun_at;   /* 0: not yet armed (VM still booting) */
static int autorun_launch_armed, autorun_launch_sent;
/* fx-dosmode: this DOS Box is the MS-DOS mode session; its prompt form
 * (Restart in MS-DOS mode) launches no program, so nothing is armed. */
static int dos_mode_session, autorun_no_launch;
static int autorun_wait_prompt=1;
/* fx-instexit: the guest did not enter the requested working directory, so
 * the command was not typed (autorun_step). The main loop ends the start
 * panel: a waiting caller gets the reason, an interactive window shows it.
 * acc-installers a018db65 and 25f4a0a4 (image 97a4e40b): the directory was
 * read while FreeCOM was still inside CD (SHELL_READY during a keyboard-peek
 * sleep, the misreading fx-pmwvesa removed); the launch was cancelled without
 * a record, the window stayed on "Loading..." and the Win32 caller waited
 * for its whole timeout. The directory is therefore read again at the next
 * prompts for DOSBOX_DIRECTORY_SETTLE_MS before the launch is given up. */
#define DOSBOX_DIRECTORY_SETTLE_MS 1000u
static int autorun_cancelled;
static uint64_t startup_mismatch_at;
/* fx-openwith round 2: a command line ending in "?" asks for parameters before
 * the program starts (params.h, KB Q137825). ask_base is the line without the
 * "?"; ask_kind 1 is a desktop launch (startup.arguments), 2 a command typed at
 * the prompt (the profile's Cmd line, which is never rewritten: the program's
 * properties keep their "?"). */
static int ask_kind, ask_pif, ask_aborted;   /* ask_pif: --ask-parameters; ask_aborted: the user left the prompt (round 3) */
static char ask_base[DOSBOX_COMMAND_MAX+1], ask_final[DOSBOX_COMMAND_MAX+1], ask_command[DOSBOX_COMMAND_MAX+1];
/* The keys that type the launch: the explicit startup, or the profile's lines. */
static int autorun_build(int typed_mode)
{
    if (startup.executable) {
        unsigned prefix=0;
        int n=dosbox_startup_profile_keys(&startup,&window.profile,autorun,DOSBOX_PROFILE_KEYS,&prefix);
        if(n<=0)return -1;
        autorun_count=(unsigned)n;
        unsigned lines=0;startup_command_at=prefix;
        for(unsigned k=prefix;k<autorun_count;k++)if(autorun[k].line_end && ++lines==2){startup_command_at=k+1;break;}
        return 0;
    }
    if (!typed_mode) return 0;
    int n=dosbox_profile_keys(&window.profile,autorun,DOSBOX_PROFILE_KEYS);
    if (n<=0) return -1;
    autorun_count=(unsigned)n; return 0;
}
/* OK in the prompt: the typed text follows the command's own words. */
static int ask_apply(void)
{
    if (dosbox_params_compose(ask_base,window.ask_text,ask_final,sizeof(ask_final))) return -1;
    if (ask_kind==1) { startup.arguments=ask_final; return autorun_build(0); }
    snprintf(ask_command,sizeof(ask_command),"%s",window.profile.command);
    snprintf(window.profile.command,sizeof(window.profile.command),"%s",ask_final);
    int e=autorun_build(1);
    snprintf(window.profile.command,sizeof(window.profile.command),"%s",ask_command);
    return e;
}
/* Types the next events; 0, or -1 on a fatal VM/input error. */
static int autorun_step(uint32_t id, uint32_t generation, int focused, int prompt_ready)
{
    uint64_t now = now_ms();
    /* fx-bc-dos2: the program waits for the CiukiDOS mode suggestion. */
    if (autorun_next >= autorun_count || !focused || now < autorun_at || window.offer || window.ask) return 0;
    if (autorun_wait_prompt) {
        if (!prompt_ready) return 0;
        autorun_wait_prompt=0;
    }
    if(startup.directory && autorun_next==startup_command_at) {
        struct ciuki_dosvm_command c;command(&c,id,generation);
        c.text.buffer=(uint32_t)(uintptr_t)startup_guest_directory;c.text.capacity=sizeof(startup_guest_directory);
        int error=ciuki_dosvm(CIUKI_DOSVM_SESSION,&c) ? (errno ? errno : EIO) : 0;
        if(error || strcasecmp(startup_guest_directory,startup.directory)) {
            if(!startup_mismatch_at)startup_mismatch_at=now ? now : 1;
            if(now-startup_mismatch_at<DOSBOX_DIRECTORY_SETTLE_MS){autorun_wait_prompt=1;return 0;}
            fprintf(stderr,"dosbox: working directory not entered vm=%u generation=%u want=%s got=%s error=%d\n",
                    (unsigned)id,(unsigned)generation,startup.directory,error ? "-" : startup_guest_directory,error);
            db_notice(&window,_("The DOS working directory could not be entered. Launch cancelled."));
            autorun_next=autorun_count;autorun_cancelled=1;return 0;
        }
    }
    for (unsigned sent = 0; sent < AUTORUN_EVENTS_PER_TICK && autorun_next < autorun_count; sent++) {
        const struct dosbox_key *k = &autorun[autorun_next];
        struct ciuki_dosvm_command c;
        if (k->code == CIUKI_KEY_ENTER && k->down && autorun_next + 2 == autorun_count && !autorun_launch_armed && !autorun_no_launch) {
            command(&c, id, generation);
            if (ciuki_dosvm(CIUKI_DOSVM_LAUNCH, &c)) return -1;
            autorun_launch_armed = 1;
        }
        command(&c, id, generation);
        c.event.type = CIUKI_INPUT_KEY; c.event.code = k->code; c.event.value = k->down;
        if (ciuki_dosvm(CIUKI_DOSVM_INPUT, &c)) {
            if (errno == EAGAIN) return 0;                       /* guest key queue full: next tick */
            if (errno == EACCES) {                               /* focus lost: held keys were released */
                autorun_next = dosbox_resume(autorun, autorun_count, autorun_next);
                return 0;
            }
            if (errno == ESRCH) return -1;
            return -1;
        }
        if (k->code == CIUKI_KEY_ENTER && k->down && autorun_next + 2 == autorun_count && !autorun_no_launch)
            autorun_launch_sent = 1;
        autorun_next++;
        if (k->line_end) { autorun_at = now + 1; autorun_wait_prompt=1; return 0; }
    }
    return 0;
}
/* fx-4b: desktop messages before the VM exists (the kernel is checking the
 * DOS system files). 1: closed by the user or the desktop; -1: protocol
 * error; 0: continue. Focus is kept and forwarded once the VM exists. */
static int pre_create_service(int channel, uint32_t *server, int *configured, int *focused)
{
    for (unsigned budget = 0; budget < 32; budget++) {
        struct ciuki_message m;
        int n = dos_clip_recv(&m);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
        if (n <= 0) return 1;                                     /* desktop gone */
        struct desk_packet packet;
        int valid = m.sender_pid && (!*server || *server == m.sender_pid) &&
                    m.data[0] == DESK_SHELL_VERSION && desk_parse(&m, 0, NULL, &packet);
        for (unsigned i = 0; i < m.fd_count && i < CIUKI_MESSAGE_FD_MAX; i++) close(m.fds[i]);
        if (!valid) return -1;
        *server = m.sender_pid;
        if (packet.opcode == DESK_CLOSED || packet.opcode == DESK_CLOSE_REQUEST) return 1;
        if (packet.opcode == DESK_END_SESSION && packet.focused) return 1;
        if (packet.opcode == DESK_QUERY_END_SESSION) {          /* no VM yet: nothing to lose */
            if (session_answer(channel, packet.serial, DESK_SESSION_AGREE)) return -1;
            continue;
        }
        if (packet.opcode == DESK_CONFIGURE) {
            if (packet.placement_version) db_placement(&window,&packet.placement);
            if (packet.width != CIUKI_DOSVM_WIDTH || packet.height != CIUKI_DOSVM_HEIGHT) return -1;
            *configured = 1;
        } else if(packet.opcode==DESK_INPUT_STATE) {desktop_blink_ms=window.caret_blink_ms=packet.input_settings[3];db_caret_restart(&window);}
        else if (packet.opcode == DESK_FOCUS) *focused = packet.focused ? 1 : 0;
        else if (packet.opcode == DESK_PING) {
            desk_message(&m, DESK_PONG, 8); desk_put32(m.data + 4, packet.serial);
            if (send_packet(channel, &m)) return -1;
        }
    }
    return 0;
}
/* fx-23: CREATE runs on a worker thread. On the T23 (image f441c5bd) one
 * CREATE stayed inside the kernel for about 53 s; the window thread was
 * inside it, answered no PING and the desktop marked it "Not responding".
 * The window thread now keeps serving the desktop (PING, close, focus),
 * shows progress and sleeps in poll() between turns; it never spins. The
 * worker only makes the system call (no window, surface or channel use). */
struct dosbox_create { struct ciuki_dosvm_command command; int result, error; };
static struct dosbox_create create_request;
static struct du_job create_job;
static void dosbox_create_work(void *arg)
{
    struct dosbox_create *r = arg;
    r->result = ciuki_dosvm(CIUKI_DOSVM_CREATE, &r->command);
    r->error = r->result ? errno : 0;
}
#define DOSBOX_CREATE_FIRST_MS 20
#define DOSBOX_CREATE_POLL_MS 100
/* fx-doswin3 round 3: the composed acknowledgement. A frame whose DAMAGE
 * finds no marker outstanding is followed by the scene-less DESK_GFX_FRAME
 * (the marker); the desktop's DESK_GFX_PRESENTED says that frame is on
 * screen (or was not needed). The DOS Box converts one more frame meanwhile
 * (the two stages overlap), then waits for the answer: it is at most one
 * frame ahead of the desktop and converts no frame the desktop would
 * coalesce away. It waits only once the desktop has answered one
 * (ack_live), and never longer than this: the desktop is not a dependency
 * of the VM. */
#define DOSBOX_ACK_MS 100
static int name_valid(const char *name)
{
    size_t n = strlen(name);
    if (!n || n > CIUKI_DOSVM_NAME_MAX) return 0;
    for (size_t i = 0; i < n; i++) if (name[i] < 32 || name[i] > 126) return 0;
    return 1;
}
/* Screen Usage belongs to the session (Windows 98 Resource Kit ch. 25).
 * FULL/EXCLUSIVE enter before typing the program; GRAPHICS enters on its
 * first graphics mode. The kernel retains ownership through mode changes.
 * Background and contained fault returns retain their existing backoff. */
#define DOSBOX_AUTO_RETRY_MS 1000u   /* after a busy display or a focus race */
#define DOSBOX_AUTO_BUSY_MS 3000u
#define DOSBOX_AUTO_ENTRIES 16u      /* automatic entries per session */
/* After a return the DOS Box did not ask for, Alt+Tab or another window takes
 * the focus a moment later (the kernel's synthetic Alt+Tab reaches the
 * desktop after the return); entering again before that would undo it. */
#define DOSBOX_AUTO_RETURN_MS 1000u
static struct { int refused, stopped, watchdog; unsigned entries; uint64_t next_at, busy_until; } fs_auto;
static int fs_graphics;              /* the last STATUS: a graphics mode */
/* 1 entered; 0 the kernel kept the window (DISPLAY_FULLSCREEN_WINDOWED is
 * success with the session still windowed); -1 busy or not focused (try
 * again); -2 refused with an error. errno is kept for the caller. */
static int fullscreen_enter(uint32_t id, uint32_t generation)
{
    struct ciuki_dosvm_command c;
    command(&c,id,generation); c.focused=1;
    if (ciuki_dosvm(CIUKI_DOSVM_FULLSCREEN,&c))
        return errno==EBUSY || errno==EACCES || errno==EAGAIN || errno==EINTR ? -1 : -2;
    command(&c,id,generation);
    if (ciuki_dosvm(CIUKI_DOSVM_STATUS,&c)) return -2;
    return (c.changed&CIUKI_DOSVM_FULL_SCREEN) ? 1 : 0;
}
/* The user's own switch is remembered per program (Windows 98 reopens a
 * program in the mode it last used). Only the usage field is stored. */
static void remember_usage(uint32_t id, uint32_t generation, int fullscreen, const char *source)
{
    if (dos_mode_session) return;   /* fx-dosmode: MS-DOS mode is always exclusive full screen */
    uint32_t before=window.profile.screen, next=dosbox_usage_after(before,fullscreen,fs_graphics);
    if (next==before) return;
    window.profile.screen=next; window.draft.screen=next;
    int saved=!db_remember_view(&window);
    fprintf(stderr,"dosbox: screen usage vm=%u generation=%u usage=%s source=%s saved=%d\n",
            id,generation,dosbox_usage_name(next),source,saved);
    if ((before==DOSBOX_SCREEN_EXCLUSIVE)!=(next==DOSBOX_SCREEN_EXCLUSIVE)) {
        struct ciuki_dosvm_command c;
        command(&c,id,generation); c.focused=next==DOSBOX_SCREEN_EXCLUSIVE || !window.profile.background;
        (void)ciuki_dosvm(CIUKI_DOSVM_BACKGROUND,&c);
    }
}
/* The toolbar's Full screen and the window menu's: the user asked, so a
 * refusal is shown (Alt+Enter's own refusal stays silent in the kernel). */
static int user_fullscreen(uint32_t id, uint32_t generation, const char *source)
{
    int r=fullscreen_enter(id,generation);
    if (r>0) { remember_usage(id,generation,1,source); return 1; }
    db_notice(&window,_("Full screen is unavailable on this display."));
    return 0;
}
static int window_action(int action, uint32_t id, uint32_t generation, int fullscreen)
{
    struct ciuki_dosvm_command c;
    if (action==DB_MARK) {
        (void)dos_clip_action(0);
        dos_clip_focus(0);
        autorun_next=dosbox_resume(autorun,autorun_count,autorun_next);
        if (window.marking) db_end_mark(&window,id,generation);
        else (void)db_mark(&window,id,generation);
    } else if (action==DB_COPY) {
        if (dos_clip_marking()) (void)dos_clip_action(2);
        else (void)db_copy(&window,id,generation);
    }
    else if (action==DB_CANCEL_MARK) db_end_mark(&window,id,generation);
    else if (action==DB_PASTE) {
        if (autorun_next<autorun_count || dos_clip_pasting()) { db_notice(&window,_("Wait for the current input to finish.")); return 0; }
        if (window.marking) db_end_mark(&window,id,generation);
        int error=dos_clip_action(3);
        if(error)db_notice(&window,error==-EILSEQ ? _("Some text cannot be represented in the guest OEM code page.") :
            error==-EOPNOTSUPP ? _("The guest OEM code page is unsupported.") : _("Cannot paste clipboard text."));
        else db_notice(&window,_("Pasting text..."));
    } else if (action==DB_FULLSCREEN) {
        (void)dos_clip_action(0);
        if (window.marking) db_end_mark(&window,id,generation);
        if (!fullscreen) (void)user_fullscreen(id,generation,"toolbar");
        else {
            command(&c,id,generation);
            if (ciuki_dosvm(CIUKI_DOSVM_FULLSCREEN,&c)) db_notice(&window,_("Full screen is unavailable on this display."));
        }
    } else if (action==DB_VIEW) {
        if (db_remember_view(&window)) db_notice(&window,_("Cannot save window settings."));
    } else if (action==DB_APPLY) {
        if (db_save_profile(&window)) db_notice(&window,_("Cannot save properties."));
        /* fx-pif: QuickEdit and Exclusive mode are also the window menu's
         * (G5); shortcut key, Run, screen saver, mouse and keys go to the desktop. */
        dos_clip_modes((int)window.profile.quickedit,(int)window.profile.mouse_exclusive);
        if (dos_channel>=0 && send_policy(dos_channel,&window.profile)) return -1;
        if (!id) return 0;
        command(&c,id,generation); c.focused=window.profile.screen==DOSBOX_SCREEN_EXCLUSIVE || !window.profile.background;
        if (ciuki_dosvm(CIUKI_DOSVM_BACKGROUND,&c) || db_policy(&window,id,generation)) return -1;
    } else if (action==DB_OFFER_SETUP) {
        /* fx-bc-dos2: the program is not started in this window; the next
         * start uses the CiukiDOS mode settings once OK and Apply store them. */
        autorun_next=autorun_count;
    } else if (action==DB_ASK_DONE) {
        /* The program starts with the parameters typed (nothing was typed yet: autorun_step waited). */
        if (ask_apply()) { db_notice(&window,_("The parameters are too long.")); autorun_next=autorun_count; ask_aborted=1; }
        else autorun_next=0;
    } else if (action==DB_ASK_ABORT) {
        /* The close box or Escape: the program is not started (Windows' prompt for optional parameters). */
        autorun_next=autorun_count; ask_aborted=1;
        db_notice(&window,_("Launch cancelled."));
    } else if (action==DB_OFFER_RUN) {
        if (!window.profile.suggest && db_save_profile(&window)) db_notice(&window,_("Cannot save properties."));
    } else if (action==DB_EXPORT_PIF) {
        /* fx-pif: the PIF beside the program, from the sheet's current values. */
        char pif[32], text[128];
        if (!dosbox_profile_valid(&window.draft)) db_notice(&window,_("Check the settings before writing the .PIF file."));
        else if (dosbox_pif_save(&window.draft,NULL,pif,sizeof(pif))) {
            int error=errno;
            if (error==EINVAL) snprintf(text,sizeof(text),_("A .PIF file needs the program's full path (X:\\FOLDER\\PROGRAM.EXE)."));
            else snprintf(text,sizeof(text),_("Cannot write the .PIF file beside the program: %s."),ciuki_strerror(error));
            db_notice(&window,text);
        } else { snprintf(text,sizeof(text),_("Wrote %s beside the program."),pif); db_notice(&window,text); }
    }
    return 0;
}
/* fx-dosmode: a program set to MS-DOS mode does not run in a window
 * (Windows 98: "MS-DOS mode ... No other processes are allowed to run
 * simultaneously"). The desktop warns when the program asks it to, asks
 * every program to close (G3; a veto cancels) and starts the MS-DOS mode
 * session itself; this DOS Box ends without a VM. */
/* guest (fx-gap61 DOS-9): command and profile folder are this window's own
 * paths (C: the CiukiDOS drive); the desktop maps them for CiukiDOS mode. */
static int dos_mode_request_hello(int channel, const char *command, uint32_t warn,const char *directory,int guest,int hello)
{
    struct ciuki_message m;
    size_t n=strlen(command),k=strlen(window.profile.key),d=directory ? strlen(directory) : 0;
    /* Keep all independent fields or reject before G3; never truncate a
     * working directory or overwrite a bounded IPC payload. */
    size_t length=20+n+k+(d ? 4+d : 0);
    if(n>DOSBOX_COMMAND_MAX || d>96 || length>sizeof(m.data)) {
        fprintf(stderr,"dosbox: CiukiDOS mode startup is too long\n");close(channel);return 2;
    }
    int e=0;
    if (hello) { desk_message(&m, DESK_HELLO, 4); e=send_packet(channel, &m); }
    if (!e) {
        desk_message(&m, DESK_DOS_MODE, (unsigned)length);
        desk_put32(m.data+16+n,k);memcpy(m.data+20+n,window.profile.key,k);
        if(d){desk_put32(m.data+20+n+k,(uint32_t)d);memcpy(m.data+24+n+k,directory,d);}
        desk_put32(m.data+4, 1); desk_put32(m.data+8, (warn ? DESK_DOS_MODE_WARN : 0)|(guest && n ? DESK_DOS_MODE_GUEST : 0));
        desk_put32(m.data+12, (uint32_t)n); memcpy(m.data+16, command, n);
        e=send_packet(channel, &m);
    }
    fprintf(stderr,"dosbox: ms-dos mode requested warn=%u guest=%d result=%d\n",warn ? 1u : 0u,guest && n ? 1 : 0,e ? -errno : 0);
    close(channel);
    return e ? 1 : 0;
}
static int dos_mode_request(int channel, const char *command, uint32_t warn,const char *directory,int guest)
{ return dos_mode_request_hello(channel,command,warn,directory,guest,1); }
/* fx-pif Font page "TrueType": a text screen redrawn with Liberation Mono
 * (textfont.h). Anything else, a graphics mode, a selection being marked or
 * a face that cannot be opened shows the VM's own raster. */
static struct { struct ciuki_font_face *face; int tried, warned; unsigned page; struct db_glyphs *glyphs; uint8_t *cells; uint32_t *frame; } tt;
static const uint32_t *text_source(uint32_t id, uint32_t generation, const uint32_t *guest)
{
    if (window.profile.font!=DOSBOX_FONT_TRUETYPE || fs_graphics || dos_clip_marking() || !id) return guest;
    if (!tt.tried) {
        tt.tried=1;
        tt.glyphs=malloc(sizeof(*tt.glyphs)); tt.cells=malloc(CIUKI_DOSVM_TEXT_MAX); tt.frame=malloc(640u*480u*4u);
        if (!tt.glyphs || !tt.cells || !tt.frame || ciuki_font_open(DB_TEXTFONT_PATH,&tt.face)) tt.face=NULL;
        if (tt.glyphs) tt.glyphs->ready=0;
    }
    if (!tt.face) {
        if (!tt.warned) { tt.warned=1; db_notice(&window,_("The TrueType font is unavailable; showing the VGA raster.")); }
        return guest;
    }
    struct ciuki_dosvm_command c; command(&c,id,generation);
    c.text.buffer=(uint32_t)(uintptr_t)tt.cells; c.text.capacity=CIUKI_DOSVM_TEXT_MAX;
    if (ciuki_dosvm(CIUKI_DOSVM_TEXT,&c) || !c.text.columns || !c.text.rows || c.text.columns>160 ||
        640u%c.text.columns || c.text.columns*c.text.rows>CIUKI_DOSVM_TEXT_MAX) return guest;
    unsigned cw=640u/c.text.columns, ch=c.text.cell_height;
    if ((!tt.glyphs->ready || tt.glyphs->cw!=cw || tt.glyphs->ch!=ch || tt.page!=c.text.code_page) &&
        db_glyphs_build(tt.glyphs,tt.face,cw,ch,db_oem_table(c.text.code_page) ? db_oem_table(c.text.code_page) : db_cp437)) { tt.glyphs->ready=0; return guest; }
    tt.page=c.text.code_page;
    return db_text_compose(tt.glyphs,guest,tt.cells,c.text.columns,c.text.rows,tt.frame) ? guest : tt.frame;
}

/* fx-pif: Files' Properties of an MS-DOS program (Windows 98 shows its
 * PIF's Program, Font, Memory, Screen and Misc pages there) without starting
 * it: the sheet alone in a window. OK or Cancel closes it; a PIF beside a
 * program without a profile is imported first, as a launch would. */
#include "properties.h"
static int dosbox_settings(int channel, const char *path,const char *command)
{
    char title[DESK_TITLE_MAX+1];
    memset(&window,0,sizeof(window)); window.standalone=1;
    int prepared=dosbox_properties_prepare(&window.profile,path,command);
    if (prepared<0) return 2;
    window.machine_scan=dosbox_machine_scan;   /* fx-bc-dos2: Configuration... options, read on demand */
    db_properties(&window);
    if (prepared>0) db_notice(&window,_("Invalid program properties. Using defaults."));
    char base[16]; snprintf(base,sizeof(base),"%s",dosbox_pif_base(window.profile.key));
    char *dot=strrchr(base,'.'); if (dot) *dot=0;
    snprintf(title,sizeof(title),_("%s Properties"),base);
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) return 1;
    int surface=ciuki_surface_create(CIUKI_DOSVM_WIDTH,CIUKI_DOSVM_HEIGHT,CIUKI_SURFACE_XRGB8888);
    if (surface<0) return 1;
    uint32_t *pixels=ciuki_surface_map(surface,PROT_READ|PROT_WRITE);
    uint32_t *blank=malloc(640u*480u*sizeof(*blank));
    if (pixels==(void *)-1 || !pixels || !blank) { free(blank); close(surface); return 1; }
    for (unsigned i=0;i<640u*480u;i++) blank[i]=DU_FACE;
    struct du_canvas canvas={pixels,CIUKI_DOSVM_WIDTH,CIUKI_DOSVM_HEIGHT,{0,0,CIUKI_DOSVM_WIDTH,CIUKI_DOSVM_HEIGHT}};
    struct ciuki_message m; size_t len=strlen(title); int result=1, configured=0;
    uint32_t server=0;
    desk_message(&m,DESK_HELLO,4);
    if (send_packet(channel,&m)) goto out;
    desk_message(&m,DESK_CREATE_WINDOW,16+(unsigned)len);
    desk_put32(m.data+4,CIUKI_DOSVM_WIDTH); desk_put32(m.data+8,CIUKI_DOSVM_HEIGHT);
    desk_put32(m.data+12,(uint32_t)len); memcpy(m.data+16,title,len);
    m.fd_count=1; m.fds[0]=surface;
    if (send_packet(channel,&m) || session_answer(channel,0,DESK_SESSION_AGREE)) goto out;
    window.caret_blink_ms=desktop_blink_ms;window.caret_focused=1;db_caret_restart(&window);
    while (window.properties) {
        db_caret_tick(&window,now_ms()*1000000);
        if (configured && window.dirty) {
            db_paint(&window,&canvas,blank);
            desk_message(&m,DESK_DAMAGE,20);
            desk_put32(m.data+12,CIUKI_DOSVM_WIDTH); desk_put32(m.data+16,CIUKI_DOSVM_HEIGHT);
            if (send_packet(channel,&m)) goto out;
        }
        struct pollfd wait={channel,POLLIN,0};
        uint64_t caret_now=now_ms()*1000000;
        int caret_wait=window.caret_next && window.caret_next!=UINT64_MAX ?
            (window.caret_next>caret_now ? (int)((window.caret_next-caret_now+999999)/1000000) : 0) : -1;
        if (poll(&wait,1,caret_wait)<0 && errno!=EINTR) goto out;
        int n=ciuki_channel_recv(channel,&m,DONTWAIT);
        if (n<0 && (errno==EAGAIN || errno==EINTR)) continue;
        if (n<=0) { result=0; goto out; }
        struct desk_packet packet;
        int valid=m.sender_pid && (!server || server==m.sender_pid) && m.data[0]==DESK_SHELL_VERSION && desk_parse(&m,0,NULL,&packet);
        for (unsigned i=0;i<m.fd_count && i<CIUKI_MESSAGE_FD_MAX;i++) close(m.fds[i]);
        if (!valid) goto out;
        server=m.sender_pid;
        if(packet.opcode==DESK_INPUT_STATE) {desktop_blink_ms=window.caret_blink_ms=packet.input_settings[3];db_caret_restart(&window);}
        if(packet.opcode==DESK_FOCUS) {window.caret_focused=packet.focused!=0;db_caret_restart(&window);}
        if((packet.opcode==DESK_KEY && packet.event.value) || (packet.opcode==DESK_BUTTON && packet.event.value))db_caret_restart(&window);
        if (packet.opcode==DESK_CLOSED || packet.opcode==DESK_CLOSE_REQUEST || (packet.opcode==DESK_END_SESSION && packet.focused)) { result=0; break; }
        if (packet.opcode==DESK_QUERY_END_SESSION) { if (session_answer(channel,packet.serial,DESK_SESSION_AGREE)) goto out; continue; }
        if (packet.opcode==DESK_PING) {
            desk_message(&m,DESK_PONG,8); desk_put32(m.data+4,packet.serial);
            if (send_packet(channel,&m)) goto out;
        } else if (packet.opcode==DESK_CONFIGURE) {
            if (packet.width!=CIUKI_DOSVM_WIDTH || packet.height!=CIUKI_DOSVM_HEIGHT) goto out;
            configured=1; window.dirty=1;
        } else if (packet.opcode==DESK_KEY || packet.opcode==DESK_MOTION || packet.opcode==DESK_BUTTON) {
            int action=DB_NONE;
            (void)db_input(&window,&packet.event,&action);
            if (action==DB_EXPORT_PIF) (void)window_action(action,0,0,0);
        }
    }
    result=0;
out:
    desk_message(&m,DESK_CLOSE,4); (void)send_packet(channel,&m);
    free(blank); close(surface); close(channel);
    return result;
}
/* fx-openwith round 3: the "?" prompt of a program set to MS-DOS mode. Windows 98
 * resolves the parameters in Windows (WINOA386's dialog) before it restarts the
 * computer in MS-DOS mode, so the prompt is shown here, alone in a window with
 * no VM, and CiukiDOS mode is requested with the answer. 1: OK (the text is in
 * window.ask_text); 0: the close box, Escape or the window's close; -1: error.
 * The channel stays open for the request that follows. */
static int dosbox_ask_alone(int channel,const char *title,unsigned room)
{
    /* The profile loaded by main stays (the request below reads its key and warning); only the view is the plain 640x480
     * one without a toolbar, as Files' Properties window has it, and is given back. */
    const unsigned toolbar=window.profile.toolbar,zoom=window.profile.zoom;
    window.standalone=1; window.profile.toolbar=0; window.profile.zoom=1;
    db_ask_open(&window,title,room);
    int surface=-1; uint32_t *blank=NULL, *pixels=NULL; int answer=-1;
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) goto out;
    surface=ciuki_surface_create(CIUKI_DOSVM_WIDTH,CIUKI_DOSVM_HEIGHT,CIUKI_SURFACE_XRGB8888);
    if (surface<0) goto out;
    pixels=ciuki_surface_map(surface,PROT_READ|PROT_WRITE);
    blank=malloc(640u*480u*sizeof(*blank));
    if (pixels==(void *)-1 || !pixels || !blank) goto out;
    for (unsigned i=0;i<640u*480u;i++) blank[i]=DU_FACE;
    struct du_canvas canvas={pixels,CIUKI_DOSVM_WIDTH,CIUKI_DOSVM_HEIGHT,{0,0,CIUKI_DOSVM_WIDTH,CIUKI_DOSVM_HEIGHT}};
    struct ciuki_message m; size_t len=strlen(title); int configured=0;
    uint32_t server=0;
    desk_message(&m,DESK_HELLO,4);
    if (send_packet(channel,&m)) goto out;
    desk_message(&m,DESK_CREATE_WINDOW,16+(unsigned)len);
    desk_put32(m.data+4,CIUKI_DOSVM_WIDTH); desk_put32(m.data+8,CIUKI_DOSVM_HEIGHT);
    desk_put32(m.data+12,(uint32_t)len); memcpy(m.data+16,title,len);
    m.fd_count=1; m.fds[0]=surface;
    if (send_packet(channel,&m) || session_answer(channel,0,DESK_SESSION_AGREE)) goto out;
    while (answer<0) {
        if (configured && window.dirty) {
            db_paint(&window,&canvas,blank);
            desk_message(&m,DESK_DAMAGE,20);
            desk_put32(m.data+12,CIUKI_DOSVM_WIDTH); desk_put32(m.data+16,CIUKI_DOSVM_HEIGHT);
            if (send_packet(channel,&m)) goto out;
        }
        struct pollfd wait={channel,POLLIN,0};
        if (poll(&wait,1,-1)<0 && errno!=EINTR) goto out;
        int n=ciuki_channel_recv(channel,&m,DONTWAIT);
        if (n<0 && (errno==EAGAIN || errno==EINTR)) continue;
        if (n<=0) { answer=0; break; }
        struct desk_packet packet;
        int valid=m.sender_pid && (!server || server==m.sender_pid) && m.data[0]==DESK_SHELL_VERSION && desk_parse(&m,0,NULL,&packet);
        for (unsigned i=0;i<m.fd_count && i<CIUKI_MESSAGE_FD_MAX;i++) close(m.fds[i]);
        if (!valid) goto out;
        server=m.sender_pid;
        if (packet.opcode==DESK_CLOSED || packet.opcode==DESK_CLOSE_REQUEST || (packet.opcode==DESK_END_SESSION && packet.focused)) { answer=0; break; }
        if (packet.opcode==DESK_QUERY_END_SESSION) { if (session_answer(channel,packet.serial,DESK_SESSION_AGREE)) goto out; continue; }
        if (packet.opcode==DESK_PING) {
            desk_message(&m,DESK_PONG,8); desk_put32(m.data+4,packet.serial);
            if (send_packet(channel,&m)) goto out;
        } else if (packet.opcode==DESK_CONFIGURE) {
            if (packet.width!=CIUKI_DOSVM_WIDTH || packet.height!=CIUKI_DOSVM_HEIGHT) goto out;
            configured=1; window.dirty=1;
        } else if (packet.opcode==DESK_KEY || packet.opcode==DESK_MOTION || packet.opcode==DESK_BUTTON) {
            int action=DB_NONE;
            (void)db_input(&window,&packet.event,&action);
            if (action==DB_ASK_DONE) answer=1; else if (action==DB_ASK_ABORT) answer=0;
        }
    }
out:
    window.standalone=0; window.profile.toolbar=toolbar; window.profile.zoom=zoom;
    free(blank); if (surface>=0) close(surface);
    return answer;
}
/* The prompt, then the CiukiDOS mode request with the answer after the
 * command's own words. `executable` is the program when the caller keeps it
 * apart from its arguments (a launcher's), NULL when `base` is a whole typed
 * command. A cancelled prompt requests nothing. */
static int dos_mode_ask(int channel,const char *executable,const char *base,const char *directory,int guest)
{
    const char *program=executable ? executable : base,*slash=strrchr(program,'\\');
    const char *name_at=slash ? slash+1 : program; char title[64];
    snprintf(title,sizeof(title),"%.*s",(int)strcspn(name_at," \t"),name_at);
    fprintf(stderr,"dosbox: parameters requested for ms-dos mode key=%s\n",window.profile.key);
    int answer=dosbox_ask_alone(channel,title,dosbox_params_room(executable,base));
    if (answer<=0) {
        struct ciuki_message m; desk_message(&m,DESK_CLOSE,4); (void)send_packet(channel,&m); close(channel);
        fprintf(stderr,"dosbox: parameters %s\n",answer<0 ? "failed" : "cancelled");
        return answer<0 ? 1 : 0;
    }
    char answered[DOSBOX_COMMAND_MAX+1],line[DOSBOX_COMMAND_MAX+1];
    if (dosbox_params_compose(base,window.ask_text,answered,sizeof(answered))) { close(channel); return 2; }
    int n=executable ? snprintf(line,sizeof(line),"%s%s%s",executable,*answered ? " " : "",answered) : snprintf(line,sizeof(line),"%s",answered);
    if (n<0 || (size_t)n>=sizeof(line)) { close(channel); return 2; }
    return dos_mode_request_hello(channel,line,window.profile.dosmode.warn,directory,guest,0);
}
/* fx-gap61 DOS-9 runtime check (fx-area-selftest, "dosbox --ciukidos-drive-check"):
 * the export Restart in CiukiDOS mode makes of this user's CiukiDOS drive (the
 * DOS Box C:), on this disk and with this user's data, then the image is
 * dropped unread. One stderr record; exit 0 when both steps succeed. */
/* The record the kernel call fills (host replays read it there). */
void *dosbox_drive_check_record;
static int drive_check(void)
{
    struct ciuki_dosvm_drive_image r; memset(&r,0,sizeof(r)); r.version=1; r.size=sizeof(r);
    struct ciuki_dosvm_command c; memset(&c,0,sizeof(c));
    c.version=CIUKI_DOSVM_VERSION; c.size=sizeof(c);
    c.text.buffer=(uint32_t)(uintptr_t)&r; c.text.capacity=sizeof(r); dosbox_drive_check_record=&r;
    uint64_t t0=now_ms();
    int e=ciuki_dosvm(CIUKI_DOSVM_DRIVE_EXPORT,&c) ? errno : 0;
    uint64_t t1=now_ms();
    if (e) { dosbox_drive_check_record=NULL; fprintf(stderr,"dosbox: ciukidos drive check failed step=export error=%d\n",e); return 1; }
    struct ciuki_dosvm_drive_image d; memset(&d,0,sizeof(d)); d.version=1; d.size=sizeof(d); d.flags=CIUKI_DOSVM_DRIVE_DISCARD;
    c.text.buffer=(uint32_t)(uintptr_t)&d; dosbox_drive_check_record=&d;
    int de=ciuki_dosvm(CIUKI_DOSVM_DRIVE_ABSORB,&c) ? errno : 0;
    dosbox_drive_check_record=NULL;
    fprintf(stderr,"dosbox: ciukidos drive check %s sectors=%u runs=%u lba=%u export_ms=%llu discard_error=%d\n",
            de ? "failed" : "ok",r.disk_sectors,r.runs,r.header_lba,(unsigned long long)(t1-t0),de);
    return de ? 1 : 0;
}
#include "pif_launch.h"
int main(int argc, char **argv)
{
    uint64_t entry_ms = now_ms();
#ifdef __i386__
    /* fx-dosfull, as fx-acc1 for the desktop: every write() is its own
     * "[console]" line and newlib's unbuffered stderr wrote each fprintf
     * conversion separately; every DOS Box record ends with a newline. */
    setvbuf(stderr, NULL, _IOLBF, BUFSIZ);
#endif
    int channel = 3, result = 1, pause_background = 0, properties_requested=0, full_start=0;
    const char *name = "CiukiDOS", *settings_path=NULL,*settings_command=NULL,*startup_profile=NULL;
    const char *physical_executable=NULL,*physical_directory=NULL;
    const char *kernel_override=NULL, *network_override=NULL;
    const char *launch_pif=NULL;   /* fx-dosfromwin: a .PIF target's settings, this launch only */
    char typed[DOSBOX_COMMAND_MAX + 1] = "";
    size_t typed_length = 0;
    if (argc==2 && !strcmp(argv[1],"--ciukidos-drive-check")) return drive_check();
    for (int i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "--channel-fd=", 13)) {
            char *end; long n = strtol(argv[i] + 13, &end, 10);
            if (!argv[i][13] || *end || n < 3 || n >= CIUKI_OPEN_MAX) return 2;
            channel = (int)n;
        } else if (!strncmp(argv[i], "--name=", 7)) name = argv[i] + 7;
        else if (!strncmp(argv[i],"--dos-kernel=",13)) kernel_override=argv[i]+13;
        else if (!strncmp(argv[i],"--network=",10)) network_override=argv[i]+10;
        else if (!strcmp(argv[i], "--screen=full")) full_start=1;
        else if (!strcmp(argv[i], "--pause-background")) pause_background = 1;
        else if(!strcmp(argv[i],"--areatest")) {
            areatest_mode=1;
            if(setenv("CIUKI_AREATEST_DOS_SETTINGS","/Documents/SelfTest/AreaTest/DOS",1))return 2;
        }
        else if (!strcmp(argv[i], "--properties")) properties_requested=1;
        else if (!strcmp(argv[i], "--dos-mode")) dos_mode_session=1;
        else if (!strcmp(argv[i], "--pipe")) pipe_mode=1;
        else if (!strcmp(argv[i], "--waited")) waited_mode=1;
        else if (!strcmp(argv[i], "--ask-parameters")) ask_pif=1;   /* fx-openwith round 3: the arguments are the PIF's (Q84668) */
        else if (!strcmp(argv[i], "--shell")) startup.shell=1;
        else if (!strcmp(argv[i],"--pif") && i+1<argc) launch_pif=argv[++i];
        else if (!strncmp(argv[i], "--settings-command=", 19)) settings_command=argv[i]+19;
        else if (!strncmp(argv[i], "--settings=", 11)) settings_path=argv[i]+11;
        else if (!strcmp(argv[i],"--executable") && i+1<argc) startup.executable=argv[++i];
        else if (!strcmp(argv[i],"--arguments") && i+1<argc) startup.arguments=argv[++i];
        else if (!strcmp(argv[i],"--directory") && i+1<argc) startup.directory=argv[++i];
        else if (!strcmp(argv[i],"--physical-executable") && i+1<argc) physical_executable=argv[++i];
        else if (!strcmp(argv[i],"--physical-directory") && i+1<argc) physical_directory=argv[++i];
        else if (!strcmp(argv[i],"--profile-key") && i+1<argc) startup_profile=argv[++i];
        else if (!strncmp(argv[i], "--", 2)) return 2;
        else {                                                    /* COMMAND words */
            size_t n = strlen(argv[i]);
            if (typed_length + !!typed_length + n > DOSBOX_COMMAND_MAX) return 2;
            if (typed_length) typed[typed_length++] = ' ';
            memcpy(typed + typed_length, argv[i], n + 1); typed_length += n;
        }
    }
    if (startup.executable || startup.arguments || startup.directory) {
        if(!startup.executable || !startup.arguments || !startup.directory || typed_length)return 2;
        /* The profile identity is the executable, independent of this launch's
         * arguments/cwd. Existing memory/video/security policy remains applied. */
        if(strlen(startup.executable)>DOSBOX_COMMAND_MAX)return 2;
        strcpy(typed,startup.executable);typed_length=strlen(typed);
    }
    /* fx-bc-dospipe: a pipe names its program explicitly and never becomes
     * a properties sheet or a CiukiDOS mode session. */
    if(pipe_mode && (!startup.executable || properties_requested || settings_path || settings_command || dos_mode_session ||
                     physical_executable || physical_directory))return 2;
    /* fx-dosfromwin: a waited program is named explicitly too; the shell
     * and PIF options belong to it. */
    if(waited_mode && (!startup.executable || properties_requested || settings_path || settings_command || dos_mode_session ||
                       physical_executable || physical_directory))return 2;
    /* The properties-only witness imports its authored PIF without starting
     * a DOS program. Other PIF launches still require the waited-exec path. */
    if(dosbox_pif_requires_waited(startup.shell,launch_pif!=NULL,ask_pif,areatest_mode,properties_requested) && !waited_mode)return 2;
    if(ask_pif && (pipe_mode || startup.shell))return 2;
    if(launch_pif && launch_pif[0]!='/')return 2;
    startup.pipe=pipe_mode;
    if(startup_profile) {
        char key[97];
        if(!startup.executable || dosbox_path_key(startup_profile,strlen(startup_profile),key) || strcmp(key,startup_profile))return 2;
    }
    if((physical_executable || physical_directory) &&
       (!startup.executable || !physical_executable || !physical_directory))return 2;
    if (!name_valid(name)) return 2;
    /* fx-pif: Files' Properties of an MS-DOS program opens its sheet alone. */
    if (settings_path || settings_command) return typed_length || (settings_path && settings_command) ? 2 : dosbox_settings(channel,settings_path,settings_command);
    unsigned game=dosbox_game(typed);
    memset(&window,0,sizeof(window));
    dosbox_profile_default(&window.profile,typed);
    if(startup_profile && dosbox_profile_default_key(&window.profile,startup_profile))return 2;
    if(startup.executable)window.profile.command[0]=0;
    window.profile.memory=game ? dosbox_memory_load(game) : 0;
    if (full_start || (game && desk_games[game-1].fullscreen)) window.profile.screen=DOSBOX_SCREEN_FULL;
    int loaded=dosbox_profile_load(&window.profile);
    if (loaded<0) db_notice(&window,_("Invalid program properties. Using defaults."));
    else if (!loaded) {
        /* fx-pif: a PIF beside the program (Windows 98 looks there first)
         * becomes its profile the first time it starts. */
        char pif[32];
        if (dosbox_pif_adopt(&window.profile,pif,sizeof(pif))>0) {
            char text[96]; snprintf(text,sizeof(text),_("Settings imported from %s."),pif); db_notice(&window,text);
            fprintf(stderr,"dosbox: pif imported %s key=%s\n",pif,window.profile.key);
        }
    }
    if (launch_pif) {
        /* fx-dosfromwin: a .PIF started by a Windows program runs its program
         * with that PIF's settings (Windows 98); they apply to this launch and
         * the program's saved profile stays as it was. */
        uint8_t *data=malloc(DOSBOX_PIF_MAX);int bytes=data ? dosbox_pif_read(launch_pif,data,DOSBOX_PIF_MAX) : -1;
        if (bytes<0 || dosbox_pif_import(data,(size_t)bytes,&window.profile))
            fprintf(stderr,"dosbox: pif %s not applied: %s\n",launch_pif,strerror(errno));
        else fprintf(stderr,"dosbox: pif applied %s key=%s\n",launch_pif,window.profile.key);
        free(data);
    }
    db_restore_view(&window);
    window.machine_scan=dosbox_machine_scan;   /* fx-bc-dos2: Configuration... options, read on demand */
    if (pause_background) window.profile.background=0;
    if (properties_requested) db_properties(&window);
    /* A stored command line replaces the launcher's; an empty one (a profile
     * that only remembers the screen usage, fx-dosfull) keeps it. */
    if(!startup.executable) {
        if (window.profile.command[0] || !typed_length) { snprintf(typed,sizeof(typed),"%s",window.profile.command); typed_length=strlen(typed); }
        else snprintf(window.profile.command,sizeof(window.profile.command),"%s",typed);
    }
    if (pipe_mode || waited_mode) window.profile.dosmode.enabled=0;   /* fx-bc-dospipe, fx-dosfromwin: always a window */
    /* fx-dosmode: Program > Advanced is part of the loaded DFP4 profile. */
    if(startup.executable && (window.profile.dosmode.enabled || dos_mode_session)) {
        /* These aliases came from native FAT metadata before V86 mapping.
         * Missing data (older launcher or removable media) cannot be guessed
         * from D:/E:, nor from the long original-path profile identity. */
        if(!physical_executable || !*physical_executable || !physical_directory || !*physical_directory) {
            fprintf(stderr,"dosbox: physical CiukiDOS startup paths are unavailable\n");return 2;
        }
        if(!dosbox_real_directory_valid(physical_directory) ||
           physical_executable[0]!='C' || physical_executable[1]!=':' || physical_executable[2]!='\\' ||
           physical_directory[0]!='C' || strpbrk(physical_executable," \t\r\n;&|><\"%"))return 2;
        /* fx-openwith round 3: a "?" ends the arguments of a program set to MS-DOS mode: the parameters are asked
         * for in Windows, before the computer restarts (dos_mode_ask). */
        if(!dos_mode_session && !properties_requested && startup.arguments &&
           dosbox_params_question(startup.arguments,ask_base,sizeof(ask_base))==1)
            return dos_mode_ask(channel,physical_executable,ask_base,physical_directory,0);
        int n=snprintf(typed,sizeof(typed),"%s%s%s",physical_executable,
                       startup.arguments && *startup.arguments ? " " : "",startup.arguments ? startup.arguments : "");
        if(n<0 || (size_t)n>=sizeof(typed)){fprintf(stderr,"dosbox: CiukiDOS mode command is too long\n");return 2;}
        return dos_mode_request(channel,typed,window.profile.dosmode.warn,physical_directory,0);
    }
    if (!dos_mode_session && !properties_requested && window.profile.dosmode.enabled && typed_length) {
        if (dosbox_params_question(typed,ask_base,sizeof(ask_base))==1 && ask_base[0]) return dos_mode_ask(channel,NULL,ask_base,NULL,1);
        return dos_mode_request(channel,typed,window.profile.dosmode.warn,NULL,1);
    }
    if (dos_mode_session) return dos_mode_request(channel,typed,window.profile.dosmode.warn,NULL,1);
    /* fx-bc-dos2: Suggest CiukiDOS mode as necessary (Apps.inf "dos"). */
    {
        uint32_t realmode=0;
        if (!properties_requested && !pipe_mode && !waited_mode && typed_length && dosbox_suggest_dosmode(&window.profile,&realmode)>0) {
            db_offer_open(&window,realmode);
            fprintf(stderr,"dosbox: ciukidos mode suggested key=%s options=%x\n",window.profile.key,realmode);
        }
    }
    /* fx-openwith round 2: "?" at the end of the command line asks for parameters. */
    /* Round 3: a waited program (a Win32 caller's CreateProcess/ShellExecute) asks only when its arguments are the
     * PIF's own (--ask-parameters: the caller gave none, KB Q84668); the caller's line is otherwise literal, as is a
     * pipe's (no one reads its window). */
    if ((!waited_mode || ask_pif) && !pipe_mode && !properties_requested && !dos_mode_session) {
        if (startup.executable) {
            if (dosbox_params_question(startup.arguments,ask_base,sizeof(ask_base))==1) ask_kind=1;
        } else if (typed_length && dosbox_params_question(typed,ask_base,sizeof(ask_base))==1 && ask_base[0]) ask_kind=2;
    }
    if (ask_kind==1) startup.arguments=ask_base;
    if (ask_kind==2) {
        snprintf(ask_command,sizeof(ask_command),"%s",window.profile.command);
        snprintf(window.profile.command,sizeof(window.profile.command),"%s",ask_base);
    }
    if (startup.executable) {
        if (autorun_build(0)) return 2;
    } else if (typed_length || window.profile.batch[0] || window.profile.directory[0]) {
        if (autorun_build(1)) { fprintf(stderr, "dosbox: cannot type '%s' at the DOS prompt\n", typed); return 2; }
    }
    if (ask_kind==2) snprintf(window.profile.command,sizeof(window.profile.command),"%s",ask_command);
    if (ask_kind) {
        const char *program=startup.executable ? startup.executable : ask_base,*slash=strrchr(program,'\\');
        const char *name_at=slash ? slash+1 : program; char title[64];
        snprintf(title,sizeof(title),"%.*s",(int)strcspn(name_at," \t"),name_at);
        db_ask_open(&window,title,dosbox_params_room(startup.executable,ask_base));
        fprintf(stderr,"dosbox: parameters requested key=%s\n",window.profile.key);
    }
    /* Restore placement overrides Program Run; minimize only after typing. */
    launch_run = dosbox_profile_run(&window.profile);
    policy_run = launch_run == DOSBOX_RUN_MINIMIZED && autorun_count ? DOSBOX_RUN_NORMAL : launch_run;
    unsigned kernel=CIUKI_DOSVM_UNIFIED;
    unsigned memory=window.profile.memory;
    unsigned network=game ? dosbox_network_load(game) : CIUKI_DOSVM_NETWORK_OFF;
    /* A shortcut may explicitly start a multiplayer session, including a
     * locally installed game outside the bundled catalog. Never persist a
     * command-line override in another program's per-game preferences. */
    if (network_override) {
        if (!strcmp(network_override,"ipx")) network=CIUKI_DOSVM_NETWORK_IPX;
        else if (!strcmp(network_override,"off")) network=CIUKI_DOSVM_NETWORK_OFF;
        else return 2;
    }
    /* Runtime selector retained for existing test callers; it never writes. */
    if (kernel_override && strcmp(kernel_override,"unified")) return 2;
    size_t len = strlen(name);
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) return 1;
    uint64_t profile_ms = now_ms();
    int vm_surface=-1;
    int surface = ciuki_surface_create(CIUKI_DOSVM_WIDTH, CIUKI_DOSVM_HEIGHT, CIUKI_SURFACE_XRGB8888);
    if (surface < 0) { perror("dosbox: surface"); return 1; }
    struct ciuki_dosvm_command c;
    uint32_t id = 0, generation = 0, server = 0;
    uint32_t *pixels = ciuki_surface_map(surface, PROT_READ | PROT_WRITE);
    uint32_t *guest=NULL;
    if (pixels == (void *)-1 || !pixels) { close(surface); return 1; }
    uint64_t surface_ms = now_ms();
    dos_channel=channel;
    struct du_canvas canvas = {pixels, CIUKI_DOSVM_WIDTH, CIUKI_DOSVM_HEIGHT,
                              {0, 0, CIUKI_DOSVM_WIDTH, CIUKI_DOSVM_HEIGHT}};
    const char *icon = dosbox_launch_icon(typed);
    uint64_t started = now_ms(), panel_at = 0, launch_at = 0;
    /* fx-openwith round 3: while the "?" prompt or the CiukiDOS-mode suggestion is open nothing is typed, so the "Loading" cover (which ignores every key
     * until the program draws) would hide the prompt for ever: the window shows the VM and the prompt over it. */
    int loading = !!typed_length && !properties_requested && !window.ask && !window.offer, shown = !loading;
    int failure_painted = 0;
    int panel_sent = 0, panel_redraw = 0, notice_painted = 0, redraw = 1, save_full_seen=0;
    unsigned precise_rows = 1;
    const char *failure = NULL;
    char detail[80]; snprintf(detail, sizeof(detail), "%s", _("Preparing..."));
    char fullscreen_notice[128]="";
    const char *fullscreen_title=_("Full screen unavailable");
    char finished[DESK_TITLE_MAX+1];
    const char *frame_title=name;
    uint64_t fullscreen_notice_until=0;
    uint32_t fullscreen_error_seen=0;
    if (loading) {
        dosbox_panel(&canvas, name, icon, NULL, detail, 0);
    }
    if (game) fprintf(stderr,"dosbox: DOS kernel: %s; memory: %s\n",
                      dosbox_kernel_label(kernel),dosbox_memory_label(memory));
    struct ciuki_message m;
    desk_message(&m, DESK_HELLO, 4);
    if (send_packet(channel, &m)) goto done;
    if (send_policy(channel, &window.profile)) goto done;   /* fx-pif: Run is read before CREATE_WINDOW */
    desk_message(&m, DESK_CREATE_WINDOW, 16 + (unsigned)len);
    desk_put32(m.data + 4, CIUKI_DOSVM_WIDTH); desk_put32(m.data + 8, CIUKI_DOSVM_HEIGHT);
    desk_put32(m.data + 12, (uint32_t)len); memcpy(m.data + 16, name, len);
    m.fd_count = 1; m.fds[0] = surface;
    if (send_packet(channel, &m)) goto done;
    /* Admit the visible window before allocating/mapping the private guest
     * frame and loading clipboard preferences. These are not prerequisites
     * for CREATE_WINDOW; both surfaces remain zeroed and independently owned. */
    uint64_t window_ms = now_ms();
    vm_surface=ciuki_surface_create(CIUKI_DOSVM_WIDTH,CIUKI_DOSVM_HEIGHT,CIUKI_SURFACE_XRGB8888);
    if (vm_surface<0) goto done;
    guest=ciuki_surface_map(vm_surface,PROT_READ|PROT_WRITE);
    if (!guest || guest==(void *)-1) goto done;
    dos_clip_init(channel,guest);
    dos_clip_settings(typed);
    dos_clip_modes((int)window.profile.quickedit,(int)window.profile.mouse_exclusive);
    fprintf(stderr,"dosbox: startup profile_ms=%llu surface_ms=%llu window_ms=%llu guest_ms=%llu\n",
            (unsigned long long)(profile_ms-entry_ms),(unsigned long long)(surface_ms-profile_ms),
            (unsigned long long)(window_ms-surface_ms),(unsigned long long)(now_ms()-window_ms));
    if (session_answer(channel, 0, DESK_SESSION_AGREE)) goto done;   /* G3 registration */
    int configured = 0, focused = 0;
    /* fx-4b: after the desktop starts, the kernel checks the DOS system files
     * in the background. While it runs, show its progress and keep answering
     * the desktop instead of blocking inside CREATE (the window would look
     * "Not responding"); a close request ends the launch here. */
    for (unsigned checks = 0;; checks++) {
        command(&c, 0, 0);
        if (ciuki_dosvm(CIUKI_DOSVM_IMAGE_QUERY, &c) || c.state != CIUKI_DOSVM_IMAGE_VERIFYING) {
            if (checks && loading) dosbox_panel(&canvas, name, icon, NULL, _("Preparing..."), 0);
            break;
        }
        int service = pre_create_service(channel, &server, &configured, &focused);
        if (service) { result = service > 0 ? 0 : 1; goto done; }
        snprintf(detail, sizeof(detail), _("Checking the DOS system files: %u%%"), (unsigned)(c.changed > 1000u ? 100u : c.changed / 10u));
        dosbox_panel_progress(&canvas, name, icon, detail, c.changed);
        if (configured) {
            desk_message(&m, DESK_DAMAGE, 20);
            desk_put32(m.data + 12, CIUKI_DOSVM_WIDTH); desk_put32(m.data + 16, CIUKI_DOSVM_HEIGHT);
            if (send_packet(channel, &m)) goto done;
        }
        struct pollfd wait = {channel, POLLIN, 0};
        if (poll(&wait, 1, 200) < 0 && errno != EINTR) goto done;
    }
    snprintf(detail, sizeof(detail), _("Preparing..."));
    command(&c, 0, 0); c.surface_fd = vm_surface; memcpy(c.name, name, len);
    c.launch.kernel=kernel; c.launch.game=game; c.launch.memory=memory;
    dosbox_profile_cpu(&window.profile,&c);
    /* fx-l10n: the guest's national language follows the UI language, as
     * Windows 98 Setup's regional choice sets the MS-DOS country: Italian
     * means country 039 and FreeCOM's Italian build (CIUKISH.COM). */
    unsigned dos_country=1,dos_code_page=437;
    ciuki_intl_dos_country(&dos_country,&dos_code_page);
    if (dos_country==39) c.boot.flags|=CIUKI_DOSVM_BOOT_ITALIAN;
    if (pipe_mode) c.boot.flags|=CIUKI_DOSVM_BOOT_STDIO;   /* fx-bc-dospipe: descriptors 0 and 1 */
    dosvm_launch_network_set(&c,network);
    /* fx-pif: the program's PIF memory limits (0 Auto, None, KB). */
    c.limits.conventional_kb=window.profile.conventional; c.limits.ems_kb=window.profile.ems;
    c.limits.xms_kb=window.profile.xms; c.limits.dpmi_kb=window.profile.dpmi;
    if (window.profile.conventional || window.profile.ems || window.profile.xms || window.profile.dpmi) {
        char kb[4][12]; const uint32_t values[4]={window.profile.conventional,window.profile.ems,window.profile.xms,window.profile.dpmi};
        for (unsigned k=0;k<4;k++) {
            if (values[k]==DOSBOX_MEMORY_NONE) snprintf(kb[k],sizeof(kb[k]),"none");
            else if (!values[k]) snprintf(kb[k],sizeof(kb[k]),"auto");
            else snprintf(kb[k],sizeof(kb[k]),"%u",values[k]);
        }
        fprintf(stderr,"dosbox: pif limits conventional=%s ems=%s xms=%s dpmi=%s\n",kb[0],kb[1],kb[2],kb[3]);
    }
    create_request = (struct dosbox_create){.command = c};
    if (du_job_start(&create_job, dosbox_create_work, &create_request)) {
        dosbox_create_work(&create_request);                  /* no thread: as before fx-23 */
    } else {
        int panel_shown = 0, checked = -1, painted = 0;
        uint64_t pulse_at = 0;
        for (unsigned turn = 0;; turn++) {
            struct pollfd wait = {channel, POLLIN, 0};
            if (poll(&wait, 1, turn ? DOSBOX_CREATE_POLL_MS : DOSBOX_CREATE_FIRST_MS) < 0 && errno != EINTR) goto abandon;
            if (du_job_ready(&create_job)) break;
            int service = pre_create_service(channel, &server, &configured, &focused);
            if (service) { result = service > 0 ? 0 : 1; goto abandon; }
            if (!configured) continue;
            /* CREATE may be waiting for a fresh check of the DOS system
             * files (kernel fx-23): show its progress, else a pulse. */
            struct ciuki_dosvm_command image;
            command(&image, 0, 0);
            int checking = !ciuki_dosvm(CIUKI_DOSVM_IMAGE_QUERY, &image) && image.state == CIUKI_DOSVM_IMAGE_VERIFYING;
            uint64_t now = now_ms();
            desk_message(&m, DESK_DAMAGE, 20);
            if (checking) {
                if ((int)image.changed == checked) continue;
                checked = (int)image.changed;
                snprintf(detail, sizeof(detail), _("Checking the DOS system files: %u%%"),
                         (unsigned)(image.changed > 1000u ? 100u : image.changed / 10u));
                dosbox_panel_progress(&canvas, name, icon, detail, image.changed);
                desk_put32(m.data + 12, CIUKI_DOSVM_WIDTH); desk_put32(m.data + 16, CIUKI_DOSVM_HEIGHT);
                panel_shown = 0;
            } else if (!panel_shown) {
                snprintf(detail, sizeof(detail), _("Starting the DOS session..."));
                dosbox_panel(&canvas, name, icon, NULL, detail, now - started);
                desk_put32(m.data + 12, CIUKI_DOSVM_WIDTH); desk_put32(m.data + 16, CIUKI_DOSVM_HEIGHT);
                panel_shown = 1; checked = -1; pulse_at = now;
            } else if (now - pulse_at >= DOSBOX_PULSE_MS) {
                struct du_rect bar = dosbox_panel_pulse(&canvas, now - started);
                desk_put32(m.data + 4, (uint32_t)bar.x); desk_put32(m.data + 8, (uint32_t)bar.y);
                desk_put32(m.data + 12, (uint32_t)bar.w); desk_put32(m.data + 16, (uint32_t)bar.h);
                pulse_at = now;
            } else continue;
            if (send_packet(channel, &m)) goto abandon;
            painted = 1;
        }
        du_job_finish(&create_job);
        if (painted) { redraw = 1; panel_redraw = 1; panel_sent = 0; snprintf(detail, sizeof(detail), _("Preparing...")); }
    }
    c = create_request.command;
    if (create_request.result) {
        int error = create_request.error;
        struct ciuki_dosvm_command image;
        command(&image, 0, 0);
        failure = _("Unable to start");
        if (pipe_mode) pipe_status = -(error ? error : EIO);
        snprintf(detail, sizeof(detail), "%s", error==EBUSY ? _("A COM or LPT port is in use. Check Game properties.") : ciuki_strerror(error));
        if (error == EIO && !ciuki_dosvm(CIUKI_DOSVM_IMAGE_QUERY, &image) && image.state == CIUKI_DOSVM_IMAGE_MISMATCH)
            snprintf(detail, sizeof(detail), _("The DOS system files are damaged (checksum mismatch)."));
        loading = 1; result = 1;
    } else {
        id = c.id; generation = c.generation;
        if (focused) {                       /* focus that arrived during the check */
            struct ciuki_dosvm_command f;
            command(&f, id, generation); f.focused = 1;
            if (ciuki_dosvm(CIUKI_DOSVM_FOCUS, &f)) focused = 0;
        }
        if (c.changed&CIUKI_DOSVM_JOYSTICK_FALLBACK) {
            fullscreen_title=_("Game controller");
            snprintf(fullscreen_notice,sizeof(fullscreen_notice),_("Selected controller is absent. Using the first available joystick, or none if disconnected."));
            fullscreen_notice_until=now_ms()+5000;
            fprintf(stderr,"dosbox: %s\n",fullscreen_notice);
        }
        if (c.changed&(CIUKI_DOSVM_PORT_FALLBACK|CIUKI_DOSVM_PORT_SETTINGS_INVALID)) {
            fullscreen_title=_("Game peripherals");
            snprintf(fullscreen_notice,sizeof(fullscreen_notice),"%s%s",
                c.changed&CIUKI_DOSVM_PORT_FALLBACK ?
                _("Unavailable ports: COM uses null; LPT is off. Check Game properties.") :
                _("Invalid port settings: using previous settings or defaults. Check Game properties."),
                c.changed&CIUKI_DOSVM_JOYSTICK_FALLBACK ? _(" Joystick uses first available.") : "");
            fullscreen_notice_until=now_ms()+10000;
            fprintf(stderr,"dosbox: %s\n",fullscreen_notice);
        }
    }
    window.caret_blink_ms=desktop_blink_ms;window.caret_focused=focused;db_caret_restart(&window);
    if (id) {
        command(&c,id,generation); c.focused=window.profile.screen==DOSBOX_SCREEN_EXCLUSIVE || !window.profile.background;
        if (ciuki_dosvm(CIUKI_DOSVM_BACKGROUND,&c)) goto done;
        if (db_policy(&window,id,generation)) goto done;
    }
    desk_message(&m,DESK_ACCEPT_FILES,8);desk_put32(m.data+4,1);
    if(send_packet(channel,&m))goto done;
    int running = 1, fullscreen = 0, fullscreen_painted = 0, fullscreen_seen = 0;
    int returned_seen=0, kept_early=0, waited_done=0;
    uint32_t ack_serial=0, ack_wait=0; uint64_t ack_until=0; unsigned ack_ahead=0;
    int ack_supported=1, ack_live=0, drained=0;
    unsigned vm_buttons=0;   /* fx-stuckfire: buttons whose press reached the VM */
    while (running) {
        dos_clip_vm(id,generation,server);
        drained=0;
        for (unsigned budget = 0; budget < 32; budget++) {
            int n = dos_clip_recv(&m);
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) { drained = errno == EAGAIN; break; }
            if (n <= 0) { running = 0; break; }               /* desktop gone */
            static struct desk_packet packet;   /* main is not reentrant; off the 4 KiB frame */
            int valid = m.sender_pid && (!server || server == m.sender_pid) &&
                        m.data[0] == DESK_SHELL_VERSION && desk_parse(&m, 0, NULL, &packet);
            for (unsigned i = 0; i < m.fd_count && i < CIUKI_MESSAGE_FD_MAX; i++) close(m.fds[i]);
            if (!valid) goto done;
            server = m.sender_pid;
            if (packet.opcode == DESK_CLOSED) { running = 0; break; }
            if (packet.opcode == DESK_QUERY_END_SESSION) {
                /* G3: an idle prompt agrees; a running program gets the
                 * desktop's "cannot shut down this program automatically". */
                if (session_answer(channel, packet.serial, window.profile.warn && dos_program_active(id, generation) ?
                                   DESK_SESSION_DOS_ACTIVE : DESK_SESSION_AGREE)) goto done;
                continue;
            }
            if (packet.opcode == DESK_END_SESSION) {
                if (packet.focused) { running = 0; break; }  /* every program agreed: close (forced if still running) */
                continue;
            }
            if (packet.opcode == DESK_GFX_PRESENTED) {
                if (packet.serial == ack_wait) { ack_wait = 0; ack_ahead = 0; }
                if (packet.result == -EPERM) ack_supported = ack_live = 0;   /* a desktop without the DOS window form */
                else ack_live = 1;
                continue;
            }
            if (packet.opcode == DESK_CLOSE_REQUEST) {
                command(&c,id,generation);
                if (id && ciuki_dosvm(CIUKI_DOSVM_CLOSE,&c)) {
                    if (errno!=EBUSY) goto done;
                    if (!window.profile.warn) { running=0; break; }
                    /* G3: the program is still running (it was asked to quit
                     * through Ctrl+C and may decline): the desktop shows the
                     * Windows 98 warning; Yes ends this process, No keeps the
                     * session. Input is still forwarded so the game can save. */
                    desk_message(&m,DESK_CLOSE_ACK,8); desk_put32(m.data+4,DESK_CLOSE_DOS_ACTIVE);
                    if (send_packet(channel,&m)) goto done;
                    continue;
                }
                id=0; running=0; break;
            }
            if (packet.opcode==DESK_DOS_CLIPBOARD) {
                if (window.marking) db_end_mark(&window,id,generation);
                dos_clip_policy(window.profile.fast_paste);
                int error=(packet.flags==3 && (autorun_next<autorun_count)) ? -EBUSY : dos_clip_action(packet.flags);
                if (error) { snprintf(fullscreen_notice,sizeof(fullscreen_notice),_("Clipboard: %s"),ciuki_strerror(-error)); fullscreen_notice_until=now_ms()+3000; notice_painted=0; }
                else if (packet.flags==4 || packet.flags==5) {
                    /* fx-pif: the window menu's QuickEdit and Exclusive mode
                     * are the Misc page's; keep the profile and the desktop in step. */
                    window.profile.quickedit=(uint32_t)dos_clip_quick_edit();
                    window.profile.mouse_exclusive=(uint32_t)dos_clip_exclusive();
                    window.draft.quickedit=window.profile.quickedit; window.draft.mouse_exclusive=window.profile.mouse_exclusive;
                    if (dosbox_profile_mouse_save(window.profile.key,window.profile.quickedit,window.profile.mouse_exclusive))
                        db_notice(&window,_("Cannot save properties."));
                    if (send_policy(channel,&window.profile)) goto done;
                }
                continue;
            }
            if (packet.opcode == DESK_DOS_FULLSCREEN && id) {
                if (window.marking) db_end_mark(&window,id,generation);
                window.properties=window.font_menu=0; window.dirty=1;
                (void)dos_clip_action(0);
                if (!fullscreen) (void)user_fullscreen(id,generation,"menu");
                else {
                    command(&c,id,generation);
                    if (ciuki_dosvm(CIUKI_DOSVM_FULLSCREEN,&c)) {
                        snprintf(fullscreen_notice,sizeof(fullscreen_notice),"%s",ciuki_strerror(errno));
                        fullscreen_notice_until=now_ms()+3000;
                        notice_painted=0;
                    }
                }
            } else if (packet.opcode == DESK_CONFIGURE) {
            if (packet.placement_version) db_placement(&window,&packet.placement);
                if (packet.width != CIUKI_DOSVM_WIDTH || packet.height != CIUKI_DOSVM_HEIGHT) goto done;
                configured = 1;
                desk_message(&m,DESK_ACCEPT_FILES,8);desk_put32(m.data+4,1);
                if(send_packet(channel,&m))goto done;
            } else if (packet.opcode == DESK_DROP_FILES) {
                char drag[320];   /* fx-settings-save-2: the session's data object (personal_dir.h) */
                int e=!id || failure || loading || fullscreen || window.properties || window.font_menu ||
                    autorun_next<autorun_count ? -EBUSY : dos_clip_drop(desk_session_path(drag,sizeof(drag),"files.drag") ? drag : DESK_DRAG_FILE);
                db_notice(&window,e ? _("Cannot insert dropped paths now. Finish the current input or check the guest code page.") :
                    _("Dropped paths inserted. Press Enter when the command is ready."));
            } else if(packet.opcode==DESK_INPUT_STATE) {
                desktop_blink_ms=window.caret_blink_ms=packet.input_settings[3];db_caret_restart(&window);
                if(id && db_policy(&window,id,generation))goto done;
            } else if (packet.opcode == DESK_PING) {
                desk_message(&m, DESK_PONG, 8); desk_put32(m.data + 4, packet.serial);
                if (send_packet(channel, &m)) goto done;
            } else if (packet.opcode == DESK_FOCUS || packet.opcode == DESK_KEY ||
                       packet.opcode == DESK_MOTION || packet.opcode == DESK_BUTTON) {
                if (!id || failure) continue;
                /* fx-stuckfire: the release of a button whose press reached
                 * the program goes to the program, wherever the pointer is.
                 * Over the toolbar (an exclusive-mouse window clips the
                 * pointer to the whole client area, toolbar included) the
                 * window kept it as a toolbar click and the DOS mouse stayed
                 * pressed until the next click. */
                int vm_release=packet.opcode==DESK_BUTTON && packet.event.type==CIUKI_INPUT_BUTTON && !packet.event.value &&
                    packet.event.code>=1 && packet.event.code<=3 && (vm_buttons&(1u<<(packet.event.code-1)));
                if (packet.opcode!=DESK_FOCUS && !loading && !vm_release) {
                    if (packet.event.type==CIUKI_INPUT_MOTION) {
                        window.mouse_x=packet.event.value; window.mouse_y=packet.event.value2;
                    }
                    if (dos_clip_marking() && !window.properties && !window.font_menu &&
                        (packet.opcode==DESK_KEY || !window.profile.toolbar || window.mouse_y>=DOSBOX_TOOLBAR)) {
                        static struct desk_packet selection; selection=packet;
                        if (selection.event.type==CIUKI_INPUT_MOTION) {
                            selection.event.value=db_source_x(&window,selection.event.value);
                            selection.event.value2=db_source_y(&window,selection.event.value2);
                        }
                        if (dos_clip_input(&selection)) continue;
                    }
                    int action=DB_NONE;
                    int was_modal=window.properties || window.font_menu || window.marking;
                    if (db_input(&window,&packet.event,&action)) {
                        if (!was_modal && (window.properties || window.font_menu || action==DB_MARK)) {
                            (void)dos_clip_action(0);
                            struct ciuki_dosvm_command release; command(&release,id,generation);
                            release.event.type=CIUKI_INPUT_RESYNC;
                            if (ciuki_dosvm(CIUKI_DOSVM_INPUT,&release) && errno!=EACCES && errno!=EAGAIN) goto done;
                            vm_buttons=0;
                            dos_clip_focus(0);
                            autorun_next=dosbox_resume(autorun,autorun_count,autorun_next);
                        }
                        if (window_action(action,id,generation,fullscreen)) goto done;
                        continue;
                    }
                    if (packet.event.type==CIUKI_INPUT_MOTION) {
                        packet.event.value=db_source_x(&window,packet.event.value);
                        packet.event.value2=db_source_y(&window,packet.event.value2);
                    }
                    if (dos_clip_input(&packet)) continue;
                }
                command(&c, id, generation);
                if(packet.opcode==DESK_FOCUS)window.caret_focused=packet.focused!=0;
                if(packet.opcode==DESK_FOCUS || packet.event.value)db_caret_restart(&window);
                unsigned op = packet.opcode == DESK_FOCUS ? CIUKI_DOSVM_FOCUS : CIUKI_DOSVM_INPUT;
                if (op == CIUKI_DOSVM_FOCUS) {
                    focused=packet.focused ? 1 : 0; c.focused=focused;
                    if (!focused) {
                        autorun_next=dosbox_resume(autorun,autorun_count,autorun_next);
                        dos_clip_focus(0);
                        window.shift=0; window.selecting=0;
                    }
                }
                else {
                    c.event = packet.event;
                    /* fx-gamekeys: an autorepeat the desktop folded while this
                     * window was behind carries a repeat count (value2); the
                     * guest's keyboard has none and gets one make, as a full
                     * device buffer keeps one (dosvm_client.c event_valid). */
                    if (c.event.type==CIUKI_INPUT_KEY) c.event.value2=0;
                    if (c.event.type==CIUKI_INPUT_WHEEL) {
                        if (c.event.value>127) c.event.value=127;
                        if (c.event.value<-127) c.event.value=-127;
                    }
                }
                /* A full guest key queue drops the key, as a full BIOS buffer does. */
                int refused = ciuki_dosvm(op, &c);
                if (refused && errno != EAGAIN && errno != EACCES) {
                    if (errno == ESRCH) { running = 0; break; }
                    goto done;
                }
                if (op == CIUKI_DOSVM_FOCUS) { if (!c.focused) vm_buttons = 0; }   /* the VM released them */
                else if (!refused && c.event.type == CIUKI_INPUT_RESYNC) vm_buttons = 0;
                else if (!refused && c.event.type == CIUKI_INPUT_BUTTON && c.event.code >= 1 && c.event.code <= 3) {
                    unsigned bit = 1u << (c.event.code - 1);
                    if (c.event.value) vm_buttons |= bit; else vm_buttons &= ~bit;
                }
            }
        }
        if (!running) break;
        dos_clip_policy(window.profile.fast_paste);
        dos_clip_tick(focused && !window.properties && !window.ask && !window.offer && !window.font_menu && !window.marking &&
                      autorun_next>=autorun_count);
        /* G5 draws selection into the intact guest surface. G17 maps those
         * changed pixels through the same viewport as ordinary VGA damage. */
        db_caret_tick(&window,now_ms()*1000000);
        if (dos_clip_dirty()) window.dirty=1;
        if (failure) goto panel;
        /* The last frame is not on screen yet: serve the channel (its
         * PRESENTED reply, input) instead of converting another frame. */
        if (ack_wait && ack_live && ack_ahead) {
            uint64_t now=now_ms();
            if (now<ack_until) {
                if (drained) { struct pollfd p={channel,POLLIN,0}; (void)poll(&p,1,(int)(ack_until-now)); }
                continue;
            }
            ack_wait=0; ack_ahead=0;
        }
        /* Producer events and the VM's fractional VGA deadline determine
         * the frame rate. This timeout bounds input/lifecycle service only. */
        /* WAIT_PRESENT does not wait on our desktop channel. In a text
         * window bound the time before draining a newly arrived key to
         * half a VGA frame; graphics keeps its existing wait/cadence. */
        command(&c,id,generation); c.wait.timeout_ms=(!fs_graphics && !fullscreen && !loading) ? 7u : CIUKI_DOSVM_WAIT_MAX_MS;
        if (ciuki_dosvm(CIUKI_DOSVM_WAIT_PRESENT,&c)) {
            if (errno==EINTR) continue;
            if (errno==ESRCH) break;
            goto done;
        }
        unsigned video_events=c.wait.events;
        if (video_events&CIUKI_DOSVM_EVENT_CLIPBOARD) (void)dos_clip_service();
        int polled_launch = autorun_launch_armed;
        command(&c, id, generation);
        if (ciuki_dosvm(CIUKI_DOSVM_STATUS, &c)) goto done;
        fullscreen=!!(c.changed&CIUKI_DOSVM_FULL_SCREEN);
        fs_graphics=!!(c.changed&CIUKI_DOSVM_GRAPHICS);
        if (fullscreen!=fullscreen_seen) {
            /* The kernel marks the user's Alt+Enter (entry or return). */
            if ((c.changed&CIUKI_DOSVM_FULLSCREEN_HOTKEY) && !dos_mode_session) remember_usage(id,generation,fullscreen,"alt-enter");
            else if (!fullscreen) fs_auto.next_at=now_ms()+DOSBOX_AUTO_RETURN_MS;
            fullscreen_seen=fullscreen;
        }
        /* fx-bc-dospipe: the command ended (or never ran): close at once. */
        if (pipe_mode && dosbox_pipe_outcome(autorun_launch_sent,c.state,c.changed,c.exit_status,c.reason,&pipe_status)) {
            fprintf(stderr,"dosbox: pipe command ended vm=%u generation=%u exit=0x%x changed=0x%x\n",
                    id,generation,(unsigned)c.exit_status,(unsigned)c.changed);
            break;
        }
        /* fx-dosfromwin: the waited program ended (or never ran). "Close on
         * exit" closes at once (no early-exit hold: the caller is waiting);
         * otherwise the window stays, "Finished - <name>", until the user
         * closes it, and the status goes with the close. */
        if (waited_mode && !pipe_mode && !waited_done &&
            dosbox_pipe_outcome(autorun_launch_sent,c.state,c.changed,c.exit_status,c.reason,&pipe_status)) {
            waited_done=1;
            fprintf(stderr,"dosbox: waited command ended vm=%u generation=%u exit=0x%x changed=0x%x status=%d close=%u\n",
                    id,generation,(unsigned)c.exit_status,(unsigned)c.changed,(int)pipe_status,(unsigned)window.profile.close_on_exit);
            if (window.profile.close_on_exit) break;
            if (c.state!=CIUKI_DOSVM_STOPPED && !returned_seen) {
                returned_seen=1; loading=0; shown=1; redraw=1;
                struct ciuki_message t;
                snprintf(finished,sizeof(finished),_("Finished - %s"),name);
                frame_title=finished;
                size_t tn=strlen(finished);
                desk_message(&t,DESK_SET_TITLE,8+(unsigned)tn);
                desk_put32(t.data+4,(uint32_t)tn); memcpy(t.data+8,finished,tn);
                if (send_packet(channel,&t)) goto done;
            }
        }
        if (autorun_launch_sent && (c.changed&CIUKI_DOSVM_PROGRAM_RETURNED) && (c.changed&CIUKI_DOSVM_SHELL_READY)) {
            if (!returned_seen) {
                kept_early=dosbox_early_exit(loading,launch_at,now_ms());
                fprintf(stderr,"dosbox: program returned vm=%u generation=%u early=%d\n",id,generation,kept_early);
            }
            if (window.profile.close_on_exit && !kept_early) break;
            if (!returned_seen) {
                returned_seen=1; loading=0; shown=1; redraw=1;
                if (fullscreen) {
                    /* The window stays with the program's last screen: show
                     * it there (the DOS Box's request, not a usage choice). */
                    struct ciuki_dosvm_command leave;
                    command(&leave,id,generation);
                    if (!ciuki_dosvm(CIUKI_DOSVM_FULLSCREEN,&leave)) fullscreen=fullscreen_seen=0;
                }
                if (kept_early) {
                    /* Show the program's text screen (its error message) and
                     * title the window "Finished - <name>", as Windows 98 does. */
                    struct ciuki_message t;
                    snprintf(finished,sizeof(finished),_("Finished - %s"),name);
                    frame_title=finished;
                    size_t n=strlen(finished);
                    desk_message(&t,DESK_SET_TITLE,8+(unsigned)n);
                    desk_put32(t.data+4,(uint32_t)n); memcpy(t.data+8,finished,n);
                    if (send_packet(channel,&t)) goto done;
                    db_notice(&window,_("The program has ended. Read its messages, then close this window."));
                } else db_notice(&window,_("The program has finished. This DOS window will remain open."));
            }
        }
        if ((c.changed&CIUKI_DOSVM_SAVE_FULL) && !save_full_seen) {
            save_full_seen=1;
            /* fx-dosc: a window without a Games title holds the user's own
             * persistent C: (256 MiB journal), not a title's game data. */
            fullscreen_title=game ? _("Game data is full") : _("Drive C: is full");
            if (game) snprintf(fullscreen_notice,sizeof(fullscreen_notice),_("Game data is full (64 MB limit or disk space). Further writes are disabled. Export or reset data in Properties."));
            else snprintf(fullscreen_notice,sizeof(fullscreen_notice),_("Drive C: is full (256 MB limit or disk space). Further writes to C: are disabled."));
            fullscreen_notice_until=now_ms()+8000; notice_painted=0;
            fs_auto.stopped=1;            /* the notice stays readable in the window */
            if (fullscreen) {
                struct ciuki_dosvm_command leave;
                command(&leave,id,generation);
                if (!ciuki_dosvm(CIUKI_DOSVM_FULLSCREEN,&leave)) fullscreen=fullscreen_seen=0;
            }
        }
        if (!(c.changed&CIUKI_DOSVM_FULLSCREEN_REFUSED)) {
            fullscreen_error_seen=0;
            /* The kernel clears only a safely restored watchdog error on
             * a later mode set/store. No unconditional timeout retry loop. */
            fs_auto.watchdog=0;
        }
        else if (c.reason!=fullscreen_error_seen) {
            fullscreen_error_seen=c.reason;
            if (c.reason==ETIMEDOUT) fs_auto.watchdog=1;
            else fs_auto.stopped=1;
            /* Still painted as full screen: the kernel ended the session
             * itself (watchdog, display error); the game keeps running. */
            fullscreen_title=fullscreen_painted ? _("Back in the window") : _("Full screen unavailable");
            snprintf(fullscreen_notice,sizeof(fullscreen_notice),"%s",
                     fullscreen_painted ? dosbox_return_text((int)c.reason) : ciuki_strerror((int)c.reason));
            fullscreen_notice_until=now_ms()+3000;
            notice_painted=0;
        }
        if (fullscreen && !fs_graphics && window.profile.screen==DOSBOX_SCREEN_GRAPHICS) {
            struct ciuki_dosvm_command leave;
            command(&leave,id,generation);
            if (!ciuki_dosvm(CIUKI_DOSVM_FULLSCREEN,&leave)) fullscreen=fullscreen_seen=0;
        }
        int full_start_pending=window.profile.screen==DOSBOX_SCREEN_FULL || window.profile.screen==DOSBOX_SCREEN_EXCLUSIVE;
        if (!fullscreen && !failure && configured && focused && c.state==CIUKI_DOSVM_RUNNING && !returned_seen && !pipe_mode &&
            window.profile.screen!=DOSBOX_SCREEN_WINDOW && (full_start_pending || (!loading && fs_graphics)) &&
            (full_start_pending || ((!typed_length || autorun_launch_sent) && autorun_next>=autorun_count)) &&
            !window.properties && !window.ask && !window.offer && !window.font_menu && !window.marking && !dos_clip_marking() && !dos_clip_pasting() &&
            !fs_auto.refused && !fs_auto.stopped && !fs_auto.watchdog && fs_auto.entries<DOSBOX_AUTO_ENTRIES && now_ms()>=fs_auto.next_at) {
            fs_auto.next_at=now_ms()+DOSBOX_AUTO_RETRY_MS;
            int entered=fullscreen_enter(id,generation);
            if (entered==-1) {
                if (!fs_auto.busy_until) fs_auto.busy_until=now_ms()+DOSBOX_AUTO_BUSY_MS;
                else if (now_ms()>=fs_auto.busy_until) entered=-2;
            } else fs_auto.busy_until=0;
            if (entered>0) {
                fs_auto.entries++; fullscreen=fullscreen_seen=1;
                fprintf(stderr,"dosbox: fullscreen auto vm=%u generation=%u usage=%s graphics=%d result=entered\n",
                        id,generation,dosbox_usage_name(window.profile.screen),fs_graphics);
            } else if (entered==0 || entered==-2) {
                int error=entered ? errno : 0;
                fs_auto.refused=1;
                fprintf(stderr,"dosbox: fullscreen auto vm=%u generation=%u usage=%s graphics=%d result=refused error=%d continuation=windowed\n",
                        id,generation,dosbox_usage_name(window.profile.screen),fs_graphics,error);
            }
        }
        if (ask_aborted && !failure) {
            /* fx-openwith round 3: the user left the "?" prompt; nothing was typed. A window stays at its DOS prompt
             * ("Launch cancelled." is its notice); a caller waiting for the program gets "did not run" at once
             * and "Close on exit" closes the window. */
            ask_aborted=0;
            if (waited_mode) {
                pipe_status=-ECANCELED; waited_done=1;
                if (window.profile.close_on_exit) break;
            }
        }
        if (autorun_cancelled && !failure) {
            /* fx-instexit: the command was not typed (autorun_step). A caller
             * waiting for the program gets the reason at once (ENOTDIR; the
             * agent's "did not run" exit code), as when the program is not
             * found, and "Close on exit" closes the window; any other window
             * leaves its start panel and says so. */
            if (fullscreen) {
                struct ciuki_dosvm_command leave;
                command(&leave,id,generation);
                if (!ciuki_dosvm(CIUKI_DOSVM_FULLSCREEN,&leave)) fullscreen=fullscreen_seen=0;
            }
            if (pipe_mode || waited_mode) {
                pipe_status=-ENOTDIR; waited_done=1;
                if (pipe_mode || window.profile.close_on_exit) break;
            }
            failure = _("Program did not start");
            snprintf(detail, sizeof(detail), "%s", _("The DOS working directory could not be entered. Launch cancelled."));
            result = 1;
            goto panel;
        }
        if (fullscreen) {
            /* Full-screen usage starts before the command, so its launcher
             * continues here while the window renderer is bypassed. */
            if (c.state==CIUKI_DOSVM_RUNNING && autorun_next<autorun_count && focused &&
                !window.properties && !window.ask && !window.offer && !window.font_menu && !window.marking && !dos_clip_marking() && !dos_clip_pasting()) {
                if (!autorun_at) autorun_at=now_ms();
                if (autorun_step(id,generation,focused,!!(c.changed&CIUKI_DOSVM_SHELL_READY))) goto done;
                if (autorun_launch_sent && !launch_at) {
                    launch_at=now_ms();
                    if (policy_run!=launch_run) { policy_run=launch_run; if (send_policy(channel,&window.profile)) goto done; }
                }
            }
            if (!fullscreen_painted && configured) {
                dosbox_panel(&canvas,name,icon,NULL,_("Running full screen — Alt+Enter to return"),0);
                desk_message(&m,DESK_DAMAGE,20);
                desk_put32(m.data+12,CIUKI_DOSVM_WIDTH); desk_put32(m.data+16,CIUKI_DOSVM_HEIGHT);
                if (send_packet(channel,&m)) goto done;
                fullscreen_painted=1;
            }
            continue;
        }
        if (fullscreen_painted) {
            fullscreen_painted=0; redraw=1;
            if (loading) { panel_redraw=1; panel_sent=0; }
        }
        if (c.state == CIUKI_DOSVM_STOPPED) {
            if (shown && !dosbox_stop_reported(c.reason) && window.profile.close_on_exit) break;
            if (shown && !dosbox_stop_reported(c.reason)) {
                /* The shell ended through EXIT (control port, reason EXIT) with
                 * "Close on exit" off: Windows 98 keeps the window and titles it
                 * "Finished - <name>". */
                snprintf(finished,sizeof(finished),_("Finished - %s"),name);
                frame_title=finished;
                if (!c.reason) {
                    struct ciuki_message t;
                    size_t n=strlen(finished);
                    desk_message(&t,DESK_SET_TITLE,8+(unsigned)n);
                    desk_put32(t.data+4,(uint32_t)n); memcpy(t.data+8,finished,n);
                    if (send_packet(channel,&t)) goto done;
                }
                failure=_("The DOS session has ended");
                snprintf(detail,sizeof(detail),_("Close this window when you have finished reading it."));
                result=0; goto panel;
            }
            failure = shown ? _("The DOS session stopped") : c.reason == 4 ? _("Startup timed out") : _("Unable to start");
            snprintf(detail, sizeof(detail), "%s", c.name[0] ? c.name : shown ?
                     _("The program stopped with an error. Close this window.") : _("Close this window and try again."));
            result = 1;
            goto panel;
        }
        if (configured && now_ms()<fullscreen_notice_until) {
            if (!notice_painted) {
                dosbox_panel_framed(&canvas,name,name,icon,fullscreen_title,fullscreen_notice,0);
                desk_message(&m,DESK_DAMAGE,20);
                desk_put32(m.data+12,CIUKI_DOSVM_WIDTH); desk_put32(m.data+16,CIUKI_DOSVM_HEIGHT);
                if (send_packet(channel,&m)) goto done;
                notice_painted=1;
            }
            continue;
        }
        if (notice_painted) {
            notice_painted=0; redraw=1; panel_sent=0;
            if (loading) panel_redraw=1;
        }
        if (polled_launch && (c.changed & CIUKI_DOSVM_LAUNCH_FAILED)) {
            failure = _("Program did not start");
            snprintf(detail, sizeof(detail), "%s", c.name[0] ? c.name : _("Check the program name and its files."));
            result = 1;
            goto panel;
        }
        if (c.state == CIUKI_DOSVM_RUNNING && autorun_next < autorun_count && !window.properties && !window.ask && !window.offer && !window.font_menu && !window.marking && !dos_clip_marking() && !dos_clip_pasting() &&
            (!full_start_pending || fs_auto.refused || fs_auto.stopped || fs_auto.watchdog || fs_auto.entries>=DOSBOX_AUTO_ENTRIES)) {
            if (!autorun_at) autorun_at = now_ms();
            if (autorun_step(id, generation, focused, !!(c.changed&CIUKI_DOSVM_SHELL_READY))) {
                failure = _("Unable to start");
                snprintf(detail, sizeof(detail), "%s", errno==EBUSY ? _("A COM or LPT port is in use. Check Game properties.") : ciuki_strerror(errno));
                result = 1;
                goto panel;
            }
        }
        if (autorun_launch_sent && !launch_at) {
            launch_at = now_ms();
            /* fx-pif: Run minimised: the program's command is in; minimise now. */
            if (policy_run != launch_run) { policy_run = launch_run; if (send_policy(channel, &window.profile)) goto done; }
        }
        if (loading && polled_launch && (c.changed & CIUKI_DOSVM_VIDEO_READY)) {
            loading = 0; shown = 1;
        }
        if (loading && launch_at && now_ms() - launch_at > 60000) {
            if (c.state == CIUKI_DOSVM_RUNNING) {
                /* A Windows 98 DOS box has no startup cutoff: a program that
                 * prepares for a long time (a batch copy, a slow loader) keeps
                 * its window. Show the session; a later frame or full-screen
                 * request is handled as usual. */
                fprintf(stderr,"dosbox: startup reveal vm=%u generation=%u waited_ms=%u\n",
                        (unsigned)id,(unsigned)generation,(unsigned)(now_ms()-launch_at));
                loading = 0; shown = 1; redraw = 1;
            } else {
                failure = _("Startup timed out");
                snprintf(detail, sizeof(detail), _("The program has not displayed a frame."));
                result = 1;
            }
        }
        if (loading) goto panel;
        int paste_error=dos_clip_error();
        if(paste_error)db_notice(&window,paste_error==-EILSEQ ? _("Paste stopped: text or the guest code page changed.") : _("Paste stopped. Clipboard input could not be delivered."));
        if(areatest_mode && configured && window.properties) {
            static int observed_page=-1;
            if(observed_page!=window.page) {
                observed_page=window.page;
                fprintf(stderr,"[dosbox] areatest pid=%u page=%d conventional=%u ems=%u xms=%u dpmi=%u screen=%u quickedit=%u\n",(unsigned)getpid(),window.page,
                    window.draft.conventional,window.draft.ems,window.draft.xms,window.draft.dpmi,window.draft.screen,window.draft.quickedit);
            }
        }
        if (configured && (redraw || window.dirty || (video_events&CIUKI_DOSVM_EVENT_VIDEO))) {
            command(&c, id, generation);
            c.presentation.redraw=redraw;
            c.presentation.flags=precise_rows ? CIUKI_DOSVM_PRESENT_SCANLINES : 0;
            int error=dos_clip_marking() ? 0 : ciuki_dosvm(CIUKI_DOSVM_PRESENT_BANDS, &c);
            if (error && errno==EINVAL && precise_rows) {
                /* Older kernels retain the original eight-line protocol. */
                precise_rows=0;command(&c,id,generation);c.presentation.redraw=redraw;
                error=ciuki_dosvm(CIUKI_DOSVM_PRESENT_BANDS,&c);
            }
            if (error) {
                if (errno == ESRCH) break;
                goto done;
            }
            if (c.changed || window.dirty || redraw) {
                uint32_t source_rows[15]={0}, damage_rows[15]={0};
                int full=redraw || window.dirty;
                if (precise_rows) memcpy(source_rows,c.scanlines.bits,sizeof(source_rows));
                else {
                    uint64_t bands=c.presentation.bands[0]|((uint64_t)c.presentation.bands[1]<<32);
                    for (unsigned y=0;y<480;y++) if (bands&(1ull<<(y/8))) source_rows[y/32]|=1u<<(y%32);
                }
                window.text_diff=!fs_graphics;
                db_paint_rows(&window,&canvas,text_source(id,generation,guest),full ? NULL : source_rows,damage_rows);
                if (full) for (unsigned y=0;y<480;y++) damage_rows[y/32]|=1u<<(y%32);
                int sent=0;
                for (unsigned y=0;y<480;) {
                    if (!(damage_rows[y/32]&(1u<<(y%32)))) { y++; continue; }
                    unsigned first=y++;
                    while (y<480 && (damage_rows[y/32]&(1u<<(y%32)))) y++;
                    desk_message(&m,DESK_DAMAGE,20); desk_put32(m.data+8,first);
                    desk_put32(m.data+12,640); desk_put32(m.data+16,y-first);
                    if (send_packet(channel,&m)) goto done;
                    sent=1;
                }
                if (sent && ack_supported && ack_wait) ack_ahead++;
                else if (sent && ack_supported) {
                    if (!++ack_serial) ack_serial=1;
                    desk_message(&m,DESK_GFX_FRAME,64); desk_put32(m.data+4,ack_serial);
                    if (send_packet(channel,&m)) goto done;
                    ack_wait=ack_serial; ack_until=now_ms()+DOSBOX_ACK_MS; ack_ahead=0;
                }
            }
            redraw=0;
        }
        continue;
panel:
        if (configured && (failure ? !failure_painted : !panel_sent || now_ms() - panel_at >= DOSBOX_PULSE_MS)) {
            struct du_rect damage={0,0,CIUKI_DOSVM_WIDTH,CIUKI_DOSVM_HEIGHT};
            if (failure || panel_redraw) {
                if (failure && shown) dosbox_panel_framed(&canvas, frame_title, name, icon, failure, detail, now_ms() - started);
                else dosbox_panel(&canvas, name, icon, failure, detail, now_ms() - started);
                panel_redraw=0;
            } else if (panel_sent) damage=dosbox_panel_pulse(&canvas,now_ms()-started);
            desk_message(&m, DESK_DAMAGE, 20);
            desk_put32(m.data + 4, damage.x); desk_put32(m.data + 8, damage.y);
            desk_put32(m.data + 12, damage.w); desk_put32(m.data + 16, damage.h);
            if (send_packet(channel, &m)) goto done;
            panel_at = now_ms();
            panel_sent=1;
            if (failure) failure_painted = 1;
        }
        if (failure && pipe_mode) goto done;   /* fx-bc-dospipe: nobody reads this window; the status says why */
        if (failure) {
            struct pollfd fd={channel,POLLIN,0};
            int r=poll(&fd,1,-1);
            if ((r<0 && errno!=EINTR) || (fd.revents&POLLNVAL)) goto done;
        }
    }
    if (!failure) result = 0;
done:
    if (id && db_remember_view(&window))
        fprintf(stderr,"dosbox: cannot save window settings: %s\n",strerror(errno));
    dos_clip_destroy();
    command(&c, id, generation);
    if (id && ciuki_dosvm(CIUKI_DOSVM_CLOSE, &c) && (window.profile.warn || errno!=EBUSY)) result = 1;
    pipe_report(channel);
    if (pipe_mode || waited_mode) result = pipe_status>=0 ? (pipe_status&255) : 255;
    desk_message(&m, DESK_CLOSE, 4); send_packet(channel, &m);
    if (vm_surface>=0) close(vm_surface);
    close(surface); close(channel);
    return result;
abandon:
    /* Closed while CREATE runs: leave now. Process exit ends the worker's
     * call; the kernel sees the owner stopping, cancels the creation (EINTR)
     * and releases the VM it may have created (owner-gone). */
    if (pipe_mode || waited_mode) { pipe_status=-EINTR; pipe_report(channel); }
    desk_message(&m, DESK_CLOSE, 4); send_packet(channel, &m);
    close(surface); close(channel);
    return result;
}
