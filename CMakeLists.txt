# cmakelists.txt for the OpenXMB project
# ™ & © 2025-2026 Syndromatic Ltd Britannia, Syndromatic Ltd Bharat. All rights reserved.
# Designed by Kavish Krishnakumar in Manchester.
# Licensed with the GPLv3, see LICENSE

cmake_minimum_required(VERSION 3.28)
cmake_policy(SET CMP0097 NEW)
cmake_policy(SET CMP0144 NEW)
if(POLICY CMP0207)
  cmake_policy(SET CMP0207 NEW)
endif()

# ANSI color codes for terminal output
string(ASCII 27 ESC)
set(COLOR_RESET   "${ESC}[0m")
set(COLOR_CYAN    "${ESC}[34m")
set(COLOR_RED     "${ESC}[31m")
set(COLOR_YELLOW  "${ESC}[33m")
set(COLOR_GREEN   "${ESC}[32m")

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" OPENXMB_RELEASE_VERSION)
string(STRIP "${OPENXMB_RELEASE_VERSION}" OPENXMB_RELEASE_VERSION)
string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" OPENXMB_NUMERIC_VERSION "${OPENXMB_RELEASE_VERSION}")
project(OpenXMB VERSION ${OPENXMB_NUMERIC_VERSION} LANGUAGES CXX)
add_compile_definitions(OPENXMB_VERSION_STRING="${OPENXMB_RELEASE_VERSION}")
# The Discord application whose name Rich Presence shows ("Playing OpenXMB").
# Public, not a secret; overridable per user with social.discord.client_id.
set(OPENXMB_DISCORD_CLIENT_ID "" CACHE STRING "Discord application ID used for Rich Presence")
add_compile_definitions(OPENXMB_DISCORD_CLIENT_ID="${OPENXMB_DISCORD_CLIENT_ID}")
if(WIN32)
  add_compile_definitions(NOMINMAX)
endif()

# OpenXMB uses CTest for backend-neutral engine and product contract tests.
# Keep this independent of third-party BUILD_TESTING cache options below.
enable_testing()

message(STATUS "${COLOR_GREEN}Starting OpenXMB Builder...${COLOR_RESET}")
message(STATUS "${COLOR_YELLOW}™ & © 2025-2026 Syndromatic Ltd Britannia, Syndromatic Ltd Bharat. All rights reserved.${COLOR_RESET}")

if(WIN32 AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "OpenXMB's current C++23 module/#embed build is supported on Windows with LLVM/Clang + Ninja. Use the windows-vcpkg preset or set CMAKE_CXX_COMPILER=clang++.")
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  set(_openxmb_clang_scan_deps_names clang-scan-deps)
  if(CMAKE_CXX_COMPILER_VERSION)
    string(REGEX MATCH "^[0-9]+" _openxmb_clang_major "${CMAKE_CXX_COMPILER_VERSION}")
    if(_openxmb_clang_major)
      list(PREPEND _openxmb_clang_scan_deps_names "clang-scan-deps-${_openxmb_clang_major}")
    endif()
  endif()
  find_program(CLANG_SCAN_DEPS_EXECUTABLE NAMES ${_openxmb_clang_scan_deps_names})
  if(NOT CLANG_SCAN_DEPS_EXECUTABLE)
    message(FATAL_ERROR "clang-scan-deps is required for C++23 module dependency scanning with Clang.")
  endif()
  set(CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS "${CLANG_SCAN_DEPS_EXECUTABLE}" CACHE FILEPATH "Path to clang-scan-deps" FORCE)
endif()

# Platform Detection
if(APPLE)
  set(PLATFORM_NAME "Mac OS X")
elseif(WIN32)
  set(PLATFORM_NAME "Windows")
elseif(UNIX)
  if(CMAKE_SYSTEM_NAME MATCHES "Linux")
    if(EXISTS "/etc/os-release")
      file(READ "/etc/os-release" OS_RELEASE_CONTENT)
      string(REGEX MATCH "ID=ubuntu" IS_UBUNTU "${OS_RELEASE_CONTENT}")
      if(IS_UBUNTU)
        set(PLATFORM_NAME "SynOS")
      else()
        set(PLATFORM_NAME "Linux")
      endif()
    else()
      set(PLATFORM_NAME "Linux")
    endif()
  else()
    set(PLATFORM_NAME "Unix (BSDs)")
  endif()
else()
  set(PLATFORM_NAME "Unknown")
endif()
message(STATUS "Running on ${COLOR_RED}${PLATFORM_NAME}${COLOR_RESET}")

# -----------------------------------------------------------------------------
# Build-type defaults and global optimizations
# -----------------------------------------------------------------------------
# If user did not provide a build type, default to Release for better perf.
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "RelWithDebInfo" "MinSizeRel")
endif()

# Optionally enable CPU-specific tuning (off by default for portability)
option(OPENXMB_ENABLE_NATIVE_OPTIMIZATIONS "Enable -march=native or /arch:..." OFF)
option(OPENXMB_ENABLE_FAST_MATH "Enable fast-math where safe" OFF)
option(OPENXMB_ENABLE_IPO "Enable interprocedural optimization/LTO" OFF)
option(OPENXMB_EMBEDDED_LINUX "Target embedded Linux handhelds (KMSDRM/EGL, no X11/Wayland desktop integrations)" OFF)
if(OPENXMB_EMBEDDED_LINUX)
  set(_openxmb_x11_default OFF)
  set(_openxmb_wayland_default OFF)
else()
  set(_openxmb_x11_default ON)
  set(_openxmb_wayland_default ON)
endif()
option(OPENXMB_ENABLE_X11 "Enable X11/XCB desktop window integration" ${_openxmb_x11_default})
option(OPENXMB_WAYLAND_OVERLAY "Build the Wayland layer-shell in-game overlay when its dependencies are present" ${_openxmb_wayland_default})
if(OPENXMB_EMBEDDED_LINUX)
  add_compile_definitions(OPENXMB_EMBEDDED_LINUX=1)
endif()

set(OPENXMB_APPLE_PREFIXES "" CACHE STRING "Additional macOS dependency prefixes, separated by semicolons")
set(OPENXMB_APPLE_INCLUDE_DIRS "")
if(APPLE)
  set(_openxmb_apple_prefix_candidates ${OPENXMB_APPLE_PREFIXES})
  if(NOT _openxmb_apple_prefix_candidates)
    set(_openxmb_apple_prefix_candidates "/opt/homebrew" "/usr/local")
  endif()
  foreach(_prefix IN LISTS _openxmb_apple_prefix_candidates)
    if(IS_DIRECTORY "${_prefix}")
      list(APPEND CMAKE_PREFIX_PATH "${_prefix}")
      if(IS_DIRECTORY "${_prefix}/opt/ffmpeg")
        list(APPEND CMAKE_PREFIX_PATH "${_prefix}/opt/ffmpeg")
      endif()
      if(IS_DIRECTORY "${_prefix}/include")
        list(APPEND OPENXMB_APPLE_INCLUDE_DIRS "${_prefix}/include")
      endif()
    endif()
  endforeach()
endif()

# Interprocedural optimization (LTO/IPO) for Release builds if supported
include(CheckIPOSupported)
check_ipo_supported(RESULT IPO_SUPPORTED OUTPUT IPO_ERROR)
if(OPENXMB_ENABLE_IPO AND IPO_SUPPORTED)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
elseif(NOT OPENXMB_ENABLE_IPO)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO OFF)
  message(STATUS "${COLOR_YELLOW}IPO/LTO disabled (enable OPENXMB_ENABLE_IPO after validating the active compiler/module combination).${COLOR_RESET}")
else()
  message(STATUS "${COLOR_YELLOW}IPO/LTO not supported: ${IPO_ERROR}${COLOR_RESET}")
endif()

if(NOT DEFINED BUILD_VERSION)
  set(BUILD_VERSION ${PROJECT_VERSION})
endif()
message(STATUS "${COLOR_CYAN}Building version ${BUILD_VERSION}${COLOR_RESET}")

# --- Feature Options ---
option(ENABLE_BROWSER "Enable native desktop browser integration" OFF)
option(ENABLE_VIDEO_PLAYER "Enable FFmpeg video player" ON)
option(ENABLE_DISC_MEDIA "Enable DVD/Blu-ray support" OFF)
option(ENABLE_LIBRETRO "Enable libretro core host" OFF)
option(OPENXMB_BUILD_NATIVE_TESTS "Build deterministic native OpenXMB contract tests" ON)
option(OPENXMB_BUILD_GPU_TESTS "Build real Vulkan rendering validation" OFF)
option(OPENXMB_IMPORT_XMB_WEB_COMPAT "Import the local-only xmb-web compatibility asset pack" OFF)
option(OPENXMB_VISUAL_REGRESSION "Enable optional visual regression CTest targets (requires reference frames)" OFF)
set(OPENXMB_XMB_WEB_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../xmb-web" CACHE PATH
  "Pinned local TheGammaSqueeze/xmb-web checkout used for the restricted compatibility pack")
set(HWACCEL "auto" CACHE STRING "Preferred hardware video decode backend")
set_property(CACHE HWACCEL PROPERTY STRINGS auto off vaapi d3d11 videotoolbox)

# Set color for ENABLE_BROWSER
if(ENABLE_BROWSER)
    set(BROWSER_COLOR "${COLOR_GREEN}")
else()
    set(BROWSER_COLOR "${COLOR_RED}")
endif()

# Set color for ENABLE_VIDEO_PLAYER
if(ENABLE_VIDEO_PLAYER)
    set(VIDEO_PLAYER_COLOR "${COLOR_GREEN}")
else()
    set(VIDEO_PLAYER_COLOR "${COLOR_RED}")
endif()

# Set color for ENABLE_DISC_MEDIA
if(ENABLE_DISC_MEDIA)
    set(DISC_MEDIA_COLOR "${COLOR_GREEN}")
else()
    set(DISC_MEDIA_COLOR "${COLOR_RED}")
endif()

# Set color for ENABLE_LIBRETRO
if(ENABLE_LIBRETRO)
    set(LIBRETRO_COLOR "${COLOR_GREEN}")
else()
    set(LIBRETRO_COLOR "${COLOR_RED}")
endif()

message(STATUS "${COLOR_YELLOW}Enabled features: ${COLOR_RESET}BROWSER=${BROWSER_COLOR}${ENABLE_BROWSER}${COLOR_RESET} VIDEO=${VIDEO_PLAYER_COLOR}${ENABLE_VIDEO_PLAYER}${COLOR_RESET} DISC=${DISC_MEDIA_COLOR}${ENABLE_DISC_MEDIA}${COLOR_RESET} LIBRETRO=${LIBRETRO_COLOR}${ENABLE_LIBRETRO}${COLOR_RESET} HWACCEL=${HWACCEL}${COLOR_RESET}")

set(CMAKE_CXX_SCAN_FOR_MODULES ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT WIN32)
  add_compile_options(-fPIC)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wno-nullability-completeness)
endif()

# Propagate HWACCEL preference for conditional code
add_compile_definitions(OPENXMB_HWACCEL_STR="${HWACCEL}")

