/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 22: pp_inf_models, the model list of the Add Printer wizard's Have Disk page. */
#include "../../../apps/libprint/pointprint_inf.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static int run(const char *text, struct pp_inf_model *out, unsigned cap, unsigned *count)
{
    struct pp_inf_input in = { text, strlen(text), "disk.inf" };
    return pp_inf_models(&in, NULL, out, cap, count);
}
int main(void)
{
    static const char head[] = "[Version]\nSignature=\"$Chicago$\"\nClass=Printer\n";
    char inf[4096]; struct pp_inf_model m[8]; unsigned n = 77;
    /* two manufacturers, a [Strings] token in a manufacturer and a model name, a model offered twice, INF order kept */
    snprintf(inf, sizeof(inf), "%s[Manufacturer]\n%%HP%%=HPModels\nAcme=AcmeModels\n"
             "[HPModels]\n\"LaserJet 4\"=Install4\n%%LJ5%%=Install5, LPTENUM\\HP,HPLJ5\n\"LaserJet 4\"=Install4b\n"
             "[AcmeModels]\n\"Acme PS\"=InstallA\n[Strings]\nHP=\"Hewlett-Packard\"\nLJ5=\"LaserJet 5\"\n", head);
    assert(!run(inf, m, 8, &n) && n == 3);
    assert(!strcmp(m[0].manufacturer, "Hewlett-Packard") && !strcmp(m[0].model, "LaserJet 4"));
    assert(!strcmp(m[1].manufacturer, "Hewlett-Packard") && !strcmp(m[1].model, "LaserJet 5"));
    assert(!strcmp(m[2].manufacturer, "Acme") && !strcmp(m[2].model, "Acme PS"));
    /* the cap: -E2BIG and the output is zeroed */
    assert(run(inf, m, 2, &n) == -E2BIG && !n && !m[0].model[0] && !m[1].model[0]);
    assert(run(inf, m, 3, &n) == 0 && n == 3);
    /* not a Windows 9x printer INF, no Manufacturer, an empty model section, malformed input */
    snprintf(inf, sizeof(inf), "[Version]\nSignature=\"$Windows NT$\"\nClass=Printer\n[Manufacturer]\nA=M\n[M]\n\"x\"=I\n");
    assert(run(inf, m, 8, &n) == -EOPNOTSUPP && !n);
    snprintf(inf, sizeof(inf), "[Version]\nSignature=\"$Chicago$\"\nClass=Net\n[Manufacturer]\nA=M\n[M]\n\"x\"=I\n");
    assert(run(inf, m, 8, &n) == -EOPNOTSUPP);
    snprintf(inf, sizeof(inf), "%s[Strings]\nA=B\n", head);
    assert(run(inf, m, 8, &n) == -ENOENT && !n);
    snprintf(inf, sizeof(inf), "%s[Manufacturer]\nA=M\n[M]\n", head);
    assert(run(inf, m, 8, &n) == -ENOENT && !n);
    snprintf(inf, sizeof(inf), "%s[Manufacturer]\nA=Missing\n", head);
    assert(run(inf, m, 8, &n) == -ENOENT);
    snprintf(inf, sizeof(inf), "%s[Manufacturer]\n%%Undefined%%=M\n[M]\n\"x\"=I\n[Strings]\nA=B\n", head);
    assert(run(inf, m, 8, &n) < 0 && !m[0].model[0]);
    snprintf(inf, sizeof(inf), "%s[Manufacturer]\nA=M\n[M]\n\"x\"\n", head);               /* a model line without its install section */
    assert(run(inf, m, 8, &n) == -EINVAL);
    assert(pp_inf_models(NULL, NULL, m, 8, &n) == -EINVAL && n == 0);
    struct pp_inf_input bad = { inf, strlen(inf), NULL };
    assert(pp_inf_models(&bad, NULL, m, 8, &n) == -EINVAL && pp_inf_models(&bad, NULL, NULL, 8, &n) == -EINVAL && pp_inf_models(&bad, NULL, m, 0, &n) == -EINVAL);
    puts("PASS pp_inf_models: manufacturers and models in INF order with [Strings] expanded, duplicates once, the cap, and refusals of other INFs");
    return 0;
}
