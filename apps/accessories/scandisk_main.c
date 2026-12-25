/* SPDX-License-Identifier: MIT
 * /Programs/scandisk: ScanDisk (desktop client).
 * Usage: scandisk [--channel-fd=N] [--test=scandisk] [--preview] [--noninteractive] [drive ...]
 * fx-win16beta round 3: the process ends with Windows 98 ScanDisk's exit code (Resource Kit ch. 10, Table 10.7), which
 * a caller waiting for it reads (the Win16 SHELL.401 SHCheckDrive, sdk/win16/ui/win98api.c; "start /w scandskw"). */
#include "scandisk.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct scandisk_main { struct du_window window; struct du_ui ui; struct scandisk_app app; };
static void quit(void *host) { du_window_close(&((struct scandisk_main *)host)->window); }
static int close_request(struct du_window *w,void *ctx)
{ (void)w; return scandisk_close_request(&((struct scandisk_main *)ctx)->app); }
int main(int argc, char **argv)
{
    struct scandisk_options o;
    /* Table 10.7: invalid parameters end the check with an error (FFh), insufficient memory with FBh */
    if (scandisk_arguments(argc, argv, &o)) return 0xff;
    struct scandisk_main *m = calloc(1, sizeof(*m));
    if (!m) return 0xfb;
    if (du_window_open(&m->window, &m->ui, o.channel, SD_W, SD_H, o.preview ? _("ScanDisk (Preview)") : "ScanDisk")) {
        fprintf(stderr, "scandisk: desktop connection failed: %s\n", strerror(errno)); free(m); return 0xff;
    }
    m->app.preview = o.preview; m->app.test = o.test; m->app.quit = quit; m->app.host = m;
    m->app.noninteractive = o.noninteractive; m->app.requested = o.drives;
    m->window.close_request=close_request; m->window.user=m;
    scandisk_attach(&m->app, &m->ui, -1);
    if (o.test) du_window_move(&m->window, 24, 48);
    int r = du_run(&m->window, NULL, NULL);
    int code = r < 0 && !m->app.checked && !m->app.unchecked ? 0xff : scandisk_exit_code(&m->app);
    fprintf(stderr, "[scandisk] window exit code=%d checked=%u unchecked=%u missing=%#x\n", code, m->app.checked,
            m->app.unchecked, (unsigned)m->app.missing);
    scandisk_destroy(&m->app); du_window_destroy(&m->window); free(m);
    return code;
}
