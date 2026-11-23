set(work "${CMAKE_CURRENT_BINARY_DIR}/standard_library")
file(MAKE_DIRECTORY "${work}" "${work}/compiled")

function(expect_command expected output_pattern error_pattern)
	execute_process(
		COMMAND ${ARGN}
		WORKING_DIRECTORY "${work}"
		RESULT_VARIABLE code
		OUTPUT_VARIABLE output
		ERROR_VARIABLE error
		ENCODING UTF-8
		TIMEOUT 20
	)
	if(NOT code STREQUAL expected OR NOT output MATCHES "${output_pattern}" OR NOT error MATCHES "${error_pattern}")
		message(FATAL_ERROR "Command failed: ${ARGN}\nExit: ${code}\nOutput: ${output}\nError: ${error}")
	endif()
endfunction()

foreach(module IN ITEMS io numeric encoding fmt)
	expect_command(0 "^$" "^$" "${XC}" --library "${LIB}/${module}.x" -o "compiled/${module}.xmod")
endforeach()

file(WRITE "${work}/core.x" [=[
import "std.fmt" as fmt;
import "std.numeric" as math;
import "std.io" as io;
import "./compiled/encoding.xmod", type=module as encoding;
func main() -> int32 {
	var text = "A文😀";
	var codepoints = encoding.codePoints(text);
	if (len(codepoints) != 3 || codepoints[2] != 128512 || encoding.fromCodePoints(codepoints) != text) { return 0; }
	if (encoding.isUtf8([192, 175]) || encoding.isUtf8([237, 160, 128])) { return 1; }
	if (math.gcd(-28, 42) != 14 || math.powInt(2, 5) != 32 || math.sqrt(16.0) != 4.0) { return 2; }
	try { math.sqrt(-1.0); return 3; } catch (error: string) {}
	try { fmt.format("{}", []); return 4; } catch (error: string) {}
	var buffer = io.TextBuffer();
	buffer.write("discarded");
	buffer.clear();
	buffer.write(fmt.format("{{{}}} {}", [text, $"count={len(codepoints)}"]));
	io.println(buffer.contents());
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" core.x)
expect_command(42 "^[{]A文😀[}] count=3\n$" "^$" "${X}" run core.xmod)
