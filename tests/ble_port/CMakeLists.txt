# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
set(DTS_ROOT ${CMAKE_CURRENT_LIST_DIR}/../common)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(courier_ble_port_test)

# The Bluetooth port alone, without the Rust library.
target_sources(app PRIVATE src/main.c ../common/fake_hci.c ../../src/port_ble.c)
target_include_directories(app PRIVATE ../common ../../include)
target_compile_definitions(app PRIVATE
  CONFIG_COURIER_LOG_LEVEL=2 CONFIG_COURIER_ATT_VALUE_MAX=244)
