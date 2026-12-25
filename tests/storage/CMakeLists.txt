# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(courier_storage_test)

# The port alone, without the Rust library.
target_sources(app PRIVATE src/main.c ../../src/port_storage_nvs.c)
target_include_directories(app PRIVATE ../../include)
target_compile_definitions(app PRIVATE CONFIG_COURIER_LOG_LEVEL=2)
