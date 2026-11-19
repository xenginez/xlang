cmake_minimum_required(VERSION 3.10)

project(xd)

file(GLOB_RECURSE SRC_FILES *.cpp)
add_executable(xd ${SRC_FILES})
target_compile_definitions(xd PRIVATE)
target_include_directories(xd PRIVATE
	${THIRD_PARTY_INCLUDE_DIRS}
	${CMAKE_CURRENT_SOURCE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/../
	${CMAKE_CURRENT_SOURCE_DIR}/../frontend
	${CMAKE_CURRENT_SOURCE_DIR}/../middleend
	${CMAKE_CURRENT_SOURCE_DIR}/../backend
	${CMAKE_CURRENT_SOURCE_DIR}/../runtime)
set_property(TARGET xd PROPERTY CXX_STANDARD 20)
set_property(TARGET xd PROPERTY CMAKE_CXX_STANDARD_REQUIRED ON)

install(TARGETS xd RUNTIME DESTINATION ${INSTALL_BIN_DIR})
