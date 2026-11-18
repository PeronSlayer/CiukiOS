/* SPDX-License-Identifier: MIT
 * fx-sessionend: the texts and controls of the session-end card for one
 * state of the desktop's phase (session_screen.h). Pure: no desktop state.
 *
 * Sources (docs/validation/fx-sessionend.md): the not-responding text and
 * End Now / Cancel follow Windows XP's End Program dialog at log off and
 * shut down; the DOS question is Windows 98's "cannot shut down this
 * program automatically" (unchanged text, Yes / No); Force and Cancel are
 * the existing "Some programs are still running" choices. Whole sentences
 * per action (fx-l10n: no verb fragments). */
#include "session_screen.h"
#include "l10n.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

/* Set 1 scan codes of the letters (US positions; the access keys are the
 * letters the label marks, as label_key in shell.c reads them). */
static const unsigned char letter_scan[26] = {
    0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
    0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c };
unsigned desk_sescreen_label(const char *label, char *out, size_t bytes)
{
    unsigned key = 0; size_t n = 0;
    for (const char *p = label; *p && n + 1 < bytes; p++) {
        if (*p == '&' && p[1] && p[1] != '&') {
            int c = tolower((unsigned char)p[1]);
            if (!key && c >= 'a' && c <= 'z') key = letter_scan[c - 'a'];
            continue;
        }
        if (*p == '&') p++;
        out[n++] = *p;
    }
    if (bytes) out[n] = 0;
    return key;
}
static void button(struct lui_session *s, int id, const char *label, int primary)
{
    if (s->buttons >= LUI_SE_BUTTONS) return;
    s->button[s->buttons].id = id; s->button[s->buttons].primary = primary;
    s->button[s->buttons].key = desk_sescreen_label(label, s->button[s->buttons].label, sizeof(s->button[0].label));
    s->buttons++;
}
void desk_sescreen_compose(const struct desk_se_facts *f, struct lui_session *s)
{
    memset(s, 0, sizeof(*s));
    s->action = f->action == 3 ? LUI_SE_LOGOFF : f->action == 2 ? LUI_SE_SHUTDOWN : LUI_SE_RESTART;
    s->safe = f->safe; s->cancel = -1;
    const char *name = f->name && f->name[0] ? f->name : NULL;
    unsigned done = f->done < f->total ? f->done : f->total;
    switch (f->phase) {
    case DESK_SE_QUERY:
        if (f->total && name)
            snprintf(s->body, sizeof(s->body), _("Closing programs: %u of %u.\nWaiting for %s."), done + 1 <= f->total ? done + 1 : f->total, f->total, name);
        else snprintf(s->body, sizeof(s->body), "%s", _("Closing programs..."));
        s->done = done; s->total = f->total;
        break;
    case DESK_SE_HUNG:
        snprintf(s->body, sizeof(s->body), _("%s is not responding.\nTo return to CiukiOS and check the status of the program, click Cancel. "
                 "If you end the program now, you will lose any unsaved information in it. To end the program now, click End Now."),
                 name ? name : _("This program"));
        button(s, DESK_SE_END_NOW, _("&End Now"), 0);
        button(s, DESK_SE_CANCEL, _("Cancel"), 1);
        s->focus = 1; s->cancel = DESK_SE_CANCEL;   /* Cancel is the default: Enter keeps the program */
        break;
    case DESK_SE_DOS:
        snprintf(s->body, sizeof(s->body), "%s\n%s", name ? name : _("Program"),
                 _("CiukiOS cannot shut down this program automatically. It is recommended that you quit this program with its quit or exit command.\n\n"
                   "If you close it now, you will lose any unsaved information in this program. Do you want to close it now?"));
        button(s, DESK_SE_YES, _("&Yes"), 0);
        button(s, DESK_SE_NO, _("&No"), 1);
        s->focus = 1; s->cancel = DESK_SE_NO;
        break;
    case DESK_SE_VETO:
        snprintf(s->title, sizeof(s->title), "%s", f->action == 3 ? _("Log off cancelled") :
                 f->action == 2 ? _("Shut down cancelled") : _("Restart cancelled"));
        if (f->action == 3) snprintf(s->body, sizeof(s->body), _("%s cancelled the log off. Your programs are still running."), name ? name : _("A program"));
        else if (f->action == 2) snprintf(s->body, sizeof(s->body), _("%s cancelled the shutdown. Your programs are still running."), name ? name : _("A program"));
        else snprintf(s->body, sizeof(s->body), _("%s cancelled the restart. Your programs are still running."), name ? name : _("A program"));
        button(s, DESK_SE_OK, "OK", 1);
        s->cancel = DESK_SE_OK;
        break;
    case DESK_SE_CLOSING:
        if (f->action == 4) snprintf(s->body, sizeof(s->body), "%s", _("Preparing to run CiukiDOS mode...\nClosing programs and virtual machines."));
        else if (name && f->total)
            snprintf(s->body, sizeof(s->body), _("Closing programs and virtual machines: %u of %u closed.\nWaiting for %s."), done, f->total, name);
        else snprintf(s->body, sizeof(s->body), "%s", _("Closing programs and virtual machines."));
        s->done = done; s->total = f->total;
        if (f->cancelable) { button(s, DESK_SE_CANCEL, _("Cancel"), 0); s->cancel = DESK_SE_CANCEL; }
        break;
    case DESK_SE_SAVING:
        /* The same sentence LOGON's Logging off screen continues with. */
        snprintf(s->body, sizeof(s->body), "%s", _("Saving your settings and closing your programs."));
        if (f->cancelable) s->cancel = DESK_SE_CANCEL;   /* Esc, as before; no button: LOGON's screen follows */
        break;
    case DESK_SE_BUSY:
        snprintf(s->body, sizeof(s->body), "%s", f->text ? f->text : "");
        button(s, DESK_SE_FORCE_NOW, _("&Force"), 0);
        if (f->cancelable) { button(s, DESK_SE_CANCEL, _("Cancel"), 1); s->focus = 1; s->cancel = DESK_SE_CANCEL; }
        break;
    case DESK_SE_FORCE: {
        /* Its texts open with "Shutting down...", which the title already says. */
        const char *t = f->text ? f->text : "", *nl = strchr(t, '\n');
        snprintf(s->body, sizeof(s->body), "%s", nl ? nl + 1 : t);
        break;
    }
    default:   /* DESK_SE_DONE */
        if (f->stopped) snprintf(s->title, sizeof(s->title), "%s", _("It is now safe to turn off your computer"));
        snprintf(s->body, sizeof(s->body), "%s", f->text ? f->text : "");
        break;
    }
}
