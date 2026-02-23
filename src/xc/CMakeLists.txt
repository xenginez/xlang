cmake_minimum_required(VERSION 3.10)

project(xc)

file(GLOB_RECURSE SRC_FILES *.cpp)
add_executable(xc ${SRC_FILES})
target_compile_definitions(xc PRIVATE)
target_include_directories(xc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../ ${THIRD_PARTY_INCLUDE_DIRS})
target_link_libraries(xc PRIVATE zlib CLI11 LLVMCore)
set_property(TARGET xc PROPERTY CXX_STANDARD 20)
set_property(TARGET xc PROPERTY CMAKE_CXX_STANDARD_REQUIRED ON)

install(TARGETS xc RUNTIME DESTINATION ${INSTALL_BIN_DIR})