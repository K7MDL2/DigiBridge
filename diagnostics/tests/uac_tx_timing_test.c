#include "../usb/uac_tx_timing.h"
#include "../usb/usb_hcd_tx_timing.h"

static void test_initial_and_nominal_cadence(void)
{
    uac_tx_timing_t timing;
    uac_tx_timing_init(&timing, 100, 3000, 1000);
    uac_tx_timing_submit(&timing, 100000, 100020, 0, 9000);
    uac_tx_timing_complete(&timing, 103000);
    uac_tx_timing_submit(&timing, 103100, 103120, 103000, 8424);
    uac_tx_timing_complete(&timing, 106000);
    assert(timing.completed == 2 && timing.submitted == 2);
    assert(timing.first_submit_us == 100000);
    assert(timing.first_complete_us == 103000 && timing.last_complete_us == 106000);
    assert(timing.max_complete_gap_us == 3000);
    assert(timing.max_resubmit_delay_us == 100);
    assert(timing.max_submit_call_us == 20);
    assert(timing.event_count == 0);
}

static void test_thresholds_and_event_details(void)
{
    uac_tx_timing_t timing;
    uac_tx_timing_init(&timing, 100, 3000, 1000);
    uac_tx_timing_complete(&timing, 200);
    uac_tx_timing_complete(&timing, 4200);
    assert(timing.complete_gaps == 0);
    uac_tx_timing_complete(&timing, 8201);
    assert(timing.complete_gaps == 1);
    assert(timing.events[0].kind == UAC_TX_TIMING_COMPLETE_GAP);
    assert(timing.events[0].at_us == 8101 && timing.events[0].delta_us == 4001);
    assert(timing.events[0].sequence == 3);

    uac_tx_timing_submit(&timing, 9201, 10201, 8201, 5000);
    assert(timing.resubmit_delays == 0 && timing.slow_submit_calls == 0);
    uac_tx_timing_submit(&timing, 13201, 13202, 0, 4000);
    assert(timing.submit_gaps == 0);
    uac_tx_timing_submit(&timing, 17202, 18203, 16201, 3000);
    assert(timing.submit_gaps == 1 && timing.resubmit_delays == 1);
    assert(timing.slow_submit_calls == 1);
    assert(timing.events[1].kind == UAC_TX_TIMING_SUBMIT_GAP);
    assert(timing.events[2].kind == UAC_TX_TIMING_RESUBMIT_DELAY);
    assert(timing.events[3].kind == UAC_TX_TIMING_SUBMIT_CALL);
    assert(timing.events[1].ring_bytes == 3000);
    assert(timing.events[2].sequence == 3);
}

static void test_bounded_events_and_resume_reset(void)
{
    uac_tx_timing_t timing;
    const int64_t start = INT64_C(5000000000);
    uac_tx_timing_init(&timing, start, 3000, 1000);
    for (int i = 0; i < 40; ++i) {
        uac_tx_timing_complete(&timing, start + i * INT64_C(5000));
    }
    assert(timing.complete_gaps == 39);
    assert(timing.event_count == UAC_TX_TIMING_EVENT_CAPACITY);
    assert(timing.dropped_events == 7);
    assert(timing.events[0].at_us == 5000);
    assert(timing.events[31].at_us == 160000);
    assert(timing.max_complete_gap_us == 5000);
    uac_tx_timing_init(&timing, start + 1000000, 3000, 1000);
    uac_tx_timing_complete(&timing, start + 2000000);
    assert(timing.completed == 1 && timing.max_complete_gap_us == 0);
    assert(timing.event_count == 0 && timing.dropped_events == 0);
}

static void test_concurrent_submit_observation_order(void)
{
    uac_tx_timing_t timing;
    uac_tx_timing_init(&timing, 100, 3000, 1000);
    uac_tx_timing_submit(&timing, 5000, 5100, 0, 5000);
    uac_tx_timing_submit(&timing, 4000, 5200, 0, 4000);
    uac_tx_timing_submit(&timing, 8000, 8100, 0, 3000);
    assert(timing.reordered_submits == 1);
    assert(timing.first_submit_us == 4000 && timing.last_submit_us == 8000);
    assert(timing.max_submit_gap_us == 3000 && timing.submit_gaps == 0);
    assert(timing.slow_submit_calls == 1);
}

