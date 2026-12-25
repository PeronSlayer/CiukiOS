/* fx-bc-net7 (AX-14): the Script page of a script's Properties (.vbs, .js).
 * Windows Script Host keeps a script's own Timeout and DisplayLogo in a .wsh
 * settings file "created in the same directory as the original script" when
 * the user changes them on the Script tab and clicks OK or Apply (IIS 4.0 WSH
 * overview; Microsoft "Setting and Customizing Script Properties (.wsh)").
 * The file is shared with wscript/cscript through sdk/win32/wsh_ini.h; Path=
 * holds the script's Windows spelling (C:\..., X:\... for /mnt/x).
 * Included by app.c. SPDX-License-Identifier: MIT */
#include "../../sdk/win32/wsh_ini.h"
#include "../../sdk/libreg/extfold.h"   /* fx-f9update round 5: extensions by the registry's folding */
#define PROPERTY_SCRIPT 440               /* slots 8-12: Stop, Seconds label, seconds, logo, Reset */
#define PROPERTY_SCRIPT_SLOT 8u
#define PROPERTY_SCRIPT_LAST (PROPERTY_SCRIPT+4)
#define SCRIPT_WSH_MAX 8192u
static struct du_item script_pages[] = {{.text={N_("General")}}, {.text={N_("Script")}}};

static int script_path(const char *path)
{
    /* fx-f9update round 5: the registry's folding (sdk/libreg/extfold.h), as HKCR\.vbs and HKCR\.js resolve it */
    const char *ext = ciuki_reg_extension(path);
    return ext && !strchr(ext, '\\') && (ciuki_reg_name_is(ext, "vbs") || ciuki_reg_name_is(ext, "js"));
}
/* The whole companion file through the Files VFS: 0 with *length bytes,
 * -ENOENT when there is none, or another -errno. */
static int script_read(const struct fm_vfs *f, const char *path, char *out, unsigned cap, unsigned *length)
{
    *length = 0;
    if (!f->open || !f->read || !f->close) return -ENOSYS;
    int fd = f->open(f->ctx, path, 0);
    if (fd < 0) return fd;
    int r = 0;
    for (;;) {
        if (*length == cap) { r = -EFBIG; break; }
        int n = f->read(f->ctx, fd, out + *length, cap - *length);
        if (n < 0) { r = n; break; }
        if (!n) break;
        *length += (unsigned)n;
    }
    f->close(f->ctx, fd);
    return r;
}
/* Worker thread (property_prepare): the current settings, defaults without a
 * .wsh (no time limit, logo shown). */
