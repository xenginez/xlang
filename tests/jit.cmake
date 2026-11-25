set(work "${CMAKE_CURRENT_BINARY_DIR}/jit")
file(MAKE_DIRECTORY "${work}")

function(expect_command expected_code expected_output expected_error)
	if(NOT DEFINED command_timeout)
		set(command_timeout 10)
	endif()
	execute_process(
		COMMAND ${ARGN}
		WORKING_DIRECTORY "${work}"
		RESULT_VARIABLE code
		OUTPUT_VARIABLE output
		ERROR_VARIABLE error
		ENCODING UTF-8
		TIMEOUT "${command_timeout}"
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

file(WRITE "${work}/calls.x" [=[
func even(n: int32) -> bool {
	if (n == 0) { return true; }
	return odd(n - 1);
}
func odd(n: int32) -> bool {
	if (n == 0) { return false; }
	return even(n - 1);
}
func sum(n: int32) -> int32 {
	if (n <= 1) { return n; }
	return n + sum(n - 1);
}
func main() -> int32 {
	if (!even(8) || !odd(7)) { return 1; }
	return sum(8) + 6;
}
]=])
expect_command(0 "" "^$" "${XC}" calls.x)
expect_command(42 "" "^$" "${X}" run --jit-only calls.xmod)

file(WRITE "${work}/depth.x" [=[
func descend(n: int32) -> int32 {
	if (n == 0) { return 42; }
	return descend(n - 1);
}
func main() -> int32 { return descend(200); }
]=])
expect_command(0 "" "^$" "${XC}" depth.x)
expect_command(42 "" "^$" "${X}" run --jit depth.xmod)
expect_command(1 "" "native call stack limit exceeded" "${X}" run --jit-only depth.xmod)

file(WRITE "${work}/fallback.x" [=[
func main() -> int32 {
	if (typeof(42) == "int32") { return 42; }
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" fallback.x)
expect_command(42 "" "^$" "${X}" run --jit fallback.xmod)
expect_command(1 "" "entry function is not supported by LLVM JIT" "${X}" run --jit-only fallback.xmod)

file(WRITE "${work}/arrays.x" [=[
func bytes() -> byte[] { return [0, 255]; }
func touch(data: byte[]) { data[1] = 42; }
func main() -> int32 {
	var data = bytes();
	var alias = data;
	touch(alias);
	if (len(data) != 2 || data[0] != 0 || alias != data) { return 1; }
	var reals = new float32[](10);
	reals[3] = 6.25;
	if (reals[3] != 6.25 || reals[4] != 0.0) { return 2; }
	return cast<int32>(data[1]);
}
]=])
expect_command(0 "" "^$" "${XC}" arrays.x)
expect_command(42 "" "^$" "${X}" run arrays.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only arrays.xmod)

file(WRITE "${work}/array-boundary.x" [=[
var shared = [40, 0];
var messages = ["已有" + "字符串", ""];
func update(first: int32[], second: int32[]) -> int32[] {
	first[0] += 1;
	if (first != second || shared != second) { return []; }
	shared[0] += 1;
	return second;
}
func create() -> int32[] {
	shared = [0];
	return shared;
}
func descend(values: int32[], depth: int32) {
	values[0]++;
	if (depth > 0) { descend(values, depth - 1); }
}
func rename(input: string[], alias: string[]) -> string[] {
	input[0] += "后缀";
	if (alias[0] != "已有字符串后缀" || alias != messages) { return []; }
	alias[1] = "独立" + "内容";
	return input;
}
func copyMessages() -> string[] {
	var result = new string[](3);
	result[0] = messages[0] + "。";
	result[1] = messages[1];
	return result;
}
func buildMany() -> string[] {
	var result = new string[](500);
	var current = "";
	for (var i = 0; i < len(result); i++) {
		current += "x";
		result[i] = current;
	}
	return result;
}
func main() -> int32 {
	if (typeof(1) != "int32") { return 1; }
	var original = shared;
	if (update(original, original) != original || original[0] != 42) { return 2; }
	var fresh = create();
	if (fresh != shared || fresh == original || original[0] != 42) { return 3; }
	descend(fresh, 200);
	if (shared[0] != 201) { return 4; }
	if (rename(messages, messages) != messages || messages[0] != "已有字符串后缀" || messages[1] != "独立内容") { return 5; }
	var copy = copyMessages();
	if (copy == messages || copy[0] != "已有字符串后缀。" || copy[1] != "独立内容" || copy[2] != "") { return 6; }
	var packed = buildMany();
	if (len(packed) != 500 || packed[0] != "x" || packed[250] == "" || packed[499] == packed[498]) { return 7; }
	return original[0];
}
]=])
expect_command(0 "" "^$" "${XC}" array-boundary.x)
expect_command(42 "" "^$" "${X}" run array-boundary.xmod)
expect_command(42 "" "^$" "${X}" run --jit array-boundary.xmod)

file(WRITE "${work}/tuples.x" [=[
struct Record { name: string; count: int32; enabled: bool; }
var total = Record("来" + "源", 40, true);
func equivalent(left: Record, right: Record) -> bool { return left == right; }
func advance(input: Record) -> Record {
	input.count += 2;
	input.name += "更新";
	return input;
}
func summarize(input: Record) -> int32, string, bool { return input.count, input.name, input.enabled; }
func main() -> int32 {
	var revised = advance(total);
	if (total.count != 40 || equivalent(revised, total) || !equivalent(revised, Record("来源更新", 42, true))) { return 1; }
	var result = summarize(revised);
	if (result != (42, "来源更新", true)) { return 2; }
	return revised.count;
}
]=])
expect_command(0 "" "^$" "${XC}" tuples.x)
expect_command(42 "" "^$" "${X}" run tuples.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only tuples.xmod)

file(WRITE "${work}/tuple-boundary.x" [=[
struct Record { name: string; count: int32; }
var record = Record("旧" + "值", 40);
func same(left: Record, right: Record) -> bool { return left == right; }
func advance(input: Record) -> Record {
	input.name += "更新";
	input.count += 2;
	record = input;
	return record;
}
func main() -> int32 {
	if (typeof(1) != "int32") { return 2; }
	var old = record;
	var newRecord = advance(old);
	if (old.name != "旧值" || !same(newRecord, record) || newRecord.name != "旧值更新") { return 0; }
	return record.count;
}
]=])
expect_command(0 "" "^$" "${XC}" tuple-boundary.x)
expect_command(42 "" "^$" "${X}" run --jit tuple-boundary.xmod)

file(WRITE "${work}/aggregate-boundary.x" [=[
struct Leaf { label: string; values: int32[]; }
struct Report { first: Leaf; second: Leaf; matrix: int32[][]; }
var row = [39];
var published = [row, row];
var reports = [Report(Leaf("start", row), Leaf("start", row), published)];

func equalAt(input: Report[]) -> bool { return input[0].first == input[0].second; }
func update(input: int32[][], alias: int32[][]) -> Report {
	input[0][0] += 1;
	var fresh = [41];
	input[0] = fresh;
	var leaf = Leaf("re" + "port", fresh);
	reports[0] = Report(leaf, Leaf("report", fresh), alias);
	return reports[0];
}
func descend(input: int32[][], count: int32) {
	input[0][0] += 1;
	if (count > 0) { descend(input, count - 1); }
}
func replace(input: int32[][]) {
	input[0] = [42];
}
func vacant() -> int32[][] { return new int32[][](1); }
func main() -> int32 {
	if (typeof(1) != "int32" || !equalAt(reports)) { return 2; }
	var old = reports[0];
	var updated = update(published, published);
	if (row[0] != 40 || old.first.label != "start" || old.first.values != row) { return 3; }
	if (updated != reports[0] || updated.first != updated.second || updated.first.label != "report") { return 4; }
	if (updated.first.values != published[0] || updated.matrix != published || published[1] != row) { return 5; }
	if (updated.first == Leaf("report", [41])) { return 6; }
	var temporary = vacant();
	replace(temporary);
	if (temporary[0][0] != 42) { return 7; }
	descend(published, 200);
	if (updated.second.values[0] != 242 || row[0] != 40) { return 8; }
	return temporary[0][0];
}
]=])
expect_command(0 "" "^$" "${XC}" aggregate-boundary.x)
expect_command(42 "" "^$" "${X}" run aggregate-boundary.xmod)
expect_command(42 "" "^$" "${X}" run --jit aggregate-boundary.xmod)
expect_command(1 "" "entry function is not supported by LLVM JIT" "${X}" run --jit-only aggregate-boundary.xmod)

set(declarations "struct Level0 { label: string; }\n")
set(construction "var left0 = Level0(\"same\");\nvar right0 = Level0(\"sa\" + \"me\");\n")
foreach(level RANGE 1 10)
	math(EXPR prior "${level} - 1")
	string(APPEND declarations "struct Level${level} { a: Level${prior}; b: Level${prior}; c: Level${prior}; d: Level${prior}; }\n")
	string(APPEND construction "var left${level} = Level${level}(left${prior}, left${prior}, left${prior}, left${prior});\n")
	string(APPEND construction "var right${level} = Level${level}(right${prior}, right${prior}, right${prior}, right${prior});\n")
endforeach()
file(WRITE "${work}/shared-tuple-comparison.x" "${declarations}
func main() -> int32 {
	${construction}
	var rows = [[left10, right10]];
	if (rows[0][0] != rows[0][1]) { return 2; }
	return 42;
}")
expect_command(0 "" "^$" "${XC}" shared-tuple-comparison.x)
set(command_timeout 30)
expect_command(42 "" "^$" "${X}" run --jit-only shared-tuple-comparison.xmod)
unset(command_timeout)

set(closure_fixture [=[
using Operation = func(bool) -> int32;
func plain(flag: bool) -> int32 { if (flag) { return 1; } return 2; }
func make() -> Operation[] {
	var table = new Operation[](2);
	var answer: Operation = func([table], flag: bool) -> int32 {
		if (flag) { return table[1](false); }
		return 41;
	};
	table[0] = answer;
	table[1] = func([answer], flag: bool) -> int32 { return answer(flag) + 1; };
	return table;
}
func identity(table: Operation[]) -> Operation[] { return table; }
func invoke(operation: Operation) -> int32 { return operation(true); }
func main() -> int32 {
	@boundary_check@
	var simple: Operation = plain;
	if (invoke(simple) != 1) { return 2; }
	var table = make();
	if (identity(table) != table || table[0] == table[1] || table[1] == simple) { return 3; }
	return invoke(table[0]);
}
]=])
set(boundary_check "")
string(CONFIGURE "${closure_fixture}" closures @ONLY)
file(WRITE "${work}/closures.x" "${closures}")
expect_command(0 "" "^$" "${XC}" closures.x)
expect_command(42 "" "^$" "${X}" run closures.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only closures.xmod)
set(boundary_check "if (typeof(1) != \"int32\") { return 4; }")
string(CONFIGURE "${closure_fixture}" closures @ONLY)
file(WRITE "${work}/closure-boundary.x" "${closures}")
expect_command(0 "" "^$" "${XC}" closure-boundary.x)
expect_command(42 "" "^$" "${X}" run --jit closure-boundary.xmod)
expect_command(1 "" "entry function is not supported by LLVM JIT" "${X}" run --jit-only closure-boundary.xmod)

set(object_fixture [=[
interface View { func score() -> int32; }
class Node : View {
	public var value: int32;
	public var label: string;
	public var next: Node;
	construct(value: int32) { this.value = value; }
	public func virtual score() -> int32 { return this.value; }
}
class Bonus : Node {
	construct(value: int32) { super(value); }
	public func override score() -> int32 { return base.score() + 1; }
}
func update(node: Node, alias: Node) -> Node {
	if (node != alias) { return null; }
	var child = new Bonus(41);
	node.next = child;
	node.label = "up" + "dated";
	child.next = node;
	return node;
}
func score(view: View) -> int32 { return view.score(); }
func main() -> int32 {
	@boundary_check@
	var original = new Node(1);
	var result = update(original, original);
	if (result != original || result.next.next != original || original.label != "updated") { return 3; }
	var child: View = result.next;
	return score(child);
}
]=])
set(boundary_check "")
string(CONFIGURE "${object_fixture}" objects @ONLY)
file(WRITE "${work}/objects.x" "${objects}")
expect_command(0 "" "^$" "${XC}" objects.x)
expect_command(42 "" "^$" "${X}" run objects.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only objects.xmod)
set(boundary_check "if (typeof(1) != \"int32\") { return 4; }")
string(CONFIGURE "${object_fixture}" objects @ONLY)
file(WRITE "${work}/object-boundary.x" "${objects}")
expect_command(0 "" "^$" "${XC}" object-boundary.x)
expect_command(42 "" "^$" "${X}" run --jit object-boundary.xmod)

set(exception_fixture [=[
import "std.io" as io;
interface Tagged { func value() -> int32; }
class Failure : Tagged {
	public func value() -> int32 { return 41; }
}
var cleanup = "";
func fail(data: int32[]) {
	defer { cleanup += "deferred"; }
	data[0] += 1;
	io.println("throw");
	throw new Failure();
}
func main() -> int32 {
	@boundary_check@
	var data = [0];
	try {
		fail(data);
		return 2;
	} catch (error: string) {
		return 3;
	} catch (error: Tagged) {
		if (cleanup != "deferred" || data[0] != 1) { return 4; }
		return error.value() + data[0];
	} finally {
		io.println("finally");
	}
}
]=])
set(boundary_check "")
string(CONFIGURE "${exception_fixture}" exceptions @ONLY)
file(WRITE "${work}/exceptions.x" "${exceptions}")
expect_command(0 "" "^$" "${XC}" exceptions.x)
expect_command(42 "throw\nfinally\n" "^$" "${X}" run exceptions.xmod)
expect_command(42 "throw\nfinally\n" "^$" "${X}" run --jit-only exceptions.xmod)
set(boundary_check "if (typeof(1) != \"int32\") { return 4; }")
string(CONFIGURE "${exception_fixture}" exceptions @ONLY)
file(WRITE "${work}/exception-boundary.x" "${exceptions}")
expect_command(0 "" "^$" "${XC}" exception-boundary.x)
expect_command(42 "throw\nfinally\n" "^$" "${X}" run --jit exception-boundary.xmod)

file(WRITE "${work}/coroutines.x" [=[
import "std.async" as tasks;
var sequence = "";
func async first() -> int32 {
	defer { sequence += "defer"; }
	sequence += "first ";
	yield;
	throw "task failed";
}
func async second() -> int32 {
	sequence += "second ";
	await tasks.sleep(1);
	sequence += " timer";
	return 42;
}
func async main() -> int32 {
	var a = first();
	var b = second();
	try {
		await a;
		return 1;
	} catch (error: string) {
		if (error != "task failed") { return 2; }
	}
	var result = await b;
	if (sequence != "first second defer timer" || await b != result) { return 3; }
	return result;
}
]=])
expect_command(0 "" "^$" "${XC}" coroutines.x)
expect_command(42 "" "^$" "${X}" run coroutines.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only coroutines.xmod)

expect_command(0 "" "^$" "${XC}" "${CMAKE_CURRENT_LIST_DIR}/native_async_methods.x" -o async-methods.xmod)
expect_command(42 "" "^$" "${X}" run async-methods.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only async-methods.xmod)

expect_command(0 "" "^$" "${XC}" "${CMAKE_CURRENT_LIST_DIR}/native_generators.x" -o generators.xmod)
expect_command(42 "" "^$" "${X}" run generators.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only generators.xmod)

expect_command(0 "" "^$" "${XC}" "${CMAKE_CURRENT_LIST_DIR}/native_math.x" -o native-math.xmod)
expect_command(42 "" "^$" "${X}" run native-math.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only native-math.xmod)

expect_command(0 "" "^$" "${XC}" "${CMAKE_CURRENT_LIST_DIR}/native_thread_local.x" -o thread-local.xmod)
expect_command(42 "" "^$" "${X}" run thread-local.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only thread-local.xmod)

file(WRITE "${work}/unobserved-task.x" [=[
func async fail() { throw "background"; }
func main() { fail(); }
]=])
expect_command(0 "" "^$" "${XC}" unobserved-task.x)
expect_command(1 "" "uncaught task exception: background" "${X}" run --jit-only unobserved-task.xmod)

file(WRITE "${work}/task-deadlock.x" [=[
var operations = new task<void>[](2);
func async first() { await operations[1]; }
func async second() { await operations[0]; }
func main() {
	operations[0] = first();
	operations[1] = second();
	await operations[0];
}
]=])
expect_command(0 "" "^$" "${XC}" task-deadlock.x)
expect_command(1 "" "task deadlock" "${X}" run --jit-only task-deadlock.xmod)

file(WRITE "${work}/strings.x" [=[
import "std.io" as io;
var selection = "";
var copy = "";
func choose(value: string, replace: bool) -> string {
	if (replace) { return "中" + "文"; }
	return value;
}
func remember(value: string) -> string {
	copy = value;
	return copy;
}
func main() -> int32 {
	selection = choose("", false);
	if (selection != "" || choose(selection, true) != "中文" || choose("中文", false) == "中英") { return 2; }
	selection = remember(choose("", true) + "\n");
	if (selection != "中文\n" || copy != selection || copy == "中文") { return 3; }
	io.print("native ");
	io.println("中文");
	return 42;
}
]=])
expect_command(0 "" "^$" "${XC}" strings.x)
expect_command(42 "native 中文\n" "^$" "${X}" run --jit-only strings.xmod)

file(WRITE "${work}/floating.x" [=[
func divide(a: float64, b: float64) -> float64 { return a / b; }
func single(a: float32) -> float32 { return a + 1.0; }
func half(value: float64) -> float16 { return cast<float16>(value); }
func main() -> int32 {
	var zero: float64 = 0.0;
	if (zero != -zero || single(16777216.0) != 16777216.0) { return 1; }
	var fraction = divide(cast<float64>(85), 2.0);
	if (fraction <= 42.0 || fraction >= 43.0 || cast<int32>(-fraction) != -42) { return 2; }
	if (half(1.00048828125) != 1.0 || half(0.0000000298023223876953125) != 0.0 ||
		half(0.0000000894069671630859375) != 0.00000011920928955078125) { return 3; }
	return cast<int32>(cast<float32>(fraction));
}
]=])
expect_command(0 "" "^$" "${XC}" floating.x)
expect_command(42 "" "^$" "${X}" run floating.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only floating.xmod)

file(WRITE "${work}/integers.x" [=[
func product(a: uint64, b: uint64) -> uint64 { return a * b; }
func shifted(n: int8) -> int8 { return (n << 1) >> 2; }
func remainder(n: int64, divisor: int64) -> int64 { return n % divisor; }
func main() -> int32 {
	var largest: uint64 = 18446744073709551615;
	if (largest / 5 != 3689348814741910323 || product(9223372036854775807, 2) != largest - 1) { return 1; }
	var smallest: int64 = -9223372036854775808;
	if (remainder(smallest, -1) != 0 || cast<int64>(-9223372036854775808.0) != smallest) { return 2; }
	var result = shifted(-24);
	if (result != -12 || ~cast<uint8>(254) != 1 || cast<uint16>(-0.75) != 0) { return 3; }
	if (cast<float32>(largest) != 18446744073709551616.0) { return 4; }
	return cast<int32>(cast<uint32>(54) + cast<uint32>(cast<int16>(-result)) - cast<uint32>(24));
}
]=])
expect_command(0 "" "^$" "${XC}" integers.x)
expect_command(42 "" "^$" "${X}" run integers.xmod)
expect_command(42 "" "^$" "${X}" run --jit-only integers.xmod)

file(WRITE "${work}/global.x" [=[
var target: uint64 = 39;
var const factor: float64 = 1.5;
func add(delta: float64) { target += cast<uint64>(delta * factor); }
func main() -> int32 {
	add(2.0);
	return cast<int32>(target);
}
]=])
expect_command(0 "" "^$" "${XC}" global.x)
expect_command(42 "" "^$" "${X}" run --jit-only global.xmod)

file(WRITE "${work}/global-fallback.x" [=[
import "std.io" as io;
var calls = 0;
func descend(n: int32) {
	calls++;
	if (n != 0) { descend(n - 1); }
}
func main() -> int32 {
	io.println("once");
	descend(200);
	if (calls != 201) { return 2; }
	return 42;
}
]=])
expect_command(0 "" "^$" "${XC}" global-fallback.x)
expect_command(42 "once\n" "^$" "${X}" run --jit global-fallback.xmod)

file(WRITE "${work}/global-uninitialized.x" [=[
var first: int32 = readSecond();
var second: int32 = 42;
func readSecond() -> int32 { return second; }
func main() -> int32 { return first; }
]=])
expect_command(0 "" "^$" "${XC}" global-uninitialized.x)
expect_command(1 "" "read of uninitialized global variable" "${X}" run --jit-only global-uninitialized.xmod)

file(WRITE "${work}/mixed.x" [=[
import "std.io" as io;
var count = 0;
func bump() { count += 1; }
func keep(value: string) -> string { return value; }
func doubleIf(n: int32, enabled: bool) -> int32 { if (enabled) { return n * 2; } return n; }
func matches(a: bool, b: bool) -> bool { return a == b; }
func main() -> int32 {
	var words = ["mixed ", "mode"];
	if (typeof(1) != "int32") { return 0; }
	io.println(keep(words[0] + words[1]));
	bump();
	return count - 1 + doubleIf(14, matches(true, true)) + doubleIf(14, matches(true, false));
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
expect_runtime_error(float32_overflow "var n: float32 = 2e38; return cast<int32>(n * 2.0);" "float32 arithmetic overflow")
expect_runtime_error(float16_overflow "var n: float16 = 65504.0; return cast<int32>(n + 16.0);" "float16 arithmetic overflow")
expect_runtime_error(float64_overflow "var n: float64 = 1e308; return cast<int32>(n * 2.0);" "float64 arithmetic overflow")
expect_runtime_error(float_zero "var n: float64 = -0.0; return cast<int32>(42.0 / n);" "division by zero")
expect_runtime_error(float_cast "var n: float64 = 2147483648.0; return cast<int32>(n);" "int32 arithmetic overflow")
expect_runtime_error(uint64_overflow "var n: uint64 = 18446744073709551615; return cast<int32>(n * n);" "uint64 arithmetic overflow")
expect_runtime_error(int8_shift "var n: int8 = 1; return cast<int32>(n << 8);" "shift count is out of range for integer width")
expect_runtime_error(uint8_cast "var n: int64 = -1; return cast<int32>(cast<uint8>(n));" "uint8 arithmetic overflow")
expect_runtime_error(array_index "var items = [42]; return items[-1];" "array index out of bounds")
expect_runtime_error(array_length "var items = new int32[](-1); return len(items);" "array length cannot be negative")
expect_runtime_error(array_uninitialized_element "var items = new int32[][](1); return len(items[0]);" "read of uninitialized array element")
expect_runtime_error(uncaught_exception "throw \"native failure\";" "uncaught exception: native failure")