find_package(glm REQUIRED)
find_package(Freetype REQUIRED)
find_package(Gettext QUIET)
find_package(Intl REQUIRED)
find_package(PkgConfig QUIET)
find_package(FFMPEG QUIET)
if(FFMPEG_FOUND)
  set(OPENXMB_FFMPEG_INCLUDE_DIRS ${FFMPEG_INCLUDE_DIRS})
  set(OPENXMB_FFMPEG_LIBRARY_DIRS ${FFMPEG_LIBRARY_DIRS})
  set(OPENXMB_FFMPEG_LIBRARIES ${FFMPEG_LIBRARIES})
elseif(PkgConfig_FOUND)
  pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavformat libavutil libswscale libswresample)
  set(OPENXMB_FFMPEG_INCLUDE_DIRS ${FFMPEG_INCLUDE_DIRS})
  set(OPENXMB_FFMPEG_LIBRARY_DIRS ${FFMPEG_LIBRARY_DIRS})
  set(OPENXMB_FFMPEG_LIBRARIES ${FFMPEG_LIBRARIES})
else()
  message(FATAL_ERROR "FFmpeg was not found. Install FFmpeg development libraries or use vcpkg/pkg-config.")
endif()

set(SDL_BUILDING_LIBRARY ON CACHE BOOL "" FORCE)
find_package(SDL2 REQUIRED)
find_package(SDL2_image REQUIRED)
find_package(SDL2_mixer REQUIRED)

