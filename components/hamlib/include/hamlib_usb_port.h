#pragma once

#include "usb/cdc_acm_host.h"
#include "usb/vcp.hpp"

bool hamlib_usb_receive(const uint8_t *data, size_t length, void *arg);
esp_err_t hamlib_usb_attach(CdcAcmDevice *device);
void hamlib_usb_detach();
