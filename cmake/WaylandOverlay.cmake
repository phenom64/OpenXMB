# Wayland (wlr-layer-shell) in-game overlay. Optional: when wayland-client,
# wayland-scanner or wayland-protocols are missing the overlay compiles out and
# Wayland sessions fall back to the normal XMB window.
#
# Defines on the target passed in:
#   OPENXMB_HAVE_WAYLAND            real overlay backend
#   OPENXMB_HAVE_XKBCOMMON          xkbcommon keymaps (otherwise a US-layout table)
# wayland-scanner's generated protocol code is C. enable_language() must run in
# directory scope (not inside the function below) to take effect.
include(CheckLanguage)
check_language(C)
if(CMAKE_C_COMPILER)
  enable_language(C)
endif()
function(openxmb_enable_wayland_overlay target)
  option(OPENXMB_WAYLAND_OVERLAY "Build the Wayland layer-shell in-game overlay when its dependencies are present" ON)
  if(NOT CMAKE_C_COMPILER_LOADED)
    message(STATUS "Wayland overlay: no C compiler for the generated protocol code, compiled out")
    return()
  endif()
  if(NOT OPENXMB_WAYLAND_OVERLAY)
    message(STATUS "Wayland overlay: disabled (OPENXMB_WAYLAND_OVERLAY=OFF)")
    return()
  endif()
  find_package(PkgConfig QUIET)
  if(NOT PkgConfig_FOUND)
    message(STATUS "Wayland overlay: pkg-config not found, compiled out")
    return()
  endif()
  pkg_check_modules(OPENXMB_WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
  pkg_check_modules(OPENXMB_WAYLAND_PROTOCOLS QUIET wayland-protocols)
  find_program(OPENXMB_WAYLAND_SCANNER wayland-scanner)
  if(NOT OPENXMB_WAYLAND_SCANNER AND PkgConfig_FOUND)
    pkg_get_variable(_openxmb_scanner wayland-scanner wayland_scanner)
    if(_openxmb_scanner)
      set(OPENXMB_WAYLAND_SCANNER "${_openxmb_scanner}")
    endif()
  endif()
  set(OPENXMB_WAYLAND_PROTOCOL_DIR "" CACHE PATH "wayland-protocols data directory (default: from pkg-config)")
  set(_protocol_dir "${OPENXMB_WAYLAND_PROTOCOL_DIR}")
  if(NOT _protocol_dir AND OPENXMB_WAYLAND_PROTOCOLS_FOUND)
    pkg_get_variable(_protocol_dir wayland-protocols pkgdatadir)
  endif()
  set(_vendored "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../third_party/protocols")
  set(_layer_xml "${_vendored}/wlr-layer-shell-unstable-v1.xml")
  set(_xdg_xml "${_protocol_dir}/stable/xdg-shell/xdg-shell.xml")
  set(_viewporter_xml "${_protocol_dir}/stable/viewporter/viewporter.xml")
  set(_fractional_xml "${_protocol_dir}/staging/fractional-scale/fractional-scale-v1.xml")
  if(NOT OPENXMB_WAYLAND_CLIENT_FOUND OR NOT OPENXMB_WAYLAND_SCANNER OR NOT _protocol_dir
     OR NOT EXISTS "${_xdg_xml}" OR NOT EXISTS "${_viewporter_xml}" OR NOT EXISTS "${_layer_xml}")
    message(STATUS "Wayland overlay: wayland-client, wayland-scanner or wayland-protocols (xdg-shell, viewporter) not found, compiled out")
    return()
  endif()
  set(_generated "${CMAKE_CURRENT_BINARY_DIR}/wayland-protocols")
  file(MAKE_DIRECTORY "${_generated}")
  set(_protocols "${_xdg_xml}" "${_viewporter_xml}" "${_layer_xml}")
  if(EXISTS "${_fractional_xml}")
    list(APPEND _protocols "${_fractional_xml}")
  else()
    message(STATUS "Wayland overlay: fractional-scale-v1 unavailable, using integer buffer scales")
  endif()
  set(_sources)
  foreach(_xml IN LISTS _protocols)
    get_filename_component(_name "${_xml}" NAME_WE)
    # wayland-scanner names the interfaces after the file; the sources are
    # placed in the build tree and compiled with the overlay target.
    add_custom_command(
      OUTPUT "${_generated}/${_name}-client-protocol.h" "${_generated}/${_name}-protocol.c"
      COMMAND "${OPENXMB_WAYLAND_SCANNER}" client-header "${_xml}" "${_generated}/${_name}-client-protocol.h"
      COMMAND "${OPENXMB_WAYLAND_SCANNER}" private-code "${_xml}" "${_generated}/${_name}-protocol.c"
      DEPENDS "${_xml}" VERBATIM)
    list(APPEND _sources "${_generated}/${_name}-protocol.c")
  endforeach()
  add_library(openxmb_wayland_protocols OBJECT ${_sources})
  target_include_directories(openxmb_wayland_protocols PRIVATE "${_generated}")
  target_link_libraries(openxmb_wayland_protocols PRIVATE PkgConfig::OPENXMB_WAYLAND_CLIENT)
  set_target_properties(openxmb_wayland_protocols PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_SCAN_FOR_MODULES OFF)
  target_sources(${target} PRIVATE $<TARGET_OBJECTS:openxmb_wayland_protocols>)
  target_include_directories(${target} PRIVATE "${_generated}")
  target_link_libraries(${target} PUBLIC PkgConfig::OPENXMB_WAYLAND_CLIENT)
  target_compile_definitions(${target} PRIVATE OPENXMB_HAVE_WAYLAND=1)
  if(EXISTS "${_fractional_xml}")
    target_compile_definitions(${target} PRIVATE OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE=1)
  endif()
  pkg_check_modules(OPENXMB_XKBCOMMON QUIET IMPORTED_TARGET xkbcommon)
  if(OPENXMB_XKBCOMMON_FOUND)
    target_link_libraries(${target} PUBLIC PkgConfig::OPENXMB_XKBCOMMON)
    target_compile_definitions(${target} PRIVATE OPENXMB_HAVE_XKBCOMMON=1)
  endif()
  message(STATUS "Wayland overlay: enabled (xkbcommon: ${OPENXMB_XKBCOMMON_FOUND}, protocols: ${_protocol_dir})")
endfunction()

# Test-only compositor input injection (virtual keyboard / pointer), used to
# exercise the overlay's input translation against a headless wlroots compositor.
function(openxmb_add_wayland_test_protocols target)
  set(_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tests/integrations/protocols")
  set(_generated "${CMAKE_CURRENT_BINARY_DIR}/wayland-test-protocols")
  file(MAKE_DIRECTORY "${_generated}")
  set(_sources)
  foreach(_name IN ITEMS virtual-keyboard-unstable-v1 wlr-virtual-pointer-unstable-v1)
    add_custom_command(
      OUTPUT "${_generated}/${_name}-client-protocol.h" "${_generated}/${_name}-protocol.c"
      COMMAND "${OPENXMB_WAYLAND_SCANNER}" client-header "${_dir}/${_name}.xml" "${_generated}/${_name}-client-protocol.h"
      COMMAND "${OPENXMB_WAYLAND_SCANNER}" private-code "${_dir}/${_name}.xml" "${_generated}/${_name}-protocol.c"
      DEPENDS "${_dir}/${_name}.xml" VERBATIM)
    list(APPEND _sources "${_generated}/${_name}-protocol.c")
  endforeach()
  target_sources(${target} PRIVATE ${_sources})
  target_include_directories(${target} PRIVATE "${_generated}")
endfunction()
