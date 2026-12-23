# Cross-compilation toolchain for Allwinner H700 handhelds (Anbernic RG34XX / RG35XX+)
# Cortex-A53 (ARM64) + Mali-G31 MP2 (OpenGL ES 3.2, KMSDRM/EGL, no X11).
#
# Usage:
#   export H700_SYSROOT=/path/to/aarch64-linux-gnu-sysroot
#   cmake --preset linux-arm64-h700-gles32
#   ninja -C build/linux-arm64-h700-gles32 -j 32

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(_openxmb_target_triple "aarch64-linux-gnu")
set(CMAKE_C_COMPILER_TARGET "${_openxmb_target_triple}")
set(CMAKE_CXX_COMPILER_TARGET "${_openxmb_target_triple}")

if(NOT CMAKE_C_COMPILER)
  find_program(_openxmb_clang NAMES clang-21 clang-20 clang-19 clang)
  if(_openxmb_clang)
    set(CMAKE_C_COMPILER "${_openxmb_clang}" CACHE FILEPATH "Clang C compiler" FORCE)
  else()
    set(CMAKE_C_COMPILER clang CACHE FILEPATH "Clang C compiler")
  endif()
endif()
if(NOT CMAKE_CXX_COMPILER)
  find_program(_openxmb_clangxx NAMES clang++-21 clang++-20 clang++-19 clang++)
  if(_openxmb_clangxx)
    set(CMAKE_CXX_COMPILER "${_openxmb_clangxx}" CACHE FILEPATH "Clang C++ compiler" FORCE)
  else()
    set(CMAKE_CXX_COMPILER clang++ CACHE FILEPATH "Clang C++ compiler")
  endif()
endif()

set(H700_SYSROOT "$ENV{H700_SYSROOT}" CACHE PATH "ARM64 sysroot for Allwinner H700 target")
if(H700_SYSROOT)
  set(CMAKE_SYSROOT "${H700_SYSROOT}")
  set(CMAKE_FIND_ROOT_PATH "${H700_SYSROOT}")
  set(ENV{PKG_CONFIG_SYSROOT_DIR} "${H700_SYSROOT}")
  set(ENV{PKG_CONFIG_LIBDIR}
    "${H700_SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig:${H700_SYSROOT}/usr/lib/pkgconfig:${H700_SYSROOT}/usr/share/pkgconfig")
endif()

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

option(OPENXMB_H700_STATIC_LIBCXX "Link static libc++/libc++abi for CFW portability across H700 distros" ON)

set(_openxmb_h700_common_flags "-mcpu=cortex-a53")
set(CMAKE_C_FLAGS_INIT "${_openxmb_h700_common_flags}")
if(OPENXMB_H700_STATIC_LIBCXX)
  set(CMAKE_CXX_FLAGS_INIT "${_openxmb_h700_common_flags} -stdlib=libc++")
  set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld -stdlib=libc++ -Wl,-Bstatic -lc++ -lc++abi -Wl,-Bdynamic")
else()
  set(CMAKE_CXX_FLAGS_INIT "${_openxmb_h700_common_flags}")
  set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld")
endif()
