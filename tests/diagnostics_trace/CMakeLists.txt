# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
set(DTS_ROOT ${CMAKE_CURRENT_LIST_DIR}/../common)
list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_LIST_DIR}/../..)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(courier_diagnostics_trace)
target_sources(app PRIVATE src/main.c ../common/fake_hci.c)
target_include_directories(app PRIVATE ../common)
# For the fault during the walk.
zephyr_ld_options(${LINKERFLAGPREFIX},--wrap=diag_stack_walk)
# The diagnostics try to send, for the stack use of their thread.
zephyr_ld_options(${LINKERFLAGPREFIX},--wrap=courier_client_state)
