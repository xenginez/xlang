add_executable(x main.cpp ../runtime/loader.cpp ../runtime/interpreter.cpp ../runtime/gc.cpp)
find_package(Threads REQUIRED)
target_link_libraries(x PRIVATE xlang_module CLI11::CLI11 Threads::Threads)
install(TARGETS x RUNTIME DESTINATION ${INSTALL_BIN_DIR})
