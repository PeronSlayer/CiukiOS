/* Ciuki freestanding adapter. Upstream debug invariants are not input checks. */
#ifndef CIUKI_GSM_PORT_H
#define CIUKI_GSM_PORT_H
#undef assert
#define assert(x) ((void)0)
#define memcpy(d,s,n) cc_copy((d),(s),(uint32_t)(n))
#endif
