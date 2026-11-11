/* NetBIOS NCB engine over NetBIOS-over-TCP (RFC 1001/1002).
 *
 * One machine-wide LANA (0), as Windows 98 VNETBIOS over VNBT provides it to
 * Win32 processes (netapi32 Netbios) and to DOS VMs (INT 5Ch). Each caller is
 * a client environment (a Win32 process's NetBIOS description or one DOS VM):
 * its names, sessions and outstanding commands are reset with it.
 *
 * The engine is single-threaded: the kernel runs every entry point on the
 * lwIP tcpip thread; the host tests drive it directly. It never blocks and
 * never calls back into the transport from a transport callback except to
 * send. Requests are owned by the submitter until their completion callback.
 * Sources and decisions: docs/validation/fx-bc-nw3.md.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETBIOS_H
#define CIUKI_NETBIOS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* NCB commands (nb30.h, IBM NetBIOS 3.0). */
#define NB_CALL 0x10
#define NB_LISTEN 0x11
#define NB_HANGUP 0x12
#define NB_SEND 0x14
#define NB_RECV 0x15
#define NB_RECVANY 0x16
#define NB_CHAINSEND 0x17
#define NB_DGSEND 0x20
#define NB_DGRECV 0x21
#define NB_DGSENDBC 0x22
#define NB_DGRECVBC 0x23
#define NB_ADDNAME 0x30
#define NB_DELNAME 0x31
#define NB_RESET 0x32
#define NB_ASTAT 0x33
#define NB_SSTAT 0x34
#define NB_CANCEL 0x35
#define NB_ADDGRNAME 0x36
#define NB_ENUM 0x37
#define NB_UNLINK 0x70
#define NB_SENDNA 0x71
#define NB_CHAINSENDNA 0x72
#define NB_LANSTALERT 0x73
#define NB_ACTION 0x77
#define NB_FINDNAME 0x78
#define NB_TRACE 0x79
/* Private: resolve a NetBIOS name (H-node order) to IPv4 addresses for the
 * SDK resolver. Never reaches a guest NCB (nb_request.privileged). */
#define NB_RESOLVE 0x7e
#define NB_PRELOAD 0x7d   /* CIUKI_NETBIOS_PRELOAD (fx-bc-net7) */
#define NB_PRELOAD_MAX 32u
/* The engine's view of struct ciuki_netbios_preload (same layout; the
 * runtime asserts it): the engine builds without the ABI header. */
struct nb_preload { uint8_t name[16]; uint32_t address; uint32_t group; };
#define NB_ASYNCH 0x80

/* Return codes (nb30.h NRC_*). */
#define NB_GOODRET 0x00
#define NB_BUFLEN 0x01
#define NB_ILLCMD 0x03
#define NB_CMDTMO 0x05
#define NB_INCOMP 0x06
#define NB_BADDR 0x07
#define NB_SNUMOUT 0x08
#define NB_NORES 0x09
#define NB_SCLOSED 0x0a
#define NB_CMDCAN 0x0b
#define NB_DUPNAME 0x0d
#define NB_NAMTFUL 0x0e
#define NB_ACTSES 0x0f
#define NB_LOCTFUL 0x11
#define NB_REMTFUL 0x12
#define NB_ILLNN 0x13
#define NB_NOCALL 0x14
#define NB_NOWILD 0x15
#define NB_INUSE 0x16
#define NB_NAMERR 0x17
#define NB_SABORT 0x18
#define NB_NAMCONF 0x19
#define NB_IFBUSY 0x21
#define NB_TOOMANY 0x22
#define NB_BRIDGE 0x23
#define NB_CANOCCR 0x24
#define NB_CANCEL_BAD 0x26
#define NB_ENVNOTDEF 0x34
#define NB_OSRESNOTAV 0x35
#define NB_SYSTEM 0x40
#define NB_PENDING 0xff

#define NB_NAME 16u
#define NB_CLIENTS 32u
#define NB_NAMES 64u
#define NB_SESSIONS 64u
#define NB_INCOMING 8u
#define NB_QUERIES 16u
#define NB_CACHE 64u   /* fx-bc-net7: room for CIUKI_NETBIOS_PRELOAD_MAX permanent #PRE entries beside the answers */
#define NB_WINS 12u
#define NB_MAX_DATAGRAM 512u
#define NB_MAX_MESSAGE 131071u /* RFC 1002 4.3.1: 17-bit length */
#define NB_WINDOW 65536u       /* queued session bytes before TCP back-pressure */
#define NB_DEFAULT_SESSIONS 16u
#define NB_DEFAULT_NAMES 16u
/* Session ports: RFC 1002 139, and the engine's own retarget port used when
 * the file-sharing server owns 139 (RFC 1002 4.3.5 SESSION RETARGET). */
