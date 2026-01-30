cmake_minimum_required(VERSION 3.10)

project(xlang)

set(INSTALL_BIN_DIR ${CMAKE_SOURCE_DIR}/install/bin)
set(INSTALL_LIB_DIR ${CMAKE_SOURCE_DIR}/install/lib)
set(INSTALL_INCLUDE_DIR ${CMAKE_SOURCE_DIR}/install/include)


add_subdirectory(3rd)
add_subdirectory(src)
