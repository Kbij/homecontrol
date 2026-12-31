# Cross-compile to a fully static musl binary for the Raspberry Pi (ARMv6 hard-float).
# ../bootstrap downloads the compiler to toolchain/arm-musl.
set(HOMECONTROL_PLATFORM "arm")

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

get_filename_component(HOMECONTROL_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(CROSS_PREFIX ${HOMECONTROL_ROOT}/toolchain/arm-musl/bin/arm-linux-)
set(CMAKE_C_COMPILER ${CROSS_PREFIX}gcc)
set(CMAKE_CXX_COMPILER ${CROSS_PREFIX}g++)
set(CMAKE_ASM_COMPILER ${CROSS_PREFIX}gcc)

# musl gives threads only 128 kB of stack by default; ask for 8 MB, like glibc.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static -Wl,-z,stack-size=8388608")

# Only look for libraries and headers of the target, never on the PC itself.
set(CMAKE_FIND_ROOT_PATH ${HOMECONTROL_ROOT}/libraries/sysroot-arm)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
