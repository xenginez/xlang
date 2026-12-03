set(work "${CMAKE_CURRENT_BINARY_DIR}/debugger")
file(MAKE_DIRECTORY "${work}/deps")

function(run expected_code input expected_output)
	execute_process(
		COMMAND ${ARGN}
		WORKING_DIRECTORY "${work}"
		INPUT_FILE "${work}/${input}"
		RESULT_VARIABLE code
		OUTPUT_VARIABLE output
		ERROR_VARIABLE error
		ENCODING UTF-8
		TIMEOUT 10
	)
	if(NOT code STREQUAL expected_code OR NOT output STREQUAL expected_output)
		message(FATAL_ERROR "Command failed: ${ARGN}\nExit: ${code}\nOutput: ${output}\nError: ${error}")
	endif()
	set(debug_output "${error}" PARENT_SCOPE)
endfunction()

file(WRITE "${work}/empty" "")
file(WRITE "${work}/deps/math.x" [=[public func add(n: int32) -> int32 {
	var answer = n + 2;
	return answer;
}
]=])
file(WRITE "${work}/program.x" [=[import "./deps/math.xmod", type=module as math;
import "std.io" as io;
func main() -> int32 {
	var result = math.add(40);
	io.println("done");
	return result;
}
]=])

run(0 empty "" "${XC}" --library --debug deps/math.x)
run(0 empty "" "${XC}" --debug program.x)
file(WRITE "${work}/commands" "break program.x:4\nbreak deps/math.x:2\ncontinue\nstepi\ncontinue\nbacktrace\nlocals\nstep\nlocals\nclear\ncontinue\n")
run(42 commands "done\n" "${XD}" debug program.xmod)
foreach(pattern IN ITEMS
	"Breakpoint set at program.x:4"
	"program.x:4:[0-9]+ .* main "
	"Breakpoint set at deps/math.x:2"
	"math.x:2:[0-9]+ .* add "
	"math.x:3:[0-9]+ .* add "
	"#0 fn=#[0-9]+ add"
	"n = 40"
	"answer = 42")
	if(NOT debug_output MATCHES "${pattern}")
		message(FATAL_ERROR "Missing debugger output ${pattern}:\n${debug_output}")
	endif()
endforeach()

run(0 empty "" "${XC}" program.x)
file(WRITE "${work}/quit" "break main\ncontinue\nquit\n")
run(0 quit "" "${XD}" debug program.xmod)
if(NOT debug_output MATCHES "Breakpoint set at main" OR NOT debug_output MATCHES "fn=#[0-9]+ main ")
	message(FATAL_ERROR "Function breakpoint on a module without source locations failed:\n${debug_output}")
endif()

# Modules emitted without the named debug records still expose their argument slots.
run(0 empty "" "${XC}" --library deps/math.x)
file(WRITE "${work}/legacy" "break add\ncontinue\nlocals\nquit\n")
run(0 legacy "" "${XD}" debug program.xmod)
if(NOT debug_output MATCHES "arg\\[0\\] = 40\n")
	message(FATAL_ERROR "Legacy argument slot was unavailable:\n${debug_output}")
endif()

file(WRITE "${work}/worker.x" [=[import "std.threading" as threading;
func workerResult(input: int32) -> int32 {
	var answer = input + 2;
	return answer;
}
func async main() -> int32 {
	var pending = threading.spawn<int32>(func() -> int32 { return workerResult(40); });
	return await pending;
}
]=])
run(0 empty "" "${XC}" --debug worker.x)
file(WRITE "${work}/worker-commands" "break worker.x:3\ncontinue\nbacktrace\nlocals\nstep\nlocals\ncontinue\n")
run(42 worker-commands "" "${XD}" debug worker.xmod)
if(NOT debug_output MATCHES "worker.x:3:[0-9]+ task=[1-9][0-9]* .* workerResult " OR
	NOT debug_output MATCHES "#0 fn=#[0-9]+ workerResult" OR NOT debug_output MATCHES "input = 40" OR
	NOT debug_output MATCHES "answer = 42")
	message(FATAL_ERROR "Worker source breakpoint, stack or step failed:\n${debug_output}")
endif()
file(WRITE "${work}/worker-quit" "break worker.x:3\ncontinue\nquit\n")
run(0 worker-quit "" "${XD}" debug worker.xmod)

if(FIXTURE)
	get_filename_component(fixture_name "${FIXTURE}" NAME)
	file(COPY "${FIXTURE}" DESTINATION "${work}")
	set(callback_source [=[import "./@fixture_name@", type=dynamic as native;
import "std.ffi" as ffi;
[extern="native.store_callback"] func store(callback: cptr);
[extern="native.invoke_stored"] func invoke(input: int32) -> int32;
[extern="native.call_result_on_thread"] [threaded] func invokeOnThread(callback: cptr, input: int32) -> int32;
func directCallback(input: int32) -> int32 {
	var answer = input + 1;
	return answer;
}
func queuedCallback(input: int32, borrowed: cptr) -> int32 {
	var answer = input + 1;
	return answer;
}
func main() -> int32 {
	var direct = ffi.retain(directCallback);
	defer { store(null); ffi.release(direct); }
	store(direct);
	var first = invoke(19);
	var queued = ffi.retainSynchronous(queuedCallback, 2000);
	defer { ffi.release(queued); }
	return first + invokeOnThread(queued, 21);
}
]=])
	string(CONFIGURE "${callback_source}" callback_source @ONLY)
	file(WRITE "${work}/callbacks.x" "${callback_source}")
	run(0 empty "" "${XC}" --debug callbacks.x)
	file(WRITE "${work}/callback-commands" "break callbacks.x:7\nbreak callbacks.x:11\ncontinue\nbacktrace\nlocals\ncontinue\nbacktrace\nlocals\nstep\nlocals\ncontinue\n")
	run(42 callback-commands "" "${XD}" debug callbacks.xmod)
	foreach(pattern IN ITEMS
		"#0 fn=#[0-9]+ directCallback"
		"#0 fn=#[0-9]+ queuedCallback"
		"#1 fn=#[0-9]+ main"
		"input = 19"
		"input = 21"
		"answer = 22")
		if(NOT debug_output MATCHES "${pattern}")
			message(FATAL_ERROR "Missing callback debugger output ${pattern}:\n${debug_output}")
		endif()
	endforeach()
	file(WRITE "${work}/callback-quit" "break callbacks.x:11\ncontinue\nquit\n")
	run(0 callback-quit "" "${XD}" debug callbacks.xmod)
endif()
