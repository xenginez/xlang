cmake_minimum_required(VERSION 3.10)

project(x)

file(GLOB_RECURSE SRC_FILES *.cpp)
add_executable(x ${SRC_FILES})
target_compile_definitions(x PRIVATE)
target_include_directories(x PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../ ${THIRD_PARTY_INCLUDE_DIRS})
target_link_libraries(x PRIVATE LLVMCore)
set_property(TARGET x PROPERTY CXX_STANDARD 20)
set_property(TARGET x PROPERTY CMAKE_CXX_STANDARD_REQUIRED ON)

install(TARGETS x RUNTIME DESTINATION ${INSTALL_BIN_DIR})