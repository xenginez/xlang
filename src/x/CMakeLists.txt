add_executable(x main.cpp ../runtime/loader.cpp ../runtime/interpreter.cpp ../runtime/gc.cpp)
target_link_libraries(x PRIVATE xlang_module CLI11::CLI11)
install(TARGETS x RUNTIME DESTINATION ${INSTALL_BIN_DIR})
