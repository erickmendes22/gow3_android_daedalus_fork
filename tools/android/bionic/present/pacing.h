/* Presentation admission only. Never release a buffer already handed to SurfaceFlinger.
 * All operations are serialized by the present server mutex. */
#pragma once
#include <stdint.h>

typedef struct {
    unsigned target, display, pending, peak;
    uint64_t epoch, received, submitted, completed, discarded;
} Gow3Pacing;

static inline int gow3_pacing_bounded(const Gow3Pacing* p, unsigned buffers) {
    return buffers >= 3 && p->display > 0 && p->target > p->display;
}
static inline int gow3_pacing_drop(const Gow3Pacing* p, unsigned buffers) {
    return gow3_pacing_bounded(p, buffers) && p->pending != 0;
}
static inline void gow3_pacing_reset(Gow3Pacing* p) {
    ++p->epoch;
    p->pending = 0;
}
static inline uint64_t gow3_pacing_submit(Gow3Pacing* p) {
    ++p->submitted;
    ++p->pending;
    if (p->pending > p->peak) p->peak = p->pending;
    return p->epoch;
}
static inline void gow3_pacing_complete(Gow3Pacing* p, uint64_t epoch) {
    if (p->epoch == epoch && p->pending) {
        --p->pending;
        ++p->completed;
    }
}
