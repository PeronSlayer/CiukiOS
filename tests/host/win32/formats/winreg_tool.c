/* XF-5 host driver over libreg: import (auto-detected), dump and export as
 * Windows formats. SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ciuki/registry.h>
#include <ciuki/devices.h>
int ciuki_devices(struct ciuki_devices_info *s) { (void)s; errno = ENOSYS; return -1; }
static void dump_key(struct reg_root *r, const char *key)
{
    printf("K %s\n", key);
    struct reg_value_info info;
    for (unsigned i = 0; !reg_enum_values(r, key, i, &info); i++) {
        size_t n = 0; unsigned char *buf; char type = 'B';
        if (info.type == REG_STRING) { type = 'S'; reg_get_string(r, key, info.name, NULL, &n); buf = malloc(n); reg_get_string(r, key, info.name, (char *)buf, &n); n--; }
        else if (info.type == REG_INT32 || info.type == REG_BOOL) {
            type = info.type == REG_BOOL ? 'L' : 'I'; int32_t v = 0; int b = 0;
            if (info.type == REG_BOOL) { reg_get_bool(r, key, info.name, &b); v = b; } else reg_get_int32(r, key, info.name, &v);
            buf = malloc(4); for (int k = 0; k < 4; k++) buf[k] = (unsigned char)((uint32_t)v >> (8 * k)); n = 4;
        } else { reg_get_binary(r, key, info.name, NULL, &n); buf = malloc(n + 1); reg_get_binary(r, key, info.name, buf, &n); }
        printf("V %s|%c|", info.name, type); for (size_t k = 0; k < n; k++) printf("%02x", buf[k]); printf("\n"); free(buf);
    }
    char child[REG_NAME_BYTES + 1];
    for (unsigned i = 0; !reg_enum_keys(r, key, i, child, sizeof(child)); i++) {
        char path[REG_PATH_MAX + 1]; snprintf(path, sizeof(path), "%s\\%s", key, child); dump_key(r, path);
    }
}
int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    struct reg_root *r = reg_open_root_at("System", argv[2]);
    if (!r) { printf("FAIL open %d\n", errno); return 1; }
    int rc = 0;
    if (!strcmp(argv[1], "import") && argc >= 4) {
        int kind = reg_file_kind(argv[3]);
        rc = argc == 5 ? reg_import_creg(r, argv[4], argv[3]) : reg_import(r, argv[3]);
        if (rc) printf("FAIL import kind=%d errno=%d\n", kind, errno); else printf("OK kind=%d\n", kind);
    } else if (!strcmp(argv[1], "dump")) dump_key(r, "System");
    else if (!strcmp(argv[1], "export") && argc == 6) {
        rc = reg_export_as(r, argv[3], argv[5], (enum reg_file_format)atoi(argv[4]));
        if (rc) printf("FAIL export errno=%d\n", errno); else puts("OK");
    } else if (!strcmp(argv[1], "set") && argc == 6) {   /* set key name literal */
        rc = reg_set_text(r, argv[3], argv[4], argv[5]); if (rc) printf("FAIL set %d\n", errno);
    } else rc = 2;
    reg_close_root(r); return rc ? 1 : 0;
}
