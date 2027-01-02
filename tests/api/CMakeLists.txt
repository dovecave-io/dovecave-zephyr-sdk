# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/modules.cmake)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(dovecave_api_test)
target_sources(app PRIVATE src/main.c src/example.c)
target_include_directories(app PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
# The test sees each message before the queue of Courier and can take the place of the server.
zephyr_ld_options(${LINKERFLAGPREFIX},--wrap=courier_client_send_message)

# The contents of the vectors as C data.
set(contents ${CMAKE_CURRENT_BINARY_DIR}/contents.h)
add_custom_command(
  OUTPUT ${contents}
  COMMAND ${PYTHON_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/contents_h.py
          ${CMAKE_CURRENT_LIST_DIR}/vectors/contents.json ${contents}
  DEPENDS contents_h.py vectors/contents.json
  VERBATIM)
target_sources(app PRIVATE ${contents})
