# Every USB source must use the same build-local private URB layout.
idf_component_get_property(usb_dir espressif__usb COMPONENT_DIR)
idf_component_get_property(usb_lib espressif__usb COMPONENT_LIB)
set(usb_private_generated "${CMAKE_CURRENT_BINARY_DIR}/usb_diag_private")
file(MAKE_DIRECTORY "${usb_private_generated}")
file(GLOB usb_private_headers CONFIGURE_DEPENDS "${usb_dir}/private_include/*.h")
foreach(header IN LISTS usb_private_headers)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${header}")
    get_filename_component(name "${header}" NAME)
    file(READ "${header}" header_code)
    if(name STREQUAL "usb_private.h")
        usb_diag_replace(header_code [=[    uint32_t hcd_var;
]=] [=[    uint32_t hcd_var;
    int64_t digibridge_hcd_done_us;
    uint32_t digibridge_hcd_sequence;
]=])
        if(CONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING)
            usb_diag_replace(header_code [=[#include "usb/usb_types_stack.h"]=]
                                         [=[#include "usb/usb_types_stack.h"
#include "usb_hcd_tx_timing.h"]=])
            usb_diag_replace(header_code [=[    uint32_t digibridge_hcd_sequence;]=]
                                         [=[    uint32_t digibridge_hcd_sequence;
    usb_hcd_tx_path_t digibridge_tx_path;]=])
        endif()
    endif()
    file(WRITE "${usb_private_generated}/${name}" "${header_code}")
endforeach()
target_include_directories("${usb_lib}" BEFORE PRIVATE
                           "${usb_private_generated}" "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries("${usb_lib}" PRIVATE "${timer_lib}")

set(hcd_source "${usb_dir}/src/hcd_dwc.c")
set(host_source "${usb_dir}/src/usb_host.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${hcd_source}" "${host_source}")
file(READ "${hcd_source}" hcd_code)
file(READ "${host_source}" host_code)

usb_diag_replace(hcd_code [=[#include "usb_private.h"]=] [=[#include "usb_private.h"
#include "esp_timer.h"
#include "esp_cpu.h"
#include <inttypes.h>
#include "usb_hcd_tx_timing.h"]=])

usb_diag_replace(hcd_code [=[static bool s_port_inited[HCD_NUM_PORTS] = {0};]=] [=[
static DRAM_ATTR usb_hcd_tx_timing_t tx_hcd_timing;
static bool tx_hcd_busy, tx_hcd_active, tx_hcd_reporting;
static uint8_t tx_hcd_addr, tx_hcd_ep;
static const void *tx_hcd_owner;

static bool IRAM_ATTR tx_hcd_matches(const pipe_t *pipe)
{
    return tx_hcd_active && pipe->ep_char.type == USB_DWC_XFER_TYPE_ISOCHRONOUS &&
           pipe->ep_char.dev_addr == tx_hcd_addr &&
           pipe->ep_char.bEndpointAddress == tx_hcd_ep;
}

esp_err_t digibridge_hcd_tx_begin(const void *owner, uint8_t addr, uint8_t ep,
                                 int64_t start_us, uint32_t urb_us)
{
    HCD_CHECK(owner && addr && addr <= 127 && ep && !(ep & 0x80) &&
              start_us > 0 && urb_us >= 1000, ESP_ERR_INVALID_ARG);
    HCD_ENTER_CRITICAL();
    HCD_CHECK_FROM_CRIT(!tx_hcd_busy, ESP_ERR_INVALID_STATE);
    tx_hcd_busy = true;
    tx_hcd_owner = owner;
    HCD_EXIT_CRITICAL();
    // Reserve ownership while resetting outside the interrupt critical section.
    usb_hcd_tx_init(&tx_hcd_timing, start_us, urb_us, 1000);
    HCD_ENTER_CRITICAL();
    tx_hcd_addr = addr;
    tx_hcd_ep = ep;
    tx_hcd_active = true;
    HCD_EXIT_CRITICAL();
    return ESP_OK;
}

void digibridge_hcd_tx_dispatch(int64_t done_us, uint32_t sequence,
                                int64_t now_us, uint32_t core)
{
    if (!done_us) {
        return; // Untracked, canceled or failed transfer.
    }
    HCD_ENTER_CRITICAL();
    if (tx_hcd_active) {
        usb_hcd_tx_dispatch(&tx_hcd_timing, done_us, sequence, now_us, core);
    }
    HCD_EXIT_CRITICAL();
}

void digibridge_hcd_tx_cancel(const void *owner)
{
    HCD_ENTER_CRITICAL();
    const bool abandoned = tx_hcd_busy && tx_hcd_owner == owner && !tx_hcd_reporting;
    if (abandoned) {
        tx_hcd_active = false;
        tx_hcd_busy = false;
        tx_hcd_owner = NULL;
    }
    HCD_EXIT_CRITICAL();
    if (abandoned) {
        ESP_LOGW("hcd-tx", "TX HCD capture abandoned on interface release/disconnect");
    }
}

void digibridge_hcd_tx_finish(const void *owner)
{
    HCD_ENTER_CRITICAL();
    if (!tx_hcd_busy || tx_hcd_owner != owner || tx_hcd_reporting) {
        HCD_EXIT_CRITICAL();
        ESP_LOGW("hcd-tx", "TX HCD report unavailable: capture abandoned or not owned");
        return;
    }
    tx_hcd_reporting = true;
    tx_hcd_active = false;
    HCD_EXIT_CRITICAL();
    // Ownership remains reserved until the stable deferred report is complete.
    const usb_hcd_tx_timing_t *t = &tx_hcd_timing;
    ESP_LOGI("hcd-tx", "TX HCD summary: addr=%u ep=0x%02x start_us=%" PRId64
             " first_done_us=%" PRId64 " last_done_us=%" PRId64
             " completed=%" PRIu32 " dispatched=%" PRIu32 " stale=%" PRIu32
             " urb_us=%" PRIu32 " frame_us=%" PRIu32,
             tx_hcd_addr, tx_hcd_ep, t->start_us, t->first_done_us, t->last_done_us,
             t->completed, t->dispatched, t->stale_dispatches, t->urb_us, t->frame_us);
    ESP_LOGI("hcd-tx", "TX HCD maxima: done_gap_us=%" PRId64
             " dispatch_delay_us=%" PRId64 " done_gaps=%" PRIu32
             " dispatch_delays=%" PRIu32 " rearms=%" PRIu32
             " retained=%" PRIu32 " dropped=%" PRIu32,
             t->max_done_gap_us, t->max_dispatch_delay_us, t->done_gaps,
             t->dispatch_delays, t->rearms, t->rearm_count, t->dropped_rearms);
    for (uint32_t i = 0; i < t->rearm_count; ++i) {
        const usb_hcd_tx_rearm_t *r = &t->rearm[i];
        ESP_LOGI("hcd-tx", "TX HCD rearm: index=%" PRIu32 " at_us=%" PRId64
                 " last_done_us=%" PRId64 " last_dispatch_us=%" PRId64
                 " completed=%" PRIu32 " pending=%" PRIu32 " done=%" PRIu32
                 " frame=%" PRIu32 " start_index=%" PRIu32 " core=%" PRIu32,
                 i, r->at_us, r->last_done_us, r->last_dispatch_us, r->completed,
                 r->pending, r->done, r->frame, r->start_index, r->core);
    }
    ESP_LOGI("hcd-tx", "TX HCD windows: width_us=%" PRId64 " capacity=%u used=%" PRIu32
             " out_of_range=%" PRIu32, USB_HCD_TX_WINDOW_US,
             USB_HCD_TX_WINDOW_CAPACITY, t->window_count, t->out_of_range);
    for (uint32_t i = 0; i < t->window_count; ++i) {
        const usb_hcd_tx_window_t *w = &t->windows[i];
        for (uint32_t kind = 0; kind < USB_HCD_TX_KIND_COUNT; ++kind) {
            if (!w->counts[kind]) {
                continue;
            }
            const usb_hcd_tx_event_t *e = &w->worst[kind];
            ESP_LOGI("hcd-tx", "TX HCD window: index=%" PRIu32 " kind=%" PRIu32
                     " count=%" PRIu32 " at_us=%" PRId64 " delta_us=%" PRId64
                     " sequence=%" PRIu32 " core=%" PRIu32,
                     i, kind, w->counts[kind], e->at_us, e->delta_us, e->sequence, e->core);
        }
    }
    if (t->dropped_rearms || t->out_of_range || t->stale_dispatches) {
        ESP_LOGW("hcd-tx", "TX HCD retention/stale warning; inspect summary before correlation");
    }
    HCD_ENTER_CRITICAL();
    tx_hcd_busy = false;
    tx_hcd_reporting = false;
    tx_hcd_owner = NULL;
    HCD_EXIT_CRITICAL();
}

static bool s_port_inited[HCD_NUM_PORTS] = {0};]=])

usb_diag_replace(hcd_code [=[static inline void _buffer_done(]=]
                         [=[static inline void IRAM_ATTR _buffer_done(]=])

usb_diag_replace(hcd_code [=[    buffer_done->status_flags.executing = 0;]=] [=[
    if (!canceled && pipe_event == HCD_PIPE_EVENT_URB_DONE && tx_hcd_matches(pipe)) {
        const int64_t now_us = esp_timer_get_time();
        buffer_done->urb->digibridge_hcd_done_us = now_us;
        buffer_done->urb->digibridge_hcd_sequence =
            usb_hcd_tx_done(&tx_hcd_timing, now_us, esp_cpu_get_core_id());
    }
    buffer_done->status_flags.executing = 0;]=])

usb_diag_replace(hcd_code [=[            start_idx %= XFER_LIST_LEN_ISOC;
        } else {]=] [=[            start_idx %= XFER_LIST_LEN_ISOC;
            if (!is_in && tx_hcd_matches(pipe)) {
                usb_hcd_tx_rearm(&tx_hcd_timing, esp_timer_get_time(),
                                 pipe->num_urb_pending, pipe->num_urb_done,
                                 cur_frame_num, start_idx, esp_cpu_get_core_id());
            }
        } else {]=])

usb_diag_replace(hcd_code [=[    urb->hcd_var = URB_HCD_STATE_PENDING;
]=] [=[    urb->digibridge_hcd_done_us = 0;
    urb->digibridge_hcd_sequence = 0;
    urb->hcd_var = URB_HCD_STATE_PENDING;
]=])

usb_diag_replace(host_code [=[#include "esp_log.h"]=] [=[#include "esp_log.h"
#include "esp_timer.h"
#include "esp_cpu.h"
#include "usb_hcd_tx_timing.h"]=])
usb_diag_replace(host_code [=[                urb->transfer.callback(&urb->transfer);]=] [=[
                digibridge_hcd_tx_dispatch(urb->digibridge_hcd_done_us,
                                           urb->digibridge_hcd_sequence,
                                           esp_timer_get_time(), esp_cpu_get_core_id());
                urb->transfer.callback(&urb->transfer);]=])

set(usb_diag_source_kinds hcd host)
if(CONFIG_DIGIBRIDGE_USB_SUBMIT_TIMING)
    include("${CMAKE_CURRENT_LIST_DIR}/usb_submit_tx_diagnostics.cmake")
    list(APPEND usb_diag_source_kinds usbh)
endif()

foreach(source_kind IN LISTS usb_diag_source_kinds)
    set(generated "${CMAKE_CURRENT_BINARY_DIR}/usb_${source_kind}_diagnostics.c")
    file(WRITE "${generated}" "${${source_kind}_code}")
    get_target_property(sources "${usb_lib}" SOURCES)
    list(FIND sources "${${source_kind}_source}" index)
    if(index EQUAL -1)
        message(FATAL_ERROR "Cannot find USB ${source_kind} source on ${usb_lib}")
    endif()
    list(REMOVE_AT sources ${index})
    list(APPEND sources "${generated}")
    set_property(TARGET "${usb_lib}" PROPERTY SOURCES "${sources}")
endforeach()

uac_diag_replace([=[#include "uac_tx_timing.h"]=] [=[#include "uac_tx_timing.h"
#include "usb_hcd_tx_timing.h"]=])
uac_diag_replace([=[        // Reset accumulator so suspend/resume does not shift the fractional packet pattern.]=] [=[
        UAC_RETURN_ON_ERROR(digibridge_hcd_tx_begin(iface, iface->parent->addr,
                            iface->iface_alt[iface->cur_alt].ep_addr,
                            iface->tx_timing.start_us, (uint32_t)iface->packet_num * 1000),
                            "Unable to reserve HCD TX diagnostics");
        // Reset accumulator so suspend/resume does not shift the fractional packet pattern.]=])
uac_diag_replace([=[        const uac_tx_timing_t *timing = &iface->tx_timing;]=] [=[
        digibridge_hcd_tx_finish(iface);
        const uac_tx_timing_t *timing = &iface->tx_timing;]=])

uac_diag_replace([=[static esp_err_t uac_host_interface_delete(uac_iface_t *uac_iface)
{]=] [=[static esp_err_t uac_host_interface_delete(uac_iface_t *uac_iface)
{
    digibridge_hcd_tx_cancel(uac_iface);]=])
uac_diag_replace([=[        if (uac_iface->parent && (uac_iface->parent->addr == uac_device->addr)) {
]=] [=[        if (uac_iface->parent && (uac_iface->parent->addr == uac_device->addr)) {
            digibridge_hcd_tx_cancel(uac_iface);
]=])
uac_diag_replace([=[    UAC_RETURN_ON_ERROR(usb_host_interface_release(s_uac_driver->client_handle, iface->parent->dev_hdl, iface->dev_info.iface_num), "Unable to release UAC Interface");]=] [=[
    digibridge_hcd_tx_cancel(iface);
    UAC_RETURN_ON_ERROR(usb_host_interface_release(s_uac_driver->client_handle, iface->parent->dev_hdl, iface->dev_info.iface_num), "Unable to release UAC Interface");]=])
