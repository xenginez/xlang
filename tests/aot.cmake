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
	if(NOT code STREQUAL expected_code OR NOT error MATCHES "${expected_error}" OR
		(DEFINED expected_output AND NOT output STREQUAL expected_output))
		message(FATAL_ERROR "Command failed: ${ARGN}\nExit: ${code}\nOutput: ${output}\nError: ${error}")
	endif()
endfunction()

file(WRITE "${work}/math.x" [=[
var calls: int32 = 0;
public var const ready: bool = true;
public var const bias: int32 = 6;

public func next() -> int32 { calls += 1; return calls; }

public func fib(n: int32) -> int32 {
	if (n < 2) { return n; }
	return fib(n - 1) + fib(n - 2);
}
]=])
file(WRITE "${work}/program.x" [=[
import "./math.x" as math;
var first: int32 = math.next();
func main() -> int32 {
	if (!math.ready || first != 1 || math.next() != 2 || math.next() != 3) { return 2; }
	var sum = 0;
	foreach (i : 0..6) { sum += i; }
	return math.fib(8) + sum + math.bias;
}
]=])
file(WRITE "${work}/failure.x" [=[
func divide(n: int32) -> int32 { return 42 / n; }
func main() -> int32 { return divide(0); }
]=])
file(WRITE "${work}/binary-dependency.x" [=[
import "./math.xmod", type=module as math;
public func answer() -> int32 {
	if (!math.ready || math.next() != 1 || math.next() != 2) { return 2; }
	return math.fib(8) + math.bias + 15;
}
]=])
file(WRITE "${work}/binary.x" [=[
import "./binary-dependency.xmod", type=module as dependency;
func main() -> int32 { return dependency.answer(); }
]=])
file(WRITE "${work}/floating.x" [=[
var scale: float64 = 1.25;
func apply(input: float32) -> float64 { return cast<float64>(input) * scale; }
func product(a: uint64, b: uint64) -> uint64 { return a * b; }
func half(value: float64) -> float16 { return cast<float16>(value); }
func main() -> int32 {
	var zero: float32 = 0.0;
	if (zero != -zero || apply(34.0) != 42.5 || product(9223372036854775807, 2) != 18446744073709551614) { return 2; }
	if (half(1.00048828125) != 1.0) { return 3; }
	return cast<int32>(apply(34.0));
}
]=])
file(WRITE "${work}/uninitialized.x" [=[
var first: int32 = readSecond();
var second: int32 = 42;
func readSecond() -> int32 { return second; }
func main() -> int32 { return first; }
]=])
file(WRITE "${work}/unsupported.x" [=[
func main() -> int32 {
	if (typeof(42) == "int32") { return 42; }
	return 0;
}
]=])
file(WRITE "${work}/arrays.x" [=[
var shared = [0, 0];
var initialAlias = shared;
func update(values: int32[]) -> int32[] { values[1] = 42; return values; }
func main() -> int32 {
	var values = [1, 2];
	var alias = update(values);
	var flags = new bool[](3);
	var reals: float64[] = [0.5, -0.25];
	if (values != alias || len(flags) != 3 || flags[2] || reals[1] != -0.25) { return 2; }
	var empty: uint64[] = [];
	if (len(empty) != 0 || empty == new uint64[](0)) { return 3; }
	var labels = new string[](2);
	if (labels[0] != "") { return 6; }
	labels[0] = "标签" + "一";
	labels[1] = labels[0];
	labels[0] += "修改";
	if (labels[0] != "标签一修改" || labels[1] != "标签一") { return 7; }
	for (var i = 0; i < 200; i++) {
		var temporary = new int32[](8192);
		temporary[8191] = i;
		if (temporary[8191] != i) { return 4; }
	}
	shared = values;
	if (shared != alias || shared == initialAlias || initialAlias[1] != 0) { return 5; }
	return shared[1];
}
]=])
file(WRITE "${work}/array-failure.x" [=[
func main() -> int32 { var items = [42]; return items[-1]; }
]=])
file(WRITE "${work}/closures.x" [=[
using Operation = func(bool) -> int32;
func plain(again: bool) -> int32 { if (again) { return 1; } return 2; }
func make() -> Operation[] {
	var table = new Operation[](1);
	var answer: Operation = func([table], again: bool) -> int32 {
		if (again) { return table[0](false); }
		return 42;
	};
	table[0] = answer;
	return table;
}
func invoke(operation: Operation, flag: bool) -> int32 { return operation(flag); }
func releaseChain() -> int32 {
	var head: Operation = plain;
	for (var i = 0; i < 50000; i++) {
		var previous = head;
		head = func([previous], flag: bool) -> int32 {
			if (flag) { return previous(false); }
			return 42;
		};
	}
	return head(false);
}
func main() -> int32 {
	var simple: Operation = plain;
	if (invoke(simple, false) != 2) { return 3; }
	var operations = make();
	var answer = operations[0];
	if (answer == simple || answer != operations[0]) { return 4; }
	if (invoke(answer, true) != 42) { return 5; }
	return releaseChain();
}
]=])
file(WRITE "${work}/aggregates.x" [=[
struct Entry { label: string; data: int32[][]; }
struct Batch { entry: Entry; enabled: bool; }
var row = [40];
var matrix = [row, row];
var shared = [Batch(Entry("原始", matrix), true)];
func create(input: int32[][]) -> Batch {
	var other = new int32[][](2);
	other[0] = input[0];
	other[1] = input[1];
	other[0][0] += 2;
	var result = Batch(Entry("更" + "新", other), true);
	shared[0] = result;
	return result;
}
func main() -> int32 {
	var result = create(matrix);
	if (result != shared[0] || result != Batch(Entry("更新", result.entry.data), true)) { return 2; }
	if (result == Batch(Entry("更新", matrix), true)) { return 3; }
	if (result == Batch(Entry("原始", result.entry.data), true)) { return 6; }
	if (result.entry.data[0] != result.entry.data[1] || matrix[1][0] != 42) { return 4; }
	var entry = result.entry;
	entry.label = "副本";
	if (result.entry.label != "更新" || entry.label != "副本") { return 5; }
	return result.entry.data[1][0];
}
]=])
file(WRITE "${work}/objects.x" [=[
interface Reader { func read() -> int32; }
class Base : Reader {
	public var text: string;
	public var next: Base;
	public var number: int32;
	public var const increment: int32 = 2;
	construct(number: int32) { this.number = number; }
	public func virtual read() -> int32 { return this.number; }
}
class Derived : Base {
	construct(number: int32) { super(number); }
	public func override read() -> int32 { return base.read() + this.increment; }
}
class Other : Base { construct(number: int32) { super(number); } }
func throughBase(value: Base) -> int32 { return value.read(); }
func throughInterface(value: Reader) -> int32 { return value.read(); }
func main() -> int32 {
	var plain = new Base(2);
	var special: Base = new Derived(40);
	var values = new Base[](3);
	if (values[2] != null || special.next != null || special.text != "") { return 2; }
	values[0] = special;
	values[1] = plain;
	if (throughBase(values[1]) != 2 || throughBase(values[0]) != 42) { return 3; }
	if (!(special is Derived) || special as Other != null || cast<Derived>(special) != special) { return 4; }
	var dynamicReader: Reader = special;
	special.next = plain;
	plain.next = special;
	if (special.next.next != special || values[0] == values[1]) { return 5; }
	return throughInterface(dynamicReader);
}
]=])
file(WRITE "${work}/exceptions.x" [=[
var trace = "";
enum Reason { Other, Failure }
func fail(flag: bool) -> int32 {
	defer { trace += "cleanup "; }
	if (flag) { throw Reason.Failure; }
	return 40;
}
func main() -> int32 {
	var number = 0;
	try {
		fail(true);
		return 2;
	} catch (value: int32) {
		return 3;
	} catch (error: Reason) {
		if (error != Reason.Failure || trace != "cleanup ") { return 4; }
		number = fail(false);
	} finally {
		trace += "finally";
	}
	if (trace != "cleanup cleanup finally") { return 5; }
	try {
		defer { throw "replacement"; }
		throw "original";
	} catch (error: string) {
		if (error != "replacement") { return 6; }
	}
	return number + 2;
}
]=])
file(WRITE "${work}/coroutines.x" [=[
import "std.async" as tasks;
var sequence = 0;
func async first() -> int32 {
	sequence = sequence * 10 + 1;
	yield;
	sequence = sequence * 10 + 3;
	return 20;
}
func async second(data: int32[]) -> int32 {
	sequence = sequence * 10 + 2;
	data[0] += 2;
	await tasks.sleep(1);
	sequence = sequence * 10 + 4;
	return data[0];
}
func async main() -> int32 {
	var data = [20];
	var one = first();
	var two = second(data);
	var firstValue = await one;
	var secondValue = await two;
	if (sequence != 1234 || data[0] != 22 || await one != firstValue) { return 1; }
	return firstValue + secondValue;
}
]=])
file(WRITE "${work}/tuples.x" [=[
struct Point { x: int32; label: string; offset: float64; }
var origin = Point(40, "起" + "点", -0.0);
func summarize(point: Point) -> int32, string, bool {
	point.x += 2;
	return point.x, point.label, point.offset == 0.0;
}
func main() -> int32 {
	var result = summarize(origin);
	if (result != (42, "起点", true) || origin.x != 40) { return 1; }
	var n = 0;
	var label = "";
	var valid = false;
	tuple(n, label, valid) = result;
	if (!valid || label != "起点") { return 2; }
	var negative: float64 = -0.0;
	if ((negative, "same") != (0.0, "same")) { return 3; }
	return n;
}
]=])
file(WRITE "${work}/strings.x" [=[
import "std.io" as io;
var text = "中文";
func echo(value: string) -> string { return value; }
func join(a: string, b: string) -> string { return a + b; }
func main() -> int32 {
	if (echo(text) != "中文" || echo("") != "" || echo(text) == "中英") { return 2; }
	text = join(echo("更"), "新");
	var i = 0;
	while (i < 1000000) {
		text = join("使累计分配量超过", "每次调用的字符串容量");
		i += 1;
	}
	if (text != "使累计分配量超过每次调用的字符串容量") { return 4; }
	text = join("更", join("", echo("新")));
	if (text != "更新") { return 3; }
	io.print(text);
	io.println("完成");
	return 42;
}
]=])

