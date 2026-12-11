cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED USBIP_BUILD_DIR OR NOT DEFINED IDF_PATH)
    message(FATAL_ERROR "Set USBIP_BUILD_DIR and IDF_PATH to the USB/IP build and ESP-IDF directories")
endif()
find_program(HOST_CXX NAMES g++ clang++ REQUIRED)
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(generated "${USBIP_BUILD_DIR}/usbip_english")
if(NOT DEFINED USBIP_SERVER_SOURCE)
    set(USBIP_SERVER_SOURCE "${generated}/src/esp32_handler/Esp32Server.cpp")
endif()
file(READ "${USBIP_SERVER_SOURCE}" server_code)
string(REGEX MATCHALL "alt_endpoints\\.emplace_back\\([^;]+\\)" constructors "${server_code}")
list(LENGTH constructors count)
if(NOT count EQUAL 1)
    message(FATAL_ERROR "Cannot isolate the adapter's endpoint cache construction")
endif()
list(GET constructors 0 constructor)

set(source [=[
#include <cstdio>
#include <vector>
#include "usb/usb_types_ch9.h"
#include "usbipdcpp/Endpoint.h"

static usbipdcpp::UsbEndpoint cache_endpoint(const usb_ep_desc_t *ep_desc)
{
    std::vector<usbipdcpp::UsbEndpoint> alt_endpoints;
    @constructor@;
    return alt_endpoints.front();
}

int main()
{
    struct Case { unsigned char attributes; usbipdcpp::EndpointAttributes type; };
    const Case cases[] = {
        {0x05, usbipdcpp::EndpointAttributes::Isochronous},
        {0x09, usbipdcpp::EndpointAttributes::Isochronous},
        {0x0d, usbipdcpp::EndpointAttributes::Isochronous},
        {0x25, usbipdcpp::EndpointAttributes::Isochronous},
        {0x00, usbipdcpp::EndpointAttributes::Control},
        {0x02, usbipdcpp::EndpointAttributes::Bulk},
        {0x03, usbipdcpp::EndpointAttributes::Interrupt},
    };
    for (const auto &test : cases) {
        usb_ep_desc_t descriptor = {};
        descriptor.bEndpointAddress = 0x82;
        descriptor.bmAttributes = test.attributes;
        descriptor.wMaxPacketSize = 192;
        descriptor.bInterval = 1;
        const auto endpoint = cache_endpoint(&descriptor);
        if (endpoint.attributes != static_cast<unsigned char>(test.type) ||
            endpoint.address != 0x82 || endpoint.max_packet_size != 192 ||
            endpoint.interval != 1 || descriptor.bmAttributes != test.attributes) {
            std::fprintf(stderr, "Endpoint cache failed for bmAttributes=0x%02x: type=%u\n",
                         test.attributes, endpoint.attributes);
            return 1;
        }
    }
    std::puts("USB/IP endpoint cache: ISO sync/usage flags and control/bulk/interrupt cases passed");
}
]=])
string(CONFIGURE "${source}" source @ONLY)
set(test_dir "${USBIP_BUILD_DIR}/host-tests")
file(MAKE_DIRECTORY "${test_dir}")
file(WRITE "${test_dir}/usbip_endpoint_type_test.cpp" "${source}")
set(executable "${test_dir}/usbip_endpoint_type_test.exe")
execute_process(
    COMMAND "${HOST_CXX}" -std=c++20 -Wall -Wextra -Werror
            "-I${generated}/usbipdcpp/include"
            "-I${repo}/managed_components/espressif__usb/include"
            "-I${IDF_PATH}/components/esp_common/include"
            "${test_dir}/usbip_endpoint_type_test.cpp" -o "${executable}"
    RESULT_VARIABLE compile_result)
if(NOT compile_result EQUAL 0)
    message(FATAL_ERROR "USB/IP endpoint cache test compilation failed")
endif()
if(WIN32)
    get_filename_component(compiler_dir "${HOST_CXX}" DIRECTORY)
    set(ENV{PATH} "${compiler_dir};$ENV{PATH}")
endif()
execute_process(COMMAND "${executable}" RESULT_VARIABLE test_result)
file(REMOVE "${test_dir}/usbip_endpoint_type_test.cpp" "${executable}")
if(NOT test_result EQUAL 0)
    message(FATAL_ERROR "USB/IP endpoint cache regression test failed: ${test_result}")
endif()
