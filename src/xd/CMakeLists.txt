add_executable(xd main.cpp)
target_link_libraries(xd PRIVATE xlang_module CLI11::CLI11)

install(TARGETS xd RUNTIME DESTINATION ${INSTALL_BIN_DIR})