static void test_windows_retain_late_events_after_detail_saturation(void)
{
    uac_tx_timing_t timing;
    const int64_t start = INT64_C(5000000000);
    uac_tx_timing_init(&timing, start, 3000, 1000);
    for (int i = 0; i <= 2000; ++i) {
        uac_tx_timing_complete(&timing, start + i * INT64_C(5000));
    }
    assert(timing.event_count == UAC_TX_TIMING_EVENT_CAPACITY);
    assert(timing.dropped_events == 1968);
    assert(timing.windows[19].counts[UAC_TX_TIMING_COMPLETE_GAP] == 100);
    assert(timing.windows[19].worst[UAC_TX_TIMING_COMPLETE_GAP].at_us == 9500000);
    uac_tx_timing_complete(&timing, start + 10006000);
    uac_tx_timing_submit(&timing, start + 10010000, start + 10011500,
                         start + 10008000, 9000);
    uac_tx_timing_submit(&timing, start + 10015000, start + 10016000,
                         start + 10014000, 8000);
    uac_tx_timing_submit(&timing, start + 10020000, start + 10022000,
                         start + 10018000, 7000);
    assert(timing.window_count == 21 && timing.window_overflow_events == 0);
    const uac_tx_timing_window_t *window = &timing.windows[20];
    for (int kind = 0; kind < UAC_TX_TIMING_KIND_COUNT; ++kind) {
        assert(window->counts[kind] == 2);
    }
    assert(window->worst[UAC_TX_TIMING_COMPLETE_GAP].delta_us == 6000);
    assert(window->worst[UAC_TX_TIMING_COMPLETE_GAP].at_us == 10006000);
    assert(window->worst[UAC_TX_TIMING_SUBMIT_GAP].at_us == 10015000);
    assert(window->worst[UAC_TX_TIMING_SUBMIT_GAP].sequence == 2);
    assert(window->worst[UAC_TX_TIMING_SUBMIT_GAP].ring_bytes == 8000);
    assert(window->worst[UAC_TX_TIMING_RESUBMIT_DELAY].at_us == 10010000);
    assert(window->worst[UAC_TX_TIMING_SUBMIT_CALL].delta_us == 2000);
    assert(window->worst[UAC_TX_TIMING_SUBMIT_CALL].at_us == 10022000);
    assert(window->worst[UAC_TX_TIMING_SUBMIT_CALL].ring_bytes == 7000);
}

static void test_window_boundaries_overflow_and_resume_reset(void)
{
    uac_tx_timing_t timing;
    const int64_t start = INT64_C(5000000000);
    uac_tx_timing_init(&timing, start, 3000, 1000);
    uac_tx_timing_record(&timing, UAC_TX_TIMING_COMPLETE_GAP, start + 499999, 5000, 1, 0);
    uac_tx_timing_record(&timing, UAC_TX_TIMING_COMPLETE_GAP, start + 500000, 6000, 2, 0);
    uac_tx_timing_record(&timing, UAC_TX_TIMING_COMPLETE_GAP, start + 15999999, 7000, 3, 0);
    uac_tx_timing_record(&timing, UAC_TX_TIMING_COMPLETE_GAP, start + 16000000, 8000, 4, 0);
    assert(timing.windows[0].counts[UAC_TX_TIMING_COMPLETE_GAP] == 1);
    assert(timing.windows[1].worst[UAC_TX_TIMING_COMPLETE_GAP].at_us == 500000);
    assert(timing.windows[31].worst[UAC_TX_TIMING_COMPLETE_GAP].at_us == 15999999);
    assert(timing.window_count == 32 && timing.window_overflow_events == 1);
    uac_tx_timing_init(&timing, start + 20000000, 3000, 1000);
    assert(timing.window_count == 0 && timing.window_overflow_events == 0);
    assert(timing.windows[0].counts[UAC_TX_TIMING_COMPLETE_GAP] == 0);
    assert(timing.windows[1].worst[UAC_TX_TIMING_COMPLETE_GAP].delta_us == 0);
    assert(timing.windows[31].counts[UAC_TX_TIMING_COMPLETE_GAP] == 0);
}