if(WIN32)
	set(object_ext obj)
else()
	set(object_ext o)
endif()
run(0 "^$" "${XC}" --aot program.x)
run(0 "^$" "${XC}" --library math.x)
run(0 "^$" "${XC}" --library binary-dependency.x)
run(1 "output path refers to an imported library module" "${XC}" --aot binary.x -o math.xmod)
run(0 "^$" "${XC}" --aot binary.x)
run(0 "^$" "${XC}" --aot floating.x)
run(0 "^$" "${XC}" --aot strings.x)
run(0 "^$" "${XC}" --aot arrays.x)
run(0 "^$" "${XC}" --aot array-failure.x)
run(0 "^$" "${XC}" --aot closures.x)
run(0 "^$" "${XC}" --aot aggregates.x)
run(0 "^$" "${XC}" --aot objects.x)
run(0 "^$" "${XC}" --aot exceptions.x)
run(0 "^$" "${XC}" --aot coroutines.x)
run(0 "^$" "${XC}" --aot "${CMAKE_CURRENT_LIST_DIR}/native_async_methods.x" -o "async-methods.${object_ext}")
run(0 "^$" "${XC}" --aot "${CMAKE_CURRENT_LIST_DIR}/native_generators.x" -o "generators.${object_ext}")
run(0 "^$" "${XC}" --aot "${CMAKE_CURRENT_LIST_DIR}/native_math.x" -o "native-math.${object_ext}")
run(0 "^$" "${XC}" --aot "${CMAKE_CURRENT_LIST_DIR}/native_thread_local.x" -o "thread-local.${object_ext}")

