# Cross-building the Windows programs from Linux (docs/packaging.md):
#
#   cmake -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release \
#       -DCMAKE_TOOLCHAIN_FILE=packaging/windows/toolchain-llvm-mingw.cmake \
#       -DLLVM_MINGW_ROOT=<llvm-mingw, the ucrt x86_64 release> \
#       -DMSYS2_ROOT=<the folder fetch_msys2.py filled>
#
# The compiler is llvm-mingw's clang with libc++; the libraries are MSYS2's UCRT64 builds.
# With Wine installed, ctest runs the test programs through it (set WINEPATH to a folder
# holding the DLLs, such as the installed package).
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LLVM_MINGW_ROOT MSYS2_ROOT)
if(NOT LLVM_MINGW_ROOT OR NOT MSYS2_ROOT)
    message(FATAL_ERROR "toolchain-llvm-mingw: set LLVM_MINGW_ROOT and MSYS2_ROOT")
endif()
set(CMAKE_C_COMPILER "${LLVM_MINGW_ROOT}/bin/x86_64-w64-mingw32-clang")
set(CMAKE_CXX_COMPILER "${LLVM_MINGW_ROOT}/bin/x86_64-w64-mingw32-clang++")
set(CMAKE_RC_COMPILER "${LLVM_MINGW_ROOT}/bin/x86_64-w64-mingw32-windres")
set(CMAKE_FIND_ROOT_PATH "${MSYS2_ROOT}/ucrt64" "${LLVM_MINGW_ROOT}/x86_64-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# The .pc files say prefix=/ucrt64.
set(ENV{PKG_CONFIG_LIBDIR} "${MSYS2_ROOT}/ucrt64/lib/pkgconfig:${MSYS2_ROOT}/ucrt64/share/pkgconfig")
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${MSYS2_ROOT}")
find_program(MECH2_WINE wine)
if(MECH2_WINE)
    set(CMAKE_CROSSCOMPILING_EMULATOR "${MECH2_WINE}")
endif()
