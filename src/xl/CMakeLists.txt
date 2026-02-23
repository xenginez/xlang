cmake_minimum_required(VERSION 3.10)

project(xl)

file(GLOB_RECURSE SRC_FILES *.cpp)
add_executable(xl ${SRC_FILES})
target_compile_definitions(xl PRIVATE)
target_include_directories(xl PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../ ${THIRD_PARTY_INCLUDE_DIRS})
target_link_libraries(xl PRIVATE LLVMCore)
set_property(TARGET xl PROPERTY CXX_STANDARD 20)
set_property(TARGET xl PROPERTY CMAKE_CXX_STANDARD_REQUIRED ON)

install(TARGETS xl RUNTIME DESTINATION ${INSTALL_BIN_DIR})