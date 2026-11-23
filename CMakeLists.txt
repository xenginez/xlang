cmake_minimum_required(VERSION 3.14)

project(xlang)

set(INSTALL_BIN_DIR ${CMAKE_SOURCE_DIR}/install/bin)
set(INSTALL_LIB_DIR ${CMAKE_SOURCE_DIR}/install/lib)
set(INSTALL_INCLUDE_DIR ${CMAKE_SOURCE_DIR}/install/include)


add_subdirectory(3rd)
include(CTest)
add_subdirectory(src)

install(DIRECTORY lib/ DESTINATION ${INSTALL_LIB_DIR}/xlang FILES_MATCHING PATTERN "*.x")
