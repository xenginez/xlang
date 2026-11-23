set(work "${CMAKE_CURRENT_BINARY_DIR}/foreign_calls")
set(module_directory "${work}/modules")
file(MAKE_DIRECTORY "${module_directory}")
get_filename_component(library "${FIXTURE}" NAME)
file(COPY "${FIXTURE}" DESTINATION "${module_directory}")

function(expect_command expected_code expected_output expected_error)
	execute_process(
		COMMAND ${ARGN}
		WORKING_DIRECTORY "${work}"
		RESULT_VARIABLE code
		OUTPUT_VARIABLE output
		ERROR_VARIABLE error
		ENCODING UTF-8
		TIMEOUT 10
	)
	if(NOT code STREQUAL expected_code OR NOT output STREQUAL expected_output OR NOT error MATCHES "${expected_error}")
		message(FATAL_ERROR "Command failed: ${ARGN}\nExit: ${code}\nOutput: ${output}\nError: ${error}")
	endif()
endfunction()

configure_file("${CMAKE_CURRENT_LIST_DIR}/foreign_calls.x.in" "${work}/calls.x" @ONLY)
expect_command(0 "" "^$" "${XC}" calls.x -o modules/calls.xmod)
expect_command(42 "xlang\n" "^$" "${X}" run modules/calls.xmod)

file(WRITE "${work}/missing_symbol.x" "import \"./${library}\", type=dynamic as ffi; [extern=\"ffi.no_such_symbol\"] func absent(); func main() { absent(); }")
expect_command(0 "" "^$" "${XC}" missing_symbol.x -o modules/missing_symbol.xmod)
expect_command(1 "" "native symbol 'no_such_symbol' was not found" "${X}" run modules/missing_symbol.xmod)

file(WRITE "${work}/missing_library.x" "import \"./missing_${library}\", type=dynamic as ffi; [extern=\"ffi.mix\"] func absent(); func main() { absent(); }")
expect_command(0 "" "^$" "${XC}" missing_library.x -o modules/missing_library.xmod)
expect_command(1 "" "could not load native library" "${X}" run modules/missing_library.xmod)

file(WRITE "${work}/invalid_ffi_type.x" "import \"./${library}\", type=dynamic as ffi; [extern=\"ffi.record_value\"] func bad(items: int32[]); func main() {}")
expect_command(1 "" "extern parameters require C-compatible scalar types" "${XC}" invalid_ffi_type.x)