file(WRITE "${work}/project/lib.x" "var thread_local number = 40; public func result() -> int32 { return number + 2; }")
file(WRITE "${work}/project/lib.xproj" [=[
[project]
name = "native-library"
version = "1.2.0"
sources = "."
root = "lib.x"
[build]
type = "library"
output = "out/native-library.xmod"
]=])
file(WRITE "${work}/project/main.x" [=[
import "answer", type=package as answer;
namespace app { func start() -> int32 { return answer.result(); } }
]=])
file(WRITE "${work}/project/app.xproj" [=[
[project]
name = "native-project"
sources = "."
root = "main.x"
entry = "app.start"
[build]
type = "module"
output = "../native-project.xmod"
[dependencies]
answer = { path = "lib.xproj", version = ">=1.0.0,<2.0.0" }
]=])
run(0 "^$" "${XB}" build --aot project/app.xproj)
run(1 "native project builds require an executable project" "${XB}" build --aot project/lib.xproj)
if(EXISTS "${work}/native-project.xmod" OR EXISTS "${work}/project/out/native-library.xmod")
	message(FATAL_ERROR "The native project build wrote intermediate bytecode modules")
endif()

cmake_host_system_information(RESULT host_arch QUERY OS_PLATFORM)
string(TOLOWER "${host_arch}" host_arch)
if(host_arch MATCHES "^(amd64|x86_64)$")
	set(target_arch x86_64)
	set(coff_magic 6486)
elseif(host_arch MATCHES "^(arm64|aarch64)$")
	set(target_arch aarch64)
	set(coff_magic 64aa)
