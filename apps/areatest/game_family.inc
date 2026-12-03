/* Launch family accounting. SPDX-License-Identifier: MIT */
static int family_has(const struct app *a, uint32_t pid)
{
    for (unsigned i = 0; pid && i < a->family_count; i++) if (a->family[i] == pid) return 1;
    return 0;
}
/* Adds the running descendants of the family (a member, once seen, stays:
 * a child keeps belonging to the launch after its parent exits). Returns
 * the members still running, or -1 when the process list is unavailable
 * or the launch cannot be tracked completely. Never silently omit a child. */
static int family_refresh(struct app *a)
{
    int n; const struct ciuki_proc_record *r = process_list(&n);
    if (n < 0) return -1;
    for (int added = 1; added;) {
        added = 0;
        for (int i = 0; i < n; i++)
            if (!family_has(a, r[i].pid) && family_has(a, r[i].ppid)) {
                if (a->family_count == FAMILY_MAX) return -1;
                a->family[a->family_count++] = r[i].pid; added = 1;
            }
    }
    int live = 0;
    for (int i = 0; i < n; i++) live += r[i].state == CIUKI_PROC_LIVE && family_has(a, r[i].pid);
    return live;
}
