# SPDX-License-Identifier: Apache-2.0
#
# The field variant changes both images. One switch selects it, so that no build locks the debug
# port in one image only.
if(SB_CONFIG_SAMPLE_PRODUCTION)
  if(NOT TARGET mcuboot)
    message(FATAL_ERROR "SB_CONFIG_SAMPLE_PRODUCTION needs SB_CONFIG_BOOTLOADER_MCUBOOT")
  endif()
  file(READ ${CMAKE_CURRENT_LIST_DIR}/production.conf courier_app_production)
  file(READ ${CMAKE_CURRENT_LIST_DIR}/sysbuild/mcuboot_production.conf courier_boot_production)
  set_property(TARGET ${DEFAULT_IMAGE} APPEND_STRING PROPERTY CONFIG
    "${courier_app_production}\nCONFIG_SAMPLE_BOOTLOADER_LOCKS_DEBUG_PORT=y\n")
  set_property(TARGET mcuboot APPEND_STRING PROPERTY CONFIG "${courier_boot_production}\n")
endif()

# Crash reports: both images leave the same region of RAM free.
if(SB_CONFIG_SAMPLE_DIAGNOSTICS)
  file(READ ${CMAKE_CURRENT_LIST_DIR}/diagnostics.conf courier_app_diagnostics)
  set_property(TARGET ${DEFAULT_IMAGE} APPEND_STRING PROPERTY CONFIG
    "${courier_app_diagnostics}\n")
  foreach(image ${DEFAULT_IMAGE} mcuboot)
    if(TARGET ${image})
      set(overlays ${${image}_EXTRA_DTC_OVERLAY_FILE})
      list(APPEND overlays ${CMAKE_CURRENT_LIST_DIR}/../common/diagnostics_nrf54l15.dtsi)
      list(REMOVE_DUPLICATES overlays)
      set(${image}_EXTRA_DTC_OVERLAY_FILE "${overlays}" CACHE STRING
        "Devicetree overlays of ${image}" FORCE)
    endif()
  endforeach()
endif()
