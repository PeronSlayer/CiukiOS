/* fx-privpayload: decode a CiukiOS .lnk with the desktop's own codec
 * (apps/desktop/shell_link.h desk_link_decode) and print every field.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "shell_link.h"
#include <stdio.h>

static void hex(const char *s)
{
    for (; *s; s++) printf("%02x", (unsigned char)*s);
    printf("\n");
}

int main(int argc, char **argv)
{
    static uint8_t bytes[DESK_LINK_BYTES + 1];
    struct desk_launch_record r;
    FILE *f = argc == 2 ? fopen(argv[1], "rb") : NULL;
    if (!f) return 2;
    size_t n = fread(bytes, 1, sizeof(bytes), f);
    fclose(f);
    if (!desk_link_decode(bytes, (unsigned)n, &r)) { printf("invalid\n"); return 1; }
    printf("valid\n%u\n%d\n%u\n", r.show, r.icon_index, r.hotkey);
    hex(r.label); hex(r.target); hex(r.arguments); hex(r.directory); hex(r.icon);
    return 0;
}
