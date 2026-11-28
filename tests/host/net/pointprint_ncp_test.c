/* NCP bindery codec driver for pointprint_ncp_cases.py. Commands on argv (hex in, hex out):
 *   req get <type> <name> | req scan <last> <type> <pattern> | req scanprop <type> <name> <last> <pattern>
 *   req read <type> <name> <segment> <property>
 *   rep get|scan|prop|seg <hex>
 *   value <type> <name> <property> <cap> <hex-segment-reply>...   (the i-th reply answers segment i+1, the last repeats;
 *   NCP_ERROR_AT / NCP_POLL_FAIL_AT inject a failing call or poll) SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_ncp.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t unhex(const char *s, uint8_t *out, size_t cap)
{
    size_t n = strlen(s) / 2; assert(n <= cap);
    for (size_t i = 0; i < n; i++) { unsigned v; assert(sscanf(s + 2 * i, "%2x", &v) == 1); out[i] = (uint8_t)v; }
    return n;
}
static void hexout(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) printf("%02x", p[i]); }
struct feed { char **replies; int count; unsigned calls; int error_at; unsigned poll_fail_at, polls; uint8_t last_body[PP_NCP_BODY]; size_t last_len; };
static int fpoll(void *v) { struct feed *f = v; f->polls++; return f->poll_fail_at && f->polls == f->poll_fail_at ? -ECANCELED : 0; }
static int fcall(void *v, const uint8_t *body, size_t n, uint8_t *reply, size_t cap)
{
    struct feed *f = v; f->calls++; memcpy(f->last_body, body, n); f->last_len = n;
    if (f->error_at && f->calls == (unsigned)f->error_at) return -ENOENT;
    char *r = f->replies[(int)(f->calls - 1) < f->count ? f->calls - 1 : f->count - 1];
    return (int)unhex(r, reply, cap);
}
int main(int argc, char **argv)
{
    uint8_t buf[512];
    if (argc >= 6 && !strcmp(argv[1], "job")) {   /* job create <queue> <description> <record-hex> | job close <queue> <number> | job rep <hex> */
        int n;
        if (!strcmp(argv[2], "create")) {
            struct pp_ncp_job j; memset(&j, 0, sizeof(j));
            assert(strlen(argv[4]) < sizeof(j.description) || argc == 6);
            snprintf(j.description, sizeof(j.description), "%s", argv[4]);
            size_t r = unhex(argv[5], j.client_record, sizeof(j.client_record)); (void)r;
            n = pp_ncp_create_job(buf, sizeof(buf), (uint32_t)strtoul(argv[3], 0, 0), &j);
            printf("%d ", n); if (n > 0) hexout(buf, (size_t)n); puts(""); return 0;
        }
        if (!strcmp(argv[2], "close")) {
            n = pp_ncp_close_job(buf, sizeof(buf), (uint32_t)strtoul(argv[3], 0, 0), (uint32_t)strtoul(argv[4], 0, 0));
            printf("%d ", n); if (n > 0) hexout(buf, (size_t)n); puts(""); return 0;
        }
        uint8_t in[512]; size_t len = unhex(argv[3], in, sizeof(in)); struct pp_ncp_job_reply r;
        int e = pp_ncp_parse_create_job(in, len, &r);
        printf("%d %u ", e, r.job_number); hexout(r.entry_time, 6); printf(" "); hexout(r.position_raw, 2); printf(" "); hexout(r.flags_raw, 2);
        printf(" %s ", r.file_name); hexout(r.file_handle_raw, 4); printf(" "); hexout(r.server_station_raw, 4); puts(""); return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "req")) {
        int n;
        if (!strcmp(argv[2], "get")) n = pp_ncp_get_object_id(buf, sizeof(buf), (uint16_t)strtoul(argv[3], 0, 0), argv[4]);
        else if (!strcmp(argv[2], "scan")) n = pp_ncp_scan_object(buf, sizeof(buf), (uint32_t)strtoul(argv[3], 0, 0), (uint16_t)strtoul(argv[4], 0, 0), argv[5]);
        else if (!strcmp(argv[2], "scanprop")) n = pp_ncp_scan_property(buf, sizeof(buf), (uint16_t)strtoul(argv[3], 0, 0), argv[4], (uint32_t)strtoul(argv[5], 0, 0), argv[6]);
        else n = pp_ncp_read_property(buf, sizeof(buf), (uint16_t)strtoul(argv[3], 0, 0), argv[4], (unsigned)strtoul(argv[5], 0, 0), argv[6]);
        printf("%d ", n); if (n > 0) hexout(buf, (size_t)n); puts(""); return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "rep")) {
        uint8_t in[512]; size_t n = unhex(argv[3], in, sizeof(in));
        if (!strcmp(argv[2], "get") || !strcmp(argv[2], "scan")) {
            struct pp_ncp_object o; int e = !strcmp(argv[2], "get") ? pp_ncp_parse_object_id(in, n, &o) : pp_ncp_parse_scan_object(in, n, &o);
            printf("%d %08x %04x %s %u %u %u\n", e, o.id, o.type, o.name, o.flags, o.security, o.has_properties);
        } else if (!strcmp(argv[2], "prop")) {
            struct pp_ncp_property p; int e = pp_ncp_parse_scan_property(in, n, &p);
            printf("%d %s %u %u %08x %u %u\n", e, p.name, p.flags, p.security, p.search_instance, p.value_available, p.more_properties);
        } else {
            struct pp_ncp_segment s; int e = pp_ncp_parse_segment(in, n, &s);
            printf("%d ", e); hexout(s.data, sizeof(s.data)); printf(" %u %u\n", s.more, s.flags);
        }
        return 0;
    }
    if (argc >= 7 && !strcmp(argv[1], "value")) {
        struct feed f = {.replies = argv + 6, .count = argc - 6};
        f.error_at = (int)strtol(getenv("NCP_ERROR_AT") ? getenv("NCP_ERROR_AT") : "0", 0, 0);
        f.poll_fail_at = (unsigned)strtoul(getenv("NCP_POLL_FAIL_AT") ? getenv("NCP_POLL_FAIL_AT") : "0", 0, 0);
        struct pp_ncp_ops ops = {&f, fpoll, fcall};
        size_t cap = strtoul(argv[5], 0, 0), len = 99; uint8_t *out = malloc(cap + 1); assert(out);
        int e = pp_ncp_read_value(&ops, (uint16_t)strtoul(argv[2], 0, 0), argv[3], argv[4], out, cap, &len);
        printf("%d %zu %u ", e, len, f.calls); hexout(out, e ? 0 : len); printf(" "); hexout(f.last_body, f.last_len); puts("");
        free(out); return 0;
    }
    return 2;
}