static void test_hcd_delayed_dispatch_does_not_imply_rearm(void)
{
    usb_hcd_tx_timing_t timing;
    usb_hcd_tx_init(&timing, 100, 3000, 1000);
    usb_hcd_tx_rearm(&timing, 200, 0, 0, 62, 2, 0);
    usb_hcd_tx_done(&timing, 3200, 0);
    usb_hcd_tx_done(&timing, 6200, 0);
    usb_hcd_tx_dispatch(&timing, 3200, 1, 9200, 1);
    usb_hcd_tx_dispatch(&timing, 6200, 2, 9300, 1);
    assert(timing.rearms == 1 && timing.done_gaps == 0);
    assert(timing.dispatched == 2 && timing.dispatch_delays == 2);
    assert(timing.max_dispatch_delay_us == 6000);
    assert(timing.windows[0].worst[USB_HCD_TX_DISPATCH_DELAY].sequence == 1);
    assert(timing.windows[0].worst[USB_HCD_TX_DISPATCH_DELAY].core == 1);
    assert(timing.rearm[0].completed == 0 && timing.rearm[0].last_done_us == -1);
    assert(timing.rearm[0].last_dispatch_us == -1 && timing.rearm[0].start_index == 2);
    usb_hcd_tx_rearm(&timing, 9400, 0, 1, 10, 14, 1);
    assert(timing.rearm[1].last_done_us == 6100);
    assert(timing.rearm[1].last_dispatch_us == 9200);
    assert(timing.rearm[1].completed == 2 && timing.rearm[1].done == 1);
}

static void test_hcd_thresholds_ties_and_stale_epoch(void)
{
    usb_hcd_tx_timing_t timing;
    usb_hcd_tx_init(&timing, 10000, 3000, 1000);
    usb_hcd_tx_dispatch(&timing, 9000, 99, 10000, 1);
    assert(timing.stale_dispatches == 1 && timing.dispatched == 0);
    usb_hcd_tx_done(&timing, 10100, 0);
    usb_hcd_tx_dispatch(&timing, 10100, 1, 11100, 1);
    usb_hcd_tx_done(&timing, 14100, 0);
    usb_hcd_tx_dispatch(&timing, 14100, 2, 15101, 1);
    usb_hcd_tx_done(&timing, 18101, 0);
    usb_hcd_tx_dispatch(&timing, 18101, 3, 19102, 0);
    assert(timing.done_gaps == 1 && timing.dispatch_delays == 2);
    assert(timing.max_done_gap_us == 4001);
    assert(timing.windows[0].worst[USB_HCD_TX_DISPATCH_DELAY].sequence == 2);
    assert(timing.windows[0].worst[USB_HCD_TX_DISPATCH_DELAY].core == 1);
}

static void test_hcd_retention_boundaries_and_reset(void)
{
    usb_hcd_tx_timing_t timing;
    usb_hcd_tx_init(&timing, 100, 3000, 1000);
    for (int i = 0; i < 70; ++i) {
        usb_hcd_tx_rearm(&timing, 200 + i * INT64_C(500000), 0, 0, i, i % 64, 0);
    }
    assert(timing.rearms == 70 && timing.rearm_count == 64 && timing.dropped_rearms == 6);
    assert(timing.rearm[63].at_us == 31500100);
    usb_hcd_tx_window(&timing, USB_HCD_TX_DONE_GAP, 500099, 5000, 1, 0);
    usb_hcd_tx_window(&timing, USB_HCD_TX_DONE_GAP, 500100, 6000, 2, 0);
    usb_hcd_tx_window(&timing, USB_HCD_TX_DONE_GAP, 16000099, 7000, 3, 0);
    usb_hcd_tx_window(&timing, USB_HCD_TX_DONE_GAP, 16000100, 8000, 4, 0);
    assert(timing.windows[0].counts[USB_HCD_TX_DONE_GAP] == 1);
    assert(timing.windows[1].worst[USB_HCD_TX_DONE_GAP].at_us == 500000);
    assert(timing.windows[31].worst[USB_HCD_TX_DONE_GAP].at_us == 15999999);
    assert(timing.window_count == 32 && timing.out_of_range == 1);
    usb_hcd_tx_init(&timing, 20000100, 3000, 1000);
    assert(timing.rearms == 0 && timing.stale_dispatches == 0 && timing.window_count == 0);
    assert(timing.dropped_rearms == 0 && timing.out_of_range == 0);
    assert(timing.rearm[63].at_us == 0);
    assert(timing.windows[31].counts[USB_HCD_TX_DONE_GAP] == 0);
}

