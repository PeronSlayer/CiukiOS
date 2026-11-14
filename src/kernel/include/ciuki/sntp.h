/* Internet time service, kernel-private. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SNTP_H
#define CIUKI_SNTP_H
#include <ciuki/abi.h>
#include <stdbool.h>
#include <stddef.h>
struct process;
void sntp_service_start(void);
int sntp_call(struct process *, struct ciuki_sntp *);
bool sntp_config_parse(const char *, size_t, char server[128], bool *on);
bool sntp_server_valid(const char server[128]);
void sntp_core_pass(void);
void sntp_transport_configure(const char *, bool);
int sntp_transport_update(void);
void sntp_transport_snapshot(struct ciuki_sntp *);
bool sntp_transport_sample(int64_t *offset);
void sntp_transport_complete(uint32_t result, int error, int64_t utc);
int64_t sntp_utc_ms(void);
#endif
