# SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
#
# SPDX-License-Identifier: LicenseRef-Espressif-Modified-MIT

cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS "components")
set(SUPPORTED_TARGETS esp32p4)

set(ESP_GSP_EXAMPLE_ASSETS_SUBTREE "scenarios/industrial_panel")
set(ESP_GSP_EXAMPLE_ASSETS_SENTINEL "scenes/artwork/cell-studio.png")
set(ESP_GSP_EXAMPLE_ASSETS_FONTS "Ubuntu-L.ttf;Ubuntu-R.ttf")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32p4-idf6_st7121-mipi-720x1440_esp-gsp_industrial-panel)

if(NOT IDF_TARGET STREQUAL "esp32p4")
    message(FATAL_ERROR "This project only supports ESP32-P4 (MIPI-DSI)")
endif()

option(GSP_RGB888
       "Compile the industrial scene and display path as native RGB888" OFF)
