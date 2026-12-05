#pragma once

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#define USB_HCD_TX_REARM_CAPACITY 64
#define USB_HCD_TX_WINDOW_CAPACITY 32
#define USB_HCD_TX_WINDOW_US INT64_C(500000)

typedef enum {
    USB_HCD_TX_DONE_GAP,
    USB_HCD_TX_DISPATCH_DELAY,
    USB_HCD_TX_KIND_COUNT,
} usb_hcd_tx_kind_t;

typedef struct {
    int64_t at_us, delta_us;
    uint32_t sequence, core;
} usb_hcd_tx_event_t;

typedef struct {
    usb_hcd_tx_event_t worst[USB_HCD_TX_KIND_COUNT];
    uint32_t counts[USB_HCD_TX_KIND_COUNT];
} usb_hcd_tx_window_t;

typedef struct {
    int64_t done_us, dispatch_us, refill_us, ring_locked_us, submit_us;
    int64_t ep_wait_us, ep_locked_us, ep_ready_us, enqueue_us, hcd_wait_us, hcd_locked_us;
    uint32_t sequence;
} usb_hcd_tx_path_t;

typedef struct {
    int64_t at_us, last_done_us, last_dispatch_us;
    uint32_t completed, pending, done, frame, start_index, core;
#ifdef CONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING
    usb_hcd_tx_path_t path;
#endif
} usb_hcd_tx_rearm_t;

typedef struct {
    int64_t start_us, first_done_us, last_done_us, last_dispatch_us;
    int64_t max_done_gap_us, max_dispatch_delay_us;
    uint32_t urb_us, frame_us, completed, dispatched, stale_dispatches;
    uint32_t done_gaps, dispatch_delays, rearms, rearm_count, dropped_rearms;
    uint32_t window_count, out_of_range;
#ifdef CONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING
    uint32_t invalid_paths;
#endif
    usb_hcd_tx_rearm_t rearm[USB_HCD_TX_REARM_CAPACITY];
    usb_hcd_tx_window_t windows[USB_HCD_TX_WINDOW_CAPACITY];
} usb_hcd_tx_timing_t;

#ifdef ESP_PLATFORM
#define USB_HCD_TX_INLINE static inline __attribute__((always_inline))
#else
#define USB_HCD_TX_INLINE static inline
#endif

USB_HCD_TX_INLINE void usb_hcd_tx_init(usb_hcd_tx_timing_t *timing, int64_t start_us,
                                      uint32_t urb_us, uint32_t frame_us)
{
    assert(start_us > 0 && frame_us && urb_us >= frame_us);
    memset(timing, 0, sizeof(*timing));
    timing->start_us = start_us;
    timing->urb_us = urb_us;
    timing->frame_us = frame_us;
}

USB_HCD_TX_INLINE void usb_hcd_tx_window(usb_hcd_tx_timing_t *timing,
                                        usb_hcd_tx_kind_t kind, int64_t now_us,
                                        int64_t delta_us, uint32_t sequence,
                                        uint32_t core)
{
    assert(now_us >= timing->start_us && delta_us >= 0);
    assert(kind >= 0 && kind < USB_HCD_TX_KIND_COUNT);
    const int64_t at_us = now_us - timing->start_us;
    const int64_t index = at_us / USB_HCD_TX_WINDOW_US;
    if (index >= USB_HCD_TX_WINDOW_CAPACITY) {
        ++timing->out_of_range;
        return;
    }
    usb_hcd_tx_window_t *window = &timing->windows[index];
    if (++window->counts[kind] == 1 || delta_us > window->worst[kind].delta_us) {
        window->worst[kind] = (usb_hcd_tx_event_t) {
            .at_us = at_us, .delta_us = delta_us,
            .sequence = sequence, .core = core,
        };
    }
    if ((uint32_t)index >= timing->window_count) {
        timing->window_count = (uint32_t)index + 1;
    }
}

USB_HCD_TX_INLINE uint32_t usb_hcd_tx_done(usb_hcd_tx_timing_t *timing,
                                          int64_t now_us, uint32_t core)
{
    assert(now_us >= timing->start_us && now_us >= timing->last_done_us);
    if (timing->completed) {
        const int64_t gap = now_us - timing->last_done_us;
        if (gap > timing->max_done_gap_us) {
            timing->max_done_gap_us = gap;
        }
        if (gap > (int64_t)timing->urb_us + timing->frame_us) {
            ++timing->done_gaps;
            usb_hcd_tx_window(timing, USB_HCD_TX_DONE_GAP, now_us, gap,
                              timing->completed + 1, core);
        }
    } else {
        timing->first_done_us = now_us;
    }
    timing->last_done_us = now_us;
    return ++timing->completed;
}

