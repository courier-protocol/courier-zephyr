# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

# Uses the SDK around this sample. An application of your own gets it from its west manifest.
list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_SOURCE_DIR}/../..)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(courier_dovecave)

target_sources(app PRIVATE src/main.c src/contract.c src/store.c src/board.c src/shell.c)
target_sources_ifdef(CONFIG_DOVECAVE_TEST_CRASH app PRIVATE src/crash.c)
