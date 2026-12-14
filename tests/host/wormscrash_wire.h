/* Authored i8042 records shared by the desktop and USER/DirectInput replay.
 * SPDX-License-Identifier: MIT */
#ifndef TEST_WORMSCRASH_WIRE_H
#define TEST_WORMSCRASH_WIRE_H
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <ciuki/abi.h>
static int wormscrash_load(struct ciuki_input_event events[4][32], unsigned counts[4])
{
    const char *path = getenv("CIUKI_WORMSCRASH_WIRE");
    if (!path) return 0;
    FILE *f = fopen(path, "rb");
    assert(f);
    for (unsigned v = 0; v < 4; v++) {
        unsigned variant;
        assert(fscanf(f, "%u %u", &variant, &counts[v]) == 2 && variant == v && counts[v] <= 32);
        for (unsigned k = 0; k < counts[v]; k++) {
            unsigned type, code;
            int value;
            assert(fscanf(f, "%u %u %d", &type, &code, &value) == 3 && type <= 6 && code <= 0x200);
            events[v][k] = (struct ciuki_input_event){.type=type, .code=code, .value=value,
                .monotonic_ns=(1000u+k)*UINT64_C(1000000)};
        }
    }
    int c;
    do { c=fgetc(f); } while (c=='\n' || c=='\r' || c==' ');
    assert(c==EOF && !ferror(f));
    assert(!fclose(f));
    return 1;
}
#endif