static void script_prepare(struct files_app *a, const char *path)
{
    a->property_have_script = script_path(path);
    a->property_script_timeout = 0; a->property_script_logo = 1;
    if (!a->property_have_script) return;
    char companion[FM_PATH]; unsigned length;
    char *text = malloc(SCRIPT_WSH_MAX);
    struct ciuki_wsh_settings s;
    if (text && ciuki_wsh_companion(path, companion, sizeof(companion)) &&
        !script_read(&a->model.fs, companion, text, SCRIPT_WSH_MAX, &length) && !ciuki_wsh_parse(text, length, &s)) {
        if (s.has_timeout) a->property_script_timeout = s.timeout;
        if (s.has_logo) a->property_script_logo = s.logo;
    }
    free(text);
}
static void script_controls(struct files_app *a)
{
    struct du_widget *w = du_property_control(a->ui, PROPERTY_SCRIPT_SLOT, DU_CHECKBOX, PROPERTY_SCRIPT,
        (struct du_rect){24, 52, 472, 22}, C_("dialog:files-prop-script", "&Stop script after specified number of seconds:"));
    w->value = a->property_script_timeout > 0;
    w = du_property_control(a->ui, PROPERTY_SCRIPT_SLOT + 1, DU_LABEL, PROPERTY_SCRIPT + 1, (struct du_rect){48, 84, 80, 20},
                            C_("dialog:files-prop-script", "Seconds:"));
    w->disabled = a->property_script_timeout <= 0;
    char seconds[8]; snprintf(seconds, sizeof(seconds), "%ld", a->property_script_timeout > 0 ? a->property_script_timeout : 10L);
    w = du_property_control(a->ui, PROPERTY_SCRIPT_SLOT + 2, DU_EDIT, PROPERTY_SCRIPT + 2, (struct du_rect){132, 80, 80, 23}, seconds);
    w->disabled = a->property_script_timeout <= 0;
    w = du_property_control(a->ui, PROPERTY_SCRIPT_SLOT + 3, DU_CHECKBOX, PROPERTY_SCRIPT + 3, (struct du_rect){24, 120, 472, 22},
        C_("dialog:files-prop-script", "&Display logo when script executed in command console"));
    w->value = a->property_script_logo;
    du_property_control(a->ui, PROPERTY_SCRIPT_SLOT + 4, DU_BUTTON, PROPERTY_SCRIPT_LAST, (struct du_rect){24, 168, 150, 25},
                        C_("dialog:files-prop-script", "&Reset to Default"));
}
static void script_changed(struct du_ui *u, const struct du_event *e)
{
    struct du_widget *items = u->dialog.items;
    if (e->type == DU_EV_ACTIVATE && e->id == PROPERTY_SCRIPT_LAST) {
        items[PROPERTY_SCRIPT_SLOT].value = 0; items[PROPERTY_SCRIPT_SLOT + 3].value = 1;
        du_set_text(&items[PROPERTY_SCRIPT_SLOT + 2], "10");
        items[2].disabled = 0;
    }
    items[PROPERTY_SCRIPT_SLOT + 1].disabled = items[PROPERTY_SCRIPT_SLOT + 2].disabled = !items[PROPERTY_SCRIPT_SLOT].value;
    du_invalidate(u, u->dialog.box);
}
/* Write script.wsh atomically, keeping lines it does not own. */
static int script_save(struct files_app *a, const char *path, long timeout, int logo)
{
    const struct fm_vfs *f = &a->model.fs;
    if (!f->open || !f->write || !f->sync || !f->close || !f->rename || !f->unlink) return -ENOSYS;
    char companion[FM_PATH], temporary[FM_PATH]; unsigned length = 0;
    struct ciuki_wsh_settings s = {.timeout = timeout, .logo = logo};
    if (!ciuki_wsh_companion(path, companion, sizeof(companion)) || fm_display_path(s.path, path) ||
        strlen(s.path) >= sizeof(s.path)) return -ENAMETOOLONG;
    char *old = malloc(SCRIPT_WSH_MAX), *out = malloc(SCRIPT_WSH_MAX + 512), *scratch = malloc(SCRIPT_WSH_MAX + 512);
    int r = old && out && scratch ? script_read(f, companion, old, SCRIPT_WSH_MAX, &length) : -ENOMEM;
    if (r == -ENOENT) r = 0, length = 0;
    struct ciuki_wsh_settings previous;
    /* BatchMode is not on the page (//B); keep the file's own value. */
    if (!r && length && !ciuki_wsh_parse(old, length, &previous) && previous.has_batch) s.batch = previous.batch;
    size_t n = r ? 0 : ciuki_wsh_format(old, length, &s, out, scratch, SCRIPT_WSH_MAX + 512);
    if (!r && !n) r = -EINVAL;
    int fd = -EEXIST;
    for (unsigned k = 0; !r && k < 1000 && fd == -EEXIST; k++) {
        snprintf(temporary, sizeof(temporary), "%s.%u.new", companion, k);
        fd = f->open(f->ctx, temporary, 1);
    }
    if (!r && fd < 0) r = fd;
    if (!r) {
        for (size_t at = 0; !r && at < n;) {
            int w = f->write(f->ctx, fd, out + at, (unsigned)(n - at));
            if (w <= 0) r = w ? w : -EIO; else at += (size_t)w;
        }
        if (!r) r = f->sync(f->ctx, fd);
        int c = f->close(f->ctx, fd); if (!r) r = c;
        if (!r) r = f->rename(f->ctx, temporary, companion);
        if (r) f->unlink(f->ctx, temporary);
    }
    free(old); free(out); free(scratch);
    return r;
}
/* Apply: 0 nothing to do or saved, 1 invalid seconds (the sheet stays open
 * under a message box it owns, fx-nestdlg), or -errno. */
static int script_accept(struct files_app *a, struct du_ui *u)
{
    struct du_widget *items = u->dialog.items;
    long timeout = 0; int logo = items[PROPERTY_SCRIPT_SLOT + 3].value != 0;
    if (items[PROPERTY_SCRIPT_SLOT].value && (!ciuki_wsh_number(items[PROPERTY_SCRIPT_SLOT + 2].text, CIUKI_WSH_TIMEOUT_MAX, &timeout) || !timeout)) {
        return du_dialog_problem(u, DU_DLG_ICON_WARNING, "%s", _("Enter a number of seconds from 1 to 32767."));
    }
    if (timeout == a->property_script_timeout && logo == a->property_script_logo) return 0;
    int r = script_save(a, a->job.sources[0], timeout, logo);
    if (!r) { a->property_script_timeout = timeout; a->property_script_logo = logo; }
    return r;
}
