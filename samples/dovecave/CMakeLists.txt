# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

# Uses the SDK around this sample. An application of your own gets it from its west manifest.
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/modules.cmake)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(dovecave_sample)

target_sources(app PRIVATE src/main.c src/led.c)
target_sources_ifdef(CONFIG_SAMPLE_TEST_CRASH app PRIVATE src/crash.c)
