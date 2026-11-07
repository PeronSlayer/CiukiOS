/* Phone Dialer model: speed dial, recent numbers, call log persistence and
 * the canonical conversion used before lineTranslateAddress.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../../../../apps/accessories/dialer_model.h"
#include "../../../../sdk/win32/tapi32/core.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VALUES 256
static struct { char name[32], value[256]; int used; } values[VALUES];
static int fail_set;
static int get(void *c, const char *n, char *out, unsigned cap)
{ (void)c; for (int i = 0; i < VALUES; i++) if (values[i].used && !strcmp(values[i].name, n)) { snprintf(out, cap, "%s", values[i].value); return 0; } return -1; }
static int set(void *c, const char *n, const char *v)
{
    (void)c; if (fail_set) return -1;
    int free_slot = -1;
    for (int i = 0; i < VALUES; i++) { if (values[i].used && !strcmp(values[i].name, n)) { snprintf(values[i].value, sizeof(values[i].value), "%s", v); return 0; } if (!values[i].used && free_slot < 0) free_slot = i; }
    assert(free_slot >= 0);
    values[free_slot].used = 1; snprintf(values[free_slot].name, 32, "%s", n); snprintf(values[free_slot].value, 256, "%s", v);
    return 0;
}
static int del(void *c, const char *n) { (void)c; for (int i = 0; i < VALUES; i++) if (values[i].used && !strcmp(values[i].name, n)) values[i].used = 0; return 0; }
static const struct dialer_store store = {0, get, set, del};

int main(void)
{
    static struct dialer_book b, back;
    dialer_defaults(&b);
    assert(dialer_valid_number("+1 (425) 555-0100") && dialer_valid_number("*69") && !dialer_valid_number("555;ATZ") && !dialer_valid_number("1+2"));
    assert(!dialer_valid_number("12345678901234567890123456789012345678901"));   /* the box holds 40 digits */
    assert(!dialer_set_speed(&b, 0, "Ciuki", "555-0100") && !dialer_set_speed(&b, 7, "", "555-0107"));
    assert(!strcmp(b.speed[7].name, "555-0107"));
    assert(dialer_set_speed(&b, 8, "x", "1") == TC_EINVAL && dialer_set_speed(&b, 1, "x", "55A") == TC_EINVAL);
    for (unsigned i = 0; i < 25; i++) { char n[16]; snprintf(n, sizeof(n), "555-%04u", i); dialer_add_recent(&b, n); }
    assert(b.recents == DIALER_RECENT && !strcmp(b.recent[0], "555-0024") && !strcmp(b.recent[19], "555-0005"));
    dialer_add_recent(&b, "555-0010");
    assert(b.recents == DIALER_RECENT && !strcmp(b.recent[0], "555-0010") && !strcmp(b.recent[1], "555-0024"));
    for (unsigned i = 0; i < 105; i++) {
        struct dialer_call c = {.year = 2026, .month = 11, .day = 7, .hour = 9, .minute = (uint16_t)(i % 60), .second = 5, .seconds = i, .completed = i % 2};
        snprintf(c.number, sizeof(c.number), "555-%04u", i); if (i % 3 == 0) snprintf(c.name, sizeof(c.name), "Name|%u", i);
        dialer_log(&b, &c);
    }
    assert(b.logs == DIALER_LOG && !strcmp(b.log[0].number, "555-0005") && !strcmp(b.log[99].number, "555-0104"));
    char line[200];
    dialer_log_line(&b.log[99], line, sizeof(line));
    assert(!strcmp(line, "Outgoing\t555-0104\t11/07/2026 09:44\tNot connected"));
    dialer_log_line(&b.log[0], line, sizeof(line));
    assert(strstr(line, "0 min 5 sec"));
    b.line = 1;
    assert(!dialer_save(&store, &b));
    assert(!dialer_load(&store, &back));
    assert(!strcmp(back.speed[0].name, "Ciuki") && !strcmp(back.speed[0].number, "555-0100") && !back.speed[3].number[0]);
    assert(back.recents == DIALER_RECENT && !strcmp(back.recent[0], "555-0010") && back.logs == DIALER_LOG && back.line == 1);
    assert(!strcmp(back.log[99].number, "555-0104") && back.log[0].seconds == 5 && back.log[0].completed == 1 && back.log[99].minute == 44);
    assert(!strcmp(back.log[1].name, "Name/6"));   /* the field separator never survives into a name */
    dialer_log_clear(&b); b.recents = 3;
    assert(!dialer_save(&store, &b) && !dialer_load(&store, &back) && !back.logs && back.recents == 3);
    /* corrupt stored values are dropped */
    set(0, "Number2", "55;5"); set(0, "Call 1", "O|555|x|2026|0909|1|1|");
    assert(!dialer_load(&store, &back) && !back.speed[1].number[0] && !back.logs);
    fail_set = 1; assert(dialer_save(&store, &b)); fail_set = 0;
    assert(!strcmp(dialer_key_letters('7'), "PQRS") && !strcmp(dialer_key_letters('1'), ""));
    char out[128];
    assert(!dialer_canonical(1, "425", "882-8080", out, sizeof(out)) && !strcmp(out, "+1 (425) 8828080"));
    assert(!dialer_canonical(39, "06", "06 1234567", out, sizeof(out)) && !strcmp(out, "+39 061234567"));
    assert(!dialer_canonical(49, "30", "0891234", out, sizeof(out)) && !strcmp(out, "+49 891234"));
    assert(dialer_canonical(1, "425", "555;ATZ", out, sizeof(out)) == TC_EADDRESS);
    puts("PASS Phone Dialer model: speed dial, recent numbers (20), call log (100) persistence, keypad letters, canonical numbers");
    return 0;
}