USB_HCD_TX_INLINE void usb_hcd_tx_dispatch(usb_hcd_tx_timing_t *timing,
                                          int64_t done_us, uint32_t sequence,
                                          int64_t now_us, uint32_t core)
{
    assert(done_us > 0 && now_us >= done_us);
    if (done_us < timing->start_us) {
        ++timing->stale_dispatches;
        return;
    }
    assert(sequence > 0 && sequence <= timing->completed);
    const int64_t delay = now_us - done_us;
    ++timing->dispatched;
    timing->last_dispatch_us = now_us;
    if (delay > timing->max_dispatch_delay_us) {
        timing->max_dispatch_delay_us = delay;
    }
    if (delay > timing->frame_us) {
        ++timing->dispatch_delays;
        usb_hcd_tx_window(timing, USB_HCD_TX_DISPATCH_DELAY, now_us, delay,
                          sequence, core);
    }
}

USB_HCD_TX_INLINE void usb_hcd_tx_rearm(usb_hcd_tx_timing_t *timing, int64_t now_us,
                                       uint32_t pending, uint32_t done,
                                       uint32_t frame, uint32_t start_index,
                                       uint32_t core)
{
    assert(now_us >= timing->start_us);
    ++timing->rearms;
    if (timing->rearm_count == USB_HCD_TX_REARM_CAPACITY) {
        ++timing->dropped_rearms;
        return;
    }
    timing->rearm[timing->rearm_count++] = (usb_hcd_tx_rearm_t) {
        .at_us = now_us - timing->start_us,
        .last_done_us = timing->completed ? timing->last_done_us - timing->start_us : -1,
        .last_dispatch_us = timing->dispatched ? timing->last_dispatch_us - timing->start_us : -1,
        .completed = timing->completed, .pending = pending, .done = done,
        .frame = frame, .start_index = start_index, .core = core,
    };
}

#ifdef CONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING
USB_HCD_TX_INLINE void usb_hcd_tx_record_path(usb_hcd_tx_timing_t *timing,
                                             uint32_t index,
                                             const usb_hcd_tx_path_t *path)
{
    if (index == USB_HCD_TX_REARM_CAPACITY) {
        return; // The rearm recorder already counted this dropped event.
    }
    assert(index < timing->rearm_count);
    timing->rearm[index].path = *path;
    const bool previous_valid = path->sequence ?
        path->sequence <= timing->completed && path->done_us >= timing->start_us &&
        path->dispatch_us >= path->done_us && path->refill_us >= path->dispatch_us :
        path->done_us == 0 && path->dispatch_us == 0;
    if (!previous_valid || path->refill_us < timing->start_us ||
        path->ring_locked_us < path->refill_us || path->submit_us < path->ring_locked_us ||
        path->ep_wait_us < path->submit_us || path->ep_locked_us < path->ep_wait_us ||
        path->ep_ready_us < path->ep_locked_us || path->enqueue_us < path->ep_ready_us ||
        path->hcd_wait_us < path->enqueue_us || path->hcd_locked_us < path->hcd_wait_us ||
        path->hcd_locked_us > timing->start_us + timing->rearm[index].at_us) {
        ++timing->invalid_paths;
    }
}
#endif

#undef USB_HCD_TX_INLINE

#ifdef ESP_PLATFORM
#include "esp_err.h"

esp_err_t digibridge_hcd_tx_begin(const void *owner, uint8_t addr, uint8_t ep,
                                 int64_t start_us, uint32_t urb_us);
void digibridge_hcd_tx_finish(const void *owner);
void digibridge_hcd_tx_cancel(const void *owner);
void digibridge_hcd_tx_dispatch(int64_t done_us, uint32_t sequence,
                                int64_t now_us, uint32_t core);
#ifdef CONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING
#include "usb/usb_types_stack.h"
void digibridge_hcd_tx_refill(usb_transfer_t *transfer, int64_t refill_us,
                              int64_t ring_locked_us, bool fresh);
#endif
#endif
