# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

# Uses the SDK around this sample. An application of your own gets it from its west manifest.
list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_SOURCE_DIR}/../..)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(courier_fw_update)

target_sources(app PRIVATE src/main.c)
target_sources_ifdef(CONFIG_ARCH_POSIX app PRIVATE src/test_options.c)
