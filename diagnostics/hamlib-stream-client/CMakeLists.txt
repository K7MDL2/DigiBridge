cmake_minimum_required(VERSION 3.16)
project(digibridge_hamlib_stream_client C CXX)

if(NOT MINGW)
    message(FATAL_ERROR "This isolated client build currently requires MinGW")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Use a 64-bit MinGW compiler for this client configuration")
endif()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(HAMLIB_SOURCE_DIR "${repo}/build-p4-hamlib/_deps/hamlib_upstream-src"
    CACHE PATH "Pinned Hamlib source fetched by the firmware build")
if(NOT EXISTS "${HAMLIB_SOURCE_DIR}/src/stream_net.c")
    message(FATAL_ERROR "Build the Hamlib firmware profile first or set HAMLIB_SOURCE_DIR")
endif()
configure_file(config.h.in "${CMAKE_CURRENT_BINARY_DIR}/hamlib/config.h" @ONLY)
configure_file(config.h.in "${CMAKE_CURRENT_BINARY_DIR}/config.h" @ONLY)
configure_file("${HAMLIB_SOURCE_DIR}/src/hamlibdatetime.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/hamlibdatetime.h" COPYONLY)
foreach(notice COPYING COPYING.LIB)
    configure_file("${HAMLIB_SOURCE_DIR}/${notice}"
        "${CMAKE_CURRENT_BINARY_DIR}/Hamlib-${notice}" COPYONLY)
endforeach()
set(core rig serial misc event cal conf tones ext mem settings parallel usb_port
    debug network cm108 gpio microham sleep sprintflst cache snapshot_data fifo iofunc
    stream stream_ringbuf stream_anchor stream_account stream_convert stream_codec
    stream_proto stream_time stream_net stream_reorder rigctl_protocol)
set(sources net_registry.c)
foreach(source IN LISTS core)
    list(APPEND sources "${HAMLIB_SOURCE_DIR}/src/${source}.c")
endforeach()
foreach(source asyncpipe termios cJSON kvparse precise_time)
    list(APPEND sources "${HAMLIB_SOURCE_DIR}/lib/${source}.c")
endforeach()
foreach(source AESStringCrypt aes md5 password sha256)
    list(APPEND sources "${HAMLIB_SOURCE_DIR}/security/${source}.c")
endforeach()
file(READ "${HAMLIB_SOURCE_DIR}/rigs/dummy/netrigctl.c" netrigctl)
set(before "if (caps_count < HAMLIB_MAX_STREAM_CAPS)")
string(FIND "${netrigctl}" "${before}" echo_patch)
if(echo_patch EQUAL -1)
    message(FATAL_ERROR "Review the upstream NET streaming capability echo fix")
endif()
string(REPLACE "${before}"
    "if (caps_count < HAMLIB_MAX_STREAM_CAPS && strncmp(buf, \"stream_caps:\", 12) != 0)"
    netrigctl "${netrigctl}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/netrigctl.c" "${netrigctl}")
list(APPEND sources "${CMAKE_CURRENT_BINARY_DIR}/netrigctl.c")
list(APPEND sources "${HAMLIB_SOURCE_DIR}/rigs/dummy/dummy_common.c")
add_library(hamlib_stream_native STATIC ${sources})
target_compile_options(hamlib_stream_native PRIVATE -ffunction-sections -fdata-sections)
target_compile_definitions(hamlib_stream_native PUBLIC HAVE_CONFIG_H PRIVATE IN_HAMLIB)
target_include_directories(hamlib_stream_native PUBLIC
    "${CMAKE_CURRENT_BINARY_DIR}" "${HAMLIB_SOURCE_DIR}/include"
    PRIVATE "${HAMLIB_SOURCE_DIR}/src" "${HAMLIB_SOURCE_DIR}/lib"
    "${HAMLIB_SOURCE_DIR}/security" "${HAMLIB_SOURCE_DIR}/tests"
    "${HAMLIB_SOURCE_DIR}/rigs/dummy")
target_link_libraries(hamlib_stream_native PUBLIC ws2_32 iphlpapi winpthread m)
add_executable(rigstreamtest "${HAMLIB_SOURCE_DIR}/tests/rigstreamtest.c"
    "${HAMLIB_SOURCE_DIR}/tests/rigstreamtest_util.c")
