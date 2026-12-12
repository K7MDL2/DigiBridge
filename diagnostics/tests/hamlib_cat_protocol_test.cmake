cmake_minimum_required(VERSION 3.16)
if(NOT DEFINED TEST_BUILD_DIR)
    message(FATAL_ERROR "Set TEST_BUILD_DIR to a scratch directory")
endif()
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT DEFINED HAMLIB_SOURCE_DIR)
    set(HAMLIB_SOURCE_DIR "${repo}/build-p4-hamlib/_deps/hamlib_upstream-src")
endif()
find_program(HOST_CXX NAMES g++ clang++ REQUIRED)
file(MAKE_DIRECTORY "${TEST_BUILD_DIR}")
set(executable "${TEST_BUILD_DIR}/hamlib_cat_protocol_test.exe")
execute_process(COMMAND "${HOST_CXX}" -std=c++17 -Wall -Wextra -Werror -DIN_HAMLIB
    "-I${HAMLIB_SOURCE_DIR}/include" "-I${repo}/components/hamlib/include"
    "${repo}/components/hamlib/cat_protocol.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/hamlib_cat_protocol_test.cpp" -o "${executable}"
    RESULT_VARIABLE compile_result)
if(NOT compile_result EQUAL 0)
    message(FATAL_ERROR "CAT protocol test compilation failed")
endif()
if(WIN32)
    get_filename_component(compiler_dir "${HOST_CXX}" DIRECTORY)
    set(ENV{PATH} "${compiler_dir};$ENV{PATH}")
endif()
execute_process(COMMAND "${executable}" RESULT_VARIABLE test_result)
if(test_result EQUAL 0)
    set(stubs "${TEST_BUILD_DIR}/hamlib-server-stubs")
    file(MAKE_DIRECTORY "${stubs}/lwip")
    foreach(header sdkconfig.h esp_log.h esp_timer.h lwip/sockets.h hamlib_rx_stream.h hamlib_tx_stream.h)
        file(WRITE "${stubs}/${header}" "#include \"hamlib_cat_server_test_stubs.h\"\n")
    endforeach()
    set(server_executable "${TEST_BUILD_DIR}/hamlib_cat_server_test.exe")
    foreach(audio 0 1)
      execute_process(COMMAND "${HOST_CXX}" -std=c++17 -Wall -Wextra -Werror -DIN_HAMLIB
        -DHAMLIB_CAT_RADIO_MOCK_ONLY -DCONFIG_DIGIBRIDGE_HAMLIB_SPIKE=1
        -DCONFIG_DIGIBRIDGE_HAMLIB_CAT_PTT=1
        "-DCONFIG_DIGIBRIDGE_HAMLIB_AUDIO_RX=${audio}"
        "-DCONFIG_DIGIBRIDGE_HAMLIB_AUDIO_TX=${audio}"
        "-I${stubs}" "-I${HAMLIB_SOURCE_DIR}/include"
        "-I${repo}/components/hamlib/include" "-I${repo}/main" "-I${CMAKE_CURRENT_LIST_DIR}"
        "${repo}/components/hamlib/cat_protocol.cpp" "${repo}/main/hamlib_cat_server.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/hamlib_cat_protocol_test.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/hamlib_cat_server_test.cpp" -o "${server_executable}"
        RESULT_VARIABLE test_result)
      if(test_result EQUAL 0)
        execute_process(COMMAND "${server_executable}" RESULT_VARIABLE test_result)
      endif()
      if(NOT test_result EQUAL 0)
        break()
      endif()
    endforeach()
    file(REMOVE "${server_executable}" "${stubs}/sdkconfig.h" "${stubs}/esp_log.h"
        "${stubs}/esp_timer.h" "${stubs}/lwip/sockets.h"
        "${stubs}/hamlib_rx_stream.h" "${stubs}/hamlib_tx_stream.h")
endif()
if(test_result EQUAL 0 AND DEFINED RIGCTL_EXECUTABLE)
    find_program(NODE NAMES node REQUIRED)
    execute_process(COMMAND "${NODE}" "${CMAKE_CURRENT_LIST_DIR}/hamlib_cat_client_test.js"
        "${executable}" "${RIGCTL_EXECUTABLE}" RESULT_VARIABLE test_result)
endif()
file(REMOVE "${executable}")
if(NOT test_result EQUAL 0)
    message(FATAL_ERROR "CAT protocol/client regression failed: ${test_result}")
endif()
