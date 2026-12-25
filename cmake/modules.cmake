# SPDX-License-Identifier: Apache-2.0
#
# Adds the SDK and the Courier library to a build without a west manifest. The samples and the tests
# include this file before find_package(Zephyr). Order for the library: CMake variable
# COURIER_ZEPHYR_DIR, environment variable COURIER_ZEPHYR_DIR, directory "courier-zephyr" beside this
# repository.
if(NOT DEFINED COURIER_ZEPHYR_DIR)
  if(DEFINED ENV{COURIER_ZEPHYR_DIR})
    set(COURIER_ZEPHYR_DIR $ENV{COURIER_ZEPHYR_DIR})
  else()
    set(COURIER_ZEPHYR_DIR ${CMAKE_CURRENT_LIST_DIR}/../../courier-zephyr)
  endif()
endif()
get_filename_component(COURIER_ZEPHYR_DIR "${COURIER_ZEPHYR_DIR}" ABSOLUTE)
if(NOT EXISTS ${COURIER_ZEPHYR_DIR}/zephyr/module.yml)
  message(FATAL_ERROR
    "Dovecave: the Courier library is not in ${COURIER_ZEPHYR_DIR}. Check out the repository "
    "courier-zephyr there, or set COURIER_ZEPHYR_DIR.")
endif()
get_filename_component(DOVECAVE_SDK_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES ${COURIER_ZEPHYR_DIR} ${DOVECAVE_SDK_DIR})
