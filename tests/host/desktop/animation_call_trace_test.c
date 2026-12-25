/* SPDX-License-Identifier: MIT
 * Strong recorder replaces the compositor's small-link weak no-op hooks. */
#include "../../../apps/desktop/desktop.h"
#include <assert.h>
extern uint64_t ticks;
uint64_t detailed_ns, generic_ns;
void desk_trace_words(struct desktop *d, unsigned type, const uint64_t *v, unsigned n)
{
    (void)d;
    if (type==DT_CALL) {
        assert(n>=3 && v[2]>=v[1]);
        if (v[0]==0x30000u) detailed_ns=v[2]-v[1];
        else generic_ns=v[2]-v[1];
    }
    ticks+=400; /* deterministic serialization cost, outside the call */
}
void desk_trace_bytes(struct desktop *d, unsigned type, const void *p, size_t n)
{ (void)d; (void)type; (void)p; (void)n; ticks+=400; }
