# Dovecave SDK for Zephyr.
# SPDX-License-Identifier: Apache-2.0

# Also without the options, so that an application can include the headers and use IS_ENABLED().
zephyr_include_directories(include)

if(NOT CONFIG_DOVECAVE AND NOT CONFIG_DOVECAVE_FW_UPDATE AND NOT CONFIG_DOVECAVE_DIAGNOSTICS)
  return()
endif()

zephyr_library_named(dovecave_sdk)

if(CONFIG_DOVECAVE)
  zephyr_library_sources(src/dovecave.c src/contract.c src/device.c src/store.c)
  zephyr_library_sources_ifdef(CONFIG_DOVECAVE_IDENTIFY_LED src/identify.c)
  zephyr_library_sources_ifdef(CONFIG_DOVECAVE_SHELL src/shell.c)
endif()

zephyr_library_sources_ifdef(CONFIG_DOVECAVE_FW_UPDATE src/update.c)

if(CONFIG_DOVECAVE_DIAGNOSTICS)
  zephyr_library_sources(
    src/diagnostics.c
    src/diagnostics_capture.c
    src/diagnostics_message.c
  )
  zephyr_library_sources_ifdef(CONFIG_DOVECAVE_DIAGNOSTICS_LOG src/diagnostics_log.c)
  if(NOT CONFIG_ARCH_POSIX)
    # A note with the SHA-1 of the linked content. The report names its build with it.
    zephyr_ld_options(${LINKERFLAGPREFIX},--build-id=sha1)
    zephyr_linker_sources(ROM_SECTIONS src/diagnostics.ld)
    zephyr_library_sources(src/arm_stack_walk.c)
    zephyr_linker_sources(ROM_SECTIONS src/arm_stack_walk.ld)
    zephyr_cc_option(-funwind-tables)
  endif()
endif()
