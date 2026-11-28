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
enum { PP_NCP_SUB_GET_ID = 53, PP_NCP_SUB_SCAN_OBJECT = 55, PP_NCP_SUB_SCAN_PROPERTY = 60, PP_NCP_SUB_READ_PROPERTY = 61 };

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
