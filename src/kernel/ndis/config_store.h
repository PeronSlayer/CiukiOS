/* fx-ndis round 21 (lead decision 1): NdisWriteConfiguration values kept
 * across reboots, as Windows keeps them in the adapter's registry key. One
 * sealed record per installed package (config.ndp in its SYSTEM-store
 * directory, fs/sysvc_drivers.c sysvc_pack_config_store/load):
 *   magic "NDCF", version 2 (1 is read too), sequence, entry count, body bytes (u32 LE),
 *   the package manifest's seal (32 bytes), the entries
 *   (u32 type, u32 data bytes, u16 key bytes, u16 name bytes, key, name,
 *   data; key and name without terminator), then SHA-256 of all before.
 * fx-ndis round 24 (lead decision 1): version 2 admits an empty name, the
 * key's unnamed default value, which ZwSetValueKey may write; version 1
 * records (no empty name) stay readable. Values of volatile keys never
 * enter the record (native_ndis.c), so a reboot clears them.
 * A record whose digest, bounds, seal or values fail is ignored as a whole,
 * never applied in part. Pure functions over caller memory, no allocation.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_CONFIG_STORE_H
#define CIUKI_NDIS_CONFIG_STORE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* The in-memory bound of one adapter's written values (native_ndis.c). Each
 * value costs more there than encoded, so a record never exceeds
 * NDIS_CONFIG_RECORD_MAX. */
#define NDIS_CONFIG_WRITE_LIMIT (1024u*1024u)
/* Key and name capacities, terminator included. fx-ndis round 33 (decision
 * 4b): 148 (136 before): the longest key a host keeps ("service/" and a
 * 127-byte registry path) with a team member's 10-byte "@<bus>:<dev>.<fn>/"
 * own-key prefix, so a device's record reads back whole when the device
 * runs as a team member; records of either bound decode alike. */
#define NDIS_CONFIG_KEY 148u
#define NDIS_CONFIG_NAME 132u
#define NDIS_CONFIG_HEADER 52u
#define NDIS_CONFIG_RECORD_MAX (NDIS_CONFIG_HEADER+NDIS_CONFIG_WRITE_LIMIT+32u)
struct ndis_config_entry { const char *key,*name; uint32_t type,bytes; const uint8_t *data; };
/* Encode entries 0.. until next() returns 0 into out[cap]; *bytes the record
 * length. 0 on an invalid entry or a full buffer. */
int ndis_config_encode(uint8_t *out,size_t cap,uint32_t sequence,const uint8_t seal[32],
                       int (*next)(void *,unsigned,struct ndis_config_entry *),void *ctx,size_t *bytes);
/* Validate the whole record (digest, seal, bounds, value types), then call
 * each() per entry in order with terminated key and name; *sequence its
 * sequence. 0: invalid (no callback was made) or a callback returned 0. */
int ndis_config_decode(const uint8_t *in,size_t bytes,const uint8_t seal[32],uint32_t *sequence,
                       int (*each)(void *,const struct ndis_config_entry *),void *ctx);
/* fx-ndis round 22 (lead decision 4): validate the whole record under
 * old_seal, then bind it to new_seal in place (sequence and entries kept).
 * 0: invalid record (nothing changed). */
int ndis_config_reseal(uint8_t *record,size_t bytes,const uint8_t old_seal[32],const uint8_t new_seal[32]);
#endif
