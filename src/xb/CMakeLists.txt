add_executable(xb main.cpp project.cpp build_project.cpp)
target_include_directories(xb SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/3rd/toml11/single_include)
target_link_libraries(xb PRIVATE xlang_compiler CLI11::CLI11)
install(TARGETS xb RUNTIME DESTINATION ${INSTALL_BIN_DIR})
