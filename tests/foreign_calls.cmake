set(work "${CMAKE_CURRENT_BINARY_DIR}/foreign_calls")
if(STATIC_FIXTURE)
	set(work "${CMAKE_CURRENT_BINARY_DIR}/static_foreign_calls")
endif()
set(module_directory "${work}/modules")
file(MAKE_DIRECTORY "${module_directory}")
get_filename_component(library_file "${FIXTURE}" NAME)
file(COPY "${FIXTURE}" DESTINATION "${module_directory}")
if(STATIC_FIXTURE)
	set(library "math")
	set(library_type "static")
else()
	set(library "./${library_file}")
	set(library_type "dynamic")
endif()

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
configure_file("${CMAKE_CURRENT_LIST_DIR}/foreign_callbacks.x.in" "${work}/callbacks.x" @ONLY)
expect_command(0 "" "^$" "${XC}" callbacks.x -o modules/callbacks.xmod)
expect_command(42 "" "^$" "${X}" run modules/callbacks.xmod)
file(WRITE "${work}/invalid_pointer_cast.x" "func main() { var handle = cast<cptr>(42); }")
expect_command(1 "" "casts require numeric types" "${XC}" --check invalid_pointer_cast.x)
file(WRITE "${work}/invalid_variadic.x" "import \"${library}\", type=${library_type} as ffi; [extern=\"ffi.sum_variadic\"] [variadic=0] func bad(count: int32) -> float64; func main() {}")
expect_command(1 "" "variadic requires the number of fixed arguments" "${XC}" --check invalid_variadic.x)

file(WRITE "${work}/missing_symbol.x" "import \"${library}\", type=${library_type} as ffi; [extern=\"ffi.no_such_symbol\"] func absent(); func main() { absent(); }")
expect_command(0 "" "^$" "${XC}" missing_symbol.x -o modules/missing_symbol.xmod)
if(STATIC_FIXTURE)
	expect_command(1 "" "static native symbol 'no_such_symbol' was not registered" "${X}" run modules/missing_symbol.xmod)
	file(WRITE "${work}/invalid_library.x" "import \"../math\", type=static as ffi; func main() {}")
	expect_command(1 "" "expected a static library name" "${XC}" invalid_library.x)
	set(mixed_source [=[
		import "math", type=static as linked;
		import "./@library_file@", type=dynamic as loaded;
		[extern="linked.record_value"] func record_linked(n: int32);
		[extern="linked.read_value"] func read_linked() -> int32;
		[extern="loaded.record_value"] func record_loaded(n: int32);
		[extern="loaded.read_value"] func read_loaded() -> int32;
		func main() -> int32 {
			record_linked(32);
			record_loaded(10);
			return read_linked() + read_loaded();
		}
	]=])
	string(CONFIGURE "${mixed_source}" mixed_source @ONLY)
	file(WRITE "${work}/mixed.x" "${mixed_source}")
	expect_command(0 "" "^$" "${XC}" mixed.x -o modules/mixed.xmod)
	expect_command(42 "" "^$" "${X}" run modules/mixed.xmod)
	return()
endif()
expect_command(1 "" "native symbol 'no_such_symbol' was not found" "${X}" run modules/missing_symbol.xmod)

file(WRITE "${work}/missing_library.x" "import \"./missing_${library_file}\", type=dynamic as ffi; [extern=\"ffi.mix\"] func absent(); func main() { absent(); }")
expect_command(0 "" "^$" "${XC}" missing_library.x -o modules/missing_library.xmod)
expect_command(1 "" "could not load native library" "${X}" run modules/missing_library.xmod)

file(WRITE "${work}/invalid_ffi_type.x" "import \"${library}\", type=dynamic as ffi; [extern=\"ffi.record_value\"] func bad(items: int32[]); func main() {}")
expect_command(1 "" "extern parameters require C-compatible scalar types" "${XC}" invalid_ffi_type.x)

file(WRITE "${work}/invalid_ffi_struct.x" "import \"${library}\", type=${library_type} as ffi; struct Inner { field: string; } struct Invalid { inner: Inner; } [extern=\"ffi.update_measurement\"] func bad(item: Invalid); func main() {}")
expect_command(1 "" "extern parameters require C-compatible scalar types" "${XC}" --check invalid_ffi_struct.x)

file(MAKE_DIRECTORY "${module_directory}/deps")
configure_file("${FIXTURE}" "${module_directory}/deps/linked_${library_file}" COPYONLY)
file(WRITE "${module_directory}/deps/native.x"
	"import \"./linked_${library_file}\", type=dynamic as ffi; [extern=\"ffi.narrow\"] public func n() -> int8; [extern=\"ffi.sum_variadic\"] [variadic=1] public func n(count: int32, value: int16) -> float64;")
file(WRITE "${module_directory}/app.x"
	"import \"./deps/native.xmod\", type=module as native; func main() -> int32 { return cast<int32>(native.n()) + cast<int32>(native.n(1, 49)); }")
expect_command(0 "" "^$" "${XC}" --library modules/deps/native.x)
expect_command(0 "" "^$" "${XC}" modules/app.x)
expect_command(42 "" "^$" "${X}" run modules/app.xmod)
