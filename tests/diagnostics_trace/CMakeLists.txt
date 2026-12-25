# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/modules.cmake)
# The controller of the tests of the Courier library.
set(DTS_ROOT ${COURIER_ZEPHYR_DIR}/tests/common)
set(DTC_OVERLAY_FILE ${COURIER_ZEPHYR_DIR}/tests/common/fake_hci.dtsi
    ${CMAKE_CURRENT_LIST_DIR}/app.overlay)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(dovecave_diagnostics_trace)
target_sources(app PRIVATE src/main.c ${COURIER_ZEPHYR_DIR}/tests/common/fake_hci.c)
target_include_directories(app PRIVATE ${COURIER_ZEPHYR_DIR}/tests/common)
# For the fault during the walk.
zephyr_ld_options(${LINKERFLAGPREFIX},--wrap=diag_stack_walk)
# The diagnostics try to send, for the stack use of their thread.
zephyr_ld_options(${LINKERFLAGPREFIX},--wrap=courier_client_state)
