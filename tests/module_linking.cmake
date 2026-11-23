set(work "${CMAKE_CURRENT_BINARY_DIR}/module_linking")
file(MAKE_DIRECTORY "${work}/libs/parts" "${work}/run/libs/parts" "${work}/missing" "${work}/global_change/libs")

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

file(WRITE "${work}/libs/shared.x" [=[
import "std.io" as io;
public var counter = start();
namespace settings { public var const adjustment = 5; }
func start() -> int32 { io.println("library initialized"); return 36; }
public func next() -> int32 { counter += 1; return counter; }
func internal() -> int32 { return counter; }
]=])
file(WRITE "${work}/libs/parts/left.x" [=[
import "../shared.xmod", type=module as core;
var start = core.next();
interface Source { func value() -> int32; }
class Counter : Source {
	public var n: int32;
	construct(n: int32) { this.n = n; }
	public func value() -> int32 { return this.n; }
}
namespace ops {
	public func adjust(delta: int32) -> int32 {
		var counter: Source = new Counter(start);
		var items = [counter.value(), 0];
		var apply = func([delta], n: int32) -> int32 { return n + delta; };
		var pair = (apply(items[0]), items[1]);
		var first = 0;
		var second = 0;
		tuple(first, second) = pair;
		return first + second;
	}
	public func adjust(text: string) -> string { return text + "!"; }
	public func current() -> int32 { return core.counter; }
}
]=])
file(WRITE "${work}/libs/parts/right.x" [=[
import "../shared.xmod", type=module as core;
import "std.async" as tasks;
var next = core.next();
public func async read() -> int32 {
	yield;
	if ((await tasks.readText("linked-input.txt")) == "linked module") { return next; }
	return 0;
}
]=])
file(WRITE "${work}/linked-input.txt" "linked module")
file(WRITE "${work}/app.x" [=[
import "./libs/parts/left.xmod", type=module as left;
import "./libs/parts/right.xmod", type=module as right;
import "./libs/shared.xmod", type=module as core;
import "./libs/shared.xmod", type=module as same;
var next = core.next();
func main() -> int32 {
	var callback: func(int32) -> int32 = left.ops.adjust;
	if (left.ops.adjust("x") != "x!") { return 0; }
	core.counter += 1;
	if (same.counter != next + 1 || left.ops.current() != same.counter) { return 0; }
	return callback(1) + (await right.read()) - next + core.settings.adjustment;
}
]=])
expect_command(0 "" "^$" "${XC}" --library libs/shared.x)
expect_command(0 "" "^$" "${XC}" --library libs/parts/left.x)
expect_command(0 "" "^$" "${XC}" --library libs/parts/right.x)
expect_command(0 "" "^$" "${XC}" app.x -o run/app.xmod)
file(COPY "${work}/libs/shared.xmod" DESTINATION "${work}/run/libs")
file(COPY "${work}/libs/parts/left.xmod" "${work}/libs/parts/right.xmod" DESTINATION "${work}/run/libs/parts")
expect_command(42 "library initialized\n" "^$" "${X}" run run/app.xmod)

file(WRITE "${work}/private.x" [=[
import "./libs/shared.xmod", type=module as core;
func main() -> int32 { return core.internal(); }
]=])
expect_command(1 "" "unknown library function 'core.internal'" "${XC}" --check private.x)
expect_command(1 "" "output path refers to an imported library module" "${XC}" app.x -o libs/shared.xmod)

file(WRITE "${work}/const_global.x" [=[
import "./libs/shared.xmod", type=module as core;
func main() { core.settings.adjustment = 0; }
]=])
expect_command(1 "" "assignment target must be a mutable" "${XC}" --check const_global.x)

file(WRITE "${work}/bad_library.x" "import \"./run/app.xmod\", type=module as app; func main() {}")
expect_command(1 "" "expected an xlang library module" "${XC}" --check bad_library.x)

file(COPY "${work}/run/app.xmod" DESTINATION "${work}/missing")
expect_command(1 "" "cannot link module 'libs/parts/left.xmod'" "${X}" run missing/app.xmod)

file(WRITE "${work}/replacement.x" "public func read() -> int32 { return 38; }")
expect_command(0 "" "^$" "${XC}" --library replacement.x -o run/libs/parts/right.xmod)
expect_command(1 "" "no compatible export for 'read'" "${X}" run run/app.xmod)

file(WRITE "${work}/global_app.x" [=[
import "./libs/shared.xmod", type=module as core;
func main() -> int32 { return core.counter; }
]=])
expect_command(0 "" "^$" "${XC}" global_app.x -o global_change/app.xmod)
file(WRITE "${work}/global_replacement.x" "public var const counter = 36;")
expect_command(0 "" "^$" "${XC}" --library global_replacement.x -o global_change/libs/shared.xmod)
expect_command(1 "" "no compatible global export for 'counter'" "${X}" run global_change/app.xmod)

file(WRITE "${work}/cycle_a.x" "public func a() {}")
file(WRITE "${work}/cycle_b.x" "import \"./cycle_a.xmod\", type=module as dependency; public func b() {}")
expect_command(0 "" "^$" "${XC}" --library cycle_a.x)
expect_command(0 "" "^$" "${XC}" --library cycle_b.x)
file(WRITE "${work}/cycle_a.x" "import \"./cycle_b.xmod\", type=module as dependency; public func a() {}")
expect_command(0 "" "^$" "${XC}" --library cycle_a.x)
file(WRITE "${work}/cycle_app.x" "import \"./cycle_a.xmod\", type=module as dependency; func main() {}")
expect_command(0 "" "^$" "${XC}" cycle_app.x)
expect_command(1 "" "cyclic xlang module import" "${X}" run cycle_app.xmod)
