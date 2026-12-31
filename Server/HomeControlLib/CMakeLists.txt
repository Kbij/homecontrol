file(GLOB lib_SRC
    "./src/*.cpp"
    "./src/Comm/*.cpp"
    "./src/CommObjects/*.cpp"
    "./src/DAL/*.cpp"
    "./src/Hw/*.cpp"
    "./src/Logic/*.cpp"
    "./src/Rest/QueryDecode.cpp"
)
# The rest of Rest/ is not used, and would need cpprest

add_library (HCServerLib ${lib_SRC})
target_include_directories (HCServerLib PUBLIC ./src)
target_compile_definitions (HCServerLib PUBLIC BOOST_ERROR_CODE_HEADER_ONLY BOOST_BIND_GLOBAL_PLACEHOLDERS)
target_link_libraries (HCServerLib glog gflags mariadbclient ssl crypto pthread dl)
if("${HOMECONTROL_PLATFORM}" STREQUAL "arm")
    # OpenSSL uses 64 bit atomics, which ARMv6 does not have
    target_link_libraries (HCServerLib atomic)
endif()
