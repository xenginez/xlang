set(work "${CMAKE_CURRENT_BINARY_DIR}/aot")
file(MAKE_DIRECTORY "${work}")

function(run expected_code expected_error)
	execute_process(
		COMMAND ${ARGN}
		WORKING_DIRECTORY "${work}"
		RESULT_VARIABLE code
		OUTPUT_VARIABLE output
		ERROR_VARIABLE error
		ENCODING UTF-8
		TIMEOUT 45
	)
	if(NOT code STREQUAL expected_code OR NOT error MATCHES "${expected_error}")
		message(FATAL_ERROR "Command failed: ${ARGN}\nExit: ${code}\nOutput: ${output}\nError: ${error}")
	endif()
endfunction()

file(WRITE "${work}/math.x" [=[
public func fib(n: int32) -> int32 {
	if (n < 2) { return n; }
	return fib(n - 1) + fib(n - 2);
}
]=])
file(WRITE "${work}/program.x" [=[
import "./math.x" as math;
func main() -> int32 {
	var sum = 0;
	foreach (i : 0..6) { sum += i; }
	return math.fib(8) + sum + 6;
}
]=])
file(WRITE "${work}/failure.x" [=[
func divide(n: int32) -> int32 { return 42 / n; }
func main() -> int32 { return divide(0); }
]=])
file(WRITE "${work}/unsupported.x" [=[
func main() -> int32 { var text = "requires runtime strings"; return 42; }
]=])

if(WIN32)
	set(object_ext obj)
else()
	set(object_ext o)
endif()
run(0 "^$" "${XC}" --aot program.x)
run(0 "^$" "${XC}" --aot failure.x)
run(1 "unsupported native bytecode" "${XC}" --aot unsupported.x)
if(EXISTS "${work}/unsupported.${object_ext}")
	message(FATAL_ERROR "An unsupported program produced a native object")
endif()

set(link_project [=[
cmake_minimum_required(VERSION 3.14)
project(xlang_native_fixture C)
foreach(name IN ITEMS program failure)
	set_source_files_properties("${name}.@object_ext@" PROPERTIES EXTERNAL_OBJECT TRUE)
	add_executable(${name} "${name}.@object_ext@")
	set_target_properties(${name} PROPERTIES LINKER_LANGUAGE C)
	file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/${name}-$<CONFIG>.txt" CONTENT "$<TARGET_FILE:${name}>")
endforeach()
]=])
string(CONFIGURE "${link_project}" link_project @ONLY)
file(WRITE "${work}/CMakeLists.txt" "${link_project}")
set(generator_args -G "${GENERATOR}" "-DCMAKE_BUILD_TYPE=${CONFIG}")
if(PLATFORM)
	list(APPEND generator_args -A "${PLATFORM}")
endif()
if(TOOLSET)
	list(APPEND generator_args -T "${TOOLSET}")
endif()
run(0 "" "${CMAKE_COMMAND}" -S . -B linked ${generator_args})
run(0 "" "${CMAKE_COMMAND}" --build linked --config "${CONFIG}")
file(READ "${work}/linked/program-${CONFIG}.txt" program)
file(READ "${work}/linked/failure-${CONFIG}.txt" failure)
run(42 "^$" "${program}")
run(1 "^$" "${failure}")
