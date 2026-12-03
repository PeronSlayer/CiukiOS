/* SPDX-License-Identifier: MIT
 * Private AWL1 workload stream. All integers on disk are little endian.
 * No kernel/SDK ABI. See docs/validation/fx-animhw2.md. */
#ifndef DESK_ANIMATION_TRACE_H
#define DESK_ANIMATION_TRACE_H
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
struct desktop;
struct ciuki_message;
struct desk_packet;
struct desk_box;
#define DESK_TRACE_CAP (8u * 1024u * 1024u)
#define DESK_TRACE_ROTATIONS 4u
#define DESK_TRACE_MAX_ANIMATIONS 256u
enum desk_trace_event {
    DT_STATE=1, DT_ANIMATION, DT_WINDOW, DT_PIXELS, DT_CACHE, DT_REQUEST,
    DT_FIRST_PAINT, DT_FRAME_BEGIN, DT_FRAME_END, DT_CALL, DT_WAIT,
    DT_RESULT, DT_END, DT_REPAINT, DT_REDUCE, DT_NATIVE, DT_LABEL,
    DT_ACCEL, DT_BATCH, DT_RATES, DT_CHECK, DT_GPU, DT_BATCH_RESULT, DT_ALLOCATION, DT_GPU_STATE, DT_GPU_HASH, DT_PIXEL_SAMPLE
};
/* A null pointer is the entire disabled fast path: no clocks, allocations,
 * formatting, file checks or worker wakeups. Arguments must be cheap. */
int desk_trace_prepare(void);   /* desktop start: the capture worker, parked until a capture is armed */
int desk_trace_arm(struct desktop *, unsigned animations);
int desk_trace_ready(const struct desktop *);
uint64_t desk_trace_wake(const struct desktop *, uint64_t now);
int desk_trace_unmap(struct desktop *, void *, size_t);
unsigned desk_trace_remaining(const struct desktop *);
void desk_trace_dispose(struct desktop *);
void desk_trace_idle(struct desktop *);
void desk_trace_words(struct desktop *, unsigned, const uint64_t *, unsigned);
void desk_trace_bytes(struct desktop *, unsigned, const void *, size_t);
void desk_trace_windows(struct desktop *, int pixels);
void desk_trace_request(struct desktop *, int, const struct ciuki_message *);
void desk_trace_native(struct desktop *, int, const struct desk_packet *);
void desk_trace_begin(struct desktop *, int, int, struct desk_box, struct desk_box);
void desk_trace_frame(struct desktop *, int end, uint64_t measured_ns);
void desk_trace_paint(struct desktop *, int);
void desk_trace_surface(struct desktop *, int);
void desk_trace_image(struct desktop *, int, const uint32_t *, uint32_t, uint32_t, uint32_t);
/* The owner frees a traced image (malloc): 1 when the capture took it over and frees it itself. */
int desk_trace_adopt(struct desktop *, void *);
#define DESK_TRACE(d, event, ...) do { if ((d)->workload_trace) { \
    int trace_errno_ = errno; \
    const uint64_t trace_words_[] = {__VA_ARGS__}; \
    desk_trace_words((d), (event), trace_words_, \
        (unsigned)(sizeof(trace_words_)/sizeof(trace_words_[0]))); \
    errno = trace_errno_; \
} } while (0)
#endif
