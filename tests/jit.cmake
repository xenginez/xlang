set(work "${CMAKE_CURRENT_BINARY_DIR}/jit")
file(MAKE_DIRECTORY "${work}")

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

file(WRITE "${work}/scalar.x" [=[
func main() -> int32 {
	var i = 0;
	var sum = 0;
	while (i < 6) {
		i += 1;
		if (i > 2 && i != 4) { sum += i; }
	}
	if ((-8 >> 2) == -2 && ((sum << 1) | 2) == 30) { return 42; }
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" scalar.x -o scalar.xmod)
expect_command(42 "" "^$" "${X}" run scalar.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only scalar.xmod)

file(WRITE "${work}/mixed.x" [=[
import "std.io" as io;
func doubleIf(n: int32, enabled: bool) -> int32 { if (enabled) { return n * 2; } return n; }
func matches(a: bool, b: bool) -> bool { return a == b; }
func main() -> int32 {
	io.println("mixed mode");
	return doubleIf(14, matches(true, true)) + doubleIf(14, matches(true, false));
}
]=])
expect_command(0 "" "^$" "${XC}" mixed.x -o mixed.xmod)
expect_command(42 "mixed mode\n" "^$" "${X}" run --jit mixed.xmod)
expect_command(1 "" "entry function is not supported by LLVM JIT" "${X}" run --jit-only mixed.xmod)

function(expect_runtime_error name expression diagnostic)
	file(WRITE "${work}/${name}.x" "func main() -> int32 { ${expression} }")
	expect_command(0 "" "^$" "${XC}" "${name}.x" -o "${name}.xmod")
	expect_command(1 "" "${diagnostic}" "${X}" run "${name}.xmod")
	expect_command(1 "" "${diagnostic}" "${X}" run --jit-only "${name}.xmod")
endfunction()

expect_runtime_error(overflow "var n = -2147483648; return n / -1;" "int32 arithmetic overflow")
expect_runtime_error(divide_by_zero "var n = 0; return 42 / n;" "division by zero")
expect_runtime_error(rem_by_zero "var n = 0; return 42 % n;" "remainder by zero")
expect_runtime_error(shift "var n = 32; return 1 << n;" "shift count must be between 0 and 31")