#define NB_SESSION_PORT 139u
#define NB_RETARGET_PORT 7139u
#define NB_NAME_PORT 137u
#define NB_DATAGRAM_PORT 138u

/* Sizes of the public records the engine writes (nb30.h). */
#define NB_ADAPTER_STATUS 60u
#define NB_NAME_BUFFER 18u
#define NB_SESSION_HEADER 4u
#define NB_SESSION_BUFFER 36u
#define NB_FIND_HEADER 4u
#define NB_FIND_BUFFER 33u
#define NB_LANA_ENUM 256u /* UCHAR length; UCHAR lana[MAX_LANA + 1] */

struct nb_engine;
struct nb_client;
struct nb_request;
typedef void (*nb_complete)(struct nb_request *);

/* One NCB in kernel memory. The submitter copies the caller's NCB fields and
 * send data in, and copies results out after completion. */
struct nb_request {
    /* input */
    uint8_t command, lana, lsn, num, rto, sto;
    uint8_t callname[NB_NAME], name[NB_NAME];
    uint8_t *buffer;     /* kernel buffer of `capacity` bytes */
    uint32_t length;     /* send/request length, or receive capacity */
    uintptr_t tag;       /* caller's NCB address: NCBCANCEL target identity */
    uintptr_t cancel;    /* NCBCANCEL: tag of the command to cancel */
    struct nb_client *client;
    nb_complete complete;
    void *context;
    /* fx-kfix-r7 (review P1-1): the private commands (NB_RESOLVE,
     * NB_PRELOAD) are kernel services for the SDK resolver and NBTSTAT; only
     * the /dev/net path sets this, after its own access check. A guest NCB
     * (DOS INT 5Ch) never does: those commands answer NB_ILLCMD. */
    bool privileged;
    /* output */
    uint8_t retcode, out_lsn, out_num;
    uint8_t out_callname[NB_NAME];
    uint32_t out_length;
    /* engine private */
    struct nb_request *next, *prev;
    uint64_t due;
    unsigned kind, step, retargets;
    void *object;
    uint32_t sent;
};

struct nb_config {
    bool up;                     /* an adapter with an IPv4 address exists */
    uint32_t address, broadcast; /* network byte order */
    uint8_t mac[6];
    uint32_t wins[NB_WINS];      /* network byte order */
    unsigned wins_count;
    /* fx-bc-nw6: NetBIOS node type, 1 b, 2 p, 4 m, 8 h (RFC 1001, Windows 98
     * MSTCP NodeType); 0 = h-node with WINS servers, else b-node. */
    uint8_t node;
    char scope[64];
};

/* Transport. Addresses and ports are network order and host order
 * respectively. tcp_connect starts an asynchronous connection: completion is
 * nb_tcp_connected. tcp_send returns bytes accepted (0 when the window is
 * full: nb_tcp_writable resumes) or negative errno. */
struct nb_ops {
    void *ctx;
    uint64_t (*now)(void *);
    void (*udp_send)(void *, uint32_t ip, uint16_t port, uint16_t source_port, const void *, unsigned);
    int (*tcp_connect)(void *, uint32_t ip, uint16_t port, uint32_t *conn);
    int (*tcp_send)(void *, uint32_t conn, const void *, unsigned);
    /* The engine forgets conn; the transport reports nothing more for it. */
    void (*tcp_close)(void *, uint32_t conn, bool abort);
    void (*tcp_resume)(void *, uint32_t conn);
    /* Another local service answers this UDP port too (the file-sharing
     * server's NBNS): the engine stays silent on node-status requests. */
    bool (*port_shared)(void *, unsigned port);
    void *(*alloc)(void *, size_t);
    void (*release)(void *, void *, size_t);
};

struct nb_msg {
    struct nb_msg *next;
    uint32_t length, offset;
    uint8_t data[];
};

struct nb_client {
    bool used;
    uint8_t max_sessions, max_names, next_num, next_lsn;
    bool name_number_1;
    uint32_t id;
};

enum { NB_N_FREE, NB_N_REGISTERING, NB_N_REGISTERED, NB_N_DEREGISTERED, NB_N_CONFLICT };
struct nb_name {
    uint8_t name[NB_NAME];
    uint8_t state, num, phase, server, tries, step;
    bool group, network;
    struct nb_client *client;
    struct nb_request *add;
    uint16_t trn;
    uint32_t registered_with; /* WINS server that accepted it, or 0 */
    uint64_t due, refresh;
};

