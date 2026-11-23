add_executable(xd main.cpp)
target_link_libraries(xd PRIVATE xlang_runtime CLI11::CLI11 xlang_static_foreign_registry)

install(TARGETS xd RUNTIME DESTINATION ${INSTALL_BIN_DIR})
