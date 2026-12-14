/* NetWare Core Protocol bindery read path for Point and Print (NetWare print queue and server discovery).
 * Wire layouts of NCP function 23 (0x17) subfunctions 53, 55, 60 and 61 as ncpfs 2.2.6 implements them (pinned in
 * printing-point-and-print.md, "Continuation 16: NetWare"). Pure codec: no I/O, no allocation. The NCP header
 * (request type, sequence, connection, task) and the transport (IPX or NCP over TCP/IP, signing) belong to the
 * transport behind pp_ncp_ops, which also maps a non-zero NCP completion code to a negative errno.
 * It decodes no Microsoft Point and Print property: that schema is private to Microsoft's Client for NetWare Networks
 * and is not in any source this project can cite (printing-point-and-print.md, "Owner material"). SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_NCP_H
#define CIUKI_POINTPRINT_NCP_H
#include <stddef.h>
#include <stdint.h>

#define PP_NCP_FUNCTION 23u          /* "bindery and queue services": the function code of every body below */
#define PP_NCP_NAME 48u              /* object name field of replies (NUL padded, at most 47 characters + NUL) */
#define PP_NCP_PROPERTY 16u          /* property name field of a scan reply */
#define PP_NCP_SEGMENT 128u          /* one property value segment */
#define PP_NCP_MAX_SEGMENTS 32u      /* bound on a reassembled value (4 KiB); NCP allows 255 */
#define PP_NCP_BODY 320u             /* the largest request body */
enum { PP_NCP_USER = 1, PP_NCP_GROUP = 2, PP_NCP_PQUEUE = 3, PP_NCP_FSERVER = 4, PP_NCP_PSERVER = 7, PP_NCP_WILD = 0xffff };
enum { PP_NCP_SUB_GET_ID = 53, PP_NCP_SUB_SCAN_OBJECT = 55, PP_NCP_SUB_SCAN_PROPERTY = 60, PP_NCP_SUB_READ_PROPERTY = 61,
       PP_NCP_SUB_CREATE_JOB = 121, PP_NCP_SUB_CLOSE_JOB = 127, PP_NCP_SUB_REMOVE_JOB = 128 };

/* Request bodies (the bytes after the NCP function code): big-endian subfunction length (the subfunction byte plus
 * the arguments), the subfunction byte, then the arguments. Names are length-prefixed (Pascal strings) of 1..47
 * characters (properties 1..15), printable ASCII without wildcard characters except in the scan patterns. Return the
 * body length or -EINVAL / -ENAMETOOLONG / -ENOSPC. */
int pp_ncp_get_object_id(uint8_t *out, size_t cap, uint16_t type, const char *name);
int pp_ncp_scan_object(uint8_t *out, size_t cap, uint32_t last_id, uint16_t type, const char *pattern);
int pp_ncp_scan_property(uint8_t *out, size_t cap, uint16_t type, const char *name, uint32_t last_id, const char *pattern);
/* segment is 1..255, the first segment is 1. */
int pp_ncp_read_property(uint8_t *out, size_t cap, uint16_t type, const char *name, unsigned segment, const char *property);

struct pp_ncp_object {
    uint32_t id;
    uint16_t type;
    char name[PP_NCP_NAME + 1];
    uint8_t flags, security, has_properties;   /* scan replies only; zero after a Get Object ID */
};
struct pp_ncp_property {
    char name[PP_NCP_PROPERTY + 1];
    uint8_t flags, security;
    uint32_t search_instance;
    uint8_t value_available, more_properties;
};
struct pp_ncp_segment { uint8_t data[PP_NCP_SEGMENT]; uint8_t more, flags; };
/* Reply decoders: the exact minimum lengths of ncpfs (54, 57, 24, 130 bytes); shorter is -EMSGSIZE. Names must be
 * NUL-terminated inside the field and printable, otherwise -EPROTO. */
int pp_ncp_parse_object_id(const uint8_t *reply, size_t n, struct pp_ncp_object *out);
int pp_ncp_parse_scan_object(const uint8_t *reply, size_t n, struct pp_ncp_object *out);
int pp_ncp_parse_scan_property(const uint8_t *reply, size_t n, struct pp_ncp_property *out);
int pp_ncp_parse_segment(const uint8_t *reply, size_t n, struct pp_ncp_segment *out);