target_include_directories(rigstreamtest PRIVATE
    "${HAMLIB_SOURCE_DIR}/src" "${HAMLIB_SOURCE_DIR}/lib")
target_link_libraries(rigstreamtest PRIVATE hamlib_stream_native)
target_link_options(rigstreamtest PRIVATE -static -Wl,--gc-sections)
add_executable(hamlib-rx rx_capture.c "${HAMLIB_SOURCE_DIR}/tests/rigstreamtest_util.c")
set_source_files_properties(rx_capture.c PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Werror")
target_include_directories(hamlib-rx PRIVATE "${HAMLIB_SOURCE_DIR}/tests")
target_link_libraries(hamlib-rx PRIVATE hamlib_stream_native)
target_link_options(hamlib-rx PRIVATE -static -Wl,--gc-sections)

add_executable(hamlib_rx_fixture ../tests/hamlib_rx_stream_fixture.cpp
    ../tests/hamlib_cat_protocol_test.cpp
    "${repo}/components/hamlib/cat_protocol.cpp"
    "${repo}/components/hamlib/rx_stream.cpp"
    "${repo}/components/hamlib/tx_stream.cpp"
    "${HAMLIB_SOURCE_DIR}/src/stream_proto.c")
target_compile_features(hamlib_rx_fixture PRIVATE cxx_std_17)
target_compile_definitions(hamlib_rx_fixture PRIVATE HAVE_CONFIG_H IN_HAMLIB
    HAMLIB_CAT_RADIO_MOCK_ONLY)
target_include_directories(hamlib_rx_fixture PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
    "${HAMLIB_SOURCE_DIR}/include" "${HAMLIB_SOURCE_DIR}/src"
    "${repo}/components/hamlib/include")
target_compile_options(hamlib_rx_fixture PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_link_options(hamlib_rx_fixture PRIVATE -static)
target_link_libraries(hamlib_rx_fixture PRIVATE ws2_32 winpthread)
enable_testing()
add_test(NAME hamlib_rx_lifecycle COMMAND hamlib_rx_fixture --unit)
add_executable(hamlib_tx_test ../tests/hamlib_tx_stream_test.cpp
    ../tests/hamlib_cat_protocol_test.cpp
    "${repo}/components/hamlib/cat_protocol.cpp"
    "${repo}/components/hamlib/rx_stream.cpp"
    "${repo}/components/hamlib/tx_stream.cpp"
    "${HAMLIB_SOURCE_DIR}/src/stream_proto.c")
target_compile_features(hamlib_tx_test PRIVATE cxx_std_17)
target_compile_definitions(hamlib_tx_test PRIVATE HAVE_CONFIG_H IN_HAMLIB
    HAMLIB_CAT_RADIO_MOCK_ONLY)
target_include_directories(hamlib_tx_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
    "${HAMLIB_SOURCE_DIR}/include" "${HAMLIB_SOURCE_DIR}/src"
    "${repo}/components/hamlib/include")
target_compile_options(hamlib_tx_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_link_options(hamlib_tx_test PRIVATE -static)
target_link_libraries(hamlib_tx_test PRIVATE ws2_32 winpthread)
add_test(NAME hamlib_tx_lifecycle COMMAND hamlib_tx_test)
add_executable(hamlib_tx_probe ../tests/hamlib_native_tx_probe.c)
target_compile_options(hamlib_tx_probe PRIVATE -Wall -Wextra -Werror)
target_link_libraries(hamlib_tx_probe PRIVATE hamlib_stream_native)
target_link_options(hamlib_tx_probe PRIVATE -static -Wl,--gc-sections)
find_program(NODE NAMES node REQUIRED)
add_test(NAME hamlib_native_audio COMMAND "${NODE}"
    "${repo}/diagnostics/tests/hamlib_rx_stream_test.js"
    "$<TARGET_FILE:hamlib_rx_fixture>" "$<TARGET_FILE:rigstreamtest>" "$<TARGET_FILE:hamlib-rx>"
    "${CMAKE_CURRENT_BINARY_DIR}" "$<TARGET_FILE:hamlib_tx_probe>")
