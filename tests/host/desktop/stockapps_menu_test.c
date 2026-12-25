/* SPDX-License-Identifier: MIT -- actual shell census of the Worms shortcut. */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/desktop/customize.h"
#include "../../../apps/areatest/model.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const uint32_t *store_icon(const char *name, unsigned size)
{ return du_icon_argb(du_icon_name(name), size); }
int main(int argc, char **argv)
{
    assert(argc == 3 && !du_file_icons_root(argv[1]));
    int generic = !strcmp(argv[2], "generic");
    static struct desktop d;
    fake_reset(); desk_init(&d, &fake_ops, 1024, 768);
    d.icon = store_icon; desk_shell_enable(&d);
    struct sh_folder_snapshot *s = calloc(1, sizeof(*s)); assert(s);
    s->native_seeded = 1; s->folders_count = SH_ROOTS; s->count = 1;
    struct sh_folder_item *e = &s->entries[0];
    e->parent = SH_ROOT_PROGRAMS; e->folder = -1;
    strcpy(e->label, "Read Me"); strcpy(e->path, "/Read Me.lnk"); strcpy(e->icon, "program:write");
    struct du_icon_source source;
    /* This is the snapshot worker's own-icon decision, using the real
     * shortcut and target PE. The menu must draw it over its generic name. */
    e->own_icon = du_file_icon_resolve(e->path, 0, &source) > 0;
    d.sh.custom = s;
    char row[DESK_AT_PAYLOAD_MAX + 1];
    assert(desk_shell_areatest_menu(&d, SH_MENU_PROGRAMS, 0, row, sizeof(row)) == 1);
    assert(!strncmp(row, "Read Me\t", 8));
    printf("CENSUS %s\n", row);
    assert(strstr(row, generic ? "\tgeneric" : "\town"));
    struct at_menu_census *census = calloc(1, sizeof(*census)); assert(census);
    assert(at_menu_census_row(census, SH_MENU_PROGRAMS, row, 0, 0) ==
           (generic ? AT_MENU_ROW_GENERIC : AT_MENU_ROW_DISTINCT));
    assert(census->entries == 1 && census->generic == (unsigned)generic && !census->missing);
    free(census); free(s); d.sh.custom = NULL;
    du_file_icons_stop();
    puts(generic ? "PASS absent WRITE.EXE: generic as expected" :
         "PASS Worms Read Me real PE icon and shell menu census: own, zero generic/missing");
    return 0;
}
