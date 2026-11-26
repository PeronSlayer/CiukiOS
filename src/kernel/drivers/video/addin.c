/* 3D add-in boards: the declarative table and the kernel's dispatchers
 * (ciuki/display_addin.h; display-driver-model.md DM12, fx-integfix6).
 * Generic callers (init, the presenter, DOS full screen, power, process
 * teardown, the render3d transport) reach a board only through these
 * functions; the table lists each family's descriptor, as registry.c
 * lists the display drivers.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/display_addin.h>
extern const struct display_addin voodoo_addin; /* declarative registration */
struct entry { const struct display_addin *builtin; };
static const struct entry entries[] = {
    {.builtin=&voodoo_addin},
};
void display_addin_boot(void)
{
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++)
        if (entries[i].builtin->boot) entries[i].builtin->boot();
}
/* A board's client runs in the calling thread under the board's own lock,
 * never on the display worker; its token is checked before the display
 * service's wire validation. */
bool display_addin_route(struct proc_thread *t, struct ciuki_w32_render3d_args *a, uint32_t *result)
{
    if (a->action!=CIUKI_R3D_DRM) return false;
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++) {
        const struct display_addin *d=entries[i].builtin;
        if (!d->token || a->token!=d->token) continue;
        *result=0;
        if (!d->call) { a->error=ENODEV; return true; }
        if (a->result || a->error || (a->bytes && (!a->address || (uint64_t)a->address+a->bytes>UINT32_MAX))) {
            a->error=EINVAL; return true;
        }
        *result=d->call(t,a);
        return true;
    }
    return false;
}
void display_addin_process_exit(struct process *p)
{
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++)
        if (entries[i].builtin->process_exit) entries[i].builtin->process_exit(p);
}
void display_addin_display_event(uint32_t pid, const char *reason)
{
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++)
        if (entries[i].builtin->display_event) entries[i].builtin->display_event(pid,reason);
}
void display_addin_power_down(void)
{
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++)
        if (entries[i].builtin->power_down) entries[i].builtin->power_down();
}