enum { NB_S_FREE, NB_S_CALLING, NB_S_ESTABLISHED, NB_S_CLOSED, NB_S_ABORTED };
struct nb_session {
    uint8_t state, lsn, rto, sto;
    struct nb_client *client;
    struct nb_name *name;
    uint8_t remote[NB_NAME];
    struct nb_session *peer;    /* local session partner */
    bool local, has_conn, input_blocked, hangup_after_sends, reported;
    uint32_t conn, remote_ip;
    struct nb_msg *rx_head, *rx_tail;
    uint32_t rx_bytes;
    uint8_t header[4], control[6];
    unsigned header_got, control_got;
    struct nb_msg *partial;
    uint32_t partial_got;
    struct nb_request *sends;   /* FIFO of SEND/CHAINSEND, head being written */
    struct nb_request *call, *hangup;
    uint64_t keepalive, last_tx;
};

struct nb_incoming {
    bool used;
    uint32_t conn, ip;
    uint8_t packet[4 + 4 + 2 * 34 + 128];
    unsigned got;
    uint64_t due;
};

struct nb_query {
    bool used, nbstat, done;
    uint8_t name[NB_NAME];
    uint8_t phase, server, tries, step;
    uint16_t trn;
    uint32_t target;      /* NBSTAT: node address */
    uint64_t due;
    /* results */
    bool found, group;
    uint32_t addresses[8];
    unsigned count;
    uint8_t status[NB_ADAPTER_STATUS + NB_NAME_BUFFER * 64];
    unsigned status_bytes;
};

struct nb_cache {
    uint8_t name[NB_NAME];
    bool group;
    uint32_t addresses[8];
    unsigned count;
    uint64_t expires;
    bool preloaded;   /* an LMHOSTS #PRE entry: never expires, evicted or replaced */
};

struct nb_engine {
    struct nb_ops ops;
    struct nb_config config;
    struct nb_client clients[NB_CLIENTS];
    struct nb_name names[NB_NAMES];
    struct nb_session sessions[NB_SESSIONS];
    struct nb_incoming incoming[NB_INCOMING];
    struct nb_query queries[NB_QUERIES];
    struct nb_cache cache[NB_CACHE];
    struct nb_query answer;     /* local/cached resolution result */
    struct nb_request *parked;  /* LISTEN, RECV(ANY), DGRECV(BC), resolving */
    uint16_t trn, datagram_id;
    uint32_t next_client, xmit, recv;
};

void nb_init(struct nb_engine *, const struct nb_ops *);
/* Reconfigure (address, WINS list, scope). Names stay in the local table;
 * those registered on the network are registered again on a new address. */
void nb_configure(struct nb_engine *, const struct nb_config *);
struct nb_client *nb_client_open(struct nb_engine *);
/* Cancel every outstanding command (NRC_CMDCAN), abort sessions, release
 * names, then free the environment. Completion callbacks run first. */
void nb_client_close(struct nb_engine *, struct nb_client *);
/* Executes one NCB. The completion callback always runs, possibly before
 * nb_submit returns. Returns true when it already ran. */
bool nb_submit(struct nb_engine *, struct nb_request *);
void nb_tick(struct nb_engine *);
/* UDP 137/138 from the network. `local` is the receiving address. */
void nb_udp_input(struct nb_engine *, uint32_t from, uint16_t from_port, uint16_t port,
                  const uint8_t *, unsigned);
void nb_tcp_accepted(struct nb_engine *, uint32_t conn, uint32_t ip);
void nb_tcp_connected(struct nb_engine *, uint32_t conn, int error);
/* Returns bytes consumed; the transport keeps the rest (window closed) until
 * tcp_resume. */
unsigned nb_tcp_input(struct nb_engine *, uint32_t conn, const uint8_t *, unsigned);
void nb_tcp_closed(struct nb_engine *, uint32_t conn, bool reset);
void nb_tcp_writable(struct nb_engine *, uint32_t conn);

/* RFC 1001 14.1 first-level encoding with scope; returns bytes or 0. */
unsigned nb_encode_name(uint8_t *out, unsigned capacity, const uint8_t name[NB_NAME], const char *scope);
/* Decodes and checks the scope; returns bytes consumed or 0. */
unsigned nb_decode_name(const uint8_t *in, unsigned bytes, uint8_t name[NB_NAME], const char *scope);
#endif
