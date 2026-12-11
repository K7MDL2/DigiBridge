cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(digibridge)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/main/Kconfig.projbuild"
             "${CMAKE_CURRENT_SOURCE_DIR}/diagnostics/Kconfig")

if(CONFIG_DIGIBRIDGE_TCI_TX_AUDIO)
    include(diagnostics/usb/uac_tx_diagnostics.cmake)
endif()

if(CONFIG_DIGIBRIDGE_USBIP)
    include(cmake/usbip_english_logs.cmake)
    include(cmake/usbip_endpoint_type.cmake)
endif()
