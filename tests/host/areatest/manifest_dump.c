/* fx-area-selftest: prints what apps/areatest/model.c parses from a manifest,
 * so tests/host/test_area_selftest.py can compare it with the Python mirror.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/model.h"
#include <stdio.h>
#include <stdlib.h>

static struct at_manifest m;
int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    static char text[1 << 20];
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    char error[128];
    if (at_manifest_parse(&m, text, n, error, sizeof(error))) { printf("ERROR %s\n", error); return 1; }
    for (unsigned a = 0; a < AT_AREAS; a++) if (m.area_key[a][0]) printf("area %u %s %s\n", a, m.area_key[a], m.area_name[a]);
    for (unsigned i = 0; i < m.check_count; i++) {
        const struct at_check *c = &m.checks[i];
        printf("check %s %s %u %u %s|%s|%s|", c->id, at_kind_name(c->kind), c->area, c->bound_ms, c->program, c->arg, c->kernel);
        for (unsigned k = 0; k < AT_PREDICATES; k++) if (c->expect[k][0]) printf("e:%s;", c->expect[k]);
        for (unsigned k = 0; k < AT_PREDICATES; k++) if (c->reject[k][0]) printf("r:%s;", c->reject[k]);
        printf("|");
        for (unsigned k = 0; k < c->row_count; k++) printf("%s%s", k ? "," : "", c->rows[k]);
        printf("|%s\n", c->steps);   /* fx-rtfm */
    }
    for (unsigned i = 0; i < m.row_count; i++) printf("row %s %u %s\n", m.rows[i].id, m.rows[i].area, m.rows[i].gap);
    return 0;
}
