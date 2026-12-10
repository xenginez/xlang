include("${PROJECT_SOURCE_DIR}/cmake/XlangDependencies.cmake")

file(GLOB_RECURSE compiler_inputs CONFIGURE_DEPENDS
	../common/*.h ../common/*.cpp ../frontend/*.h ../frontend/*.cpp ../backend/*.h ../backend/*.cpp)
set(compiler_id_header "${CMAKE_CURRENT_BINARY_DIR}/compiler_build_id.h")
add_custom_command(
	OUTPUT "${compiler_id_header}"
	COMMAND ${CMAKE_COMMAND} "-DINPUTS=${compiler_inputs}" "-DOUTPUT=${compiler_id_header}"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/generate_compiler_id.cmake"
	DEPENDS ${compiler_inputs} "${CMAKE_CURRENT_SOURCE_DIR}/generate_compiler_id.cmake"
	VERBATIM
)
add_library(xlang_compiler STATIC
	"${compiler_id_header}"
	../frontend/compiler.cpp
	../frontend/c_header.cpp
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
	../frontend/remote_source.cpp
	../frontend/template_source.cpp
	../frontend/semantic_analysis.cpp
	../frontend/symbol_resolution.cpp
	../frontend/type_checker.cpp
	../frontend/type_resolution.cpp
	../backend/code_generation.cpp
	../backend/escape_analysis.cpp
)
target_include_directories(xlang_compiler PRIVATE ../common ../frontend "${CMAKE_CURRENT_BINARY_DIR}")
set_source_files_properties(../frontend/source_module.cpp PROPERTIES COMPILE_DEFINITIONS
	"XLANG_STDLIB_SOURCE=\"${PROJECT_SOURCE_DIR}/lib\";XLANG_STDLIB_INSTALLED=\"${CMAKE_INSTALL_PREFIX}/${INSTALL_LIB_DIR}/xlang\"")
target_link_libraries(xlang_compiler PUBLIC xlang_module)
option(XLANG_ENABLE_C_HEADERS "Import C header declarations with libclang" OFF)
if(XLANG_ENABLE_C_HEADERS)
	find_path(XLANG_LIBCLANG_INCLUDE_DIR clang-c/Index.h HINTS ${PROJECT_SOURCE_DIR}/3rd/llvm-project/clang/include)
	find_library(XLANG_LIBCLANG_LIBRARY NAMES clang libclang)
	if(NOT XLANG_LIBCLANG_INCLUDE_DIR OR NOT XLANG_LIBCLANG_LIBRARY)
		message(FATAL_ERROR "XLANG_ENABLE_C_HEADERS requires libclang headers and a library. Set CMAKE_PREFIX_PATH to the libclang installation.")
	endif()
	target_compile_definitions(xlang_compiler PRIVATE XLANG_ENABLE_C_HEADERS)
	target_include_directories(xlang_compiler SYSTEM PRIVATE ${XLANG_LIBCLANG_INCLUDE_DIR})
	target_link_libraries(xlang_compiler PRIVATE ${XLANG_LIBCLANG_LIBRARY})
endif()
if(XLANG_ENABLE_HTTP)
	xlang_require_curl()
	target_compile_definitions(xlang_compiler PRIVATE XLANG_ENABLE_HTTP)
	target_link_libraries(xlang_compiler PRIVATE xlang_curl)
endif()

add_executable(xc main.cpp)
target_link_libraries(xc PRIVATE xlang_compiler xlang_native xlang_loader CLI11::CLI11)
install(TARGETS xc RUNTIME DESTINATION ${INSTALL_BIN_DIR} COMPONENT xlang_tools)
