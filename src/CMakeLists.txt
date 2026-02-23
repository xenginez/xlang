cmake_minimum_required(VERSION 3.10)

file(GLOB_RECURSE SRC_FILES *.cpp)
add_executable(xlang ${SRC_FILES})
target_compile_definitions(xlang PRIVATE)
target_include_directories(xlang PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${THIRD_PARTY_INCLUDE_DIRS})
target_link_libraries(xlang PRIVATE zlib CLI11 LLVMCore)
set_property(TARGET xlang PROPERTY CXX_STANDARD 20)
set_property(TARGET xlang PROPERTY CMAKE_CXX_STANDARD_REQUIRED ON)

install(TARGETS xlang RUNTIME DESTINATION ${INSTALL_BIN_DIR})