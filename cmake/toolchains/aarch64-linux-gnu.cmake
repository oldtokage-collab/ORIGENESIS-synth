# Cross build for Linux aarch64 (CardputerZero: Raspberry Pi CM0, Cortex-A53).
#   cmake -B build-aarch64 -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake
# Requires the GNU cross toolchain (Debian / Ubuntu: g++-aarch64-linux-gnu).
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(OG_CROSS_PREFIX "aarch64-linux-gnu-" CACHE STRING "Cross compiler prefix")
set(CMAKE_C_COMPILER   ${OG_CROSS_PREFIX}gcc)
set(CMAKE_CXX_COMPILER ${OG_CROSS_PREFIX}g++)

if(DEFINED ENV{OG_SYSROOT})
  set(CMAKE_SYSROOT $ENV{OG_SYSROOT})
endif()

# Tune for the Cortex-A53.
set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex-a53")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Tests can run under qemu-user if it is installed.
find_program(OG_QEMU_AARCH64 qemu-aarch64)
if(OG_QEMU_AARCH64)
  set(CMAKE_CROSSCOMPILING_EMULATOR ${OG_QEMU_AARCH64} -L /usr/aarch64-linux-gnu)
endif()
