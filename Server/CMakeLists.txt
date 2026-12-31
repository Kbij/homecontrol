cmake_minimum_required (VERSION 3.10)

project (HCM)
message(STATUS "CMAKE platform: " ${HOMECONTROL_PLATFORM})

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall)

# Only a notice about mixing code of GCC 6 and older with newer code; here one compiler builds everything
if("${HOMECONTROL_PLATFORM}" STREQUAL "arm")
    add_compile_options(-Wno-psabi)
endif()

set (CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/bin-${HOMECONTROL_PLATFORM})
set (SYSROOT ${CMAKE_CURRENT_SOURCE_DIR}/libraries/sysroot-${HOMECONTROL_PLATFORM})
message(STATUS "Sysroot: " ${SYSROOT})

include_directories(SYSTEM ${SYSROOT}/include)
link_directories(${SYSROOT}/lib)
add_subdirectory (./HomeControlLib)
add_subdirectory (./HomeControlServer)
add_subdirectory (./HomeControlTest)