/* Queue job calls (continuation 17): subfunction 121 "Create Queue Job And File" and 127 "Close File And Start Queue Job".
 * Layouts: the NetWare 3.11+ queue job structure of 280 bytes (Ralf Brown's Interrupt List, Int 21/AX=F217h/SF=79h and
 * its Table 02210; ncpfs 2.2.6 include/ncp/ncp.h struct nw_queue_job_entry, lib/queue.c). Request 121: length word 285,
 * subfunction 121, queue ID (big-endian, ncpfs ncp_add_dword_hl), the 280-byte entry; reply: its first 78 bytes (ncpfs
 * ncp_reply_queue_job copies 78). Request 127: length word 9, subfunction 127, queue ID (big-endian), job number
 * (little-endian: ncpfs ncp_add_dword_lh, and ncp_queue_job_2_out reads it with DVAL_LH). Only values whose byte order
 * the sources leave open are kept at values where order is irrelevant (target server 0xFFFFFFFF, execution time
 * 0xFFFFFFFFFFFF "first opportunity", job type 0, control flags 0, zeroed station/task/object fields the server
 * fills); every other multi-byte reply field is returned raw. */
#define PP_NCP_JOB_ENTRY 280u
#define PP_NCP_JOB_REPLY 78u
#define PP_NCP_JOB_DESCRIPTION 50u   /* ASCIZ, at most 49 characters */
#define PP_NCP_CLIENT_RECORD 152u    /* opaque client record area (the print job record of the client) */
struct pp_ncp_job {
    char description[PP_NCP_JOB_DESCRIPTION];   /* printable ASCII, NUL terminated, may be empty */
    uint8_t client_record[PP_NCP_CLIENT_RECORD];
};
struct pp_ncp_job_reply {
    uint32_t job_number;                        /* offset 0x26, little-endian (ncpfs DVAL_LH): the id for subfunction 127 */
    uint8_t entry_time[6];                      /* 0x20, set by the queue manager */
    uint8_t position_raw[2], flags_raw[2];      /* 0x2C, 0x2E: byte order not verified, raw */
    char file_name[14];                         /* 0x30, ASCIZ */
    uint8_t file_handle_raw[4];                 /* 0x3E, the 4-byte handle ncpfs converts to a 6-byte NetWare file handle: raw */
    uint8_t server_station_raw[4];              /* 0x42 */
};
/* Return the body length, or -EINVAL (queue id 0, description not printable) / -ENOSPC. */
int pp_ncp_create_job(uint8_t *out, size_t cap, uint32_t queue_id, const struct pp_ncp_job *job);
int pp_ncp_parse_create_job(const uint8_t *reply, size_t n, struct pp_ncp_job_reply *out);   /* -EMSGSIZE under 78, -EPROTO job number 0 */
int pp_ncp_close_job(uint8_t *out, size_t cap, uint32_t queue_id, uint32_t job_number);
/* Subfunction 128 "Remove Job From Queue" (continuation 19; ncpfs 2.2.6-9 lib/queue.c NWRemoveJobFromQueue2: ncp_init_request_s 0x80, queue ID
 * big-endian, job number little-endian, function 0x17): the body is as pp_ncp_close_job's with another subfunction, which is how a
 * job that was created but never started is taken out of the queue. */
int pp_ncp_remove_job(uint8_t *out, size_t cap, uint32_t queue_id, uint32_t job_number);

struct pp_ncp_ops {
    void *ctx;
    int (*poll)(void *);   /* the initiating session is still live: 0, else negative errno */
    /* One NCP function-23 round trip: returns the reply length (>= 0) or a negative errno (a NetWare completion
     * code such as "no such property" is the transport's error, never a short reply). reply capacity is `cap`. */
    int (*call)(void *, const uint8_t *body, size_t body_len, uint8_t *reply, size_t cap);
};
/* Reads a whole property value: segments 1.. until the server says there are no more (at most PP_NCP_MAX_SEGMENTS,
 * then -E2BIG). The value is the concatenation of full 128-byte segments (NCP does not report the used length: the
 * property format says it). *length is set to segments * 128. Failure leaves nothing meaningful in out. */
int pp_ncp_read_value(const struct pp_ncp_ops *, uint16_t type, const char *name, const char *property,
                      uint8_t *out, size_t cap, size_t *length);
#endif