#ifdef CONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING
static void test_same_urb_submit_path_retention_and_validation(void)
{
    usb_hcd_tx_timing_t timing;
    usb_hcd_tx_init(&timing, 100, 3000, 1000);
    usb_hcd_tx_done(&timing, 200, 0);
    const usb_hcd_tx_path_t path = {
        .done_us = 200, .dispatch_us = 7000, .refill_us = 7020,
        .ring_locked_us = 7040, .submit_us = 7060, .ep_wait_us = 7080,
        .ep_locked_us = 8000, .ep_ready_us = 8010, .enqueue_us = 8020,
        .hcd_wait_us = 8030, .hcd_locked_us = 8040, .sequence = 1,
    };
    usb_hcd_tx_rearm(&timing, 8100, 0, 2, 62, 2, 1);
    usb_hcd_tx_record_path(&timing, 0, &path);
    assert(timing.invalid_paths == 0);
    assert(timing.rearm[0].path.sequence == 1);
    assert(timing.rearm[0].path.done_us == 200);
    assert(timing.rearm[0].path.ep_locked_us - timing.rearm[0].path.ep_wait_us == 920);
    usb_hcd_tx_path_t bad = path;
    bad.ep_locked_us = 0;
    usb_hcd_tx_rearm(&timing, 8200, 0, 2, 63, 3, 0);
    usb_hcd_tx_record_path(&timing, 1, &bad);
    assert(timing.invalid_paths == 1 && timing.rearm[1].path.ep_locked_us == 0);
    usb_hcd_tx_path_t initial = path;
    initial.sequence = 0;
    initial.done_us = initial.dispatch_us = 0;
    usb_hcd_tx_rearm(&timing, 8300, 0, 0, 0, 4, 1);
    usb_hcd_tx_record_path(&timing, 2, &initial);
    assert(timing.invalid_paths == 1);
    for (uint32_t index = 3; index < USB_HCD_TX_REARM_CAPACITY; ++index) {
        usb_hcd_tx_rearm(&timing, 8400 + index, 0, 2, 0, 4, 1);
        usb_hcd_tx_record_path(&timing, index, &path);
    }
    assert(timing.rearm_count == USB_HCD_TX_REARM_CAPACITY);
    usb_hcd_tx_rearm(&timing, 9000, 0, 2, 0, 4, 1);
    usb_hcd_tx_record_path(&timing, USB_HCD_TX_REARM_CAPACITY, &bad);
    assert(timing.dropped_rearms == 1 && timing.invalid_paths == 1);
    assert(timing.rearm[63].path.ep_locked_us == 8000);
    usb_hcd_tx_init(&timing, 10000, 3000, 1000);
    assert(timing.invalid_paths == 0 && timing.rearm[63].path.sequence == 0);
}
#endif

int main(void)
{
    test_initial_and_nominal_cadence();
    test_thresholds_and_event_details();
    test_bounded_events_and_resume_reset();
    test_concurrent_submit_observation_order();
    test_windows_retain_late_events_after_detail_saturation();
    test_window_boundaries_overflow_and_resume_reset();
    test_hcd_delayed_dispatch_does_not_imply_rearm();
    test_hcd_thresholds_ties_and_stale_epoch();
    test_hcd_retention_boundaries_and_reset();
#ifdef CONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING
    test_same_urb_submit_path_retention_and_validation();
#endif
    return 0;
}
