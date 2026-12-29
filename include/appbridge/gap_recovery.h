/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#include <stdbool.h>

enum ab_gap_kind { AB_GAP_PASS, AB_GAP_SILENCE, AB_GAP_DUPLICATE_EMPTY, AB_GAP_RESET };
struct ab_gap_state { bool valid; uint64_t last, end; uint32_t frames, clock_id; };
struct ab_gap_result { enum ab_gap_kind kind; uint32_t frames; uint64_t timestamp; };

/* Experimental 48kHz bounded, explicitly accounted gap preservation.
 * Only insert neutral samples for a positive gap that rounds to a whole
 * sample within 2us; never stretch, replay or invent missing hitsounds.
 * Duplicate empty buffer may be discarded only for identical interval.
 * Unknown clock, rate, overlapping nonempty data, large gap: reset,
 * preserve original block and let downstream handle discontinuity.
 */
static inline struct ab_gap_result ab_gap_plan(struct ab_gap_state *s,
        uint64_t ts, uint32_t frames, uint32_t rate, uint32_t clock_id,
        bool trusted, bool empty)
{
    struct ab_gap_result r={AB_GAP_PASS,0,0};
    if (!trusted || !ts || !frames || frames>2400 || rate!=48000 ||
        ts>UINT64_MAX-50000000ULL) {
        s->valid=false; r.kind=AB_GAP_RESET; return r;
    }
    uint64_t end=ts+(uint64_t)frames*1000000000ULL/rate;
    if (s->valid) {
        if (clock_id!=s->clock_id) r.kind=AB_GAP_RESET;
        else if (empty && ts==s->last && frames==s->frames) {
            r.kind=AB_GAP_DUPLICATE_EMPTY; return r;
        } else if (ts>=s->end && ts-s->end<=2000ULL) {
            /* Subsample rounding. */
        } else if (ts<s->end && s->end-ts<=2000ULL && ts>s->last) {
            /* Subsample rounding. */
        } else if (ts>s->end && ts-s->end<=50000000ULL) {
            uint64_t delta=ts-s->end;
            uint32_t count=(uint32_t)((delta*rate+500000000ULL)/1000000000ULL);
            uint64_t nominal=(uint64_t)count*1000000000ULL/rate;
            uint64_t err=delta>nominal?delta-nominal:nominal-delta;
            if (count && count<=2400 && err<=2000ULL) {
                r.kind=AB_GAP_SILENCE; r.frames=count; r.timestamp=s->end;
            } else r.kind=AB_GAP_RESET;
        } else r.kind=AB_GAP_RESET;
    }
    s->valid=true;s->last=ts;s->end=end;s->frames=frames;s->clock_id=clock_id;
    return r;
}
