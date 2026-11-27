/* Phone Dialer model: speed dial, recent numbers, call log, keypad letters
 * and the typed-number to canonical-address step. Pure C (no CRT): built
 * into DIALER.EXE and the host tests.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_DIALER_MODEL_H
#define CIUKI_DIALER_MODEL_H
#include <stdint.h>
#define DIALER_SPEED 8
#define DIALER_RECENT 20
#define DIALER_LOG 100
#define DIALER_NAME 40
#define DIALER_NUMBER 64     /* the Number to dial box holds 40 digits plus formatting */
#define DIALER_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\Dialer"
struct dialer_entry { char name[DIALER_NAME], number[DIALER_NUMBER]; };
struct dialer_call {
    char number[DIALER_NUMBER], name[DIALER_NAME];
    uint16_t year, month, day, hour, minute, second;
    uint32_t seconds; uint8_t incoming, completed;
};
struct dialer_book {
    struct dialer_entry speed[DIALER_SPEED];
    char recent[DIALER_RECENT][DIALER_NUMBER]; unsigned recents;
    struct dialer_call log[DIALER_LOG]; unsigned logs;   /* oldest first */
    uint32_t line;          /* line device used ("Connect Using") */
};
/* Per-user storage: string values under HKCU\DIALER_KEY (Speed Dial, Last
 * Dialed, Call Log, Line). get returns 0 when present. */
struct dialer_store {
    void *ctx;
    int (*get)(void *, const char *name, char *out, unsigned cap);
    int (*set)(void *, const char *name, const char *value);
    int (*remove)(void *, const char *name);
};
void dialer_defaults(struct dialer_book *);
int dialer_load(const struct dialer_store *, struct dialer_book *);
int dialer_save(const struct dialer_store *, const struct dialer_book *);
int dialer_valid_number(const char *);
int dialer_set_speed(struct dialer_book *, unsigned slot, const char *name, const char *number);
void dialer_add_recent(struct dialer_book *, const char *number);
void dialer_log(struct dialer_book *, const struct dialer_call *);
void dialer_log_clear(struct dialer_book *);
void dialer_log_line(const struct dialer_call *, char *out, unsigned cap);
const char *dialer_key_letters(char key);
/* The typed number as a canonical address for COUNTRY_CODE/AREA (Phone
 * Dialer prefixes "1" from the Area Code Rules through TAPI translation). */
int dialer_canonical(uint32_t country_code, const char *area, const char *typed, char *out, unsigned cap);
#endif
