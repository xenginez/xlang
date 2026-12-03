add_library(xlang_formatter STATIC formatter.cpp)
target_include_directories(xlang_formatter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(xlang_formatter PUBLIC xlang_compiler)

add_executable(xf main.cpp)
target_link_libraries(xf PRIVATE xlang_formatter CLI11::CLI11)

install(TARGETS xf RUNTIME DESTINATION ${INSTALL_BIN_DIR} COMPONENT xlang_tools)
