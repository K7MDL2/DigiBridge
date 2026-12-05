#pragma once

#include <assert.h>
#include <stdint.h>
#include <string.h>

#define UAC_TX_TIMING_EVENT_CAPACITY 32
#define UAC_TX_TIMING_WINDOW_CAPACITY 32
#define UAC_TX_TIMING_WINDOW_US INT64_C(500000)

typedef enum {
    UAC_TX_TIMING_COMPLETE_GAP,
    UAC_TX_TIMING_SUBMIT_GAP,
    UAC_TX_TIMING_RESUBMIT_DELAY,
    UAC_TX_TIMING_SUBMIT_CALL,
    UAC_TX_TIMING_KIND_COUNT,
} uac_tx_timing_kind_t;

typedef struct {
    int64_t at_us, delta_us;
    uint32_t sequence, ring_bytes;
    uac_tx_timing_kind_t kind;
} uac_tx_timing_event_t;

typedef struct {
    uac_tx_timing_event_t worst[UAC_TX_TIMING_KIND_COUNT];
    uint32_t counts[UAC_TX_TIMING_KIND_COUNT];
} uac_tx_timing_window_t;

typedef struct {
    int64_t start_us, first_submit_us, last_submit_us;
    int64_t first_complete_us, last_complete_us;
    int64_t max_complete_gap_us, max_submit_gap_us;
    int64_t max_resubmit_delay_us, max_submit_call_us;
    uint32_t urb_us, frame_us, completed, submitted;
    uint32_t complete_gaps, submit_gaps, resubmit_delays, slow_submit_calls;
    uint32_t event_count, dropped_events, reordered_submits;
    uac_tx_timing_event_t events[UAC_TX_TIMING_EVENT_CAPACITY];
    uint32_t window_count, window_overflow_events;
    uac_tx_timing_window_t windows[UAC_TX_TIMING_WINDOW_CAPACITY];
} uac_tx_timing_t;

static inline void uac_tx_timing_init(uac_tx_timing_t *timing, int64_t now_us,
                                      uint32_t urb_us, uint32_t frame_us)
{
    assert(frame_us && urb_us >= frame_us);
    memset(timing, 0, sizeof(*timing));
    timing->start_us = now_us;
    timing->urb_us = urb_us;
    timing->frame_us = frame_us;
}

static inline void uac_tx_timing_record(uac_tx_timing_t *timing,
                                        uac_tx_timing_kind_t kind, int64_t now_us,
                                        int64_t delta_us, uint32_t sequence,
                                        uint32_t ring_bytes)
{
    assert(now_us >= timing->start_us && delta_us >= 0);
    assert(kind >= 0 && kind < UAC_TX_TIMING_KIND_COUNT);
    const uac_tx_timing_event_t event = {
        .at_us = now_us - timing->start_us,
        .delta_us = delta_us,
        .sequence = sequence,
        .ring_bytes = ring_bytes,
        .kind = kind,
    };
    const int64_t index = event.at_us / UAC_TX_TIMING_WINDOW_US;
    if (index < UAC_TX_TIMING_WINDOW_CAPACITY) {
        uac_tx_timing_window_t *window = &timing->windows[index];
        if (++window->counts[kind] == 1 || delta_us > window->worst[kind].delta_us) {
            window->worst[kind] = event;
        }
        if ((uint32_t)index >= timing->window_count) {
            timing->window_count = (uint32_t)index + 1;
        }
    } else {
        ++timing->window_overflow_events;
    }
    if (timing->event_count == UAC_TX_TIMING_EVENT_CAPACITY) {
        ++timing->dropped_events;
        return;
    }
    timing->events[timing->event_count++] = event;
}

static inline void uac_tx_timing_complete(uac_tx_timing_t *timing, int64_t now_us)
{
    if (timing->completed) {
        const int64_t gap = now_us - timing->last_complete_us;
        assert(gap >= 0);
        if (gap > timing->max_complete_gap_us) {
            timing->max_complete_gap_us = gap;
        }
        if (gap > (int64_t)timing->urb_us + timing->frame_us) {
            ++timing->complete_gaps;
            uac_tx_timing_record(timing, UAC_TX_TIMING_COMPLETE_GAP, now_us,
                                 gap, timing->completed + 1, 0);
        }
    } else {
        timing->first_complete_us = now_us;
    }
    ++timing->completed;
    timing->last_complete_us = now_us;
}

static inline void uac_tx_timing_submit(uac_tx_timing_t *timing, int64_t begin_us,
                                        int64_t end_us, int64_t completed_at_us,
                                        uint32_t ring_bytes)
{
    assert(end_us >= begin_us);
    const uint32_t sequence = timing->submitted + 1;
    if (timing->submitted) {
        const int64_t gap = begin_us - timing->last_submit_us;
        if (gap < 0) {
            // Concurrent submitters can return in a different order than their API-entry times.
            ++timing->reordered_submits;
        }
        if (gap > timing->max_submit_gap_us) {
            timing->max_submit_gap_us = gap;
        }
        if (gap > (int64_t)timing->urb_us + timing->frame_us) {
            ++timing->submit_gaps;
            uac_tx_timing_record(timing, UAC_TX_TIMING_SUBMIT_GAP, begin_us,
                                 gap, sequence, ring_bytes);
        }
    } else {
        timing->first_submit_us = begin_us;
    }
    if (completed_at_us) {
        const int64_t delay = begin_us - completed_at_us;
        assert(delay >= 0);
        if (delay > timing->max_resubmit_delay_us) {
            timing->max_resubmit_delay_us = delay;
        }
        if (delay > timing->frame_us) {
            ++timing->resubmit_delays;
            uac_tx_timing_record(timing, UAC_TX_TIMING_RESUBMIT_DELAY, begin_us,
                                 delay, sequence, ring_bytes);
        }
    }
    const int64_t call_us = end_us - begin_us;
    if (call_us > timing->max_submit_call_us) {
        timing->max_submit_call_us = call_us;
    }
    if (call_us > timing->frame_us) {
        ++timing->slow_submit_calls;
        uac_tx_timing_record(timing, UAC_TX_TIMING_SUBMIT_CALL, end_us,
                             call_us, sequence, ring_bytes);
    }
    if (!timing->submitted || begin_us < timing->first_submit_us) {
        timing->first_submit_us = begin_us;
    }
    if (!timing->submitted || begin_us > timing->last_submit_us) {
        timing->last_submit_us = begin_us;
    }
    ++timing->submitted;
}
