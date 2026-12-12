cmake_minimum_required(VERSION 3.16)
if(NOT DEFINED TEST_BUILD_DIR)
    message(FATAL_ERROR "Set TEST_BUILD_DIR to a scratch directory for the host test")
endif()
find_program(HOST_CXX NAMES g++ clang++ REQUIRED)
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT DEFINED HAMLIB_SOURCE_DIR)
    set(HAMLIB_SOURCE_DIR "${repo}/build-p4-hamlib/_deps/hamlib_upstream-src")
endif()
file(READ "${HAMLIB_SOURCE_DIR}/src/misc.c" misc_code)
string(FIND "${misc_code}" "int HAMLIB_API parse_hoststr(" parser_start)
if(parser_start EQUAL -1)
    message(FATAL_ERROR "Cannot find the pinned Hamlib host/path parser")
endif()
string(SUBSTRING "${misc_code}" ${parser_start} -1 parser_tail)
string(FIND "${parser_tail}" "\n}\n" parser_end)
if(parser_end EQUAL -1)
    message(FATAL_ERROR "Cannot isolate Hamlib's host/path parser")
endif()
math(EXPR parser_length "${parser_end} + 3")
string(SUBSTRING "${parser_tail}" 0 ${parser_length} parser)
file(READ "${repo}/main/hamlib_spike.cpp" spike_code)
string(REGEX MATCHALL "std::strcpy\\(port->pathname, [^;\n]+\\)" path_initializers "${spike_code}")
list(LENGTH path_initializers initializer_count)
if(NOT initializer_count EQUAL 1)
    message(FATAL_ERROR "Cannot isolate the diagnostic's CAT path initialization")
endif()
list(GET path_initializers 0 path_initializer)
set(stubs "${TEST_BUILD_DIR}/hamlib-port-stubs")
file(MAKE_DIRECTORY "${stubs}")
set(path_test [=[
#pragma once
#include <strings.h>
#define HAMLIB_API
#define SNPRINTF std::snprintf
constexpr int RIG_DEBUG_VERBOSE = 0, RIG_DEBUG_BUG = 1;
void rig_debug(int, const char *, ...) {}
@parser@
void configure_path(hamlib_port_t *port) { @path_initializer@; }
]=])
string(CONFIGURE "${path_test}" path_test @ONLY)
file(WRITE "${stubs}/hamlib_path_test.h" "${path_test}")
foreach(header esp_log.h esp_timer.h freertos/FreeRTOS.h freertos/stream_buffer.h
        freertos/task.h usb/cdc_acm_host.h usb/vcp.hpp hamlib/rig.h hamlib/port.h
        iofunc.h serial.h)
    get_filename_component(directory "${stubs}/${header}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    file(WRITE "${stubs}/${header}" "#pragma once\n")
endforeach()
set(executable "${TEST_BUILD_DIR}/hamlib_usb_port_test.exe")
execute_process(COMMAND "${HOST_CXX}" -std=c++17 -Wall -Wextra -Werror
    "-I${stubs}" "-I${repo}" "-I${repo}/components/hamlib/include"
    "${CMAKE_CURRENT_LIST_DIR}/hamlib_usb_port_test.cpp" -o "${executable}"
    RESULT_VARIABLE compile_result)
if(NOT compile_result EQUAL 0)
    message(FATAL_ERROR "Hamlib USB transport host test compilation failed")
endif()
if(WIN32)
    get_filename_component(compiler_dir "${HOST_CXX}" DIRECTORY)
    set(ENV{PATH} "${compiler_dir};$ENV{PATH}")
endif()
execute_process(COMMAND "${executable}" RESULT_VARIABLE test_result)
file(REMOVE "${executable}")
file(REMOVE "${stubs}/hamlib_path_test.h")
foreach(header esp_log.h esp_timer.h freertos/FreeRTOS.h freertos/stream_buffer.h
        freertos/task.h usb/cdc_acm_host.h usb/vcp.hpp hamlib/rig.h hamlib/port.h
        iofunc.h serial.h)
    file(REMOVE "${stubs}/${header}")
endforeach()
if(NOT test_result EQUAL 0)
    message(FATAL_ERROR "Hamlib USB transport regression failed: ${test_result}")
endif()
