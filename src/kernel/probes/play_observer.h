/* Private sustained-play instrumentation; no user ABI. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PLAY_OBSERVER_H
#define CIUKI_PLAY_OBSERVER_H
#include <stdint.h>
#include <stdbool.h>
#include "../../probes/win32_play/protocol.h"
#define PLAY_INPUTS 32u
#define PLAY_PENDING_INPUTS 64u
#define PLAY_HISTOGRAM 2002u
#define PLAY_PCM_BLOCKS 64u
#define PLAY_RECORDS (128u + PLAY_GAPS)
#define PLAY_FRAME_HISTORY 256u
#define PLAY_GAPS 256u
enum play_path { PLAY_2D, PLAY_3D, PLAY_AUDIO, PLAY_INPUT, PLAY_INTRO, PLAY_NETWORK, PLAY_EXIT, PLAY_PATHS };
enum play_renderer { PLAY_DDRAW, PLAY_GDI, PLAY_GL };
struct play_input {
    uint32_t id, message, key, latency_ms, latency_frames;
    bool delivered;
};
struct play_input_pending {
    uint32_t input, device, queued_ms, latest_ms, latest_message;
    bool queued;
};
struct play_config {
    char exe[260], checkpoint[32];
    uint32_t duration_ms, progress_address, progress_start, paths, renderer;
    uint32_t input_count, exit_code, exit_signed;
    struct play_input inputs[PLAY_INPUTS];
};
struct play_pcm {
    uint64_t first;
    uint32_t frames, at, active[8], audible[8];
};
struct play_observation {
    struct play_config config;
    uint32_t pid, desktop_pid, records, paths, shims, histogram[PLAY_HISTOGRAM];
    uint32_t gap_count, gap_dropped;
    struct { uint64_t start_ms, end_ms; } gaps[PLAY_GAPS];
    uint32_t frames, samples, stream_id, rate, channels, frame_ms[PLAY_FRAME_HISTORY];
    uint64_t bound_ms, begin_ms, end_ms, last_frame_ms, cpu_begin, cpu_end, exit_ms;
    uint64_t consumed, non_silent, underruns, transport_underruns, pcm_begin;
    uint32_t first_progress, last_progress, peak_bytes, exit_peak_bytes, width, height, bpp;
    uint32_t loader, loader_emitted, exit_code, exit_reason;
    struct play_pcm pcm[PLAY_PCM_BLOCKS];
    struct play_input_pending pending[PLAY_PENDING_INPUTS];
    unsigned pcm_head, pcm_count;
    bool armed, playing, measured, ending, stopped, bound_emitted, summary_emitted, exit_emitted, intro_start, intro_emitted, audio_seen, qualified, failed;
};
typedef void (*play_emit)(const char *, const char *, const char *, ...);
bool play_config_valid(const struct play_config *);
bool play_parse_config(const char *, struct play_config *);
void play_arm(struct play_observation *, const struct play_config *);
void play_bind(struct play_observation *, uint32_t pid, uint64_t now);
void play_frame(struct play_observation *, uint32_t renderer, uint64_t now);
void play_input_delivered(struct play_observation *, uint32_t device, uint32_t message, uint32_t key, uint32_t posted_ms, uint64_t now);
void play_input_queued(struct play_observation *, uint32_t device, uint32_t message, uint32_t key, uint32_t posted_ms);
void play_input_state(struct play_observation *, uint32_t device, uint32_t family, uint64_t now);
void play_pcm_mixed(struct play_observation *, uint64_t first, unsigned frames, const uint32_t active[8], const uint32_t audible[8]);
void play_pcm_retired(struct play_observation *, uint64_t played, uint64_t underruns, bool qualified);
void play_begin(struct play_observation *, uint64_t now, uint64_t cpu, uint32_t progress);
void play_end(struct play_observation *, uint64_t now, uint64_t cpu, uint32_t progress);
void play_publish_start(struct play_observation *, const char *, play_emit);
void play_publish_summary(struct play_observation *, const char *, play_emit);
void play_publish_exit(struct play_observation *, const char *, play_emit, uint64_t now);

/* Hooks only update resident, bounded state. No formatting, allocation, waits
 * or serial I/O; caller owns its existing serialization (UP kernel). */
struct process;
struct play_observation *play_runtime_get(void);
bool play_runtime_diagnostic(struct process *, const char *, uint32_t *enabled);
void play_runtime_exit(struct process *);
void play_runtime_stopping(struct process *);
void play_runtime_shims(struct process *, uint32_t);
void play_runtime_input(struct process *, uint32_t message, uint32_t key, uint32_t posted_ms);
void play_runtime_input_queued(struct process *, uint32_t message, uint32_t key, uint32_t posted_ms);
void play_runtime_network(struct process *, unsigned bytes);
uint32_t play_runtime_audio_pid(void);
void play_runtime_pcm(uint64_t first, unsigned frames, const uint32_t active[8], const uint32_t audible[8], unsigned starved);
void play_runtime_retired(uint64_t played, uint64_t underruns, bool qualified);
void play_runtime_audio_discard(void);
void play_runtime_stream(uint32_t generation, uint32_t rate, uint32_t channels);
void play_runtime_window(uint32_t pid, uint32_t sources);
void play_runtime_sample(void);
/* Controller only, IRQs enabled: attempt one serialized start-boundary
 * callback without waiting for a busy audio service turn. */
void audio_play_sample(void (*sample)(void));
#endif
