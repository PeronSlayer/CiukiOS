/* SPDX-License-Identifier: MIT. Optional private spool metadata, not SDK ABI. */
#ifndef CIUKI_PRINT_DETAILS_H
#define CIUKI_PRINT_DETAILS_H
#include <stdint.h>
#define CP_DETAILS_MAGIC 0x32445043u
struct cp_details {
    uint32_t magic;
    uint32_t pages;
    uint16_t submitted[8]; /* UTC year, month, weekday, day, hour, minute, second, ms */
    char user[64];
    char machine[64];
};
_Static_assert(sizeof(struct cp_details)==152,"private spool details record");
int cp_job_details(const char *root,unsigned id,struct cp_details *);
#endif
