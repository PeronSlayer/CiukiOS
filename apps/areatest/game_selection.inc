/* Game window selection. SPDX-License-Identifier: MIT */
/* A window of the game whose title starts with `prefix` (case ignored). */
static int game_titled(struct app *a, const char *prefix, struct opened *o)
{
    if (windows(a) <= 0) return -ENOENT;
    (void)family_refresh(a);
    size_t k = strlen(prefix);
    for (unsigned i = 0; i < a->list_count; i++) {
        const struct win *r = &a->rows[i];
        if (family_has(a, r->pid) && !(r->flags & (DESK_WINDOW_HIDDEN|DESK_WINDOW_MINIMIZED)) &&
            !strncasecmp(r->title, prefix, k)) { o->window = r->id; o->pid = r->pid; return 0; }
    }
    return -ENOENT;
}
/* The launcher was identified before New Game exposed the engine's
 * identically titled window. Never replace its identity during Quit. */
static int game_launcher(struct app *a, struct opened *o)
{
    if (!o->launcher_window || windows(a)<=0) return -ENOENT;
    (void)family_refresh(a);
    for (unsigned i=0;i<a->list_count;i++) {
        const struct win *r=&a->rows[i];
        if (r->id==o->launcher_window && r->pid==o->launcher_pid && family_has(a,r->pid) &&
            !(r->flags & (DESK_WINDOW_HIDDEN|DESK_WINDOW_MINIMIZED)) && !strcasecmp(r->title,"Half-Life")) {
            o->window=r->id; o->pid=r->pid; return 0;
        }
    }
    return -ENOENT;
}
