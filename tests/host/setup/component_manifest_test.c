/* SPDX-License-Identifier: MIT -- production Setup manifest/default selection. */
#include "../../../apps/setup/native.h"
#include <assert.h>
#include <stdio.h>

int main(int argc,char **argv)
{
    assert(argc==2);
    static struct st_app app;
    FILE *manifest=fopen(argv[1],"rb");assert(manifest);
    assert(!st_manifest_sizes(manifest,app.sizes));assert(!fclose(manifest));
    app.sizes_ok=1;
    struct setup_answers defaults;setup_answers_defaults(&defaults);
    printf("%x %x %u\n",st_components_available(&app),
           st_components_select(&app,defaults.components),app.sizes[6].files);
    return 0;
}
