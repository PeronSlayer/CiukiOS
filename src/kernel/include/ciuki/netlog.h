/* fx-ota netlog: kernel and system log records streamed to a collector on
 * the LAN as RFC 5424 syslog messages over UDP (RFC 5426), the way Linux
 * netconsole streams printk: non-blocking, lossy, from as early as the
 * network is up. Design and sources: docs/design/ciukios-update.md
 * ("netlog"), docs/validation/fx-ota-netlog.md.
 *
 * Producers (any context, IRQs on or off) copy one record into a bounded RAM
 * queue under the IRQ lock and never wait; a full queue drops its oldest
 * records and counts them. The TCP/IP core thread is the only consumer
 * (net/lwip/netlog_udp.c): it formats and sends a bounded batch per pass.
 * The queue captures from the first kernel line, so the records of this
 * boot logged before the network came up are replayed first.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLOG_H
#define CIUKI_NETLOG_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Static queue used from the first line until the configuration is known
 * (about 12 KiB of log on the T23 trials before C:\SYSTEM is read). */
#define NETLOG_EARLY_BYTES (32u * 1024u)
/* NORMAL pages taken when netlog is enabled (the early records move in):
 * the T23 trials log 40-55 KiB before the DHCP lease is bound. */
#define NETLOG_QUEUE_BYTES (256u * 1024u)
/* Message octets of one record; a longer line continues in the next record
 * (one RFC 5426 datagram stays inside one Ethernet frame: 1472 octets). */
#define NETLOG_RECORD_MAX 1024u
#define NETLOG_APP_MAX 12u
#define NETLOG_DATAGRAM_MAX 1472u
#define NETLOG_DEFAULT_PORT 5514u
/* netlog.cfg sits in the SETTINGS folder (ID 50; system_settings_path). */
#define NETLOG_SETTINGS_LEAF "netlog.cfg"
#define NETLOG_SETTINGS_BYTES 1024u
/* Core-thread pacing: datagrams per pass (the NIC hand-off queue holds 16
 * frames), periodic statistics record, ARP re-query, shutdown flush bound. */
#define NETLOG_PASS_RECORDS 16u
#define NETLOG_STAT_MS 60000u
#define NETLOG_STAT_QUIET_MS 600000u
#define NETLOG_ARP_RETRY_MS 1000u
#define NETLOG_FLUSH_MS 1000u
/* Emergency (panic) path: newest queued records and panic records sent by
 * polled transmit with interrupts off, like netconsole's netpoll. */
#define NETLOG_PANIC_BACKLOG 64u
/* Tail of the previous boot's black box sent after the hello (its crash
 * record when the panic path could not send it). */
#define NETLOG_PREVBOOT_BYTES (32u * 1024u)
#define NETLOG_PANIC_SLOTS 8u
#define NETLOG_PANIC_SLOT_BYTES 256u
#define NETLOG_SEQ_MAX 2147483647u /* RFC 5424 meta sequenceId wraps to 1 */
#define NETLOG_ID_MAX 64u

enum netlog_kind {
    NETLOG_BOOT,     /* ordinary kernel record (klog, records, w32_log) */
    NETLOG_RING,     /* periodic kernel record (klog_periodic) */
    NETLOG_DIAG,     /* verbose diagnostic (klog_diag) */
    NETLOG_SYSLOG,   /* line appended to a system log in C:\SYSTEM\LOGS */
    NETLOG_PREVBOOT, /* previous boot's black-box tail (crash evidence) */
    NETLOG_PANIC,    /* panic record (emergency path) */
    NETLOG_HELLO,    /* stream start: identity of this boot */
};
enum netlog_mode { NETLOG_OFF, NETLOG_UNICAST, NETLOG_BROADCAST };
/* fx-ota review M6: broadcast exists only under QEMU (SMBIOS), and the
 * SYSTEM logs (C:\SYSTEM\LOGS is POLICY_SECRET) go only to a unicast
 * collector configured explicitly in netlog.cfg or BOOT.CFG. */
#define NETLOG_CF_QEMU 1u        /* the platform is QEMU (SMBIOS) */
#define NETLOG_CF_SYSTEM_LOGS 2u /* explicit unicast from netlog.cfg/BOOT.CFG */
struct netlog_config {
    uint8_t mode;     /* enum netlog_mode */
    uint16_t port;    /* host order */
    uint32_t address; /* IPv4, network byte order (UNICAST) */
    uint8_t flags;    /* NETLOG_CF_*, set by the caller, never by the parsers */
};
/* netlog_configure results: what was refused (netlog stays off). */
enum netlog_refusal { NETLOG_ACCEPTED, NETLOG_REFUSED_BROADCAST, NETLOG_REFUSED_ADDRESS };
struct netlog_record {
    uint32_t seq, uptime_ms;
    uint16_t length;
    uint8_t kind;
    char app[NETLOG_APP_MAX + 1];
    char text[NETLOG_RECORD_MAX];
};
struct netlog_stats {
    uint64_t captured, sent, dropped, dropped_bytes, errors, bytes_sent;
    uint32_t queued, queued_bytes, capacity;
    bool enabled, decided, route;
};
/* What the emergency path needs, published by the core thread. */
struct netlog_route {
    bool valid;
    unsigned index;                 /* NIC index (net_get) */
    uint8_t src_mac[6], dst_mac[6];
    uint32_t src_ip, dst_ip;        /* network byte order */
    uint16_t src_port, dst_port;    /* host order */
    char hostname[64];
    int64_t utc_ms_base;            /* UTC ms at uptime 0; < 0 unknown */
};
struct netlog_origin {
    const char *hostname, *procid;
    int64_t utc_ms_base;
};

