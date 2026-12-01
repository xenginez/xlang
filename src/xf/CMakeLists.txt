add_executable(xf main.cpp formatter.cpp)
target_link_libraries(xf PRIVATE xlang_compiler CLI11::CLI11)

install(TARGETS xf RUNTIME DESTINATION ${INSTALL_BIN_DIR} COMPONENT xlang_tools)
