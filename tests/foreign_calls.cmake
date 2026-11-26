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
if(C_HEADERS)
	configure_file("${CMAKE_CURRENT_LIST_DIR}/foreign_fixture.h" "${work}/abi.h" COPYONLY)
	set(header_import [=[
import "@library@", type=@library_type@, header="abi.h" as c;

func main() -> int32 {
	if (c.narrow() != -7 || c.echo_text("sample") != "sample") { return 1; }
	var sample = c.measurement(17, 2.0, -5, 1);
	var value = c.nested_measurement(40, sample, c.pair(8, 1.0), c.pair(9, 2.0));
	var updated = c.update_nested(value);
	if (updated.sample.number != 42.0 || updated.pair.left != 9 || updated.sample.valid != 1) { return 2; }
	var handle = c.new_opaque(19);
	defer { c.free_opaque(handle); }
	var returned = c.invoke_small(func(start: int16, pointer: cptr, label: string) -> int8 {
		return label == "native" ? cast<int8>(c.read_opaque(pointer) + cast<int32>(start)) : 0;
	});
	if (returned != 14 || c.read_opaque(handle) != 19) { return 3; }
	if (c.sum_variadic(0) != 0.0 || c.sum_variadic(1, 12) != 12.0) { return 4; }
	if (c.sum_variadic(5, cast<int16>(-5), cast<float32>(2.5), cast<uint32>(23), handle, true) != 40.5) { return 5; }
	if (c.sum_variadic(1, 7) != 7.0) { return 6; }
	return 42;
}
]=])
	string(CONFIGURE "${header_import}" header_import @ONLY)
	file(WRITE "${work}/headers.x" "${header_import}")
	expect_command(0 "" "^$" "${XC}" headers.x -o modules/headers.xmod)
	expect_command(42 "" "^$" "${X}" run modules/headers.xmod)
	file(WRITE "${work}/header_varargs_array.x"
		"import \"${library}\", type=${library_type}, header=\"abi.h\" as c; func main() { var extra = [1, 2]; c.sum_variadic(1, extra); }")
	expect_command(1 "" "C variadic arguments require C-compatible scalar types" "${XC}" --check header_varargs_array.x)
	file(WRITE "${work}/only-packed.h" "#pragma pack(push, 1)\nstruct Packed { unsigned char a; double b; };\n#pragma pack(pop)\nstruct Packed use_packed(struct Packed value);\n")
	file(WRITE "${work}/packed.x" "import \"${library}\", type=${library_type}, header=\"only-packed.h\" as c; func main() {}")
	expect_command(1 "" "C header has no supported externally linked function declarations" "${XC}" --check packed.x)
endif()
file(WRITE "${work}/invalid_pointer_cast.x" "func main() { var handle = cast<cptr>(42); }")
expect_command(1 "" "casts require numeric types" "${XC}" --check invalid_pointer_cast.x)
file(WRITE "${work}/invalid_variadic.x" "import \"${library}\", type=${library_type} as ffi; [extern=\"ffi.sum_variadic\"] [variadic=0] func bad(count: int32) -> float64; func main() {}")
expect_command(1 "" "variadic requires the number of fixed arguments" "${XC}" --check invalid_variadic.x)
file(WRITE "${work}/invalid_threaded.x"
	"import \"${library}\", type=${library_type} as ffi; [extern=\"ffi.invoke_small\"] [threaded] func bad(callback: func(int16, cptr, string) -> int8) -> int8; func main() {}")
expect_command(1 "" "threaded extern calls require retained C callback pointers" "${XC}" --check invalid_threaded.x)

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
	"import \"./linked_${library_file}\", type=dynamic as ffi; [extern=\"ffi.narrow\"] public func n() -> int8; [extern=\"ffi.sum_variadic\"] [variadic=1] public func n(count: int32, value: int16) -> float64; [extern=\"ffi.call_result_on_thread\"] [threaded] public func call(callback: cptr, input: int32) -> int32;")
file(WRITE "${module_directory}/app.x" [=[
import "./deps/native.xmod", type=module as native;
import "std.ffi" as ffi;
func main() -> int32 {
	var callback = ffi.retainSynchronous(func(value: int32, borrowed: cptr) -> int32 { return value + 1; }, 2000);
	defer { ffi.release(callback); }
	if (native.call(callback, 6) != 7) { return 1; }
	return cast<int32>(native.n()) + cast<int32>(native.n(1, 49));
}
]=])
expect_command(0 "" "^$" "${XC}" --library modules/deps/native.x)
expect_command(0 "" "^$" "${XC}" modules/app.x)
expect_command(42 "" "^$" "${X}" run modules/app.xmod)
