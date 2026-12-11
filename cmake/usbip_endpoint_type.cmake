# UsbEndpoint stores only the transfer type, not ISO sync/usage flags.
set(usbip_server_source "${usbip_english_dir}/src/esp32_handler/Esp32Server.cpp")
file(READ "${usbip_server_source}" usbip_server_code)
string(REGEX MATCHALL "ep_desc->bmAttributes," usbip_attribute_anchors "${usbip_server_code}")
list(LENGTH usbip_attribute_anchors usbip_attribute_count)
if(NOT usbip_attribute_count EQUAL 1)
    message(FATAL_ERROR "USB/IP endpoint attribute anchor changed; review the pinned adapter")
endif()
string(REPLACE "ep_desc->bmAttributes,"
               "ep_desc->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK,"
               usbip_server_code "${usbip_server_code}")
file(WRITE "${usbip_server_source}" "${usbip_server_code}")