/* ---- producers: no allocation, no I/O, no logging ---- */
void netlog_capture(const char *, size_t, bool periodic, bool verbose);
/* A successful append to a SYSTEM log (C:\SYSTEM\LOGS\<name>), line by line. */
void netlog_system_log(const char *name, const void *, size_t);
/* rec_emit_panicsafe records: kept apart for netlog_panic_flush. */
void netlog_panic_record(const char *, size_t);

/* ---- configuration ---- */
/* Settings file: 0 valid (out set), -1 invalid. */
int netlog_parse_settings(const char *, size_t, struct netlog_config *);
/* BOOT.CFG token netlog=0 | netlog=<a.b.c.d>[:port] | netlog=broadcast[:port]:
 * 1 found (out set), 0 absent, -1 malformed token. */
int netlog_parse_boot_option(const char *, size_t, struct netlog_config *);
/* Once at boot: OFF empties the queue and stops capture. ON with memory
 * moves the queued records into it (bytes >= NETLOG_EARLY_BYTES). A
 * broadcast without NETLOG_CF_QEMU or a unicast collector outside RFC 1918
 * / link-local is refused (returned) and leaves netlog off. */
int netlog_configure(const struct netlog_config *, void *memory, size_t bytes);
/* RFC 1918 (10/8, 172.16/12, 192.168/16) or link-local 169.254/16
 * (RFC 3927), network byte order: the only collectors allowed. */
bool netlog_lan_address(uint32_t);
bool netlog_config_get(struct netlog_config *); /* true: enabled */
bool netlog_decided(void);

/* ---- consumer (TCP/IP core thread) ---- */
bool netlog_peek(struct netlog_record *); /* oldest record, left queued */
void netlog_commit(uint32_t seq);         /* removes it when still the oldest */
uint32_t netlog_next_seq(void);           /* for messages built at send time */
void netlog_note_sent(size_t bytes);
void netlog_note_error(void);
void netlog_snapshot(struct netlog_stats *);
void netlog_set_route(const struct netlog_route *);
void netlog_get_route(struct netlog_route *);
void netlog_set_boot_id(const char *);
const char *netlog_boot_id(void);
/* Values seen in "[update] identity=... base=..." and "[bootstat] bound ... boot=N". */
void netlog_identity(char identity[NETLOG_ID_MAX + 1], char base[NETLOG_ID_MAX + 1], uint32_t *boots);
/* One RFC 5424 message; returns its length (0: does not fit). */
size_t netlog_format(char *out, size_t cap, const struct netlog_origin *, const struct netlog_record *);
/* Ethernet II + IPv4 + UDP (checksummed) around a payload; returns frame length. */
size_t netlog_build_frame(uint8_t *frame, size_t cap, const struct netlog_route *, uint16_t ip_id,
                          const void *payload, size_t bytes);

/* ---- emergency path (panic, interrupts off) ---- */
void netlog_panic_flush(void);
/* fx-hangdiag: lockup push, oldest first, at most max records consumed;
 * interrupts off, never waits; returns the records sent. */
#define NETLOG_EMERGENCY_RECORDS 512u
unsigned netlog_emergency_drain(unsigned max);
/* drivers/net.c: polled transmit on an idle device, interrupts off. */
int netif_emergency_transmit(unsigned index, const void *frame, unsigned length);

/* ---- lwIP glue (net/lwip/netlog_udp.c) ---- */
void netlog_core_pass(void);    /* TCP/IP core thread */
void netlog_kick(void);         /* any task: posts one preallocated core pass */
/* Before a restart or power-off (fx-ota review L5): the final statistics
 * record, then at most timeout_ms while the core sends the queue. Task
 * context with interrupts on; with interrupts off (fatal-screen restart,
 * update apply before kernel_reboot) it sends by polled transmit instead.
 * core/reboot.c holds a weak default returning 0, so a kernel or harness
 * without netlog links and calls it unconditionally. */
int netlog_flush(uint32_t timeout_ms);

/* Host fixtures: the clock and a lock-free reset. */
void netlog_reset(void);
#endif