endif()
if(DEFINED target_arch)
	if(CMAKE_HOST_WIN32)
		set(target_platform linux)
		set(target_triple "${target_arch}-unknown-linux-gnu")
		set(target_ext o)
		set(target_magic 7f454c4602)
	else()
		set(target_platform windows)
		set(target_triple "${target_arch}-pc-windows-msvc")
		set(target_ext obj)
		set(target_magic "${coff_magic}")
	endif()
	file(WRITE "${work}/project/target-library.x" "public func answer() -> int32 { return 42; }")
	file(WRITE "${work}/project/target.x"
		"import \"./target-library.x\", platform=${target_platform} as lib; func main() -> int32 { return lib.answer(); }")
	file(WRITE "${work}/project/cross.xproj" [=[
[project]
name = "cross-project"
sources = "."
root = "target.x"
[build]
type = "module"
output = "../cross-project.xmod"
]=])
	run(0 "^$" "${XC}" --aot --target "${target_triple}" project/target.x)
	run(0 "^$" "${XB}" build --aot --target "${target_triple}" project/cross.xproj)
	foreach(cross_result IN ITEMS "project/target" cross-project)
		file(READ "${work}/${cross_result}.${target_ext}" object_magic LIMIT 5 HEX)
		if(NOT object_magic MATCHES "^${target_magic}")
			message(FATAL_ERROR "Unexpected object format for ${cross_result}: ${object_magic}")
		endif()
	endforeach()
endif()
run(1 "unsupported native target architecture" "${XC}" --aot --target wasm32-unknown-unknown program.x -o invalid-target.o)
if(EXISTS "${work}/invalid-target.o")
	message(FATAL_ERROR "An invalid target produced a native object")
endif()

run(0 "^$" "${XC}" --aot tuples.x)
run(0 "^$" "${XC}" --aot failure.x)
run(0 "^$" "${XC}" --aot uninitialized.x)
run(1 "unsupported native bytecode" "${XC}" --aot unsupported.x)
if(EXISTS "${work}/unsupported.${object_ext}")
	message(FATAL_ERROR "An unsupported program produced a native object")
endif()

set(link_project [=[
cmake_minimum_required(VERSION 3.14)
project(xlang_native_fixture C CXX)
find_package(Threads REQUIRED)
foreach(name IN ITEMS program binary floating strings arrays array-failure aggregates closures objects exceptions coroutines async-methods generators native-math thread-local native-project tuples failure uninitialized)
	set_source_files_properties("${name}.@object_ext@" PROPERTIES EXTERNAL_OBJECT TRUE)
	add_executable(${name} "${name}.@object_ext@")
	set_target_properties(${name} PROPERTIES LINKER_LANGUAGE C)
	file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/${name}-$<CONFIG>.txt" CONTENT "$<TARGET_FILE:${name}>")
endforeach()
if(UNIX)
	target_link_libraries(native-math PRIVATE m)
endif()
foreach(name IN ITEMS coroutines async-methods generators thread-local)
	set_target_properties(${name} PROPERTIES LINKER_LANGUAGE CXX)
	target_link_libraries(${name} PRIVATE "@NATIVE_TASKS@" Threads::Threads)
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
file(READ "${work}/linked/binary-${CONFIG}.txt" binary)
file(READ "${work}/linked/floating-${CONFIG}.txt" floating)
file(READ "${work}/linked/strings-${CONFIG}.txt" strings)
file(READ "${work}/linked/arrays-${CONFIG}.txt" arrays)
file(READ "${work}/linked/array-failure-${CONFIG}.txt" array_failure)
file(READ "${work}/linked/aggregates-${CONFIG}.txt" aggregates)
file(READ "${work}/linked/closures-${CONFIG}.txt" closures)
file(READ "${work}/linked/objects-${CONFIG}.txt" objects)
file(READ "${work}/linked/exceptions-${CONFIG}.txt" exceptions)
file(READ "${work}/linked/coroutines-${CONFIG}.txt" coroutines)
file(READ "${work}/linked/async-methods-${CONFIG}.txt" async_methods)
file(READ "${work}/linked/generators-${CONFIG}.txt" generators)
file(READ "${work}/linked/native-math-${CONFIG}.txt" native_math)
file(READ "${work}/linked/thread-local-${CONFIG}.txt" thread_local)
file(READ "${work}/linked/native-project-${CONFIG}.txt" native_project)
file(READ "${work}/linked/tuples-${CONFIG}.txt" tuples)
file(READ "${work}/linked/failure-${CONFIG}.txt" failure)
file(READ "${work}/linked/uninitialized-${CONFIG}.txt" uninitialized)
run(42 "^$" "${program}")
run(42 "^$" "${binary}")
run(42 "^$" "${floating}")
set(expected_output "更新完成\n")
run(42 "^$" "${strings}")
unset(expected_output)
run(42 "^$" "${arrays}")
run(1 "^$" "${array_failure}")
run(42 "^$" "${aggregates}")
run(42 "^$" "${closures}")
run(42 "^$" "${objects}")
run(42 "^$" "${exceptions}")
run(42 "^$" "${coroutines}")
run(42 "^$" "${async_methods}")
run(42 "^$" "${generators}")
run(42 "^$" "${native_math}")
run(42 "^$" "${thread_local}")
run(42 "^$" "${native_project}")
run(42 "^$" "${tuples}")
run(1 "^$" "${failure}")
run(1 "^$" "${uninitialized}")
