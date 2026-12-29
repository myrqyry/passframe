/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#include <stdbool.h>

struct ab_queue_result { uint64_t timestamp; bool valid; };

/* Experimental capture-cycle estimate, NOT the device presentation clock.
 * Anchor to the individual buffer queue time rather than callback arrival;
 * use the same end-minus-duration convention as the legacy block fallback.
 * No sample generation, retiming of consecutive blocks, or drift correction.
 * Invalid or excessively old metadata is explicitly unqualified. */
static inline struct ab_queue_result ab_queue_stamp(uint64_t observed,
        uint64_t queued, uint32_t frames, uint32_t rate)
{
    struct ab_queue_result r = {0,false};
    if (!rate || !frames || !queued) return r;
    uint64_t duration=(uint64_t)frames*1000000000ULL/rate;
    if (!duration || duration>100000000ULL || queued<=duration) return r;
    if ((queued>observed && queued-observed>2000000ULL) ||
        (observed>queued && observed-queued>250000000ULL)) return r;
    r.timestamp=queued-duration;
    r.valid=true;
    return r;
}
