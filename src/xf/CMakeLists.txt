cmake_minimum_required(VERSION 3.10)

project(xf)

file(GLOB_RECURSE SRC_FILES *.cpp)
add_executable(xf ${SRC_FILES})
target_compile_definitions(xf PRIVATE)
target_include_directories(xf PRIVATE
	${THIRD_PARTY_INCLUDE_DIRS}
	${CMAKE_CURRENT_SOURCE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/../
	${CMAKE_CURRENT_SOURCE_DIR}/../frontend
	${CMAKE_CURRENT_SOURCE_DIR}/../middleend
	${CMAKE_CURRENT_SOURCE_DIR}/../backend
	${CMAKE_CURRENT_SOURCE_DIR}/../runtime)
set_property(TARGET xf PROPERTY CXX_STANDARD 20)
set_property(TARGET xf PROPERTY CMAKE_CXX_STANDARD_REQUIRED ON)

install(TARGETS xf RUNTIME DESTINATION ${INSTALL_BIN_DIR})