function(openxmb_append_sdl2_parent_include target_name)
  if(NOT TARGET ${target_name})
    return()
  endif()
  get_target_property(_openxmb_sdl2_target_includes ${target_name} INTERFACE_INCLUDE_DIRECTORIES)
  if(NOT _openxmb_sdl2_target_includes)
    return()
  endif()
  foreach(_sdl2_include_dir IN LISTS _openxmb_sdl2_target_includes)
    if(IS_ABSOLUTE "${_sdl2_include_dir}")
      get_filename_component(_sdl2_include_parent "${_sdl2_include_dir}" DIRECTORY)
      if(IS_DIRECTORY "${_sdl2_include_parent}/SDL2")
        set_property(TARGET ${target_name} APPEND PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${_sdl2_include_parent}")
      endif()
    endif()
  endforeach()
endfunction()

openxmb_append_sdl2_parent_include(SDL2::SDL2)
openxmb_append_sdl2_parent_include(SDL2_image::SDL2_image)
openxmb_append_sdl2_parent_include(SDL2_mixer::SDL2_mixer)

include(FetchContent)

# Keep logging and application formatting on one tested implementation. Older
# distro/vcpkg releases differ in ABI and compile-time format checking behavior.
FetchContent_Declare(fmt
  GIT_REPOSITORY https://github.com/fmtlib/fmt.git
  GIT_TAG 40626af88bd7df9a5fb80be7b25ac85b122d6c21
  EXCLUDE_FROM_ALL
)
set(FMT_INSTALL OFF CACHE BOOL "Do not install formatter development files" FORCE)
set(FMT_TEST OFF CACHE BOOL "Disable dependency tests" FORCE)
set(FMT_DOC OFF CACHE BOOL "Disable dependency documentation" FORCE)
FetchContent_MakeAvailable(fmt)
# SDK include roots (notably vcpkg's FFmpeg/Vulkan directory) can also contain
# another fmt release. Keep the pinned headers first in every consuming target,
# including the logging module; matching inline namespaces do not ensure ABI compatibility.
include_directories(BEFORE "${fmt_SOURCE_DIR}/include")
set(SPDLOG_FMT_EXTERNAL ON CACHE BOOL "Use the application's pinned formatter" FORCE)

if(APPLE AND NOT AUROREENGINE_BACKEND STREQUAL "GLES32")
  find_package(Vulkan REQUIRED)
endif()

FetchContent_Declare(i18n++
  GIT_REPOSITORY https://github.com/JnCrMx/i18n-cpp.git
  GIT_TAG        998ba2e80e3a8967f916df68d8543659dd1c453f
)

# We are using our own stable, maintained fork of the rendering engine.
# Allow overriding the engine source with a local path for development.
set(AUROREENGINE_BUILD_WITH_POSIX_THREADS ON CACHE BOOL "" FORCE)
set(AUROREENGINE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(AUROREENGINE_BUILD_V2_TESTS ON CACHE BOOL "Build Aurore v2 contract tests during OpenXMB integration" FORCE)
set(AUROREENGINE_FIND_PACKAGES ON CACHE BOOL "Allow AuroreEngine to create required package targets" FORCE)

set(AUROREENGINE_LOCAL "" CACHE PATH "Path to local AuroreEngine checkout (optional)")
if(AUROREENGINE_LOCAL)
  get_filename_component(_auroreengine_local "${AUROREENGINE_LOCAL}" ABSOLUTE)
  if(NOT EXISTS "${_auroreengine_local}/CMakeLists.txt")
    message(FATAL_ERROR "AUROREENGINE_LOCAL does not point to an AuroreEngine checkout: ${_auroreengine_local}")
  endif()
  message(STATUS "${COLOR_YELLOW}Using local AuroreEngine at ${COLOR_CYAN}${_auroreengine_local}${COLOR_RESET}")
  add_subdirectory("${_auroreengine_local}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/auroreengine-build")
else()
  FetchContent_Declare(auroreengine
    GIT_REPOSITORY https://github.com/phenom64/AuroreEngine.git
    GIT_TAG        94050ce4790adfd66362e43833816dc73999e002
    OVERRIDE_FIND_PACKAGE
  )
  FetchContent_GetProperties(auroreengine)
  if(NOT auroreengine_POPULATED)
    FetchContent_Populate(auroreengine)
    add_subdirectory("${auroreengine_SOURCE_DIR}" "${auroreengine_BINARY_DIR}")
  endif()
endif()

if(TARGET SDL2::SDL2 AND TARGET auroreengine_sdl2Module)
  get_target_property(_openxmb_sdl2_includes SDL2::SDL2 INTERFACE_INCLUDE_DIRECTORIES)
  foreach(_sdl2_include_dir IN LISTS _openxmb_sdl2_includes)
    get_filename_component(_sdl2_include_parent "${_sdl2_include_dir}" DIRECTORY)
    if(EXISTS "${_sdl2_include_parent}/SDL2/SDL.h")
      target_include_directories(auroreengine_sdl2Module PUBLIC "${_sdl2_include_parent}")
    endif()
  endforeach()
endif()
FetchContent_Declare(argparse
  GIT_REPOSITORY https://github.com/p-ranav/argparse.git
  GIT_TAG        v3.1
)

FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG        v3.12.0
)
FetchContent_Declare(fast_float
  GIT_REPOSITORY https://github.com/fastfloat/fast_float.git
  GIT_TAG 50a80a73ab2ab256ba1c3bf86923ddd8b4202bc7
  EXCLUDE_FROM_ALL
)
set(PUGIXML_BUILD_TESTS OFF CACHE BOOL "Disable dependency tests" FORCE)
set(PUGIXML_BUILD_SHARED_AND_STATIC_LIBS OFF CACHE BOOL "Build one XML parser library" FORCE)
FetchContent_Declare(pugixml
  GIT_REPOSITORY https://github.com/zeux/pugixml.git
  GIT_TAG c8033ce9d039e7f9d134877c363397b3cfe20816
  EXCLUDE_FROM_ALL
)
set(FASTFLOAT_INSTALL OFF CACHE BOOL "Do not install number-parser development files" FORCE)
set(FASTFLOAT_TEST OFF CACHE BOOL "Disable dependency tests" FORCE)


# For i18n++, we disable the optional tools (plugin, merge tool) and tests
# by setting these cache variables before FetchContent makes the project available.
# prevents it from needing dependencies like Clang and fmt blah blah etc.
set(BUILD_PLUGIN OFF CACHE BOOL "Disable i18n++ Clang plugin" FORCE)
set(BUILD_MERGE OFF CACHE BOOL "Disable i18n++ merge tool" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Disable i18n++ tests" FORCE)

# make both dependencies available. CMake will use the options we just set
# when it configures i18n++.
FetchContent_MakeAvailable(i18n++ argparse nlohmann_json fast_float pugixml)

add_library(i18nModule STATIC)
target_sources(i18nModule PUBLIC FILE_SET CXX_MODULES FILES third_party/i18n.cppm)
target_compile_features(i18nModule PUBLIC cxx_std_20)
target_link_libraries(i18nModule PUBLIC i18n::i18n-lib)
if(NOT WIN32)
  target_compile_options(i18nModule PRIVATE -pthread)
endif()

add_library(argparseModule STATIC)
target_sources(argparseModule PUBLIC FILE_SET CXX_MODULES BASE_DIRS ${argparse_SOURCE_DIR}/module FILES ${argparse_SOURCE_DIR}/module/argparse.cppm)
target_compile_features(argparseModule PUBLIC cxx_std_23)
target_link_libraries(argparseModule PUBLIC argparse::argparse)
if(NOT WIN32)
  target_compile_options(argparseModule PRIVATE -pthread)
endif()

find_package(ZLIB REQUIRED)

# Backend-neutral OpenXMB model and presentation substrate. Keeping this out of
# the module/Vulkan graph makes the asset parser, clocks, and layout testable by
# Clang, GCC, and MSVC in isolation.
add_library(openxmb_shell_core STATIC
  src/xmb/model/firmware_palettes.cpp
  src/xmb/model/firmware_wave.cpp
  src/xmb/model/procedural_wave.cpp
  src/xmb/model/wave_data.cpp
  src/xmb/presentation/background.cpp
  src/xmb/presentation/boot_pack.cpp
  src/xmb/presentation/boot_timeline.cpp
  src/xmb/presentation/earth_geometry.cpp
  src/xmb/presentation/gameboot_logo.cpp
  src/xmb/presentation/layout.cpp
  src/xmb/presentation/ps2_logo_intro.cpp
  src/xmb/presentation/ps2_logo_sound.cpp
  src/xmb/presentation/status_bar.cpp
)
add_library(OpenXMB::ShellCore ALIAS openxmb_shell_core)
target_compile_features(openxmb_shell_core PUBLIC cxx_std_23)
target_link_libraries(openxmb_shell_core PUBLIC FastFloat::fast_float PRIVATE ZLIB::ZLIB)
target_include_directories(openxmb_shell_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
set_target_properties(openxmb_shell_core PROPERTIES CXX_SCAN_FOR_MODULES OFF)

add_library(openxmb_media_core STATIC
  src/media/catalog.cpp
  src/media/clock.cpp
  src/media/player_state.cpp
)
add_library(OpenXMB::MediaCore ALIAS openxmb_media_core)
target_compile_features(openxmb_media_core PUBLIC cxx_std_23)
target_include_directories(openxmb_media_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
set_target_properties(openxmb_media_core PROPERTIES CXX_SCAN_FOR_MODULES OFF)

add_library(openxmb_catalog_core STATIC
  src/xmb/model/catalog.cpp
  src/xmb/model/navigation_state.cpp
  src/xmb/model/settings_actions.cpp
  src/xmb/model/settings_controller.cpp
  src/xmb/presentation/settings_scene.cpp
)
add_library(OpenXMB::CatalogCore ALIAS openxmb_catalog_core)
target_compile_features(openxmb_catalog_core PUBLIC cxx_std_23)
target_include_directories(openxmb_catalog_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
target_link_libraries(openxmb_catalog_core PUBLIC nlohmann_json::nlohmann_json)
set_target_properties(openxmb_catalog_core PROPERTIES CXX_SCAN_FOR_MODULES OFF)

add_library(openxmb_settings_core STATIC
  src/settings/domain.cpp
)
add_library(OpenXMB::SettingsCore ALIAS openxmb_settings_core)
target_compile_features(openxmb_settings_core PUBLIC cxx_std_23)
target_include_directories(openxmb_settings_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
set_target_properties(openxmb_settings_core PROPERTIES CXX_SCAN_FOR_MODULES OFF)

add_library(openxmb_dialogs_core STATIC
  src/dialogs/model.cpp
  src/dialogs/state_machine.cpp
  src/dialogs/recovery.cpp
)
add_library(OpenXMB::DialogsCore ALIAS openxmb_dialogs_core)
target_compile_features(openxmb_dialogs_core PUBLIC cxx_std_23)
target_include_directories(openxmb_dialogs_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
set_target_properties(openxmb_dialogs_core PROPERTIES CXX_SCAN_FOR_MODULES OFF)

add_library(openxmb_localization_core STATIC
  src/localization/catalog.cpp
  src/localization/locale.cpp
  src/localization/message.cpp
)
add_library(OpenXMB::LocalizationCore ALIAS openxmb_localization_core)
target_compile_features(openxmb_localization_core PUBLIC cxx_std_23)
target_include_directories(openxmb_localization_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
set_target_properties(openxmb_localization_core PROPERTIES CXX_SCAN_FOR_MODULES OFF)

if(OPENXMB_IMPORT_XMB_WEB_COMPAT)
  find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
  if(NOT EXISTS "${OPENXMB_XMB_WEB_SOURCE}/wave_geo.bin")
    message(FATAL_ERROR
      "OPENXMB_IMPORT_XMB_WEB_COMPAT requires the pinned xmb-web checkout at "
      "${OPENXMB_XMB_WEB_SOURCE}. Disable the option for the clean Classic fallback.")
  endif()

  set(OPENXMB_COMPAT_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/shell/compat/xmb-ui-compat")
  set(_openxmb_compat_manifest
    "${OPENXMB_COMPAT_DIR}/manifest.json")
  set(_openxmb_compat_family_inputs)
  foreach(_openxmb_compat_family IN ITEMS
      assets backgrounds dialogs icons images normalmaps photos video)
    file(GLOB_RECURSE _openxmb_compat_family_files
      CONFIGURE_DEPENDS
      LIST_DIRECTORIES FALSE
      "${OPENXMB_XMB_WEB_SOURCE}/${_openxmb_compat_family}/*")
    list(APPEND _openxmb_compat_family_inputs
      ${_openxmb_compat_family_files})
  endforeach()
  add_custom_command(
    OUTPUT "${_openxmb_compat_manifest}"
    BYPRODUCTS
      "${OPENXMB_COMPAT_DIR}/data/month-gradient.json"
      "${OPENXMB_COMPAT_DIR}/data/particle-cloud.bin"
      "${OPENXMB_COMPAT_DIR}/normalmaps/nmap_000.png"
      "${OPENXMB_COMPAT_DIR}/wave/wave_geo.bin"
      "${OPENXMB_COMPAT_DIR}/wave/wave_seq2.bin"
      "${OPENXMB_COMPAT_DIR}/wave/wave_seq2.json"
      "${OPENXMB_COMPAT_DIR}/wave/wave_boot.bin"
      "${OPENXMB_COMPAT_DIR}/wave/wave_boot.json"
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/tools/xmb/import_xmb_web.py"
      --source "${OPENXMB_XMB_WEB_SOURCE}"
      --output "${OPENXMB_COMPAT_DIR}"
    DEPENDS
      tools/xmb/import_xmb_web.py
      assets/xmb/manifests/xmb-web-source.json
      "${OPENXMB_XMB_WEB_SOURCE}/wave_geo.bin"
      "${OPENXMB_XMB_WEB_SOURCE}/wave_seq2.bin"
      "${OPENXMB_XMB_WEB_SOURCE}/wave_seq2.json"
      "${OPENXMB_XMB_WEB_SOURCE}/wave_boot.bin"
      "${OPENXMB_XMB_WEB_SOURCE}/wave_boot.json"
      "${OPENXMB_XMB_WEB_SOURCE}/normalmaps/nmap_000.png"
      "${OPENXMB_XMB_WEB_SOURCE}/index.html"
      "${OPENXMB_XMB_WEB_SOURCE}/particle_cloud.js"
      ${_openxmb_compat_family_inputs}
    COMMENT "Verifying and importing the local-only OpenXMB xmb-web compatibility pack"
    VERBATIM
  )
  add_custom_target(openxmb_compat_assets ALL
    DEPENDS "${_openxmb_compat_manifest}")
endif()

set(XMS_SOURCES
  src/app/shell.cpp
  src/app/components/choice_overlay.cpp
  src/app/components/main_menu.cpp
  src/app/components/message_overlay.cpp
  src/app/components/news_display.cpp
  src/app/components/progress_overlay.cpp
  src/app/components/startup_overlay.cpp
  src/menu/applications_menu.cpp
  src/menu/files_menu.cpp
  src/menu/settings_menu.cpp
  src/menu/users_menu.cpp
  src/render/shaders.cpp
  src/config.cpp
  src/main.cpp
  src/utils.cpp
  src/programs.cpp
)
set(XMS_MODULE_SOURCES
  src/app/components/desktop_settings.cppm
  src/programs/about.cppm
  src/app/components/text_entry.cppm
  src/app/module.cppm
  src/app/shell.cppm
  src/app/component.cppm
  src/app/components/choice_overlay.cppm
  src/app/components/main_menu.cppm
  src/app/components/message_overlay.cppm
  src/app/components/news_display.cppm
  src/app/components/progress_overlay.cppm
  src/app/components/startup_overlay.cppm
  src/config.cppm
  src/constants.cppm
  src/menu/applications_menu.cppm
  src/menu/base.cppm
  src/menu/files_menu.cppm
  src/menu/settings_menu.cppm
  src/menu/users_menu.cppm
  src/menu/utils.cppm
  src/programs.cppm
  src/programs/base_viewer.cppm
  src/programs/image_viewer.cppm
  src/programs/text_viewer.cppm
  src/render/module.cppm
  src/render/shaders.cppm
  src/render/components/wave_renderer.cppm
  src/render/components/procedural_wave_renderer.cppm
  src/xmb/presentation/root_scene.cppm
  src/xmb/renderer/canyon_visualizer.cppm
  src/xmb/renderer/firmware_dialog_blur.cppm
  src/xmb/renderer/firmware_glass_icon_renderer.cppm
  src/xmb/renderer/firmware_wave_renderer.cppm
  src/xmb/renderer/gaia_visualizer.cppm
  src/xmb/renderer/monthly_background_renderer.cppm
  src/xmb/renderer/settings_scene_renderer.cppm
  src/xmb/renderer/status_bar_renderer.cppm
  src/utils.cppm
)

if(ENABLE_VIDEO_PLAYER)
  list(APPEND XMS_MODULE_SOURCES src/programs/video_player.cppm)
  add_compile_definitions(OPENXMB_ENABLE_VIDEO_PLAYER=1)
else()
  add_compile_definitions(OPENXMB_ENABLE_VIDEO_PLAYER=0)
endif()

if(ENABLE_BROWSER)
  list(APPEND XMS_MODULE_SOURCES src/modules/browser.cppm)
  add_compile_definitions(OPENXMB_ENABLE_BROWSER=1)
else()
  add_compile_definitions(OPENXMB_ENABLE_BROWSER=0)
endif()

if(ENABLE_LIBRETRO)
  list(APPEND XMS_MODULE_SOURCES src/modules/libretro.cppm)
  add_compile_definitions(OPENXMB_ENABLE_LIBRETRO=1)
else()
  add_compile_definitions(OPENXMB_ENABLE_LIBRETRO=0)
endif()

if(ENABLE_DISC_MEDIA)
  list(APPEND XMS_MODULE_SOURCES src/modules/disc.cppm)
  add_compile_definitions(OPENXMB_ENABLE_DISC_MEDIA=1)
else()
  add_compile_definitions(OPENXMB_ENABLE_DISC_MEDIA=0)
endif()
set(XMS_SHADERS
  shaders/procedural_wave.vert
  shaders/procedural_wave.frag
  shaders/wave.vert
  shaders/wave.frag
  shaders/monthly_background.vert
  shaders/monthly_background.frag
  shaders/firmware_fullscreen.vert
  shaders/firmware_bg.frag
  shaders/firmware_ribbon.vert
  shaders/firmware_ribbon.frag
  shaders/firmware_composite.frag
  shaders/firmware_glare_pre.frag
  shaders/firmware_glare_blur.frag
  shaders/firmware_glare_acc.frag
  shaders/firmware_present.frag
  shaders/firmware_particles.vert
  shaders/firmware_particles.frag
  shaders/firmware_screen_copy.frag
  shaders/firmware_cone_filter.frag
  shaders/firmware_blur_output.frag
  shaders/firmware_glass_icon.vert
  shaders/firmware_glass_icon.frag
  shaders/gaia_earth.frag
  shaders/canyon.frag
)

add_executable(XMS ${XMS_SOURCES})
target_sources(XMS PRIVATE src/localization/font_selection.cpp)
target_sources(XMS PRIVATE src/setup/model.cpp)
target_sources(XMS PUBLIC FILE_SET CXX_MODULES BASE_DIRS src FILES
  src/app/components/game_presentation.cppm
  src/app/components/trophy_collection.cppm
  src/app/components/youtube_setup.cppm
  src/app/components/system_update.cppm
  src/app/components/remote_play.cppm
  src/app/components/core_download.cppm
  src/app/components/gameboot_overlay.cppm
  src/app/components/session_return_overlay.cppm
  src/app/components/game_artwork.cppm
  src/app/components/session_xmb.cppm
  src/app/components/game_launch_settings.cppm
  src/menu/games_menu.cppm
  src/menu/friends_menu.cppm
  src/app/components/setup_controls.cppm
  src/app/components/initial_setup.cppm)
if(TARGET openxmb_compat_assets)
  add_dependencies(XMS openxmb_compat_assets)
endif()
target_sources(XMS PUBLIC
  FILE_SET CXX_MODULES
  BASE_DIRS src
  FILES ${XMS_MODULE_SOURCES}
)

# Extra optimization flags and definitions (safe-by-default)
if(MSVC)
  target_compile_options(XMS PRIVATE
    $<$<CONFIG:Release>:/O2 /Oi /GL>
    $<$<CONFIG:RelWithDebInfo>:/O2 /Oi>
  )
  # Link-time code generation in Release
  target_link_options(XMS PRIVATE $<$<CONFIG:Release>:/LTCG>)
else()
  target_compile_options(XMS PRIVATE
    $<$<CONFIG:Release>:-O2 -DNDEBUG>
    $<$<CONFIG:RelWithDebInfo>:-O2>
    $<$<AND:$<CONFIG:Release>,$<BOOL:${OPENXMB_ENABLE_FAST_MATH}>>:-ffast-math>
    $<$<BOOL:${OPENXMB_ENABLE_NATIVE_OPTIMIZATIONS}>:-march=native>
  )
  # If IPO is not supported, attempt LTO flags in Release
  if(NOT IPO_SUPPORTED)
    target_link_options(XMS PRIVATE $<$<CONFIG:Release>:-flto>)
  endif()
endif()

# Reduce logging overhead in Release by compiling out debug/trace
target_compile_definitions(XMS PRIVATE
  $<$<CONFIG:Release>:SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_INFO>
)

if(NOT WIN32)
  target_compile_options(XMS PRIVATE -pthread)
endif()

target_include_directories(XMS PRIVATE include/ ${OPENXMB_FFMPEG_INCLUDE_DIRS} ${nlohmann_json_SOURCE_DIR}/include)
if(APPLE)
  target_include_directories(XMS PRIVATE ${Vulkan_INCLUDE_DIRS} ${OPENXMB_APPLE_INCLUDE_DIRS})
endif()

target_compile_options(XMS PRIVATE --embed-dir=${CMAKE_CURRENT_BINARY_DIR}/shaders)
target_compile_options(XMS PRIVATE --embed-dir=${CMAKE_CURRENT_BINARY_DIR})

target_link_libraries(XMS PRIVATE auroreengine::auroreengine)
target_link_libraries(XMS PRIVATE OpenXMB::ShellCore)
target_link_libraries(XMS PRIVATE OpenXMB::MediaCore)
target_link_libraries(XMS PRIVATE OpenXMB::CatalogCore)
target_link_libraries(XMS PRIVATE OpenXMB::SettingsCore)
target_link_libraries(XMS PRIVATE OpenXMB::DialogsCore)
target_link_libraries(XMS PRIVATE OpenXMB::LocalizationCore)
target_link_libraries(XMS PRIVATE auroreengine::sdl2Module)
target_link_libraries(XMS PRIVATE auroreengine::glmModule)
if(NOT AUROREENGINE_BACKEND STREQUAL "GLES32")
  target_link_libraries(XMS PRIVATE auroreengine::VulkanHppModule)
  target_link_libraries(XMS PRIVATE auroreengine::vmaModule)
endif()
target_link_libraries(XMS PRIVATE auroreengine::spdlogModule)
target_link_libraries(XMS PRIVATE Freetype::Freetype)
target_link_libraries(XMS PRIVATE i18nModule)
target_link_libraries(XMS PRIVATE argparseModule)
target_link_libraries(XMS PRIVATE nlohmann_json::nlohmann_json)

target_link_directories(XMS PRIVATE ${OPENXMB_FFMPEG_LIBRARY_DIRS})

target_link_libraries(XMS PRIVATE ${OPENXMB_FFMPEG_LIBRARIES})
target_link_libraries(XMS PRIVATE i18n::i18n-lib)
if(TARGET Intl::Intl)
  target_link_libraries(XMS PRIVATE Intl::Intl)
endif()
target_link_libraries(XMS PRIVATE fmt::fmt)

include(cmake/Desktop.cmake)
include(cmake/Music.cmake)
include(cmake/Photos.cmake)
include(cmake/Documents.cmake)
include(cmake/Themes.cmake)
include(cmake/Integrations.cmake)
if(ENABLE_BROWSER AND WIN32)
  include(cmake/OpenXMBBrowserWindows.cmake)
endif()
if(ENABLE_BROWSER AND APPLE)
  include(cmake/OpenXMBBrowserMac.cmake)
endif()
if(ENABLE_BROWSER AND OPENXMB_BUILD_NATIVE_TESTS)
  # Pure logic shared by every embedded-browser backend (header only).
  add_executable(openxmb_browser_freeze_tests tests/integrations/browser_freeze_tests.cpp)
  target_compile_features(openxmb_browser_freeze_tests PRIVATE cxx_std_23)
  set_target_properties(openxmb_browser_freeze_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_browser_freeze_tests COMMAND openxmb_browser_freeze_tests)
endif()
target_link_libraries(XMS PRIVATE OpenXMB::MusicCore OpenXMB::Integrations OpenXMB::DesktopCore)
target_sources(XMS PUBLIC FILE_SET CXX_MODULES FILES
  src/app/xmb_presentation.cppm
  src/app/components/dialog_chrome.cppm
  src/app/components/info_table_overlay.cppm
  src/app/components/wizard_overlay.cppm
  src/app/components/system_control_overlays.cppm
  src/app/components/power_overlay.cppm
  src/app/components/user_information.cppm
  src/app/components/passcode_entry.cppm
  src/app/components/date_time_settings.cppm
  src/programs/music_player.cppm
  src/programs/integration_center.cppm
  src/menu/live_menu.cppm
  src/menu/tool_menus.cppm
  )

if(ENABLE_VIDEO_PLAYER)
  target_sources(XMS PRIVATE src/video.cpp src/video_worker.cpp)
  target_sources(XMS PUBLIC FILE_SET CXX_MODULES FILES src/render/components/video_background.cppm src/render/components/video_texture.cppm)
  auroreengine_add_shader(XMS shaders/video_background.vert)
  auroreengine_add_shader(XMS shaders/video_background.frag)
endif()

if(OPENXMB_BUILD_NATIVE_TESTS AND ENABLE_VIDEO_PLAYER)
  add_executable(openxmb_video_tests tests/video/video_playback_test.cpp src/video.cpp src/video_worker.cpp)
  target_include_directories(openxmb_video_tests PRIVATE include ${OPENXMB_FFMPEG_INCLUDE_DIRS})
  target_link_directories(openxmb_video_tests PRIVATE ${OPENXMB_FFMPEG_LIBRARY_DIRS})
  target_link_libraries(openxmb_video_tests PRIVATE SDL2::SDL2 SDL2_mixer::SDL2_mixer ${OPENXMB_FFMPEG_LIBRARIES})
  set_target_properties(openxmb_video_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME openxmb_video_playback
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/video/run_video_playback_test.py"
      --ffmpeg "${OPENXMB_MUSIC_FFMPEG_EXECUTABLE}" --player "$<TARGET_FILE:openxmb_video_tests>" --output "${CMAKE_CURRENT_BINARY_DIR}/video-fixtures")
  add_executable(openxmb_video_native_tests tests/video/native_pipeline_tests.cpp src/video.cpp)
  target_include_directories(openxmb_video_native_tests PRIVATE include ${OPENXMB_FFMPEG_INCLUDE_DIRS})
  target_link_directories(openxmb_video_native_tests PRIVATE ${OPENXMB_FFMPEG_LIBRARY_DIRS})
  target_link_libraries(openxmb_video_native_tests PRIVATE SDL2::SDL2 SDL2_mixer::SDL2_mixer ${OPENXMB_FFMPEG_LIBRARIES})
  set_target_properties(openxmb_video_native_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_video_native_pipeline COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/video/native_pipeline_fixtures.py" --ffmpeg "${OPENXMB_MUSIC_FFMPEG_EXECUTABLE}" --player "$<TARGET_FILE:openxmb_video_native_tests>")
  set_tests_properties(openxmb_video_native_pipeline PROPERTIES TIMEOUT 120 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
  set_tests_properties(openxmb_video_playback PROPERTIES TIMEOUT 120 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
endif()

if(WIN32 AND DEFINED _VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_openxmb_vcpkg_runtime_dir
      "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/bin")
  else()
    set(_openxmb_vcpkg_runtime_dir
      "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
  endif()
  add_custom_target(openxmb_stage_windows_runtime ALL
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${_openxmb_vcpkg_runtime_dir}"
      "$<TARGET_FILE_DIR:XMS>"
    DEPENDS XMS
    COMMENT "Staging vcpkg runtime libraries beside OpenXMB"
    VERBATIM)
endif()

if(OPENXMB_BUILD_NATIVE_TESTS)
  add_test(NAME openxmb_startup_help COMMAND XMS --help)
  add_test(NAME openxmb_startup_version COMMAND XMS --version)
  set_tests_properties(openxmb_startup_help openxmb_startup_version PROPERTIES
    TIMEOUT 30 ENVIRONMENT "OPENXMB_STARTUP_TRACE=1" LABELS "startup")
  set_tests_properties(openxmb_startup_help PROPERTIES PASS_REGULAR_EXPRESSION "--fresh.*--list-displays.*--system-info")
  set_tests_properties(openxmb_startup_version PROPERTIES PASS_REGULAR_EXPRESSION "${OPENXMB_RELEASE_VERSION}")

  function(openxmb_configure_native_test target_name)
    target_compile_features(${target_name} PRIVATE cxx_std_23)
    target_include_directories(${target_name} PRIVATE include)
    if(MSVC)
      target_compile_options(${target_name} PRIVATE /W4 /WX)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
      target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
  endfunction()

  add_test(NAME openxmb_source_invariants
    COMMAND "${CMAKE_COMMAND}"
      -DOPENXMB_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckSourceInvariants.cmake)

  add_executable(openxmb_setup_tests tests/setup/model_tests.cpp src/setup/model.cpp)
  target_include_directories(openxmb_setup_tests PRIVATE include)
  set_target_properties(openxmb_setup_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  target_compile_definitions(openxmb_setup_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
  openxmb_configure_native_test(openxmb_setup_tests)
  add_test(NAME openxmb_setup_tests COMMAND openxmb_setup_tests)
  add_executable(openxmb_input_prompt_tests tests/localization/input_prompt_tests.cpp)
  target_include_directories(openxmb_input_prompt_tests PRIVATE include)
  set_target_properties(openxmb_input_prompt_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_input_prompt_tests)
  add_test(NAME openxmb_input_prompt_tests COMMAND openxmb_input_prompt_tests)

  add_executable(openxmb_layout_timeline_tests
    tests/xmb/layout_timeline_tests.cpp
  )
  target_sources(openxmb_layout_timeline_tests PRIVATE
    FILE_SET CXX_MODULES
    BASE_DIRS src
    FILES src/xmb/presentation/root_scene.cppm
  )
  target_link_libraries(openxmb_layout_timeline_tests PRIVATE OpenXMB::ShellCore)
  openxmb_configure_native_test(openxmb_layout_timeline_tests)
  add_test(NAME openxmb_layout_timeline_tests
    COMMAND openxmb_layout_timeline_tests)

  add_executable(openxmb_earth_geometry_tests tests/xmb/earth_geometry_tests.cpp)
  target_link_libraries(openxmb_earth_geometry_tests PRIVATE OpenXMB::ShellCore)
  openxmb_configure_native_test(openxmb_earth_geometry_tests)
  add_test(NAME openxmb_earth_geometry_tests COMMAND openxmb_earth_geometry_tests)

  add_executable(openxmb_procedural_wave_tests tests/xmb/procedural_wave_tests.cpp)
  target_link_libraries(openxmb_procedural_wave_tests PRIVATE OpenXMB::ShellCore)
  set_target_properties(openxmb_procedural_wave_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_procedural_wave_tests)
  add_test(NAME openxmb_procedural_wave_tests COMMAND openxmb_procedural_wave_tests)

  add_executable(openxmb_firmware_wave_tests tests/xmb/firmware_wave_tests.cpp)
  target_link_libraries(openxmb_firmware_wave_tests PRIVATE OpenXMB::ShellCore)
  set_target_properties(openxmb_firmware_wave_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_firmware_wave_tests)
  add_test(NAME openxmb_firmware_wave_tests COMMAND openxmb_firmware_wave_tests)

  add_executable(openxmb_wave_data_tests
    tests/xmb/wave_data_tests.cpp
  )
  target_link_libraries(openxmb_wave_data_tests PRIVATE OpenXMB::ShellCore)
  set_target_properties(openxmb_wave_data_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_wave_data_tests)
  add_test(NAME openxmb_wave_data_tests COMMAND openxmb_wave_data_tests)
  if(OPENXMB_IMPORT_XMB_WEB_COMPAT)
    add_test(NAME openxmb_wave_reference_tests COMMAND openxmb_wave_data_tests "${CMAKE_CURRENT_SOURCE_DIR}/../xmb-web")
  endif()

  add_executable(openxmb_identity_tests
    tests/xmb/identity_tests.cpp
  )
  set_target_properties(openxmb_identity_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_identity_tests)
  add_test(NAME openxmb_identity_tests
    COMMAND openxmb_identity_tests
      "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(openxmb_background_tests
    tests/xmb/background_tests.cpp
  )
  target_link_libraries(openxmb_background_tests PRIVATE OpenXMB::ShellCore)
  set_target_properties(openxmb_background_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_background_tests)
  add_test(NAME openxmb_background_tests
    COMMAND openxmb_background_tests)

  add_executable(openxmb_animation_clock_tests
    tests/xmb/animation_clock_tests.cpp
  )
  target_link_libraries(openxmb_animation_clock_tests PRIVATE OpenXMB::ShellCore)
  set_target_properties(openxmb_animation_clock_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_animation_clock_tests)
  add_test(NAME openxmb_animation_clock_tests
    COMMAND openxmb_animation_clock_tests)

  add_executable(openxmb_status_bar_tests
    tests/xmb/status_bar_tests.cpp
  )
  target_link_libraries(openxmb_status_bar_tests PRIVATE OpenXMB::ShellCore)
  set_target_properties(openxmb_status_bar_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_status_bar_tests)
  add_test(NAME openxmb_status_bar_tests
    COMMAND openxmb_status_bar_tests)

  add_executable(openxmb_live_crossbar_contract_tests
    tests/xmb/live_crossbar_contract_tests.cpp
  )
  target_sources(openxmb_live_crossbar_contract_tests PRIVATE
    FILE_SET CXX_MODULES
    BASE_DIRS src
    FILES src/xmb/presentation/root_scene.cppm
  )
  target_link_libraries(openxmb_live_crossbar_contract_tests PRIVATE OpenXMB::ShellCore)
  openxmb_configure_native_test(openxmb_live_crossbar_contract_tests)
  add_test(NAME openxmb_live_crossbar_contract_tests
    COMMAND openxmb_live_crossbar_contract_tests)

  add_executable(openxmb_media_foundation_tests
    tests/media/media_foundation_tests.cpp
  )
  target_link_libraries(openxmb_media_foundation_tests PRIVATE OpenXMB::MediaCore)
  set_target_properties(openxmb_media_foundation_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_media_foundation_tests)
  add_test(NAME openxmb_media_foundation_tests
    COMMAND openxmb_media_foundation_tests)

  add_executable(openxmb_catalog_state_tests
    tests/xmb/catalog_state_tests.cpp
  )
  target_link_libraries(openxmb_catalog_state_tests PRIVATE OpenXMB::CatalogCore)
  set_target_properties(openxmb_catalog_state_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_catalog_state_tests)
  add_test(NAME openxmb_catalog_state_tests
    COMMAND openxmb_catalog_state_tests)

  add_executable(openxmb_settings_domain_tests
    tests/settings/settings_domain_tests.cpp
  )
  target_link_libraries(openxmb_settings_domain_tests PRIVATE OpenXMB::SettingsCore)
  set_target_properties(openxmb_settings_domain_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_settings_domain_tests)
  add_test(NAME openxmb_settings_domain_tests
    COMMAND openxmb_settings_domain_tests)

  add_executable(openxmb_dialog_wizard_state_tests
    tests/dialogs/dialog_wizard_state_tests.cpp
  )
  target_link_libraries(openxmb_dialog_wizard_state_tests PRIVATE OpenXMB::DialogsCore)
  set_target_properties(openxmb_dialog_wizard_state_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_dialog_wizard_state_tests)
  add_test(NAME openxmb_dialog_wizard_state_tests
    COMMAND openxmb_dialog_wizard_state_tests)

  add_executable(openxmb_settings_scene_tests
    tests/xmb/settings_scene_tests.cpp
  )
  target_link_libraries(openxmb_settings_scene_tests PRIVATE OpenXMB::CatalogCore)
  set_target_properties(openxmb_settings_scene_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_settings_scene_tests)
  add_test(NAME openxmb_settings_scene_tests
    COMMAND openxmb_settings_scene_tests)

  add_executable(openxmb_settings_actions_tests
    tests/xmb/settings_actions_tests.cpp
  )
  target_link_libraries(openxmb_settings_actions_tests PRIVATE OpenXMB::CatalogCore)
  set_target_properties(openxmb_settings_actions_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_settings_actions_tests)
  add_test(NAME openxmb_settings_actions_tests
    COMMAND openxmb_settings_actions_tests)

  add_executable(openxmb_settings_controller_tests
    tests/xmb/settings_controller_tests.cpp
  )
  target_link_libraries(openxmb_settings_controller_tests PRIVATE OpenXMB::CatalogCore)
  set_target_properties(openxmb_settings_controller_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_settings_controller_tests)
  add_test(NAME openxmb_settings_controller_tests
    COMMAND openxmb_settings_controller_tests)

  add_executable(openxmb_localization_core_tests
    tests/localization/localization_core_tests.cpp
  )
  target_link_libraries(openxmb_localization_core_tests PRIVATE OpenXMB::LocalizationCore)
  set_target_properties(openxmb_localization_core_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_localization_core_tests)
  add_test(NAME openxmb_localization_core_tests
    COMMAND openxmb_localization_core_tests)

  add_executable(openxmb_icon_resolver_tests
    tests/xmb/icon_resolver_tests.cpp
  )
  target_include_directories(openxmb_icon_resolver_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include")
  set_target_properties(openxmb_icon_resolver_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_icon_resolver_tests)
  add_test(NAME openxmb_icon_resolver_tests
    COMMAND openxmb_icon_resolver_tests)
  if(OPENXMB_IMPORT_XMB_WEB_COMPAT)
    add_test(NAME openxmb_compat_icon_materials
      COMMAND openxmb_icon_resolver_tests
        "${CMAKE_BINARY_DIR}/shell/compat/xmb-ui-compat")
  endif()

  add_executable(openxmb_visual_harness_tests
    tests/xmb/visual_harness_tests.cpp
  )
  set_target_properties(openxmb_visual_harness_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_visual_harness_tests)
  add_test(NAME openxmb_visual_harness_tests
    COMMAND openxmb_visual_harness_tests
      "${CMAKE_CURRENT_SOURCE_DIR}")

  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND)
    set(_openxmb_reference_root
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/xmb/reference_frames/root.png")
    add_test(NAME openxmb_verify_reference_frames
      COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/xmb/verify_reference_frames.py"
        --reference-dir
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/xmb/reference_frames"
        --thresholds
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/manifests/visual-thresholds.json")
    set_tests_properties(openxmb_verify_reference_frames PROPERTIES
      LABELS "visual-regression")
    if(NOT EXISTS "${_openxmb_reference_root}")
      set_tests_properties(openxmb_verify_reference_frames PROPERTIES DISABLED TRUE)
    endif()

    if(OPENXMB_VISUAL_REGRESSION)
      if(EXISTS "${_openxmb_reference_root}")
        if(WIN32)
          add_test(NAME openxmb_visual_regression
            COMMAND pwsh -NoProfile -File
              "${CMAKE_CURRENT_SOURCE_DIR}/tools/xmb/run_visual_regression.ps1"
              -RepoRoot "${CMAKE_CURRENT_SOURCE_DIR}"
              -BuildDir "${CMAKE_BINARY_DIR}"
              -SkipCapture
              -Heatmap)
        else()
          add_test(NAME openxmb_visual_regression
            COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tools/xmb/compare_frames.py"
              --reference "${CMAKE_CURRENT_SOURCE_DIR}/tests/xmb/reference_frames/root.png"
              --actual "${CMAKE_BINARY_DIR}/visual-regression/captures/root/root.png"
              --thresholds "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/manifests/visual-thresholds.json"
              --scene root)
          set_tests_properties(openxmb_visual_regression PROPERTIES
            DISABLED TRUE
            LABELS "visual-regression")
        endif()
        set_tests_properties(openxmb_visual_regression PROPERTIES LABELS "visual-regression")
      endif()
    endif()
  endif()
endif()

if(APPLE)
  if(NOT AUROREENGINE_BACKEND STREQUAL "GLES32")
    target_link_libraries(XMS PRIVATE ${Vulkan_LIBRARIES})
  endif()
  find_library(ICONV_LIBRARY iconv)
  if(ICONV_LIBRARY)
    target_link_libraries(XMS PRIVATE ${ICONV_LIBRARY})
  endif()
  target_link_libraries(XMS PRIVATE "-framework CoreVideo -framework Cocoa -framework IOKit -framework Carbon -framework ForceFeedback -framework Metal")
endif()

if(UNIX AND NOT APPLE)
  target_link_libraries(XMS PRIVATE dl)
  if(OPENXMB_ENABLE_X11)
    target_link_libraries(XMS PRIVATE X11)
  endif()
endif()

foreach(shader ${XMS_SHADERS})
  auroreengine_add_shader(XMS ${shader})
endforeach()
foreach(stage IN ITEMS vert frag)
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/shaders/procedural_wave.${stage}.spv"
    APPEND DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/flow_scene.glsl")
endforeach()
target_include_directories(XMS PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/shaders)

# =============================================================================
# --- Installation ---
# =============================================================================
include(GNUInstallDirs)

# We rename the final executable to "XMS.bin". A launcher script named "XMS"
# will be created to set up the environment and run this binary.
set_target_properties(XMS PROPERTIES OUTPUT_NAME "XMS.bin")

set(OPENXMB_CONFIG_INSTALL_DIR "${CMAKE_INSTALL_DATADIR}/OpenXMB")
set(OPENXMB_SHELL_INSTALL_DIR "${CMAKE_INSTALL_DATADIR}/shell")
set(OPENXMB_ICON_ASSET_MAP
  photo300.png    icon_category_photo.png
  music300.png    icon_category_music.png
  movie300.png    icon_category_video.png
  movie300.png    icon_category_tv.png
  settings300.png icon_category_settings.png
  settings300.png icon_settings_personalization.png
  settings300.png icon_settings_video.png
  settings300.png icon_settings_input.png
  settings300.png icon_settings_debug.png
  settings300.png icon_settings_toggle-background-blur.png
  settings300.png icon_settings-toggle-ingame-mode.png
  settings300.png icon_settings_update.png
  settings300.png icon_settings_reset.png
  settings300.png icon_bug.png
  settings300.png icon_licenses.png
  settings300.png icon_license.png
  settings300.png icon_settings_background-type.png
  settings300.png icon_settings_language.png
  settings300.png icon_settings_vsync.png
  settings300.png icon_settings_sample-count.png
  settings300.png icon_settings_max-fps.png
  settings300.png icon_settings_icon-glass-refraction.png
  settings300.png icon_settings_controller-type.png
  settings300.png icon_settings_controller-rumble.png
  settings300.png icon_settings_controller-analog-stick.png
  settings300.png icon_settings_show-fps.png
  settings300.png icon_settings_show-mem.png
  game300.png     icon_category_game.png
  game300.png     icon_category_application.png
  network300.png  icon_category_network.png
  friends350.png  icon_category_users.png
  friends350.png  icon_category_friends.png
)
set(OPENXMB_SOUND_ASSETS
  NSE.questionMark.wav
  NSE.questionMark.ogg
  NSE.startup.GameBoot.wav
  NSE.ui.Confirm.wav
  NSE.ui.Confirm.ogg
  NSE.ui.Cancel.wav
  NSE.ui.Cancel.ogg
  NSE.clicker.Cancel.wav
  NSE.clicker.Cancel.ogg
)
set(OPENXMB_PLACEHOLDER_ICON_ASSETS
  icon_action_lock.png
  icon_action_logout.png
  icon_action_poweroff.png
  icon_action_quit.png
  icon_action_reboot.png
  icon_action_suspend.png
  icon_cursor.png
  icon_files_file.png
  icon_files_folder.png
  icon_settings_autostart.png
  icon_settings_controller-cursor-speed.png
  icon_settings_date-time-format.png
  icon_settings_hide-login1-options.png
  icon_settings_hide-power-options.png
)
set(OPENXMB_BUTTON_ICON_TYPES default keyboard playstation xbox steam ouya)
set(OPENXMB_BUTTON_ICON_ACTIONS left right up down ok cancel options extra)

function(openxmb_install_file_if_exists source destination)
  if(EXISTS "${source}")
    install(FILES "${source}" DESTINATION "${destination}" ${ARGN})
  endif()
endfunction()

function(openxmb_configure_copy_if_exists source destination)
  if(EXISTS "${source}")
    configure_file("${source}" "${destination}" COPYONLY)
  endif()
endfunction()

# On Unix platforms (macOS, Linux), handle all deployment steps.
if(UNIX)
    # On macOS, set the RPATH so the executable can find Homebrew libraries.
    # This must be done BEFORE the install() command for the target.
    if(APPLE)
        if(NOT AUROREENGINE_BACKEND STREQUAL "GLES32")
            find_package(Vulkan REQUIRED)
            get_filename_component(VULKAN_LIB_DIR ${Vulkan_LIBRARIES} DIRECTORY)
            set_target_properties(XMS PROPERTIES
                INSTALL_RPATH "@executable_path/../lib;${VULKAN_LIB_DIR}"
            )
        else()
            set_target_properties(XMS PROPERTIES INSTALL_RPATH "@executable_path/../lib")
        endif()
    endif()

    # Install the main executable binary.
    install(TARGETS XMS
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )

    # Install the default config.json so the launcher script can copy it on first run.
    install(
        FILES ${CMAKE_CURRENT_SOURCE_DIR}/config.json
        DESTINATION "${OPENXMB_CONFIG_INSTALL_DIR}"
    )
    install(
        FILES ${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/catalog/en.json
        DESTINATION "${OPENXMB_SHELL_INSTALL_DIR}/catalog"
    )
    if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/visualizers/gaia")
      install(
          DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/visualizers/gaia"
          DESTINATION "${OPENXMB_SHELL_INSTALL_DIR}/visualizers"
      )
    endif()

    # Install assets from interfaceFX (icons, sounds, fonts) into share/shell
    install(CODE "
      file(MAKE_DIRECTORY \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${OPENXMB_SHELL_INSTALL_DIR}/icons\")
      file(MAKE_DIRECTORY \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${OPENXMB_SHELL_INSTALL_DIR}/sounds\")
    ")
    # Fonts
    openxmb_install_file_if_exists(
        "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/Play-Regular.ttf"
        "${OPENXMB_SHELL_INSTALL_DIR}"
        RENAME Play-Regular.ttf
    )
    openxmb_install_file_if_exists(
        "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/ConsoleSquare-Regular.otf"
        "${OPENXMB_SHELL_INSTALL_DIR}"
        RENAME ConsoleSquare-Regular.otf
    )
    openxmb_install_file_if_exists(
        "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/PreludeWGL-Medium.ttf"
        "${OPENXMB_SHELL_INSTALL_DIR}"
        RENAME PreludeWGL-Medium.ttf
    )
    # Sounds
    # Use clicker sound for tick/OK feedback
    set(_snd_dir "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/AudioServer")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/AudioServer/NSE.clicker.Opt.wav")
      openxmb_install_file_if_exists("${_snd_dir}/NSE.clicker.Opt.wav" "${OPENXMB_SHELL_INSTALL_DIR}/sounds" RENAME ok.wav)
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/AudioServer/NSE.ui.Confirm.wav")
      # Fallback to confirm if clicker is unavailable
      openxmb_install_file_if_exists("${_snd_dir}/NSE.ui.Confirm.wav" "${OPENXMB_SHELL_INSTALL_DIR}/sounds" RENAME ok.wav)
    endif()
    # Additional UI sounds (copied as-is if present)
    foreach(_snd IN LISTS OPENXMB_SOUND_ASSETS)
      openxmb_install_file_if_exists("${_snd_dir}/${_snd}" "${OPENXMB_SHELL_INSTALL_DIR}/sounds")
    endforeach()
    # Startup jingle (used by startup overlay)
    openxmb_install_file_if_exists("${_snd_dir}/NSE.startup.ogg" "${OPENXMB_SHELL_INSTALL_DIR}/sounds" RENAME startup.ogg)
    openxmb_install_file_if_exists("${_snd_dir}/NSE.startup.GameBoot.wav" "${OPENXMB_SHELL_INSTALL_DIR}/sounds" RENAME startup.wav)
    # The Original soundscape (Sound Settings > Interface Sounds); the files
    # above are the Classic one.
    file(GLOB _original_sounds "${_snd_dir}/Original/*.flac")
    foreach(_snd IN LISTS _original_sounds)
      openxmb_install_file_if_exists("${_snd}" "${OPENXMB_SHELL_INSTALL_DIR}/sounds/original")
    endforeach()
    # Category icons mapping (use existing as placeholders where needed)
    set(_icon_src_dir "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/GraphicsServer/HomeMenu")
    list(LENGTH OPENXMB_ICON_ASSET_MAP _icon_map_len)
    math(EXPR _icon_map_last "${_icon_map_len} - 1")
    foreach(_icon_index RANGE 0 ${_icon_map_last} 2)
      math(EXPR _icon_name_index "${_icon_index} + 1")
      list(GET OPENXMB_ICON_ASSET_MAP ${_icon_index} _icon_source)
      list(GET OPENXMB_ICON_ASSET_MAP ${_icon_name_index} _icon_name)
      openxmb_install_file_if_exists("${_icon_src_dir}/${_icon_source}" "${OPENXMB_SHELL_INSTALL_DIR}/icons" RENAME "${_icon_name}")
    endforeach()
    foreach(_icon_name IN LISTS OPENXMB_PLACEHOLDER_ICON_ASSETS)
      openxmb_install_file_if_exists("${_icon_src_dir}/settings300.png" "${OPENXMB_SHELL_INSTALL_DIR}/icons" RENAME "${_icon_name}")
    endforeach()
    foreach(_type IN LISTS OPENXMB_BUTTON_ICON_TYPES)
      foreach(_action IN LISTS OPENXMB_BUTTON_ICON_ACTIONS)
        openxmb_install_file_if_exists("${_icon_src_dir}/settings300.png" "${OPENXMB_SHELL_INSTALL_DIR}/icons" RENAME "icon_button_${_type}_${_action}.png")
      endforeach()
    endforeach()

    # Configure our launcher script template and install it.
    configure_file(
        scripts/XMS.sh.in
        ${CMAKE_CURRENT_BINARY_DIR}/XMS.sh
        @ONLY
    )
    # Ensure the build-folder script is executable for direct use pre-install
    file(CHMOD ${CMAKE_CURRENT_BINARY_DIR}/XMS.sh
        PERMISSIONS
          OWNER_READ OWNER_WRITE OWNER_EXECUTE
          GROUP_READ GROUP_EXECUTE
          WORLD_READ WORLD_EXECUTE
    )
    install(
        FILES ${CMAKE_CURRENT_BINARY_DIR}/XMS.sh
        DESTINATION "${CMAKE_INSTALL_BINDIR}"
        RENAME "XMS"
        PERMISSIONS OWNER_EXECUTE OWNER_WRITE OWNER_READ GROUP_EXECUTE GROUP_READ WORLD_EXECUTE WORLD_READ
    )

    # -------------------------------------------------------------------------
    # Dev assets for running from the build tree (no install). We mirror a
    # minimal asset set into ${CMAKE_CURRENT_BINARY_DIR}/share/shell
    # so the launcher can find icons/sounds/fonts.
    # -------------------------------------------------------------------------
    set(_dev_shell_dir "${CMAKE_CURRENT_BINARY_DIR}/share/shell")
    file(MAKE_DIRECTORY "${_dev_shell_dir}/icons")
    file(MAKE_DIRECTORY "${_dev_shell_dir}/sounds")
    file(MAKE_DIRECTORY "${_dev_shell_dir}/catalog")
    openxmb_configure_copy_if_exists(
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/catalog/en.json"
      "${_dev_shell_dir}/catalog/en.json"
    )
    # Font
    openxmb_configure_copy_if_exists(
      "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/Play-Regular.ttf"
      "${_dev_shell_dir}/Play-Regular.ttf"
    )
    openxmb_configure_copy_if_exists(
      "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/ConsoleSquare-Regular.otf"
      "${_dev_shell_dir}/ConsoleSquare-Regular.otf"
    )
    openxmb_configure_copy_if_exists(
      "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/PreludeWGL-Medium.ttf"
      "${_dev_shell_dir}/PreludeWGL-Medium.ttf"
    )
    # Sounds
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/AudioServer/NSE.clicker.Opt.wav")
      openxmb_configure_copy_if_exists("${_snd_dir}/NSE.clicker.Opt.wav" "${_dev_shell_dir}/sounds/ok.wav")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/AudioServer/NSE.ui.Confirm.wav")
      openxmb_configure_copy_if_exists("${_snd_dir}/NSE.ui.Confirm.wav" "${_dev_shell_dir}/sounds/ok.wav")
    endif()
    foreach(_snd IN LISTS OPENXMB_SOUND_ASSETS)
      openxmb_configure_copy_if_exists("${_snd_dir}/${_snd}" "${_dev_shell_dir}/sounds/${_snd}")
    endforeach()
    openxmb_configure_copy_if_exists("${_snd_dir}/NSE.startup.ogg" "${_dev_shell_dir}/sounds/startup.ogg")
    openxmb_configure_copy_if_exists("${_snd_dir}/NSE.startup.GameBoot.wav" "${_dev_shell_dir}/sounds/startup.wav")
    file(GLOB _original_sounds "${_snd_dir}/Original/*.flac")
    foreach(_snd IN LISTS _original_sounds)
      get_filename_component(_snd_name "${_snd}" NAME)
      openxmb_configure_copy_if_exists("${_snd}" "${_dev_shell_dir}/sounds/original/${_snd_name}")
    endforeach()
    # Icons (map available HomeMenu and settings placeholders)
    foreach(_icon_index RANGE 0 ${_icon_map_last} 2)
      math(EXPR _icon_name_index "${_icon_index} + 1")
      list(GET OPENXMB_ICON_ASSET_MAP ${_icon_index} _icon_source)
      list(GET OPENXMB_ICON_ASSET_MAP ${_icon_name_index} _icon_name)
      openxmb_configure_copy_if_exists("${_icon_src_dir}/${_icon_source}" "${_dev_shell_dir}/icons/${_icon_name}")
    endforeach()
    foreach(_icon_name IN LISTS OPENXMB_PLACEHOLDER_ICON_ASSETS)
      openxmb_configure_copy_if_exists("${_icon_src_dir}/settings300.png" "${_dev_shell_dir}/icons/${_icon_name}")
    endforeach()
    # Placeholder button icons to avoid load errors until dedicated glyphs exist.
    if(EXISTS "${_icon_src_dir}/settings300.png")
      foreach(_type IN LISTS OPENXMB_BUTTON_ICON_TYPES)
        foreach(_action IN LISTS OPENXMB_BUTTON_ICON_ACTIONS)
          openxmb_configure_copy_if_exists("${_icon_src_dir}/settings300.png" "${_dev_shell_dir}/icons/icon_button_${_type}_${_action}.png")
        endforeach()
      endforeach()
    endif()
endif()

if(WIN32)
    # Build-tree assets for direct XMS.bin.exe runs on Windows. The Windows
    # constants look for ./shell beside the executable, so mirror the same
    # minimal runtime assets there during configure.
    set(_win_dev_shell_dir "${CMAKE_CURRENT_BINARY_DIR}/shell")
    set(_win_snd_dir "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/AudioServer")
    set(_win_icon_src_dir "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/GraphicsServer/HomeMenu")
    file(MAKE_DIRECTORY "${_win_dev_shell_dir}/icons")
    file(MAKE_DIRECTORY "${_win_dev_shell_dir}/sounds")
    file(MAKE_DIRECTORY "${_win_dev_shell_dir}/catalog")
    file(MAKE_DIRECTORY "${_win_dev_shell_dir}/visualizers/gaia")
    openxmb_configure_copy_if_exists(
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/catalog/en.json"
      "${_win_dev_shell_dir}/catalog/en.json"
    )
    file(GLOB _win_gaia_assets "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/visualizers/gaia/*.jpg")
    foreach(_gaia_file IN LISTS _win_gaia_assets)
      get_filename_component(_gaia_name "${_gaia_file}" NAME)
      openxmb_configure_copy_if_exists("${_gaia_file}" "${_win_dev_shell_dir}/visualizers/gaia/${_gaia_name}")
    endforeach()
    openxmb_configure_copy_if_exists(
      "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/Play-Regular.ttf"
      "${_win_dev_shell_dir}/Play-Regular.ttf"
    )
    openxmb_configure_copy_if_exists(
      "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/ConsoleSquare-Regular.otf"
      "${_win_dev_shell_dir}/ConsoleSquare-Regular.otf"
    )
    openxmb_configure_copy_if_exists(
      "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/PreludeWGL-Medium.ttf"
      "${_win_dev_shell_dir}/PreludeWGL-Medium.ttf"
    )
    openxmb_configure_copy_if_exists(
      "${CMAKE_CURRENT_SOURCE_DIR}/config.json"
      "${CMAKE_CURRENT_BINARY_DIR}/config.json"
    )
    if(EXISTS "${_win_snd_dir}/NSE.clicker.Opt.wav")
      openxmb_configure_copy_if_exists("${_win_snd_dir}/NSE.clicker.Opt.wav" "${_win_dev_shell_dir}/sounds/ok.wav")
    elseif(EXISTS "${_win_snd_dir}/NSE.ui.Confirm.wav")
      openxmb_configure_copy_if_exists("${_win_snd_dir}/NSE.ui.Confirm.wav" "${_win_dev_shell_dir}/sounds/ok.wav")
    endif()
    foreach(_snd IN LISTS OPENXMB_SOUND_ASSETS)
      openxmb_configure_copy_if_exists("${_win_snd_dir}/${_snd}" "${_win_dev_shell_dir}/sounds/${_snd}")
    endforeach()
    openxmb_configure_copy_if_exists("${_win_snd_dir}/NSE.startup.ogg" "${_win_dev_shell_dir}/sounds/startup.ogg")
    openxmb_configure_copy_if_exists("${_win_snd_dir}/NSE.startup.GameBoot.wav" "${_win_dev_shell_dir}/sounds/startup.wav")
    file(GLOB _win_original_sounds "${_win_snd_dir}/Original/*.flac")
    foreach(_snd IN LISTS _win_original_sounds)
      get_filename_component(_snd_name "${_snd}" NAME)
      openxmb_configure_copy_if_exists("${_snd}" "${_win_dev_shell_dir}/sounds/original/${_snd_name}")
    endforeach()

    list(LENGTH OPENXMB_ICON_ASSET_MAP _win_icon_map_len)
    math(EXPR _win_icon_map_last "${_win_icon_map_len} - 1")
    foreach(_icon_index RANGE 0 ${_win_icon_map_last} 2)
      math(EXPR _icon_name_index "${_icon_index} + 1")
      list(GET OPENXMB_ICON_ASSET_MAP ${_icon_index} _icon_source)
      list(GET OPENXMB_ICON_ASSET_MAP ${_icon_name_index} _icon_name)
      openxmb_configure_copy_if_exists("${_win_icon_src_dir}/${_icon_source}" "${_win_dev_shell_dir}/icons/${_icon_name}")
    endforeach()
    foreach(_icon_name IN LISTS OPENXMB_PLACEHOLDER_ICON_ASSETS)
      openxmb_configure_copy_if_exists("${_win_icon_src_dir}/settings300.png" "${_win_dev_shell_dir}/icons/${_icon_name}")
    endforeach()
    if(EXISTS "${_win_icon_src_dir}/settings300.png")
      foreach(_type IN LISTS OPENXMB_BUTTON_ICON_TYPES)
        foreach(_action IN LISTS OPENXMB_BUTTON_ICON_ACTIONS)
          openxmb_configure_copy_if_exists("${_win_icon_src_dir}/settings300.png" "${_win_dev_shell_dir}/icons/icon_button_${_type}_${_action}.png")
        endforeach()
      endforeach()
    endif()
endif()

if(WIN32)
    install(TARGETS XMS
        RUNTIME_DEPENDENCY_SET openxmb_runtime_deps
        RUNTIME DESTINATION "."
    )

    set(_openxmb_runtime_dependency_dirs)
    if(DEFINED _VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
      list(APPEND _openxmb_runtime_dependency_dirs "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
    endif()
    set(_openxmb_runtime_dependency_directories_arg)
    if(_openxmb_runtime_dependency_dirs)
      list(APPEND _openxmb_runtime_dependency_directories_arg DIRECTORIES ${_openxmb_runtime_dependency_dirs})
    endif()
    install(RUNTIME_DEPENDENCY_SET openxmb_runtime_deps
        PRE_EXCLUDE_REGEXES "api-ms-" "ext-ms-"
        POST_EXCLUDE_REGEXES ".*[Ww]indows[\\\\/].*" ".*[Ss]ystem32[\\\\/].*"
        ${_openxmb_runtime_dependency_directories_arg}
        RUNTIME DESTINATION "."
    )
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/config.json" DESTINATION ".")
    install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shell/" DESTINATION "shell")
endif()

# Optional external dependencies when flags are enabled (best-effort)
if(ENABLE_DISC_MEDIA)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(BLURAY QUIET IMPORTED_TARGET libbluray)
    pkg_check_modules(DVDREAD QUIET IMPORTED_TARGET libdvdread)
    pkg_check_modules(DVDNAV QUIET IMPORTED_TARGET libdvdnav)
    if(BLURAY_FOUND)
      target_link_libraries(XMS PRIVATE PkgConfig::BLURAY)
    endif()
    if(DVDREAD_FOUND)
      target_link_libraries(XMS PRIVATE PkgConfig::DVDREAD)
    endif()
    if(DVDNAV_FOUND)
      target_link_libraries(XMS PRIVATE PkgConfig::DVDNAV)
    endif()
  endif()
endif()
# =============================================================================
# --- i18n (gettext) locales ---
# =============================================================================

# Define locale install dir (default to share/locale on non-Windows)
if(WIN32)
  set(CMAKE_INSTALL_LOCALEDIR "locales")
else()
  if(NOT DEFINED CMAKE_INSTALL_LOCALEDIR)
    set(CMAKE_INSTALL_LOCALEDIR "${CMAKE_INSTALL_DATADIR}/locale")
  endif()
endif()

# GNU gettext ignores LANGUAGE under C.UTF-8. Carry one real message locale
# for minimal Linux installations without changing their system locale setup.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_program(OPENXMB_LOCALEDEF_EXECUTABLE localedef)
  if(OPENXMB_LOCALEDEF_EXECUTABLE AND EXISTS "/usr/share/i18n/locales/en_US")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/.native-locales")
    execute_process(COMMAND "${OPENXMB_LOCALEDEF_EXECUTABLE}" --no-archive -i en_US -f UTF-8
      "${CMAKE_CURRENT_BINARY_DIR}/.native-locales/en_US.UTF-8"
      RESULT_VARIABLE _openxmb_locale_result)
    if(NOT _openxmb_locale_result EQUAL 0)
      message(FATAL_ERROR "Could not prepare the portable gettext message locale")
    endif()
    if(EXISTS "/usr/share/doc/locales/copyright")
      configure_file("/usr/share/doc/locales/copyright"
        "${CMAKE_CURRENT_BINARY_DIR}/.native-locales/COPYRIGHT" COPYONLY)
    endif()
    install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/.native-locales" DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}")
  else()
    message(WARNING "localedef/en_US source unavailable; explicit language selection requires an installed non-C locale")
  endif()
endif()

# Read languages and compile .po -> .mo for development and install
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/po/LINGUAS" AND GETTEXT_FOUND)
  file(STRINGS po/LINGUAS LINGUAS)
  foreach(LING ${LINGUAS})
    # Build binary catalog in build dir as <ling>.gmo
    gettext_process_po_files(${LING} ALL PO_FILES po/${LING}.po)
    # Install as "shell.mo" to match textdomain used by the app
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${LING}.gmo
      DESTINATION ${CMAKE_INSTALL_LOCALEDIR}/${LING}/LC_MESSAGES/
      RENAME shell.mo)
    # For running from build tree: create locales/<ling>/LC_MESSAGES/shell.mo.
    # Windows does not always grant symlink privileges, so copy there.
    if(WIN32)
      add_custom_target(openxmb-link-po-${LING} ALL
        COMMAND
          ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/locales/${LING}/LC_MESSAGES
        COMMAND
          ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_BINARY_DIR}/${LING}.gmo ${CMAKE_CURRENT_BINARY_DIR}/locales/${LING}/LC_MESSAGES/shell.mo
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${LING}.gmo"
        BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/locales/${LING}/LC_MESSAGES/shell.mo
        VERBATIM)
    else()
      add_custom_target(openxmb-link-po-${LING} ALL
        COMMAND
          ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/locales/${LING}/LC_MESSAGES
        COMMAND
          ${CMAKE_COMMAND} -E create_symlink ${CMAKE_CURRENT_BINARY_DIR}/${LING}.gmo ${CMAKE_CURRENT_BINARY_DIR}/locales/${LING}/LC_MESSAGES/shell.mo
        DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${LING}.gmo"
        BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/locales/${LING}/LC_MESSAGES/shell.mo
        VERBATIM)
    endif()
  endforeach()
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/po/LINGUAS")
  message(STATUS "${COLOR_YELLOW}Gettext tools not found; skipping compiled locale catalogs.${COLOR_RESET}")
endif()

include(cmake/ShellAssets.cmake)

# Native desktop artwork and notices override the minimal development fallbacks.
if(WIN32)
  file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/assets/shell/" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/shell")
endif()
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/shell/" DESTINATION "${OPENXMB_SHELL_INSTALL_DIR}")

if(OPENXMB_BUILD_NATIVE_TESTS)
  add_executable(openxmb_desktop_settings_tests tests/xmb/desktop_settings_tests.cpp)
  target_link_libraries(openxmb_desktop_settings_tests PRIVATE OpenXMB::CatalogCore)
  set_target_properties(openxmb_desktop_settings_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_desktop_settings_tests)
  add_test(NAME openxmb_desktop_settings_tests COMMAND openxmb_desktop_settings_tests "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/catalog/en.json")
endif()

if(OPENXMB_BUILD_NATIVE_TESTS)
  add_executable(openxmb_input_bindings_tests tests/xmb/input_bindings_tests.cpp)
  set_target_properties(openxmb_input_bindings_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_input_bindings_tests COMMAND openxmb_input_bindings_tests)
endif()

if(OPENXMB_BUILD_NATIVE_TESTS AND ENABLE_VIDEO_PLAYER)
  add_executable(openxmb_video_texture_tests tests/video/video_texture_tests.cpp)
  target_include_directories(openxmb_video_texture_tests PRIVATE include)
  set_target_properties(openxmb_video_texture_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_video_texture_tests COMMAND openxmb_video_texture_tests)
  if(OPENXMB_BUILD_GPU_TESTS)
    add_executable(openxmb_video_texture_gpu_tests tests/video/video_texture_gpu_tests.cpp)
    target_include_directories(openxmb_video_texture_gpu_tests PRIVATE include)
    target_link_libraries(openxmb_video_texture_gpu_tests PRIVATE auroreengine::auroreengine)
    set_target_properties(openxmb_video_texture_gpu_tests PROPERTIES CXX_SCAN_FOR_MODULES ON)
    target_compile_features(openxmb_video_texture_gpu_tests PRIVATE cxx_std_23)
    add_test(NAME openxmb_video_texture_gpu COMMAND openxmb_video_texture_gpu_tests)
    set_tests_properties(openxmb_video_texture_gpu PROPERTIES LABELS "gpu")
    if(WIN32 AND DEFINED _VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
      set_tests_properties(openxmb_video_texture_gpu PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/$<IF:$<CONFIG:Debug>,debug/bin,bin>")
    endif()
  endif()
endif()

if(OPENXMB_BUILD_NATIVE_TESTS)
  add_executable(openxmb_input_timing_tests tests/xmb/input_timing_tests.cpp)
  set_target_properties(openxmb_input_timing_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  target_link_libraries(openxmb_input_timing_tests PRIVATE Aurore::Core)
  add_test(NAME openxmb_input_timing_tests COMMAND openxmb_input_timing_tests)
  add_executable(openxmb_column_memory_tests tests/xmb/column_memory_tests.cpp)
  set_target_properties(openxmb_column_memory_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_column_memory_tests COMMAND openxmb_column_memory_tests)
  add_executable(openxmb_overlay_keys_tests tests/xmb/overlay_keys_tests.cpp)
  target_link_libraries(openxmb_overlay_keys_tests PRIVATE SDL2::SDL2)
  target_compile_definitions(openxmb_overlay_keys_tests PRIVATE SDL_MAIN_HANDLED)
  set_target_properties(openxmb_overlay_keys_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_overlay_keys_tests COMMAND openxmb_overlay_keys_tests)
  add_executable(openxmb_trophy_notice_tests tests/xmb/trophy_notice_tests.cpp)
  target_include_directories(openxmb_trophy_notice_tests PRIVATE include)
  set_target_properties(openxmb_trophy_notice_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_trophy_notice_tests)
  add_test(NAME openxmb_trophy_notice_tests COMMAND openxmb_trophy_notice_tests)
  if(OPENXMB_BUILD_GPU_TESTS)
    add_executable(openxmb_trophy_notice_render_tests tests/xmb/trophy_notice_render_tests.cpp)
    target_link_libraries(openxmb_trophy_notice_render_tests PRIVATE auroreengine::auroreengine)
    set_target_properties(openxmb_trophy_notice_render_tests PROPERTIES CXX_SCAN_FOR_MODULES ON)
    openxmb_configure_native_test(openxmb_trophy_notice_render_tests)
    add_test(NAME openxmb_trophy_notice_render COMMAND openxmb_trophy_notice_render_tests
      "${CMAKE_CURRENT_SOURCE_DIR}/interfaceFX/TypefaceServer/Play-Regular.ttf")
    set_tests_properties(openxmb_trophy_notice_render PROPERTIES TIMEOUT 60 LABELS "gpu")
    if(WIN32 AND DEFINED _VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
      set_tests_properties(openxmb_trophy_notice_render PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/$<IF:$<CONFIG:Debug>,debug/bin,bin>")
    endif()
  endif()
endif()

if(OPENXMB_BUILD_NATIVE_TESTS)
  add_executable(openxmb_dialog_input_layout_tests tests/dialogs/ui_input_layout_tests.cpp)
  set_target_properties(openxmb_dialog_input_layout_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_dialog_input_layout_tests COMMAND openxmb_dialog_input_layout_tests)
endif()

if(OPENXMB_BUILD_NATIVE_TESTS AND ENABLE_VIDEO_PLAYER)
  foreach(video_target IN ITEMS interleave_tests clock_diagnostics)
    add_executable(openxmb_video_${video_target} tests/video/${video_target}.cpp src/video.cpp)
    target_include_directories(openxmb_video_${video_target} PRIVATE include ${OPENXMB_FFMPEG_INCLUDE_DIRS})
    target_link_directories(openxmb_video_${video_target} PRIVATE ${OPENXMB_FFMPEG_LIBRARY_DIRS})
    target_link_libraries(openxmb_video_${video_target} PRIVATE SDL2::SDL2 SDL2_mixer::SDL2_mixer ${OPENXMB_FFMPEG_LIBRARIES})
    set_target_properties(openxmb_video_${video_target} PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  endforeach()
  target_compile_definitions(openxmb_video_interleave_tests PRIVATE OPENXMB_VIDEO_PAUSE_TESTS)
  add_test(NAME openxmb_video_interleave COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/video/interleave_fixtures.py" --ffmpeg "${OPENXMB_MUSIC_FFMPEG_EXECUTABLE}" --player "$<TARGET_FILE:openxmb_video_interleave_tests>")
  set_tests_properties(openxmb_video_interleave PROPERTIES TIMEOUT 90 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
endif()

if(OPENXMB_BUILD_NATIVE_TESTS AND ENABLE_VIDEO_PLAYER)
  add_executable(openxmb_video_reduced_motion_tests tests/video/video_reduced_motion_tests.cpp src/video.cpp src/video_worker.cpp)
  target_include_directories(openxmb_video_reduced_motion_tests PRIVATE include ${OPENXMB_FFMPEG_INCLUDE_DIRS})
  target_link_directories(openxmb_video_reduced_motion_tests PRIVATE ${OPENXMB_FFMPEG_LIBRARY_DIRS})
  target_link_libraries(openxmb_video_reduced_motion_tests PRIVATE SDL2::SDL2 SDL2_mixer::SDL2_mixer ${OPENXMB_FFMPEG_LIBRARIES})
  set_target_properties(openxmb_video_reduced_motion_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_video_reduced_motion COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/video/run_video_playback_test.py" --ffmpeg "${OPENXMB_MUSIC_FFMPEG_EXECUTABLE}" --player "$<TARGET_FILE:openxmb_video_reduced_motion_tests>" --output "${CMAKE_CURRENT_BINARY_DIR}/video-reduced-motion-fixtures")
  set_tests_properties(openxmb_video_reduced_motion PROPERTIES TIMEOUT 30 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
endif()

if(OPENXMB_BUILD_NATIVE_TESTS)
  foreach(music_polish IN ITEMS media_motion music_response flow_scene flow_tempo)
    add_executable(openxmb_${music_polish}_tests tests/xmb/${music_polish}_tests.cpp)
    set_target_properties(openxmb_${music_polish}_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
    add_test(NAME openxmb_${music_polish}_tests COMMAND openxmb_${music_polish}_tests)
  endforeach()
  add_executable(openxmb_language_switch_tests tests/localization/language_switch_tests.cpp)
  target_link_libraries(openxmb_language_switch_tests PRIVATE OpenXMB::CatalogCore Intl::Intl)
  set_target_properties(openxmb_language_switch_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_language_switch_tests)
  add_test(NAME openxmb_language_switch_tests COMMAND openxmb_language_switch_tests
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/locales" --all-packs)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_tests_properties(openxmb_language_switch_tests PROPERTIES ENVIRONMENT "LC_ALL=C.UTF-8")
  endif()
  add_executable(openxmb_language_font_tests tests/localization/font_selection_tests.cpp src/localization/font_selection.cpp)
  target_link_libraries(openxmb_language_font_tests PRIVATE Freetype::Freetype Intl::Intl)
  set_target_properties(openxmb_language_font_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  openxmb_configure_native_test(openxmb_language_font_tests)
  if(WIN32)
    set(_openxmb_font_test_assets "${CMAKE_CURRENT_BINARY_DIR}/shell")
  else()
    set(_openxmb_font_test_assets "${CMAKE_CURRENT_BINARY_DIR}/share/shell")
  endif()
  add_test(NAME openxmb_language_font_tests COMMAND openxmb_language_font_tests "${_openxmb_font_test_assets}" "${CMAKE_CURRENT_BINARY_DIR}/locales")
endif()

if(OPENXMB_BUILD_NATIVE_TESTS)
  add_executable(openxmb_artwork_decode_tests tests/media/artwork_decode_tests.cpp)
  target_link_libraries(openxmb_artwork_decode_tests PRIVATE SDL2::SDL2 SDL2_image::SDL2_image)
  set_target_properties(openxmb_artwork_decode_tests PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  add_test(NAME openxmb_artwork_decode_tests COMMAND openxmb_artwork_decode_tests "${PROJECT_SOURCE_DIR}/tests/media/artwork-fixtures")
  add_test(NAME openxmb_keyboard_svg_tests COMMAND openxmb_artwork_decode_tests --keyboard "${PROJECT_SOURCE_DIR}/assets/shell/icons/keyboard")
endif()
