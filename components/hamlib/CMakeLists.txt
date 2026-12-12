if(NOT CONFIG_DIGIBRIDGE_HAMLIB_SPIKE)
    idf_component_register(PRIV_REQUIRES esp_timer esp_netif pthread
        espressif__usb_host_cdc_acm espressif__usb_host_vcp)
    return()
endif()

include(FetchContent)
FetchContent_Declare(hamlib_upstream
    URL https://api.github.com/repos/Hamlib/Hamlib/tarball/9cab68931351eb619cc0e7d4b3314cad021698cd
    URL_HASH SHA256=926ebf40b5e486683dac4c372a23b694e98e5a11d29aaae1bfbf5a47dc4a3642)
FetchContent_MakeAvailable(hamlib_upstream)
set(upstream "${hamlib_upstream_SOURCE_DIR}")
function(hamlib_replace variable before after)
    string(FIND "${${variable}}" "${before}" offset)
    if(offset EQUAL -1)
        message(FATAL_ERROR "Review Hamlib's ESP-IDF portability patch: ${before}")
    endif()
    string(REPLACE "${before}" "${after}" patched "${${variable}}")
    set(${variable} "${patched}" PARENT_SCOPE)
endfunction()

file(READ "${upstream}/include/hamlib/rig.h" rig_header)
hamlib_replace(rig_header
    "#define __FILENAME__ (strrchr(__FILE__, '/') ? strrchr(__FILE__, '/') + 1 : __FILE__)"
    "#define __FILENAME__ (__builtin_strrchr( \"/\" __FILE__, '/') + 1)")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/include/hamlib")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/include/hamlib/rig.h" "${rig_header}")
configure_file("${upstream}/src/hamlibdatetime.h.in"
               "${CMAKE_CURRENT_BINARY_DIR}/hamlibdatetime.h" COPYONLY)
file(READ "${upstream}/src/misc.c" misc_code)
hamlib_replace(misc_code "mytimezone = - (int)result.tm_gmtoff; // does not compile on mingw"
    "struct tm utc;\n        gmtime_r(&t, &utc);\n        utc.tm_isdst = result.tm_isdst;\n        mytimezone = (int)difftime(mktime(&utc), t);")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/misc.c" "${misc_code}")
file(READ "${upstream}/src/network.c" network_code)
string(FIND "${network_code}" "#include <ifaddrs.h>" interfaces_start)
string(FIND "${network_code}" "#ifdef __linux__" interfaces_end)
if(interfaces_start EQUAL -1 OR interfaces_end LESS interfaces_start)
    message(FATAL_ERROR "Review Hamlib's network-interface portability patch")
endif()
math(EXPR interfaces_length "${interfaces_end} - ${interfaces_start}")
string(SUBSTRING "${network_code}" ${interfaces_start} ${interfaces_length} interfaces_code)
string(REPLACE "${interfaces_code}"
    "extern int hamlib_network_address(char *ipv4, int length);\n#define is_networked hamlib_network_address\n\n"
    network_code "${network_code}")
hamlib_replace(network_code "cannot get host \\\"%s\\\": %s" "cannot get host \\\"%s\\\": %d")
hamlib_replace(network_code "gai_strerror(status)" "status")
hamlib_replace(network_code "status = pipe(data_pipe_fds);"
    "extern int hamlib_network_pipe(int fds[2]);\n    status = hamlib_network_pipe(data_pipe_fds);")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/network.c" "${network_code}")
file(READ "${upstream}/src/stream.c" stream_code)
foreach(anchor "int *rates" "int *native_rates" "int *list" "const int *)" "sizeof(int)")
    string(REPLACE "int" "int32_t" replacement "${anchor}")
    hamlib_replace(stream_code "${anchor}" "${replacement}")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/stream.c" "${stream_code}")
file(READ "${upstream}/src/stream_proto.c" stream_proto_code)
hamlib_replace(stream_proto_code "const int *list" "const int32_t *list")
hamlib_replace(stream_proto_code "i > 0 ? \",\" : \"\", list[i]);"
    "i > 0 ? \",\" : \"\", (int)list[i]);")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/stream_proto.c" "${stream_proto_code}")

set(core_sources
    rig event cal conf tones ext mem settings debug sprintflst cache
    snapshot_data fifo parallel usb_port cm108 gpio microham
    stream_ringbuf stream_anchor stream_account stream_convert
    stream_codec stream_time stream_reorder)
set(sources "${CMAKE_CURRENT_BINARY_DIR}/misc.c" "${CMAKE_CURRENT_BINARY_DIR}/network.c"
    "${CMAKE_CURRENT_BINARY_DIR}/stream.c" "${CMAKE_CURRENT_BINARY_DIR}/stream_proto.c")
if(CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX)
    list(APPEND sources "${CMAKE_CURRENT_SOURCE_DIR}/rx_stream.cpp")
endif()
foreach(source IN LISTS core_sources)
    list(APPEND sources "${upstream}/src/${source}.c")
endforeach()
foreach(source kenwood elecraft k2 k3)
    list(APPEND sources "${upstream}/rigs/kenwood/${source}.c")
endforeach()
foreach(source cJSON precise_time kvparse)
    list(APPEND sources "${upstream}/lib/${source}.c")
endforeach()

# Keep ESP-IDF's warning-as-error policy for the local transport and registry.
set_source_files_properties(${sources} PROPERTIES COMPILE_OPTIONS "-Wno-error;-fmax-errors=1")
if(CONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX)
    list(APPEND sources "${CMAKE_CURRENT_SOURCE_DIR}/tx_stream.cpp")
endif()
idf_component_register(SRCS "k3_registry.c" "usb_port.cpp" "platform.c" "cat_protocol.cpp" ${sources}
    INCLUDE_DIRS "include" "${CMAKE_CURRENT_BINARY_DIR}/include" "${upstream}/include"
    PRIV_INCLUDE_DIRS "${upstream}/src" "${upstream}/lib"
                      "${upstream}/rigs/kenwood" "${upstream}/tests"
                      "${CMAKE_CURRENT_BINARY_DIR}"
    PRIV_REQUIRES esp_timer esp_netif pthread espressif__usb_host_cdc_acm espressif__usb_host_vcp)
target_compile_definitions(${COMPONENT_LIB} PUBLIC HAVE_CONFIG_H PRIVATE IN_HAMLIB)
