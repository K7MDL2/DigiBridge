set(usbh_source "${usb_dir}/src/usbh.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${usbh_source}")
file(READ "${usbh_source}" usbh_code)
usb_diag_replace(usbh_code [=[#include "esp_log.h"]=]
                          [=[#include "esp_log.h"
#include "esp_timer.h"
#include "usb_hcd_tx_timing.h"]=])

# Preserve the existing API, sharing its implementation with the timed caller.
usb_diag_replace(usbh_code [=[esp_err_t usbh_ep_get_handle(usb_device_handle_t dev_hdl, uint8_t bEndpointAddress, usbh_ep_handle_t *ep_hdl_ret)]=]
                          [=[static esp_err_t ep_get_handle_impl(usb_device_handle_t dev_hdl, uint8_t bEndpointAddress,
                                     usbh_ep_handle_t *ep_hdl_ret, usb_hcd_tx_path_t *path)]=])
usb_diag_replace(usbh_code [=[    // We need to take the mux_lock to access mux_protected members
    xSemaphoreTake(p_usbh_obj->constant.mux_lock, portMAX_DELAY);
    ep_obj = get_ep_from_addr(dev_obj, bEndpointAddress);
    xSemaphoreGive(p_usbh_obj->constant.mux_lock);
]=] [=[    // We need to take the mux_lock to access mux_protected members
    if (path) {
        path->ep_wait_us = esp_timer_get_time();
    }
    xSemaphoreTake(p_usbh_obj->constant.mux_lock, portMAX_DELAY);
    if (path) {
        path->ep_locked_us = esp_timer_get_time();
    }
    ep_obj = get_ep_from_addr(dev_obj, bEndpointAddress);
    xSemaphoreGive(p_usbh_obj->constant.mux_lock);
    if (path) {
        path->ep_ready_us = esp_timer_get_time();
    }
]=])
usb_diag_replace(usbh_code [=[esp_err_t usbh_ep_command(usbh_ep_handle_t ep_hdl, usbh_ep_cmd_t command)]=] [=[
esp_err_t usbh_ep_get_handle(usb_device_handle_t dev_hdl, uint8_t bEndpointAddress,
                            usbh_ep_handle_t *ep_hdl_ret)
{
    return ep_get_handle_impl(dev_hdl, bEndpointAddress, ep_hdl_ret, NULL);
}

esp_err_t digibridge_usbh_ep_get_handle_timed(usb_device_handle_t dev_hdl, uint8_t ep,
                                            usbh_ep_handle_t *ep_hdl_ret,
                                            usb_hcd_tx_path_t *path)
{
    return ep_get_handle_impl(dev_hdl, ep, ep_hdl_ret, path);
}

esp_err_t usbh_ep_command(usbh_ep_handle_t ep_hdl, usbh_ep_cmd_t command)]=])

usb_diag_replace(host_code [=[#include "usbh.h"]=] [=[#include "usbh.h"
esp_err_t digibridge_usbh_ep_get_handle_timed(usb_device_handle_t dev_hdl, uint8_t ep,
                                            usbh_ep_handle_t *ep_hdl_ret,
                                            usb_hcd_tx_path_t *path);]=])
usb_diag_replace(host_code [=[                digibridge_hcd_tx_dispatch(urb->digibridge_hcd_done_us,
                                           urb->digibridge_hcd_sequence,
                                           esp_timer_get_time(), esp_cpu_get_core_id());]=] [=[
                urb->digibridge_tx_path = (usb_hcd_tx_path_t) {
                    .done_us = urb->digibridge_hcd_done_us,
                    .sequence = urb->digibridge_hcd_sequence,
                    .dispatch_us = urb->digibridge_hcd_done_us ? esp_timer_get_time() : 0,
                };
                digibridge_hcd_tx_dispatch(urb->digibridge_hcd_done_us,
                                           urb->digibridge_hcd_sequence,
                                           urb->digibridge_tx_path.dispatch_us,
                                           esp_cpu_get_core_id());]=])
usb_diag_replace(host_code [=[esp_err_t usb_host_transfer_submit(usb_transfer_t *transfer)
{]=] [=[
void digibridge_hcd_tx_refill(usb_transfer_t *transfer, int64_t refill_us,
                              int64_t ring_locked_us, bool fresh)
{
    assert(transfer);
    urb_t *urb = __containerof(transfer, urb_t, transfer);
    if (fresh) {
        memset(&urb->digibridge_tx_path, 0, sizeof(urb->digibridge_tx_path));
    }
    urb->digibridge_tx_path.refill_us = refill_us;
    urb->digibridge_tx_path.ring_locked_us = ring_locked_us;
}

esp_err_t usb_host_transfer_submit(usb_transfer_t *transfer)
{
    const int64_t api_enter_us = esp_timer_get_time();]=])
usb_diag_replace(host_code [=[    ret = usbh_ep_get_handle(transfer->device_handle, transfer->bEndpointAddress, &ep_hdl);]=] [=[
    urb_obj->digibridge_tx_path.submit_us = api_enter_us;
    urb_obj->digibridge_tx_path.ep_wait_us = 0;
    urb_obj->digibridge_tx_path.ep_locked_us = 0;
    urb_obj->digibridge_tx_path.ep_ready_us = 0;
    urb_obj->digibridge_tx_path.enqueue_us = 0;
    urb_obj->digibridge_tx_path.hcd_wait_us = 0;
    urb_obj->digibridge_tx_path.hcd_locked_us = 0;
    ret = digibridge_usbh_ep_get_handle_timed(transfer->device_handle,
                                            transfer->bEndpointAddress, &ep_hdl,
                                            &urb_obj->digibridge_tx_path);]=])

usb_diag_replace(hcd_code [=[esp_err_t hcd_urb_enqueue(hcd_pipe_handle_t pipe_hdl, urb_t *urb)
{]=] [=[esp_err_t hcd_urb_enqueue(hcd_pipe_handle_t pipe_hdl, urb_t *urb)
{
    urb->digibridge_tx_path.enqueue_us = esp_timer_get_time();]=])
usb_diag_replace(hcd_code [=[    HCD_ENTER_CRITICAL();
    bool submit_urb;]=] [=[
    urb->digibridge_tx_path.hcd_wait_us = esp_timer_get_time();
    HCD_ENTER_CRITICAL();
    urb->digibridge_tx_path.hcd_locked_us = esp_timer_get_time();
    bool submit_urb;]=])
usb_diag_replace(hcd_code [=[                usb_hcd_tx_rearm(&tx_hcd_timing, esp_timer_get_time(),
                                 pipe->num_urb_pending, pipe->num_urb_done,
                                 cur_frame_num, start_idx, esp_cpu_get_core_id());]=] [=[
                const uint32_t index = tx_hcd_timing.rearm_count;
                usb_hcd_tx_rearm(&tx_hcd_timing, esp_timer_get_time(),
                                 pipe->num_urb_pending, pipe->num_urb_done,
                                 cur_frame_num, start_idx, esp_cpu_get_core_id());
                usb_hcd_tx_record_path(&tx_hcd_timing, index, &urb->digibridge_tx_path);]=])
usb_diag_replace(hcd_code [=[    ESP_LOGI("hcd-tx", "TX HCD windows: width_us=]=] [=[
    ESP_LOGI("hcd-tx", "TX HCD submit paths: retained=%" PRIu32 " invalid=%" PRIu32,
             t->rearm_count, t->invalid_paths);
    for (uint32_t i = 0; i < t->rearm_count; ++i) {
        const usb_hcd_tx_path_t *p = &t->rearm[i].path;
        ESP_LOGI("hcd-tx", "TX HCD submit path: index=%" PRIu32 " sequence=%" PRIu32
                 " done_us=%" PRId64 " dispatch_us=%" PRId64 " refill_us=%" PRId64
                 " ring_locked_us=%" PRId64 " submit_us=%" PRId64
                 " ep_wait_us=%" PRId64 " ep_locked_us=%" PRId64 " ep_ready_us=%" PRId64
                 " enqueue_us=%" PRId64 " hcd_wait_us=%" PRId64 " hcd_locked_us=%" PRId64,
                 i, p->sequence, p->done_us, p->dispatch_us, p->refill_us, p->ring_locked_us,
                 p->submit_us, p->ep_wait_us, p->ep_locked_us, p->ep_ready_us,
                 p->enqueue_us, p->hcd_wait_us, p->hcd_locked_us);
    }
    if (t->invalid_paths) {
        ESP_LOGW("hcd-tx", "TX HCD submit paths incomplete/inconsistent; inspect raw timestamps");
    }
    ESP_LOGI("hcd-tx", "TX HCD windows: width_us=]=])

uac_diag_replace([=[    xSemaphoreTake(iface->ringbuf_mutex, portMAX_DELAY);]=] [=[
    const int64_t refill_begin_us = esp_timer_get_time();
    xSemaphoreTake(iface->ringbuf_mutex, portMAX_DELAY);
    const int64_t ring_locked_us = esp_timer_get_time();]=])
uac_diag_replace([=[        const int64_t submit_begin_us = esp_timer_get_time();]=] [=[
        digibridge_hcd_tx_refill(out_xfer, refill_begin_us, ring_locked_us,
                                 completed_at_us == 0);
        const int64_t submit_begin_us = esp_timer_get_time();]=])
