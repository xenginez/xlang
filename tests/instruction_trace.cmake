set(work "${CMAKE_CURRENT_BINARY_DIR}/instruction_trace")
file(MAKE_DIRECTORY "${work}/deps")

function(run expected_code expected_output)
	execute_process(
		COMMAND ${ARGN}
		WORKING_DIRECTORY "${work}"
		RESULT_VARIABLE code
		OUTPUT_VARIABLE output
		ERROR_VARIABLE error
		ENCODING UTF-8
		TIMEOUT 10
	)
	if(NOT code STREQUAL expected_code OR NOT output STREQUAL expected_output)
		message(FATAL_ERROR "Command failed: ${ARGN}\nExit: ${code}\nOutput: ${output}\nError: ${error}")
	endif()
	set(error "${error}" PARENT_SCOPE)
endfunction()

file(WRITE "${work}/deps/math.x" [=[
public func answer() -> int32 { return 42; }
]=])
file(WRITE "${work}/app.x" [=[
import "./deps/math.xmod", type=module as math;
import "std.io" as io;
func async worker() -> int32 { yield; return math.answer(); }
func main() -> int32 {
	var n = await worker();
	if (n == 42) {
		io.println("done");
		return n;
	}
	return 999;
}
]=])
run(0 "" "${XC}" --library deps/math.x)
run(0 "" "${XC}" app.x)
run(42 "done\n" "${X}" run app.xmod)
if(error)
	message(FATAL_ERROR "Regular execution wrote to stderr: ${error}")
endif()

run(42 "done\n" "${XD}" trace app.xmod)
foreach(pattern IN ITEMS
	"task=0 depth=[0-9]+ fn=#[0-9]+ main [0-9]+  spawn_task [0-9]+, [0-9]+"
	"task=0 depth=[0-9]+ fn=#[0-9]+ main [0-9]+  await_typed_task"
	"task=1 depth=1 fn=#[0-9]+ worker [0-9]+  yield_task"
	"task=1 depth=[2-9][0-9]* fn=#[0-9]+ answer [0-9]+  ldc_i32 42")
	if(NOT error MATCHES "${pattern}")
		message(FATAL_ERROR "Missing trace pattern ${pattern}: ${error}")
	endif()
endforeach()
if(error MATCHES "ldc_i32 999")
	message(FATAL_ERROR "Trace included a skipped branch: ${error}")
endif()

file(WRITE "${work}/failure.x" "func main() -> int32 { var n = 0; return 1 / n; }")
run(0 "" "${XC}" failure.x)
run(1 "" "${XD}" trace failure.xmod)
if(NOT error MATCHES "div_i32\nxd: failure.xmod: division by zero")
	message(FATAL_ERROR "Missing failing instruction or runtime error: ${error}")
endif()
