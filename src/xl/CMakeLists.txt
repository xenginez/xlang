add_executable(xl main.cpp navigation.cpp)
target_include_directories(xl PRIVATE ../common)
target_link_libraries(xl PRIVATE xlang_compiler xlang_tool_json)

install(TARGETS xl RUNTIME DESTINATION ${INSTALL_BIN_DIR} COMPONENT xlang_tools)
