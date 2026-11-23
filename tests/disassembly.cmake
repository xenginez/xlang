set(work "${CMAKE_CURRENT_BINARY_DIR}/disassembly")
file(MAKE_DIRECTORY "${work}/deps" "${work}/offline")

function(run expected_code expected_error)
	execute_process(
		COMMAND ${ARGN}
		WORKING_DIRECTORY "${work}"
		RESULT_VARIABLE code
		OUTPUT_VARIABLE output
		ERROR_VARIABLE error
		ENCODING UTF-8
		TIMEOUT 10
	)
	if(NOT code STREQUAL expected_code OR NOT error MATCHES "${expected_error}")
		message(FATAL_ERROR "Command failed: ${ARGN}\nExit: ${code}\nOutput: ${output}\nError: ${error}")
	endif()
	set(output "${output}" PARENT_SCOPE)
endfunction()

file(WRITE "${work}/deps/math.x" "public func answer() -> int32 { return 42; }")
file(WRITE "${work}/app.x" [=[
import "./deps/math.xmod", type=module as math;
func helper(n: int32) -> int32 {
	if (n > 0) { return n; }
	return 0;
}
func main() -> int32 { return helper(math.answer()); }
]=])
run(0 "^$" "${XC}" --library deps/math.x)
run(0 "^$" "${XC}" app.x)

run(0 "^$" "${XD}" disasm deps/math.xmod)
if(NOT output MATCHES " \\(initializer\\)" OR NOT output MATCHES "\"answer\" params=0")
	message(FATAL_ERROR "Missing library function or initializer: ${output}")
endif()

file(COPY "${work}/app.xmod" DESTINATION "${work}/offline")
run(0 "^$" "${XD}" disasm offline/app.xmod)
if(NOT output MATCHES "fn #([0-9]+) \"main\" \\(entry\\)")
	message(FATAL_ERROR "Missing entry function: ${output}")
endif()
set(entry "${CMAKE_MATCH_1}")
foreach(pattern IN ITEMS
	"Module v1, [0-9]+ functions"
	"\"helper\" params=1 results=1 locals=[0-9]+"
	"0004  ldarg 0"
	"jz [0-9]+"
	"call [0-9]+"
	"ret\n")
	if(NOT output MATCHES "${pattern}")
		message(FATAL_ERROR "Missing pattern ${pattern}: ${output}")
	endif()
endforeach()

run(0 "^$" "${XD}" disasm offline/app.xmod --function "${entry}")
if(NOT output MATCHES "fn #${entry} \"main\"" OR output MATCHES "\"helper\"")
	message(FATAL_ERROR "Function filter produced unexpected output: ${output}")
endif()
run(1 "function index is out of range" "${XD}" disasm app.xmod --function 99999)
file(WRITE "${work}/broken.xmod" "invalid")
run(1 "invalid or truncated xlang module" "${XD}" disasm broken.xmod)

file(WRITE "${work}/aggregates.x" [=[
struct Point { x: int32; y: int32; }
func direct(n: int32) -> int32 { return Point(n, 0).x; }
func local(n: int32) -> int32 { var p = Point(n, 0); return p.x + p.y; }
func returned(n: int32) -> Point { return Point(n, 0); }
func reassigned(n: int32) -> int32 { var p = Point(1, 0); p = Point(n, 0); return p.x; }
func main() -> int32 { return direct(42) + local(0) + returned(0).x + reassigned(0); }
]=])
run(0 "^$" "${XC}" aggregates.x)
run(0 "^$" "${XD}" disasm aggregates.xmod)
set(module_dump "${output}")
foreach(fn IN ITEMS direct local returned reassigned)
	if(NOT module_dump MATCHES "fn #([0-9]+) \"${fn}\"")
		message(FATAL_ERROR "Missing function ${fn}: ${module_dump}")
	endif()
	run(0 "^$" "${XD}" disasm aggregates.xmod --function "${CMAKE_MATCH_1}")
	if(fn STREQUAL "direct" OR fn STREQUAL "local")
		if(output MATCHES "newtuple|ldtuple")
			message(FATAL_ERROR "Non-escaping aggregate remained in ${fn}: ${output}")
		endif()
	elseif(NOT output MATCHES "newtuple")
		message(FATAL_ERROR "Missing aggregate in ${fn}: ${output}")
	endif()
endforeach()
