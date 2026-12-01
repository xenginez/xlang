cmake_minimum_required(VERSION 3.14)

project(xlang)

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
	set(CMAKE_INSTALL_PREFIX "${CMAKE_SOURCE_DIR}/install" CACHE PATH "Installation prefix" FORCE)
endif()
set(INSTALL_BIN_DIR bin)
set(INSTALL_LIB_DIR lib)
set(INSTALL_INCLUDE_DIR include)


add_subdirectory(3rd)
include(CTest)
add_subdirectory(src)

install(DIRECTORY lib/ DESTINATION ${INSTALL_LIB_DIR}/xlang COMPONENT xlang_tools FILES_MATCHING PATTERN "*.x")
install(FILES LICENSE DESTINATION . COMPONENT xlang_tools)
