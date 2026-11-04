/* Private, bounded acceptance evidence. No user ABI. GPL-2.0-only. */
#ifndef CIUKI_DOSPROOF_H
#define CIUKI_DOSPROOF_H
#include <ciuki/audio_vm.h>
struct dosproof_energy {
    uint64_t frames;
    uint64_t energy[2];
    uint64_t nonzero[2];
};
struct dosproof_output {
    struct dosproof_energy pcm, opl, sink;
    uint64_t starved, fifo, halts;
    uint32_t rate;
};
/* Only call after a successful backend publication; retries retain pending
 * source evidence. Sink describes the actual post-master publication. Source
 * components are independently gain-adjusted projections, not isolated DACs. */
void audio_vm_delivered(const struct audio_frame *frames, unsigned count);
bool audio_vm_output(struct dosvm_key key, struct dosproof_output *out);
/* Existing vm-clock task, after device turns, physical IF enabled. Bounded
 * coherent snapshots for all attached slots, including idle/OPL-only VMs.
 * Only copies/enqueues; device-work emits through bounded periodic logging. */
void audio_vm_output_poll(void);
#endif
