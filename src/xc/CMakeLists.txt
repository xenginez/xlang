add_library(xlang_compiler STATIC
	../frontend/compiler.cpp
	../common/ast_node.cpp
	../common/hir_node.cpp
	../common/logger.cpp
	../common/mir_node.cpp
	../common/symbol_table.cpp
	../common/token.cpp
	../frontend/ast_visitor.cpp
	../frontend/hir_generation.cpp
	../frontend/mir_generation.cpp
	../frontend/parser.cpp
	../frontend/scanner.cpp
	../frontend/source_module.cpp
	../frontend/semantic_analysis.cpp
	../frontend/symbol_resolution.cpp
	../frontend/type_checker.cpp
	../frontend/type_resolution.cpp
	../backend/code_generation.cpp
)
target_include_directories(xlang_compiler PRIVATE ../common ../frontend)
target_link_libraries(xlang_compiler PUBLIC xlang_module)

add_executable(xc main.cpp)
target_link_libraries(xc PRIVATE xlang_compiler CLI11::CLI11)
install(TARGETS xc RUNTIME DESTINATION ${INSTALL_BIN_DIR})
