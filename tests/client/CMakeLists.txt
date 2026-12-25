# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/modules.cmake)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(dovecave_client_test)
target_sources(app PRIVATE src/main.c)
# The test takes the place of the server.
zephyr_ld_options(${LINKERFLAGPREFIX},--wrap=courier_client_send_message)
