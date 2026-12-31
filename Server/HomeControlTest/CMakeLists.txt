file(GLOB test_SRC "./src/*.cpp")

add_executable (HCServerTest ${test_SRC})
target_link_libraries (HCServerTest HCServerLib gtest)
