# Native desktop services and a process-isolated software libretro host.
get_filename_component(_openxmb_integrations_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
add_library(openxmb_integrations STATIC
  "${_openxmb_integrations_root}/src/integrations/desktop.cpp"
  "${_openxmb_integrations_root}/src/integrations/owned_process.cpp"
  "${_openxmb_integrations_root}/src/integrations/observed_process.cpp"
  "${_openxmb_integrations_root}/src/integrations/session_window.cpp"
  "${_openxmb_integrations_root}/src/integrations/windows_capture.cpp"
  "${_openxmb_integrations_root}/src/integrations/xmb_overlay.cpp"
  "${_openxmb_integrations_root}/src/integrations/guide_input.cpp"
  "${_openxmb_integrations_root}/src/integrations/guide_takeover.cpp"
  "${_openxmb_integrations_root}/src/integrations/session_hotkey.cpp"
  "${_openxmb_integrations_root}/src/integrations/browser_input.cpp"
  "${_openxmb_integrations_root}/src/integrations/disc.cpp"
  "${_openxmb_integrations_root}/src/integrations/system_controls.cpp")
add_library(OpenXMB::Integrations ALIAS openxmb_integrations)
target_include_directories(openxmb_integrations PUBLIC "${_openxmb_integrations_root}/include")
target_compile_features(openxmb_integrations PUBLIC cxx_std_23)
target_link_libraries(openxmb_integrations PRIVATE nlohmann_json::nlohmann_json)
set_target_properties(openxmb_integrations PROPERTIES CXX_SCAN_FOR_MODULES OFF)
if(WIN32)
  target_sources(openxmb_integrations PRIVATE
    "${_openxmb_integrations_root}/src/integrations/focus_handoff.cpp")
  option(OPENXMB_REQUIRE_WINDOWS_CAPTURE "Require Windows Graphics Capture SDK support" ON)
  target_link_libraries(openxmb_integrations PUBLIC advapi32 gdiplus gdi32 user32 dwmapi iphlpapi ws2_32 winhttp ole32)
  file(GLOB _openxmb_cppwinrt_roots "$ENV{SystemDrive}/Program Files (x86)/Windows Kits/10/Include/*/cppwinrt")
  list(SORT _openxmb_cppwinrt_roots COMPARE NATURAL ORDER DESCENDING)
  find_path(OPENXMB_CPPWINRT_INCLUDE_DIR winrt/Windows.Graphics.Capture.h HINTS ${_openxmb_cppwinrt_roots})
  if(OPENXMB_CPPWINRT_INCLUDE_DIR AND EXISTS "${OPENXMB_CPPWINRT_INCLUDE_DIR}/winrt/Windows.Graphics.Capture.h")
    message(STATUS "Windows screenshot backend: Windows Graphics Capture (exact window)")
    target_include_directories(openxmb_integrations SYSTEM PRIVATE "${OPENXMB_CPPWINRT_INCLUDE_DIR}")
    target_compile_definitions(openxmb_integrations PRIVATE OPENXMB_HAVE_WINDOWS_CAPTURE=1)
    target_link_libraries(openxmb_integrations PUBLIC d3d11 dxgi windowsapp)
  elseif(OPENXMB_REQUIRE_WINDOWS_CAPTURE)
    message(FATAL_ERROR "Windows Graphics Capture C++/WinRT headers are required. Install a Windows 10/11 SDK, or explicitly set OPENXMB_REQUIRE_WINDOWS_CAPTURE=OFF for a development build with conservative desktop capture.")
  else()
    message(WARNING "Windows Graphics Capture is disabled: screenshots use conservative visible-screen sampling and may be unavailable with other overlays.")
  endif()
elseif(APPLE)
  # Objective-C++ adapters: NSPanel overlay, Carbon shortcut, CGWindowList
  # identity and ScreenCaptureKit capture (deployment target 15.0).
  enable_language(OBJCXX)
  set(_openxmb_macos_sources
    "${_openxmb_integrations_root}/src/integrations/macos_overlay.mm"
    "${_openxmb_integrations_root}/src/integrations/macos_session_window.mm")
  target_sources(openxmb_integrations PRIVATE ${_openxmb_macos_sources})
  set_source_files_properties(${_openxmb_macos_sources} PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  set_target_properties(openxmb_integrations PROPERTIES OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED ON)
  target_link_libraries(openxmb_integrations PUBLIC "-framework ApplicationServices" "-framework AppKit"
    "-framework QuartzCore" "-framework CoreGraphics" "-framework ImageIO" "-framework Carbon"
    "-framework ScreenCaptureKit" "-framework UniformTypeIdentifiers" "-framework IOKit")
else()
  if(OPENXMB_ENABLE_X11)
    find_package(X11 REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(OPENXMB_XCB REQUIRED IMPORTED_TARGET xcb xcb-render xcb-res)
    target_include_directories(openxmb_integrations PRIVATE ${X11_INCLUDE_DIR})
    target_link_libraries(openxmb_integrations PUBLIC ${X11_LIBRARIES} PkgConfig::OPENXMB_XCB)
    target_compile_definitions(openxmb_integrations PUBLIC OPENXMB_ENABLE_X11=1)
  endif()
  target_link_libraries(openxmb_integrations PUBLIC ${CMAKE_DL_LIBS})
  # Wayland: layer-shell overlay, desktop-portal screenshots and global
  # shortcuts. libdbus-1 is dlopen'd at run time; wayland-client and xkbcommon
  # are optional build-time dependencies (see cmake/WaylandOverlay.cmake).
  target_sources(openxmb_integrations PRIVATE
    "${_openxmb_integrations_root}/src/integrations/wayland_overlay.cpp"
    "${_openxmb_integrations_root}/src/integrations/xdg_portal.cpp"
    "${_openxmb_integrations_root}/src/integrations/portal_dbus.cpp")
  include("${CMAKE_CURRENT_LIST_DIR}/WaylandOverlay.cmake")
  openxmb_enable_wayland_overlay(openxmb_integrations)
endif()
add_executable(openxmb-integrations "${_openxmb_integrations_root}/src/integrations/cli.cpp")
target_link_libraries(openxmb-integrations PRIVATE OpenXMB::Integrations)
if(WIN32 AND TARGET XMS)
  add_dependencies(XMS openxmb-integrations)
endif()
set_target_properties(openxmb-integrations PROPERTIES CXX_SCAN_FOR_MODULES OFF)
add_executable(openxmb-retro "${_openxmb_integrations_root}/src/integrations/retro_host.cpp")
target_link_libraries(openxmb-retro PRIVATE OpenXMB::Integrations SDL2::SDL2 ${CMAKE_DL_LIBS})
target_compile_definitions(openxmb-retro PRIVATE SDL_MAIN_HANDLED)
set_target_properties(openxmb-retro PROPERTIES CXX_SCAN_FOR_MODULES OFF)
if(MSVC)
  target_compile_options(openxmb_integrations PRIVATE /W4)
  target_compile_options(openxmb-retro PRIVATE /W4)
else()
  target_compile_options(openxmb_integrations PRIVATE -Wall -Wextra -Wpedantic)
  target_compile_options(openxmb-retro PRIVATE -Wall -Wextra -Wpedantic)
endif()
install(TARGETS openxmb-integrations openxmb-retro RUNTIME DESTINATION bin)
if(OPENXMB_BUILD_NATIVE_TESTS)
  add_executable(openxmb_process_environment_tests "${_openxmb_integrations_root}/tests/integrations/process_environment_tests.cpp")
  target_link_libraries(openxmb_process_environment_tests PRIVATE OpenXMB::Integrations)
  set_target_properties(openxmb_process_environment_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_process_environment_tests COMMAND openxmb_process_environment_tests)
  add_executable(openxmb_overlay_tests "${_openxmb_integrations_root}/tests/integrations/xmb_overlay_tests.cpp")
  target_link_libraries(openxmb_overlay_tests PRIVATE OpenXMB::Integrations)
  set_target_properties(openxmb_overlay_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_overlay_tests COMMAND openxmb_overlay_tests)
  # Pure Wayland/portal logic: scaling, key translation, portal paths and URIs.
  add_executable(openxmb_wayland_logic_tests "${_openxmb_integrations_root}/tests/integrations/wayland_logic_tests.cpp")
  target_include_directories(openxmb_wayland_logic_tests PRIVATE "${_openxmb_integrations_root}/src/integrations")
  target_compile_features(openxmb_wayland_logic_tests PRIVATE cxx_std_23)
  set_target_properties(openxmb_wayland_logic_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_wayland_logic_tests COMMAND openxmb_wayland_logic_tests)
  add_executable(openxmb_session_hotkey_tests "${_openxmb_integrations_root}/tests/integrations/session_hotkey_tests.cpp")
  target_link_libraries(openxmb_session_hotkey_tests PRIVATE OpenXMB::Integrations)
  set_target_properties(openxmb_session_hotkey_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  if(WIN32 OR APPLE)
    add_test(NAME openxmb_session_hotkey_tests COMMAND openxmb_session_hotkey_tests)
  endif()
  if(APPLE)
    # Copies itself into fixture installation roots; window cases need a
    # window-server session and are skipped (with a message) without one.
    set(_openxmb_macos_observed_test "${_openxmb_integrations_root}/tests/integrations/macos_observed_process_tests.mm")
    add_executable(openxmb_macos_observed_process_tests "${_openxmb_macos_observed_test}")
    set_source_files_properties("${_openxmb_macos_observed_test}" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_include_directories(openxmb_macos_observed_process_tests PRIVATE "${_openxmb_integrations_root}/src/integrations")
    target_link_libraries(openxmb_macos_observed_process_tests PRIVATE OpenXMB::Integrations "-framework AppKit")
    set_target_properties(openxmb_macos_observed_process_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF
      OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED ON)
    add_test(NAME openxmb_macos_observed_process_tests COMMAND openxmb_macos_observed_process_tests)
    set_tests_properties(openxmb_macos_observed_process_tests PROPERTIES TIMEOUT 180)
  endif()
  if(WIN32)
    add_executable(openxmb_focus_handoff_test_helper
      "${_openxmb_integrations_root}/tests/integrations/focus_handoff_test_helper.cpp")
    add_executable(openxmb_focus_handoff_tests
      "${_openxmb_integrations_root}/tests/integrations/focus_handoff_tests.cpp")
    foreach(_focus_target IN ITEMS openxmb_focus_handoff_tests openxmb_focus_handoff_test_helper)
      target_link_libraries(${_focus_target} PRIVATE OpenXMB::Integrations)
      target_include_directories(${_focus_target} PRIVATE "${_openxmb_integrations_root}/src/integrations")
      set_target_properties(${_focus_target} PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    endforeach()
    add_dependencies(openxmb_focus_handoff_tests openxmb_focus_handoff_test_helper)
    add_test(NAME openxmb_focus_handoff_tests COMMAND openxmb_focus_handoff_tests
      "$<TARGET_FILE:openxmb_focus_handoff_test_helper>")
    set_tests_properties(openxmb_focus_handoff_tests PROPERTIES TIMEOUT 30)
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles("#include <windows.h>\n#include <GameInput.h>\n#if defined(GAMEINPUT_API_VERSION) && GAMEINPUT_API_VERSION != 0\n#error Unsupported GameInput ABI\n#endif\nint main() { return 0; }" OPENXMB_HAS_GAMEINPUT_V0)
    if(OPENXMB_HAS_GAMEINPUT_V0)
      add_executable(openxmb_guide_input_tests "${_openxmb_integrations_root}/tests/integrations/guide_input_tests.cpp")
      target_include_directories(openxmb_guide_input_tests PRIVATE "${_openxmb_integrations_root}/include")
      target_compile_features(openxmb_guide_input_tests PRIVATE cxx_std_23)
      set_target_properties(openxmb_guide_input_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
      add_test(NAME openxmb_guide_input_tests COMMAND openxmb_guide_input_tests)
    endif()
    # Opt-in installed-runtime lifecycle check; never generates controller input.
    add_executable(openxmb_guide_input_runtime_tests EXCLUDE_FROM_ALL "${_openxmb_integrations_root}/tests/integrations/guide_input_runtime_tests.cpp")
    target_link_libraries(openxmb_guide_input_runtime_tests PRIVATE OpenXMB::Integrations)
    set_target_properties(openxmb_guide_input_runtime_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    add_executable(openxmb_session_window_child EXCLUDE_FROM_ALL "${_openxmb_integrations_root}/tests/integrations/session_window_child.cpp")
    add_executable(openxmb_session_window_tests EXCLUDE_FROM_ALL "${_openxmb_integrations_root}/tests/integrations/session_window_tests.cpp")
    target_link_libraries(openxmb_session_window_child PRIVATE user32 gdi32)
    target_link_libraries(openxmb_session_window_tests PRIVATE OpenXMB::Integrations OpenXMB::DesktopCore)
    set_target_properties(openxmb_session_window_child openxmb_session_window_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    add_executable(openxmb_windows_capture_tests EXCLUDE_FROM_ALL "${_openxmb_integrations_root}/tests/integrations/windows_capture_tests.cpp")
    target_link_libraries(openxmb_windows_capture_tests PRIVATE OpenXMB::Integrations)
    set_target_properties(openxmb_windows_capture_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  endif()
  add_executable(openxmb_integrations_tests "${_openxmb_integrations_root}/tests/integrations/integration_tests.cpp")
  target_link_libraries(openxmb_integrations_tests PRIVATE OpenXMB::Integrations)
  set_target_properties(openxmb_integrations_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_integrations_tests COMMAND openxmb_integrations_tests "$<TARGET_FILE:openxmb-integrations>")
  add_executable(openxmb_system_controls_tests "${_openxmb_integrations_root}/tests/integrations/system_controls_tests.cpp")
  target_link_libraries(openxmb_system_controls_tests PRIVATE OpenXMB::Integrations)
  set_target_properties(openxmb_system_controls_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_system_controls_tests COMMAND openxmb_system_controls_tests)
  add_library(openxmb_test_retro_core SHARED "${_openxmb_integrations_root}/tests/integrations/test_core.cpp")
  target_include_directories(openxmb_test_retro_core PRIVATE "${_openxmb_integrations_root}/include")
  target_compile_features(openxmb_test_retro_core PRIVATE cxx_std_23)
  set_target_properties(openxmb_test_retro_core PROPERTIES CXX_SCAN_FOR_MODULES OFF PREFIX "")
  add_test(NAME openxmb_retro_host_smoke
    COMMAND "${CMAKE_COMMAND}" -DHOST=$<TARGET_FILE:openxmb-retro>
      -DCORE=$<TARGET_FILE:openxmb_test_retro_core>
      -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/retro-smoke
      -P "${_openxmb_integrations_root}/tests/integrations/retro_smoke.cmake")
endif()
if(OPENXMB_BUILD_NATIVE_TESTS AND UNIX AND NOT APPLE AND OPENXMB_ENABLE_X11)
  find_program(OPENXMB_XVFB_RUN xvfb-run)
  if(OPENXMB_XVFB_RUN)
    find_program(OPENXMB_XCOMPMGR xcompmgr)
    find_program(OPENXMB_BASH bash)
    if(OPENXMB_XCOMPMGR AND OPENXMB_BASH)
      add_executable(openxmb_x11_session_tests "${_openxmb_integrations_root}/tests/integrations/x11_session_tests.cpp")
      target_include_directories(openxmb_x11_session_tests PRIVATE ${X11_INCLUDE_DIR})
      target_link_libraries(openxmb_x11_session_tests PRIVATE OpenXMB::Integrations)
      set_target_properties(openxmb_x11_session_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
      add_test(NAME openxmb_x11_session_tests COMMAND "${CMAKE_COMMAND}" -E env
        "OPENXMB_X11_TEST_BINARY=$<TARGET_FILE:openxmb_x11_session_tests>" "OPENXMB_X11_COMPOSITOR=${OPENXMB_XCOMPMGR}"
        "${OPENXMB_BASH}" "${_openxmb_integrations_root}/tests/integrations/run_x11_session_tests.sh")
      set_tests_properties(openxmb_x11_session_tests PROPERTIES TIMEOUT 30)
    endif()
    if(OPENXMB_BASH)
      add_executable(openxmb_linux_observed_process_tests "${_openxmb_integrations_root}/tests/integrations/linux_observed_process_tests.cpp")
      target_include_directories(openxmb_linux_observed_process_tests PRIVATE ${X11_INCLUDE_DIR} "${_openxmb_integrations_root}/src/integrations")
      target_link_libraries(openxmb_linux_observed_process_tests PRIVATE OpenXMB::Integrations)
      set_target_properties(openxmb_linux_observed_process_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
      add_test(NAME openxmb_linux_observed_process_tests COMMAND "${CMAKE_COMMAND}" -E env
        "OPENXMB_OBSERVED_TEST_BINARY=$<TARGET_FILE:openxmb_linux_observed_process_tests>"
        "${OPENXMB_BASH}" "${_openxmb_integrations_root}/tests/integrations/run_linux_observed_process_tests.sh")
      set_tests_properties(openxmb_linux_observed_process_tests PROPERTIES TIMEOUT 90)
    endif()
    add_test(NAME openxmb_session_hotkey_tests COMMAND "${OPENXMB_XVFB_RUN}" -a
      "${CMAKE_COMMAND}" -E env --unset=WAYLAND_DISPLAY XDG_SESSION_TYPE=x11 OPENXMB_HOTKEY_TEST_ISOLATED=1
      "$<TARGET_FILE:openxmb_session_hotkey_tests>")
    set_tests_properties(openxmb_session_hotkey_tests PROPERTIES TIMEOUT 30)
    add_executable(openxmb_browser_input_tests "${_openxmb_integrations_root}/tests/integrations/browser_input_tests.cpp")
    target_include_directories(openxmb_browser_input_tests PRIVATE ${X11_INCLUDE_DIR})
    target_link_libraries(openxmb_browser_input_tests PRIVATE OpenXMB::Integrations)
    set_target_properties(openxmb_browser_input_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    add_test(NAME openxmb_browser_input_tests COMMAND "${OPENXMB_XVFB_RUN}" -a -s "-screen 0 800x600x24" "$<TARGET_FILE:openxmb_browser_input_tests>")
  endif()
endif()

if(OPENXMB_BUILD_NATIVE_TESTS AND UNIX AND NOT APPLE)
  find_program(OPENXMB_BASH bash)
  find_program(OPENXMB_DBUS_RUN_SESSION dbus-run-session)
  if(OPENXMB_BASH AND OPENXMB_DBUS_RUN_SESSION)
    # Screenshot and GlobalShortcuts clients against an in-process portal test
    # double on a private session bus.
    add_executable(openxmb_portal_tests "${_openxmb_integrations_root}/tests/integrations/portal_tests.cpp")
    target_include_directories(openxmb_portal_tests PRIVATE "${_openxmb_integrations_root}/src/integrations")
    target_link_libraries(openxmb_portal_tests PRIVATE OpenXMB::Integrations)
    set_target_properties(openxmb_portal_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    add_test(NAME openxmb_portal_tests COMMAND "${OPENXMB_DBUS_RUN_SESSION}" -- "$<TARGET_FILE:openxmb_portal_tests>")
    set_tests_properties(openxmb_portal_tests PROPERTIES TIMEOUT 60)
  endif()
  find_program(OPENXMB_SWAY sway)
  if(OPENXMB_BASH AND OPENXMB_SWAY AND TARGET openxmb_wayland_protocols)
    # Maps a real layer surface on a headless wlroots compositor.
    add_executable(openxmb_wayland_overlay_tests "${_openxmb_integrations_root}/tests/integrations/wayland_overlay_tests.cpp")
    target_link_libraries(openxmb_wayland_overlay_tests PRIVATE OpenXMB::Integrations)
    set_target_properties(openxmb_wayland_overlay_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    set(_openxmb_input_test_env)
    if(TARGET PkgConfig::OPENXMB_XKBCOMMON)
      # Real keyboard/pointer events injected through wlroots virtual-input protocols.
      add_executable(openxmb_wayland_input_tests "${_openxmb_integrations_root}/tests/integrations/wayland_input_tests.cpp")
      openxmb_add_wayland_test_protocols(openxmb_wayland_input_tests)
      target_link_libraries(openxmb_wayland_input_tests PRIVATE OpenXMB::Integrations PkgConfig::OPENXMB_WAYLAND_CLIENT PkgConfig::OPENXMB_XKBCOMMON)
      set_target_properties(openxmb_wayland_input_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
      set(_openxmb_input_test_env "OPENXMB_WAYLAND_INPUT_TEST_BINARY=$<TARGET_FILE:openxmb_wayland_input_tests>")
    endif()
    add_test(NAME openxmb_wayland_overlay_tests COMMAND "${CMAKE_COMMAND}" -E env
      "OPENXMB_WAYLAND_TEST_BINARY=$<TARGET_FILE:openxmb_wayland_overlay_tests>" "OPENXMB_SWAY=${OPENXMB_SWAY}" ${_openxmb_input_test_env}
      "${OPENXMB_BASH}" "${_openxmb_integrations_root}/tests/integrations/run_wayland_overlay_tests.sh")
    set_tests_properties(openxmb_wayland_overlay_tests PROPERTIES TIMEOUT 60)
  endif()
endif()

# A native child web surface keeps page rendering out of the Vulkan frame loop.
# WebKit is optional; platforms without it retain the explicit system browser.
if(UNIX AND NOT APPLE AND OPENXMB_ENABLE_X11 AND NOT OPENXMB_EMBEDDED_LINUX)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(OPENXMB_WEBKIT QUIET IMPORTED_TARGET webkit2gtk-4.1 gtk+-3.0)
    if(OPENXMB_WEBKIT_FOUND)
      add_executable(openxmb-web src/integrations/web_view.cpp)
      target_link_libraries(openxmb-web PRIVATE PkgConfig::OPENXMB_WEBKIT nlohmann_json::nlohmann_json ${X11_LIBRARIES})
      target_compile_features(openxmb-web PRIVATE cxx_std_23)
      set_target_properties(openxmb-web PROPERTIES CXX_SCAN_FOR_MODULES OFF)
      install(TARGETS openxmb-web RUNTIME DESTINATION bin)
    endif()
  endif()
endif()
