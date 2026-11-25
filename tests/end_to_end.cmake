set(work "${CMAKE_CURRENT_BINARY_DIR}/end_to_end")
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

file(WRITE "${work}/library.x" [=[
var value = 41;
public func read(increment: int32) -> int32 { return value + increment; }
public func async readAsync() -> int32 { return value; }
]=])
expect_command(0 "" "^$" "${XC}" --library --check library.x)
expect_command(0 "" "^$" "${XC}" --library library.x -o library.xmod)
expect_command(1 "" "library module has no executable entry function" "${X}" run library.xmod)
expect_command(1 "" "missing entry function 'main'" "${XC}" --check library.x)

file(WRITE "${work}/control.x" [=[
func add(left: int32, right: int32) -> int32 {
	return left + right;
}

func unreachable() -> bool {
	return (1 / 0) == 0;
}

func factorial(n: int32) -> int32 {
	if (n <= 1) {
		return 1;
	} else {
		return n * factorial(n - 1);
	}
}

func main() -> int32 {
	var total: int32 = 0;
	var i = 0;
	while (i < 8) {
		++i;
		if (i == 2) { continue; }
		if (i == 5) { break; }
		total = add(total, i);
	}
	if (false && unreachable()) { return 99; }
	if (true || unreachable()) {
		return total + factorial(4) + (50 / 5);
	}
	return 99;
}
]=])
expect_command(0 "" "^$" "${XC}" control.x)
expect_command(42 "" "^$" "${X}" run control.xmod)

expect_command(0 "" "^$" "${XC}" "${CMAKE_CURRENT_LIST_DIR}/../examples/hello.x" -o hello.xmod)
expect_command(0 "Hello, xlang!\n" "^$" "${X}" run hello.xmod)

file(WRITE "${work}/scope.x" [=[
func combine(a: int32, b: int32) -> int32 {
	a += 1;
	return a * 10 + b;
}
func main() -> int {
	var i = 1;
	var combined = combine(i++, ++i); // 23, i is now 3
	{
		var i = 18;
		combined += i;
	}
	return (i == 3 && "same" == "same") ? combined + 1 : (1 / 0);
}
]=])
expect_command(0 "" "^$" "${XC}" scope.x -o scope.xmod)
expect_command(42 "" "^$" "${X}" run scope.xmod)

file(WRITE "${work}/no_output.x" "func main() -> int32 { return 42; }")
file(REMOVE "${work}/no_output.xmod")
expect_command(0 "" "^$" "${XC}" --check no_output.x)
if(EXISTS "${work}/no_output.xmod")
	message(FATAL_ERROR "--check wrote a module")
endif()

file(WRITE "${work}/bad_type.x" "func main() -> int32 { return false; }")
file(WRITE "${work}/preserved.xmod" "existing output")
expect_command(1 "" "bad_type.x.*expected int32, got bool" "${XC}" bad_type.x -o preserved.xmod)
file(READ "${work}/preserved.xmod" preserved)
if(NOT preserved STREQUAL "existing output")
	message(FATAL_ERROR "Failed compilation overwrote existing output")
endif()

file(WRITE "${work}/bad_syntax.x" "func main() -> int32 { return 1 +")
expect_command(1 "" "bad_syntax.x.*expected an operand" "${XC}" bad_syntax.x)

file(WRITE "${work}/bad_return.x" "func main() -> int32 { if (true) { return 1; } }")
expect_command(1 "" "may finish without returning int32" "${XC}" bad_return.x)

file(WRITE "${work}/bad_comment.x" "func main() {} /*")
expect_command(1 "" "unterminated block comment" "${XC}" bad_comment.x)

file(WRITE "${work}/overflow.x" "func main() -> int32 { return -2147483648 / -1; }")
expect_command(0 "" "^$" "${XC}" overflow.x)
expect_command(1 "" "int32 arithmetic overflow" "${X}" run overflow.xmod)

file(WRITE "${work}/bad_module.xmod" "not an xlang module")
expect_command(1 "" "invalid or truncated xlang module" "${X}" run bad_module.xmod)

file(MAKE_DIRECTORY "${work}/dependencies")
file(WRITE "${work}/dependencies/base.x" [=[
func main() -> int32 { return 99; }
public func initial() -> int32 { return 40; }
]=])
file(WRITE "${work}/dependencies/helper.x" [=[
import "./base.x" as seed;
namespace calculations {
	func private_offset() -> int32 { return 2; }
	public func answer() -> int32 { return seed.initial() + private_offset(); }
}
]=])
file(WRITE "${work}/imports.x" [=[
import "./dependencies/helper.x" as helper;
import "./dependencies/base.x" as shared;
func main() -> int32 { return helper.calculations.answer() + shared.initial() - 40; }
]=])
expect_command(0 "" "^$" "${XC}" imports.x)
expect_command(42 "" "^$" "${X}" run imports.xmod)
expect_command(1 "" "output path refers to an input source file" "${XC}" imports.x -o dependencies/base.x)

file(WRITE "${work}/private_import.x" [=[
import "./dependencies/helper.x" as helper;
func main() -> int32 { return helper.calculations.private_offset(); }
]=])
expect_command(1 "" "is private to its source module" "${XC}" private_import.x)

file(WRITE "${work}/dependencies/cycle.x" [=[
import "../cycle.x" as root;
]=])
file(WRITE "${work}/cycle.x" [=[
import "./dependencies/cycle.x" as dependency;
func main() {}
]=])
expect_command(1 "" "cyclic source import" "${XC}" cycle.x)

file(WRITE "${work}/中文.x" [=[
import "std.io" as io;
func main() { io.println("你好，xlang！"); }
]=])
expect_command(0 "" "^$" "${XC}" 中文.x)
expect_command(0 "你好，xlang！\n" "^$" "${X}" run 中文.xmod)

string(ASCII 226 truncated_utf8)
file(WRITE "${work}/bad_utf8.x" "${truncated_utf8}")
expect_command(1 "" "invalid UTF-8 sequence" "${XC}" bad_utf8.x)

string(REPEAT "(" 300 nested)
file(WRITE "${work}/deep.x" "func main() -> int32 { return ${nested}")
expect_command(1 "" "syntax nesting limit exceeded" "${XC}" deep.x)

file(WRITE "${work}/dependencies/array_math.x" [=[
public func update(items: int[]) -> int32[] {
	var index = 0;
	items[index++] = 5;
	items[index++] += 10;
	var previous = items[index++]++;
	if (index == 3 && previous == 12) { return items; }
	return [];
}
]=])
file(WRITE "${work}/arrays.x" [=[
import "./dependencies/array_math.x" as math;

func empty(values: int32[]) -> bool { return len(values) == 0; }

func main() -> int32 {
	var original = [1, 10, 12,];
	var alias = math.update(original);
	var buffer = new int32[](len(alias));
	var flags: bool[] = true ? [] : [false];
	var strings = new string[](1);
	var words = ["xlang", strings[0]];
	var booleans = new bool[](1);
	if (alias != original || buffer == original || !empty([]) || len(flags) != 0
		|| words[1] != "" || words[0] != "xlang" || booleans[0] || buffer[0] != 0) {
		return 99;
	}
	++buffer[0];
	return original[0] + alias[1] + alias[2] + len(buffer) + buffer[0];
}
]=])
expect_command(0 "" "^$" "${XC}" arrays.x)
expect_command(42 "" "^$" "${X}" run arrays.xmod)

file(WRITE "${work}/bad_elements.x" "func main() { var items = [1, true]; }")
expect_command(1 "" "expected int32, got bool" "${XC}" bad_elements.x)

file(WRITE "${work}/bad_index.x" "func main() { var items = [1]; items[true] = 2; }")
expect_command(1 "" "expected int32, got bool" "${XC}" bad_index.x)

file(WRITE "${work}/untyped_empty.x" "func main() { var items = []; }")
expect_command(1 "" "empty array literal requires an array type" "${XC}" untyped_empty.x)

file(WRITE "${work}/out_of_bounds.x" "func main() -> int32 { var items = [1]; return items[-1]; }")
expect_command(0 "" "^$" "${XC}" out_of_bounds.x)
expect_command(1 "" "array index out of bounds" "${X}" run out_of_bounds.xmod)

file(WRITE "${work}/bad_store.x" "func main() { var items: int32[] = []; items[0] = 1; }")
expect_command(0 "" "^$" "${XC}" bad_store.x)
expect_command(1 "" "array index out of bounds" "${X}" run bad_store.xmod)

file(WRITE "${work}/bad_length.x" "func main() { var items = new bool[](-1); }")
expect_command(0 "" "^$" "${XC}" bad_length.x)
expect_command(1 "" "array length cannot be negative" "${X}" run bad_length.xmod)

file(WRITE "${work}/for_loop.x" [=[
func answer() -> int32 {
	for (;;) { return 42; }
}

func main() -> int32 {
	var i = 99;
	var total = 0;
	for (var i = 0; i < 6; i++) {
		if (i == 2) { continue; }
		if (i == 5) { break; }
		total += i;
	}
	var j = 0;
	for (; j < 2;) {
		total += j + 10;
		++j;
	}
	for (j = 0; ; j++) {
		if (j == 13) { break; }
	}
	return (i == 99 && total + j == answer()) ? total + j : 99;
}
]=])
expect_command(0 "" "^$" "${XC}" for_loop.x)
expect_command(42 "" "^$" "${X}" run for_loop.xmod)

file(WRITE "${work}/for_scope.x" "func main() -> int32 { for (var i = 0; i < 1; i++) {} return i; }")
expect_command(1 "" "unknown variable 'i'" "${XC}" for_scope.x)

file(WRITE "${work}/for_type.x" "func main() { for (; 1; ) {} }")
expect_command(1 "" "expected bool, got int32" "${XC}" for_type.x)

file(WRITE "${work}/foreach_loop.x" [=[
func collect(calls: int32[]) -> int32[] {
	calls[0]++;
	return [5, 7, 11, 15, 19];
}

func main() -> int32 {
	var calls = [0];
	var total = 0;
	foreach (item, index : collect(calls)) {
		if (index == 1) { continue; }
		if (index == 4) { break; }
		total += item + index;
		item = 100;
		index = 99;
	}
	var values = [4];
	foreach (item : values) { item = 7; }
	foreach (item index : [1]) { total += item + index; }
	var empty: int32[] = [];
	foreach (item : empty) { return 99; }
	return total + values[0] + calls[0];
}
]=])
expect_command(0 "" "^$" "${XC}" foreach_loop.x)
expect_command(42 "" "^$" "${X}" run foreach_loop.xmod)

file(WRITE "${work}/foreach_type.x" "func main() { foreach (item : 42) {} }")
expect_command(1 "" "foreach requires an array" "${XC}" foreach_type.x)

file(WRITE "${work}/foreach_scope.x" "func main() -> int32 { foreach (item : [1]) {} return item; }")
expect_command(1 "" "unknown variable 'item'" "${XC}" foreach_scope.x)

file(WRITE "${work}/foreach_names.x" "func main() { foreach (item, item : [1]) {} }")
expect_command(1 "" "foreach value and index require different names" "${XC}" foreach_names.x)

file(WRITE "${work}/do_while_loop.x" [=[
func guaranteed() -> int32 {
	do { return 42; } while (false);
}

func main() -> int32 {
	var i = 0;
	var total = 0;
	var checks = 0;
	do {
		i++;
		if (i == 2) { continue; }
		if (i == 5) { break; }
		total += i;
	} while (++checks < 10);
	do { total += 30; } while (false);
	do { break; } while (1 / 0 == 0);
	return (guaranteed() == 42) ? total + checks : 99;
}
]=])
expect_command(0 "" "^$" "${XC}" do_while_loop.x)
expect_command(42 "" "^$" "${X}" run do_while_loop.xmod)

file(WRITE "${work}/do_while_type.x" "func main() { do {} while (1); }")
expect_command(1 "" "expected bool, got int32" "${XC}" do_while_type.x)

file(WRITE "${work}/do_while_scope.x" "func main() { do { var again = true; } while (again); }")
expect_command(1 "" "unknown variable 'again'" "${XC}" do_while_scope.x)

file(WRITE "${work}/dependencies/modes.x" [=[
namespace game {
	public enum Mode {
		Start,
		Read = 1 << 3,
		Run = Read | 32,
		End,
		Alias = Run,
		Min = -2147483648,
		Shifted = -4 >> 1,
	}
	enum Hidden { One }
	public func start() -> Mode { return Mode.Start; }
}
]=])
file(WRITE "${work}/enums.x" [=[
import "./dependencies/modes.x" as modes;

func choose(active: bool) -> modes.game.Mode {
	return active ? modes.game.Mode.Run : modes.game.Mode.Start;
}

enum Forward { First, Second }

func main() -> int32 {
	var current = choose(true);
	var next: modes.game.Mode = modes.game.Mode.End;
	var forward: Forward = Forward.Second;
	if (current != modes.game.Mode.Alias || next == current
		|| modes.game.start() != modes.game.Mode.Start
		|| cast<int32>(modes.game.Mode.Min) != -2147483648
		|| cast<int32>(modes.game.Mode.Shifted) != -2) {
		return 99;
	}
	var data = cast<int32>(current) + cast<int32>(forward);
	current = cast<modes.game.Mode>(data);
	return current == next ? cast<int32>(current) + 1 : 99;
}
]=])
expect_command(0 "" "^$" "${XC}" enums.x)
expect_command(42 "" "^$" "${X}" run enums.xmod)

file(WRITE "${work}/bad_enum_type.x" "enum A { One } enum B { One } func main() { var x: A = B.One; }")
expect_command(1 "" "expected A, got B" "${XC}" bad_enum_type.x)

file(WRITE "${work}/bad_enum_value.x" "enum E { A } func main() { var x: E = 0; }")
expect_command(1 "" "expected E, got int32" "${XC}" bad_enum_value.x)

file(WRITE "${work}/duplicate_enum_member.x" "enum E { A, A } func main() {}")
expect_command(1 "" "duplicate enum member 'A'" "${XC}" duplicate_enum_member.x)

file(WRITE "${work}/overflow_enum_member.x" "enum E { A = 2147483647, B } func main() {}")
expect_command(1 "" "enum value is out of range for int32" "${XC}" overflow_enum_member.x)

file(WRITE "${work}/invalid_enum_cast.x" "enum E { A } func main() { var x = cast<E>(1); }")
expect_command(0 "" "^$" "${XC}" invalid_enum_cast.x)
expect_command(1 "" "integer does not correspond to a member of the enum" "${X}" run invalid_enum_cast.xmod)

file(WRITE "${work}/private_enum.x" [=[
import "./dependencies/modes.x" as modes;
func main() { var x = modes.game.Hidden.One; }
]=])
expect_command(1 "" "enum 'modes.game.Hidden' is private" "${XC}" private_enum.x)

file(WRITE "${work}/dependencies/status_a.x" "public enum Status { Ready }")
file(WRITE "${work}/dependencies/status_b.x" "public enum Status { Ready }")
file(WRITE "${work}/distinct_enums.x" [=[
import "./dependencies/status_a.x" as first;
import "./dependencies/status_b.x" as second;
func main() { var status: first.Status = second.Status.Ready; }
]=])
expect_command(1 "" "incompatible declarations of type 'Status'" "${XC}" distinct_enums.x)

file(WRITE "${work}/switches.x" [=[
enum Mode { Idle, Ready, Busy }

func pick(calls: int32[]) -> Mode {
	calls[0]++;
	return Mode.Ready;
}

func points(calls: int32[]) -> int32 {
	switch (pick(calls)) {
		default: return 99;
		case Mode.Idle: return 98;
		case Mode.Ready, Mode.Busy: return 5;
	}
}

func main() -> int32 {
	var calls = [0];
	var total = 0;
	for (var i = 0; i < 4; i++) {
		switch (i) {
			case 0:
				total += 1;
				break;
			case 1: continue;
			case 2 { total += 2; }
			default: total += 3;
		}
		total += 10;
	}
	switch ("xlang") {
		case "xlang":
			var default = true;
			switch (default) {
				case true: break;
				default: return 97;
			}
			break;
		default: return 96;
	}
	switch (-1) {
		case 0: return 95;
		case -1:
	}
	return total + points(calls) + calls[0];
}
]=])
expect_command(0 "" "^$" "${XC}" switches.x)
expect_command(42 "" "^$" "${X}" run switches.xmod)

file(WRITE "${work}/duplicate_switch_case.x" [=[
enum E { A, B = A }
func main() { switch (E.A) { case E.A: case E.B: } }
]=])
expect_command(1 "" "duplicate case value in switch" "${XC}" duplicate_switch_case.x)

file(WRITE "${work}/duplicate_switch_default.x" "func main() { switch (0) { default: default: } }")
expect_command(1 "" "duplicate default branch in switch" "${XC}" duplicate_switch_default.x)

file(WRITE "${work}/variable_switch_case.x" "func main() { var label = 1; switch (0) { case label: } }")
expect_command(1 "" "case label requires a literal or enum member" "${XC}" variable_switch_case.x)

file(WRITE "${work}/wrong_switch_case.x" "func main() { switch (0) { case true: } }")
expect_command(1 "" "expected int32, got bool" "${XC}" wrong_switch_case.x)

file(WRITE "${work}/switch_continue.x" "func main() { switch (0) { default: continue; } }")
expect_command(1 "" "'continue' requires a loop" "${XC}" switch_continue.x)

file(WRITE "${work}/switch_return.x" "func main() -> int32 { switch (0) { case 0: return 1; } }")
expect_command(1 "" "may finish without returning int32" "${XC}" switch_return.x)

file(WRITE "${work}/dependencies/objects.x" [=[
namespace model {
	public class Counter {
		var value: int32;
		public var const offset: int32 = 2;
		public var next: Counter;
		construct(value: int32) { this.value = value; }
		public func add(amount: int32) { this.value += amount; }
		public func total() -> int32 { return this.value + this.offset; }
		public func self() -> Counter { return this; }
	}

	public class Settings {
		public var enabled: bool;
		public var name: string = "default";
	}
}
]=])
file(WRITE "${work}/classes.x" [=[
import "./dependencies/objects.x" as objects;

func adjust(counter: objects.model.Counter) -> objects.model.Counter {
	counter.add(4);
	return counter.self();
}

func main() -> int32 {
	var settings = new objects.model.Settings();
	var counter = objects.model.Counter(35);
	var alias = adjust(counter);
	if (settings.enabled || settings.name != "default" || null != counter.next || alias != counter) {
		return 99;
	}
	counter.next = alias;
	return counter.next.total() + counter.offset - 1;
}
]=])
expect_command(0 "" "^$" "${XC}" classes.x)
expect_command(42 "" "^$" "${X}" run classes.xmod)

file(WRITE "${work}/class_private_field.x" "class C { var item: int32; } func main() { var c = C(); c.item = 1; }")
expect_command(1 "" "member 'C.item' is not accessible" "${XC}" class_private_field.x)

file(WRITE "${work}/class_private_constructor.x" "class C { private construct() {} } func main() { var c = new C(); }")
expect_command(1 "" "member 'C.construct' is not accessible" "${XC}" class_private_constructor.x)

file(WRITE "${work}/class_const_field.x" "class C { public var const item: int32 = 2; } func main() { var c = C(); c.item++; }")
expect_command(1 "" "requires a mutable variable, field or array element" "${XC}" class_const_field.x)

file(WRITE "${work}/class_null_method.x" "class C { public func test() -> bool { return true; } } func main() { var c: C = null; c.test(); }")
expect_command(0 "" "^$" "${XC}" class_null_method.x)
expect_command(1 "" "method call requires a non-null object" "${X}" run class_null_method.xmod)

file(WRITE "${work}/inheritance.x" [=[
class Top : Derived {
	construct(value: int32) { base(value); }
	public func final override score() -> int32 { return base.score() + 3; }
}

class Derived : Base {
	public var const snapshot: int32 = base.read();
	construct(value: int32) { super(value); this.bump(); }
	private func bump() { ++this.value; }
	public func override score() -> int32 { return base.score() + this.snapshot; }
}

class Base {
	protected var value: int32;
	public var child: Top;
	protected construct(value: int32) { this.value = value; }
	public func read() -> int32 { return this.value; }
	public func virtual score() -> int32 { return this.value; }
}

class DefaultBase {
	public var amount: int32 = 3;
}

class DefaultDerived : DefaultBase {}

func evaluate(value: Base) -> int32 { return value.score(); }

func main() -> int32 {
	var top = new Top(19);
	var subject: Base = top;
	var fallback = DefaultDerived();
	if (top != subject || subject.child != null || fallback.amount != 3 || subject.read() != 20) {
		return 99;
	}
	subject.child = top;
	return evaluate(subject.child);
}
]=])
expect_command(0 "" "^$" "${XC}" inheritance.x)
expect_command(42 "" "^$" "${X}" run inheritance.xmod)

file(WRITE "${work}/inheritance_cycle.x" "class A : B {} class B : A {} func main() {}")
expect_command(1 "" "cyclic class inheritance" "${XC}" inheritance_cycle.x)

file(WRITE "${work}/inheritance_final.x" "final class A {} class B : A {} func main() {}")
expect_command(1 "" "cannot inherit a final class" "${XC}" inheritance_final.x)

file(WRITE "${work}/override_signature.x" [=[
class A { public func virtual run(n: int32) {} }
class B : A { public func override run(n: bool) {} }
func main() {}
]=])
expect_command(1 "" "override must match the inherited method's signature" "${XC}" override_signature.x)

file(WRITE "${work}/override_final.x" [=[
class A { public func virtual run() {} }
class B : A { public func final override run() {} }
class C : B { public func override run() {} }
func main() {}
]=])
expect_command(1 "" "cannot override a final method" "${XC}" override_final.x)

file(WRITE "${work}/missing_super.x" "class A { construct(n: int32) {} } class B : A {} func main() {}")
expect_command(1 "" "base constructor requires an explicit first" "${XC}" missing_super.x)

file(WRITE "${work}/protected_field.x" "class A { protected var value: int32; } class B : A {} func main() { var b = B(); b.value = 0; }")
expect_command(1 "" "member 'A.value' is not accessible" "${XC}" protected_field.x)

file(WRITE "${work}/dependencies/contracts.x" [=[
namespace api {
	public interface Measure { func score(scale: int32) -> int32; }
	public interface Label { func name() -> string; }
	public interface Marker {}
}
]=])
file(WRITE "${work}/interfaces.x" [=[
import "./dependencies/contracts.x" as contracts;

class Shape : contracts.api.Measure, contracts.api.Label {
	protected var value: int32;
	construct(value: int32) { this.value = value; }
	public func virtual score(scale: int32) -> int32 { return this.value * scale; }
	public func name() -> string { return "shape"; }
}

class Circle : Shape, contracts.api.Marker {
	public var related: contracts.api.Measure;
	construct(value: int32) { super(value); }
	public func override score(scale: int32) -> int32 { return base.score(scale) + 2; }
}

func provide(circle: Circle) -> contracts.api.Measure { return circle; }
func present(marker: contracts.api.Marker) -> bool { return marker != null; }
func measure(value: contracts.api.Measure) -> int32 { return value.score(2); }

func main() -> int32 {
	var circle = Circle(20);
	var shape: Shape = circle;
	var label: contracts.api.Label = shape;
	var plain: contracts.api.Measure = Shape(20);
	if (!present(circle) || label.name() != "shape" || circle.related != null || measure(plain) != 40) {
		return 99;
	}
	circle.related = provide(circle);
	return measure(circle.related);
}
]=])
expect_command(0 "" "^$" "${XC}" interfaces.x)
expect_command(42 "" "^$" "${X}" run interfaces.xmod)

file(WRITE "${work}/missing_interface_method.x" "interface I { func run(); } class C : I {} func main() {}")
expect_command(1 "" "must implement public method 'I.run'" "${XC}" missing_interface_method.x)

file(WRITE "${work}/wrong_interface_signature.x" [=[
interface I { func run(n: int32) -> int32; }
class C : I { public func run(n: bool) -> int32 { return 0; } }
func main() {}
]=])
expect_command(1 "" "must implement public method 'I.run' with a matching signature" "${XC}" wrong_interface_signature.x)

file(WRITE "${work}/private_interface_method.x" "interface I { func run(); } class C : I { func run() {} } func main() {}")
expect_command(1 "" "must implement public method 'I.run'" "${XC}" private_interface_method.x)

file(WRITE "${work}/interface_body.x" "interface I { func run() {} } func main() {}")
expect_command(1 "" "interface members must be public method signatures" "${XC}" interface_body.x)

file(WRITE "${work}/construct_interface.x" "interface I {} func main() { var i = new I(); }")
expect_command(1 "" "cannot instantiate an interface" "${XC}" construct_interface.x)

file(WRITE "${work}/interface_null.x" "interface I { func run(); } func main() { var i: I = null; i.run(); }")
expect_command(0 "" "^$" "${XC}" interface_null.x)
expect_command(1 "" "method call requires a non-null object" "${X}" run interface_null.xmod)

file(WRITE "${work}/dependencies/static_methods.x" [=[
public class Item {
	var value: int32;
	construct(value: int32) { this.value = value; }
	public func read() -> int32 { return this.value; }
}
public class Factory {
	private func static offset(value: int32) -> int32 { return value + 2; }
	public func static make(value: int32) -> Item { return new Item(Factory.offset(value)); }
}
]=])
file(WRITE "${work}/static_methods.x" [=[
import "./dependencies/static_methods.x" as tools;
class DerivedFactory : tools.Factory {}
func main() -> int32 { return DerivedFactory.make(40).read(); }
]=])
expect_command(0 "" "^$" "${XC}" static_methods.x)
expect_command(42 "" "^$" "${X}" run static_methods.xmod)

file(WRITE "${work}/static_this.x" "class C { public func static make() -> C { return this; } } func main() {}")
expect_command(1 "" "'this' requires an instance method or constructor" "${XC}" static_this.x)

file(WRITE "${work}/static_instance_call.x" "class C { public func static run() {} } func main() { var c = C(); c.run(); }")
expect_command(1 "" "static method must be called on a class name" "${XC}" static_instance_call.x)

file(WRITE "${work}/instance_type_call.x" "class C { public func run() {} } func main() { C.run(); }")
expect_command(1 "" "instance method requires an object receiver" "${XC}" instance_type_call.x)

file(WRITE "${work}/static_interface.x" "interface I { func run(); } class C : I { public func static run() {} } func main() {}")
expect_command(1 "" "must implement public method 'I.run'" "${XC}" static_interface.x)

file(WRITE "${work}/const_local.x" [=[
func main() -> int32 {
	var const target: int32 = 40;
	var const values = [target];
	{
		var target = 2;
		values[0] += target;
	}
	return values[0];
}
]=])
expect_command(0 "" "^$" "${XC}" const_local.x)
expect_command(42 "" "^$" "${X}" run const_local.xmod)

file(WRITE "${work}/const_reassign.x" "func main() { var const value = 1; value += 2; }")
expect_command(1 "" "assignment target must be a mutable variable" "${XC}" const_reassign.x)

file(WRITE "${work}/const_increment.x" "func main() { var const value = 1; ++value; }")
expect_command(1 "" "increment or decrement requires a mutable variable" "${XC}" const_increment.x)

file(WRITE "${work}/const_uninitialized.x" "func main() { var const value: int32; }")
expect_command(1 "" "local variables require an initializer" "${XC}" const_uninitialized.x)

file(WRITE "${work}/reference_casts.x" [=[
interface Measurable { func measure() -> int32; }
class Base {}
class Item : Base, Measurable {
	public func measure() -> int32 { return 21; }
}
class Other : Base {}

func main() -> int32 {
	var base_value: Base = Item();
	var empty: Base = null;
	var is = 0;
	if (!(base_value is Item) || !(base_value is Measurable) || (base_value is Other) || (empty is Measurable)) {
		return 99;
	}
	var view = base_value as Measurable;
	var missing = base_value as Other;
	var still_empty = cast<Item>(empty);
	if (view == null || missing != null || still_empty != null) {
		return 98;
	}
	var narrowed = cast<Item>(view);
	return narrowed.measure() + cast<Measurable>(base_value).measure() + is;
}
]=])
expect_command(0 "" "^$" "${XC}" reference_casts.x)
expect_command(42 "" "^$" "${X}" run reference_casts.xmod)

file(WRITE "${work}/invalid_reference_cast.x" [=[
class Base {}
class Child : Base {}
func main() { var item: Base = Base(); var child = cast<Child>(item); }
]=])
expect_command(0 "" "^$" "${XC}" invalid_reference_cast.x)
expect_command(1 "" "object does not match the requested cast type" "${X}" run invalid_reference_cast.xmod)

file(WRITE "${work}/invalid_reference_test.x" "class C {} func main() { var okay = 1 is C; }")
expect_command(1 "" "'is' and 'as' require class or interface types" "${XC}" invalid_reference_test.x)

file(WRITE "${work}/abstract_classes.x" [=[
interface Measure { func area() -> int32; func label() -> string; }
abstract class Shape : Measure {
	protected var width: int32;
	protected construct(width: int32) { this.width = width; }
	public func abstract area() -> int32;
}
abstract class Intermediate : Shape {
	protected construct(width: int32) { super(width); }
	public func abstract override area() -> int32;
}
class Rectangle : Intermediate {
	construct(width: int32) { base(width); }
	public func override area() -> int32 { return this.width * 3; }
	public func label() -> string { return "rectangle"; }
}
func main() -> int32 {
	var shape: Shape = Rectangle(7);
	var view: Measure = shape;
	return view.label() == "rectangle" ? shape.area() + view.area() : 99;
}
]=])
expect_command(0 "" "^$" "${XC}" abstract_classes.x)
expect_command(42 "" "^$" "${X}" run abstract_classes.xmod)

file(WRITE "${work}/construct_abstract.x" "abstract class A {} func main() { var a = new A(); }")
expect_command(1 "" "cannot instantiate abstract class 'A'" "${XC}" construct_abstract.x)

file(WRITE "${work}/unimplemented_abstract.x" [=[
abstract class A { public func abstract run(); }
class B : A {}
func main() {}
]=])
expect_command(1 "" "must implement abstract method 'run'" "${XC}" unimplemented_abstract.x)

file(WRITE "${work}/abstract_with_body.x" "abstract class A { public func abstract run() {} } func main() {}")
expect_command(1 "" "abstract methods require an abstract class, no body" "${XC}" abstract_with_body.x)

file(WRITE "${work}/abstract_base_call.x" [=[
abstract class A { public func abstract run(); }
class B : A { public func override run() { base.run(); } }
func main() {}
]=])
expect_command(1 "" "cannot call an abstract method through 'base'" "${XC}" abstract_base_call.x)

file(WRITE "${work}/dependencies/overload_helpers.x" [=[
public func choose(flag: bool) -> int32 { return flag ? 1 : 0; }
public func choose(text: string) -> int32 { return text == "ok" ? 2 : 0; }
func choose(value: int32) -> int32 { return value; }
]=])
file(WRITE "${work}/overloads.x" [=[
import "./dependencies/overload_helpers.x" as helpers;

interface Scoring { func score(value: int32) -> int32; func score(value: bool) -> int32; }
class Base : Scoring {
	protected var bias: int32;
	protected construct() { this.bias = 3; }
	protected construct(value: int32) { this.bias = value; }
	public func virtual score(value: int32) -> int32 { return this.bias + value; }
	public func score(value: bool) -> int32 { return value ? 4 : 0; }
	public func static score(value: string) -> int32 { return value == "ok" ? 5 : 0; }
}
class Derived : Base {
	construct(value: bool) {}
	construct(value: int32) { super(value); }
	public func override score(value: int32) -> int32 { return base.score(value) + 1; }
	public func score() -> int32 { return this.bias; }
}
func select(value: Base) -> int32 { return 1; }
func select(value: Derived) -> int32 { return 2; }
func size(values: int32[]) -> int32 { return len(values); }
func size(values: bool[]) -> int32 { return len(values); }
func main(value: int32) -> int32 { return value; }
func main() -> int32 {
	var item = new Derived(34);
	var base_view: Base = item;
	var interface_view: Scoring = item;
	var default_object = Derived(true);
	if (select(base_view) != 1 || select(item) != 2 || select(null) != 2 ||
		select(true ? item : null) != 2 || default_object.score() != 3 ||
		Base.score("ok") != 5 || size([true]) != 1 || size([1, 2]) != 2 ||
		helpers.choose(true) != 1 || helpers.choose("ok") != 2 ||
		base_view.score(3) != 38) {
		return 99;
	}
	return main(interface_view.score(3) + interface_view.score(true));
}
]=])
expect_command(0 "" "^$" "${XC}" overloads.x)
expect_command(42 "" "^$" "${X}" run overloads.xmod)

file(WRITE "${work}/ambiguous_overload.x" [=[
interface A {}
interface B {}
class Both : A, B {}
func pick(item: A) {}
func pick(item: B) {}
func main() { pick(Both()); }
]=])
expect_command(1 "" "ambiguous overload for 'pick'" "${XC}" ambiguous_overload.x)

file(WRITE "${work}/ambiguous_empty_array.x" [=[
func size(items: int32[]) {}
func size(items: bool[]) {}
func main() { size([]); }
]=])
expect_command(1 "" "ambiguous overload for 'size'" "${XC}" ambiguous_empty_array.x)

file(WRITE "${work}/missing_overload.x" [=[
func f(value: bool) {}
func f(value: int32) {}
func main() { f("text"); }
]=])
expect_command(1 "" "no matching overload for 'f'" "${XC}" missing_overload.x)

file(WRITE "${work}/duplicate_overload.x" [=[
func f(value: int32) -> int32 { return value; }
func f(value: int) -> bool { return true; }
func main() {}
]=])
expect_command(1 "" "duplicate function signature 'f'" "${XC}" duplicate_overload.x)

file(WRITE "${work}/duplicate_ctor_overload.x" "class C { construct(x: int32) {} construct(y: int32) {} } func main() {}")
expect_command(1 "" "duplicate constructor signature" "${XC}" duplicate_ctor_overload.x)

file(WRITE "${work}/dependencies/inherited_contracts.x" [=[
namespace shapes {
	public interface Root {
		func score(value: int32) -> int32;
		func tag() -> int32;
	}
	public interface Parallel { func tag() -> int32; }
}
]=])
file(WRITE "${work}/interface_inheritance.x" [=[
import "./dependencies/inherited_contracts.x" as contracts;

interface Joined : Left, Right { func score(value: int32) -> int32; }
interface Left : contracts.shapes.Root { func score(value: bool) -> int32; }
interface Right : contracts.shapes.Root, contracts.shapes.Parallel {
	func score(value: string) -> int32;
}
interface Leaf : Joined {}

abstract class Base : Leaf, contracts.shapes.Root {
	public func abstract score(value: int32) -> int32;
	public func score(value: bool) -> int32 { return value ? 4 : 0; }
	public func score(value: string) -> int32 { return value == "ok" ? 8 : 0; }
}
class Item : Base {
	public func override score(value: int32) -> int32 { return value * 3; }
	public func tag() -> int32 { return 7; }
}
class RootOnly : contracts.shapes.Root {
	public func score(value: int32) -> int32 { return value; }
	public func tag() -> int32 { return 0; }
}

func select(view: contracts.shapes.Root) -> int32 { return 1; }
func select(view: Leaf) -> int32 { return 2; }
func read(view: contracts.shapes.Root) -> int32 { return view.score(10); }
func main() -> int32 {
	var leaf: Leaf = Item();
	var root: contracts.shapes.Root = leaf;
	var right: Right = leaf;
	var parallel: contracts.shapes.Parallel = leaf;
	var root_only: contracts.shapes.Root = RootOnly();
	if (leaf.score(10) != 30 || read(root) != 30 || read(leaf) != 30 ||
		leaf.tag() != 7 || right.tag() != 7 || parallel.tag() != 7 ||
		select(leaf) != 2 || select(root) != 1 ||
		!(root is Joined) || !(leaf is contracts.shapes.Root) ||
		root_only is Leaf || (root_only as Leaf) != null) {
		return 99;
	}
	var downcast = root as Leaf;
	var other_root = cast<contracts.shapes.Root>(downcast);
	return other_root.score(10) + downcast.score(true) + downcast.score("ok");
}
]=])
expect_command(0 "" "^$" "${XC}" interface_inheritance.x)
expect_command(42 "" "^$" "${X}" run interface_inheritance.xmod)

file(WRITE "${work}/cyclic_interfaces.x" "interface A : B {} interface B : A {} func main() {}")
expect_command(1 "" "cyclic interface inheritance" "${XC}" cyclic_interfaces.x)

file(WRITE "${work}/noninterface_base.x" "class A {} interface B : A {} func main() {}")
expect_command(1 "" "an interface may only inherit other interfaces" "${XC}" noninterface_base.x)

file(WRITE "${work}/duplicate_base_interface.x" "interface A {} interface B : A, A {} func main() {}")
expect_command(1 "" "duplicate base interface" "${XC}" duplicate_base_interface.x)

file(WRITE "${work}/inherited_contract_conflict.x" [=[
interface A { func run(value: int32) -> int32; }
interface B { func run(value: int32) -> bool; }
interface C : A, B {}
func main() {}
]=])
expect_command(1 "" "conflicting return types for inherited interface method 'C.run'" "${XC}" inherited_contract_conflict.x)

file(WRITE "${work}/redeclared_contract_conflict.x" [=[
interface A { func run() -> int32; }
interface B : A { func run() -> bool; }
func main() {}
]=])
expect_command(1 "" "conflicting return types for inherited interface method 'B.run'" "${XC}" redeclared_contract_conflict.x)

file(WRITE "${work}/missing_inherited_interface_method.x" [=[
interface A { func run(value: int32); }
interface B : A { func run(value: bool); }
class C : B { public func run(value: bool) {} }
func main() {}
]=])
expect_command(1 "" "must implement public method 'A.run'" "${XC}" missing_inherited_interface_method.x)

file(WRITE "${work}/implicit_interface_downcast.x" [=[
interface A {}
interface B : A {}
func main() { var parent: A = null; var child: B = parent; }
]=])
expect_command(1 "" "expected B, got A" "${XC}" implicit_interface_downcast.x)

file(WRITE "${work}/bitwise.x" [=[
func main() -> int32 {
	var masks = [0];
	var i = 0;
	masks[i++] |= 42;
	masks[0] ^= 2;
	masks[0] &= ~1;
	masks[0] <<= 2;
	masks[0] >>= 1;
	if (i == 1 && (-8 >> 2) == -2 && (10 ^ 8 | 4 & 6) == 6) {
		return (masks[0] >> 1) | (1 << 1);
	}
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" bitwise.x)
expect_command(42 "" "^$" "${X}" run bitwise.xmod)

file(WRITE "${work}/bad_shift.x" "func main() -> int32 { return 1 >> 32; }")
expect_command(0 "" "^$" "${XC}" bad_shift.x)
expect_command(1 "" "shift count must be between 0 and 31" "${X}" run bad_shift.xmod)

file(WRITE "${work}/overflow_shift.x" "func main() -> int32 { return 1 << 31; }")
expect_command(0 "" "^$" "${XC}" overflow_shift.x)
expect_command(1 "" "int32 arithmetic overflow" "${X}" run overflow_shift.xmod)

file(WRITE "${work}/bad_bitwise.x" "func main() { var x = ~true; }")
expect_command(1 "" "expected int32, got bool" "${XC}" bad_bitwise.x)

file(WRITE "${work}/concatenation.x" [=[
import "std.io" as io;

class Message {
	public var text: string;
}

func join(a: string, b: string) -> string { return a + b; }

func main() -> int32 {
	var msg = Message();
	msg.text += join("Hello", ", ");
	var words = new string[](1);
	words[0] += join("xlang", "!");
	var result = msg.text + words[0];
	io.println(result);
	switch (result) {
		case "Hello, xlang!": return 42;
		default: return 0;
	}
}
]=])
expect_command(0 "" "^$" "${XC}" concatenation.x)
expect_command(42 "Hello, xlang!\n" "^$" "${X}" run concatenation.xmod)

file(WRITE "${work}/mixed_concatenation.x" "func main() { var x = \"xlang\" + 1; }")
expect_command(1 "" "expected string, got int32" "${XC}" mixed_concatenation.x)

file(WRITE "${work}/string_limit.x" [=[
func main() {
	var s = "x";
	for (var i = 0; i < 24; i++) { s += s; }
}
]=])
expect_command(0 "" "^$" "${XC}" string_limit.x)
expect_command(1 "" "string allocation limit exceeded" "${X}" run string_limit.xmod)

file(WRITE "${work}/dependencies/aliases.x" [=[
public namespace model {
	public using Box = Item;
	public using Status = State;
	using Number = int;
	public using Items = Number[];
	public class Item {
		public var value: Number = 41;
		public func static make() -> Box { return Box(); }
	}
	public enum State { Ready = 1 }
}
]=])
file(WRITE "${work}/type_aliases.x" [=[
import "./dependencies/aliases.x" as dep;
using Box = dep.model.Box;
using Done = void;
namespace local {
	using Box = int32;
	func value(x: Box) -> Box { return x; }
}
func touch() -> Done {}
func main() -> int32 {
	touch();
	var a: Box = Box.make();
	var b: Box = new Box();
	var values: dep.model.Items = [local.value(b.value)];
	if (values[0] != a.value) { return 0; }
	return a.value + cast<int32>(dep.model.Status.Ready);
}
]=])
expect_command(0 "" "^$" "${XC}" type_aliases.x)
expect_command(42 "" "^$" "${X}" run type_aliases.xmod)

file(WRITE "${work}/private_type_alias.x" [=[
import "./dependencies/aliases.x" as dep;
func main() { var n: dep.model.Number = 1; }
]=])
expect_command(1 "" "type alias 'dep.model.Number' is private" "${XC}" private_type_alias.x)

file(WRITE "${work}/cyclic_type_alias.x" "using A = B[]; using B = A; func main() {}")
expect_command(1 "" "cyclic type alias" "${XC}" cyclic_type_alias.x)

file(WRITE "${work}/duplicate_type_alias.x" "class A {} using A = bool; func main() {}")
expect_command(1 "" "duplicate type 'A'" "${XC}" duplicate_type_alias.x)

file(WRITE "${work}/alias_overload.x" [=[
using Count = int;
func f(n: Count) {}
func f(n: int32) {}
func main() {}
]=])
expect_command(1 "" "duplicate function signature 'f'" "${XC}" alias_overload.x)

file(WRITE "${work}/defer.x" [=[
import "std.io" as io;

func choose(flag: bool) -> int32 {
	var result = 42;
	defer {
		var text = "out";
		foreach (word, i : ["er"]) {
			if (i == 0) { io.println(text + word); }
		}
		result = 0;
	}
	if (flag) { defer { io.println("early"); } return result; }
	return result;
}

func main() -> int32 {
	if (true) defer { io.println("branch"); }
	var text = "old";
	defer { io.println(text); }
	for (var i = 0; i < 4; i++) {
		defer { io.println("iteration"); }
		switch (i) {
			case 0: defer { io.println("continue"); } continue;
			case 1: defer { io.println("case"); } break;
			default: break;
		}
		if (i == 2) break;
	}
	{
		defer { io.println("first"); }
		defer { defer { io.println("nested"); } io.println("second"); }
	}
	text = "new";
	if (choose(false) == 42) { return choose(true); }
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" defer.x)
expect_command(42 "branch\ncontinue\niteration\ncase\niteration\niteration\nsecond\nnested\nfirst\nouter\nearly\nouter\nnew\n" "^$" "${X}" run defer.xmod)

file(WRITE "${work}/defer_return.x" "func main() { defer { return; } }")
expect_command(1 "" "'return' cannot leave a defer block" "${XC}" defer_return.x)

file(WRITE "${work}/defer_continue.x" "func main() { while (true) { defer { continue; } } }")
expect_command(1 "" "'continue' requires a loop" "${XC}" defer_continue.x)

file(WRITE "${work}/loop_labels.x" [=[
template<T> func pick(n: T) -> T {
	search: foreach (item : [n]) {
		while (true) { break search; }
		return item;
	}
	return n;
}
func main() -> int32 {
	var total = 0;
	outer: for (var i = 0; i < 4; i++) {
		defer { total += 4; }
		foreach (item : [0, 1]) {
			try {
				switch (i) {
					case 0: continue outer;
					case 1: break outer;
				}
			} finally { total += 8; }
		}
	}
	repeat: while (true) {
		total += 6;
		break repeat;
	}
	repeat: do {
		total += 7;
		while (true) { continue repeat; }
	} while (false);
	return total + pick<int32>(5);
}
]=])
expect_command(0 "" "^$" "${XC}" loop_labels.x)
expect_command(42 "" "^$" "${X}" run loop_labels.xmod)

file(WRITE "${work}/unknown_label.x" "func main() { while (true) { break missing; } }")
expect_command(1 "" "unknown loop label 'missing'" "${XC}" unknown_label.x)
file(WRITE "${work}/duplicate_label.x" "func main() { same: while (true) { same: while (true) {} } }")
expect_command(1 "" "duplicate active loop label 'same'" "${XC}" duplicate_label.x)
file(WRITE "${work}/non_loop_label.x" "func main() { block: {} }")
expect_command(1 "" "a label must precede a loop" "${XC}" non_loop_label.x)
file(WRITE "${work}/cleanup_label.x" "func main() { outer: while (true) { defer { continue outer; } } }")
expect_command(1 "" "unknown loop label 'outer'" "${XC}" cleanup_label.x)

file(WRITE "${work}/range_loops.x" [=[
var calls = 0;
func start() -> int32 { calls = calls * 10 + 1; return -2; }
func stop() -> int32 { calls = calls * 10 + 2; return 3; }
func main() -> int32 {
	var sum = 0;
	count: foreach (n, index : start()..stop()) {
		if (n == 0) { continue count; }
		sum += n + index;
		n = 100;
		index = 100;
	}
	foreach (n : 1..1) { return 1; }
	foreach (n : 2..=1) { return 2; }
	foreach (n : 2147483646..=2147483647) {
		if (n == 2147483647) { sum += 10; }
	}
	var last: uint8 = 255;
	foreach (n : 254..=last) {
		if (n == last) { sum += 12; }
	}
	return sum + calls;
}
]=])
expect_command(0 "" "^$" "${XC}" range_loops.x)
expect_command(42 "" "^$" "${X}" run range_loops.xmod)
file(WRITE "${work}/invalid_range.x" "func main() { foreach (n : 0.5..4.5) {} }")
expect_command(1 "" "range bounds must be integers" "${XC}" invalid_range.x)
file(WRITE "${work}/incomplete_range.x" "func main() { foreach (n : 1..=) {} }")
expect_command(1 "" "expected an upper bound" "${XC}" incomplete_range.x)

file(WRITE "${work}/interpolation.x" [=[
import "std.io" as io;
enum Code { Value = 7 }
var count = 0;
func next() -> int32 { count++; return count; }
template<T> func display(value: T) -> string { return $"<{value}>"; }
func main() -> int32 {
	var wide: uint64 = 18446744073709551615;
	var negative: int64 = -9223372036854775808;
	var ratio: float32 = 0.1;
	var result = $"{{{next()}}} {next()} {false} {ratio} {wide} {negative} {Code.Value}";
	io.println(result);
	io.println($"中文\t{display<bool>(true)} {$"nested {"}"}"} {1 /* } */ + 1}");
	if ($"" == "" && count == 2) { return 42; }
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" interpolation.x)
expect_command(42 "{1} 2 false 0.1 18446744073709551615 -9223372036854775808 7\n中文\t<true> nested } 2\n" "^$" "${X}" run interpolation.xmod)

file(WRITE "${work}/interpolation_type.x" [=[
func main() { var text = $"invalid {[1, 2]}"; }
]=])
expect_command(1 "" "interpolation requires a string, bool, number or enum" "${XC}" interpolation_type.x)
file(WRITE "${work}/interpolation_empty.x" [=[
func main() { var text = $"invalid { }"; }
]=])
expect_command(1 "" "expected an expression in string interpolation" "${XC}" interpolation_empty.x)
file(WRITE "${work}/interpolation_brace.x" [=[
func main() { var text = $"invalid }"; }
]=])
expect_command(1 "" "unescaped '}' in interpolated string" "${XC}" interpolation_brace.x)

file(WRITE "${work}/match_patterns.x" [=[
enum Choice { Yes = 1, No = 2 }
var subject_calls = 0;
var guard_calls = 0;
func subject() -> (int32, (string, int32)) {
	subject_calls++;
	return 5, ("ready", 20);
}
func guard(n: int32) -> bool { guard_calls++; return n == 20; }
template<T> func passthrough(value: T) -> T { return match (value) { var captured => captured }; }
func main() -> int32 {
	var n = match (subject()) {
		(0..5, (_, var candidate)) if guard(candidate) => -1,
		(5..=5, ("waiting", var candidate)) => -2,
		(5, ("ready", var candidate)) if guard(candidate) => candidate,
		(_, (_, _)) => -3,
	};
	var extra = match (Choice.Yes) { Choice.Yes => 10, _ => 0 };
	var signed_case = match (-3) { -3..-1 => 12, _ => 0 };
	if (subject_calls != 1 || guard_calls != 1) { return 0; }
	return passthrough<int32>(n + extra + signed_case);
}
]=])
expect_command(0 "" "^$" "${XC}" match_patterns.x)
expect_command(42 "" "^$" "${X}" run match_patterns.xmod)
file(WRITE "${work}/incomplete_match.x" "func main() -> int32 { return match (1) { 1 => 42 }; }")
expect_command(1 "" "match requires a final unguarded pattern" "${XC}" incomplete_match.x)
file(WRITE "${work}/unreachable_match.x" "func main() -> int32 { return match (1) { _ => 42, 1 => 0 }; }")
expect_command(1 "" "unreachable match arm" "${XC}" unreachable_match.x)
file(WRITE "${work}/duplicate_match_binding.x" "func main() -> int32 { return match ((1, 2)) { (var n, var n) => n }; }")
expect_command(1 "" "duplicate pattern binding 'n'" "${XC}" duplicate_match_binding.x)
file(WRITE "${work}/wrong_match_shape.x" "func main() -> int32 { return match (1) { (_, _) => 42 }; }")
expect_command(1 "" "tuple pattern requires a tuple with the same number of elements" "${XC}" wrong_match_shape.x)

file(WRITE "${work}/struct_values.x" [=[
struct Point { x: int32; y: int32; }
struct Cell { point: Point; const id: int32; }
var lookups = 0;
func index() -> int32 { lookups++; return 0; }
func bump(p: Point) -> Point { p.x++; return p; }
func main() -> int32 {
	var original = Cell(Point(10, 7), 12);
	var copy = original;
	copy.point.x += 3;
	copy.point.y++;
	var points = [copy.point];
	points[index()].x += 2;
	var changed = bump(copy.point);
	if (original.point != Point(10, 7) || copy.point != Point(13, 8) ||
		lookups != 1 || typeof(original) != "Cell" || copy.id != 12) { return 0; }
	return points[0].x + changed.x + original.point.x + new Point(3, 0).x;
}
]=])
expect_command(0 "" "^$" "${XC}" struct_values.x)
expect_command(42 "" "^$" "${X}" run struct_values.xmod)

file(WRITE "${work}/struct_recursive.x" "struct Node { children: Node[]; } func main() {}")
expect_command(1 "" "recursive struct value layout" "${XC}" struct_recursive.x)
file(WRITE "${work}/struct_recursive_signature.x" "struct Node { make: func() -> Node; } func main() {}")
expect_command(1 "" "recursive struct value layout" "${XC}" struct_recursive_signature.x)
file(WRITE "${work}/struct_duplicate.x" "struct Pair { a: int32; a: int32; } func main() {}")
expect_command(1 "" "duplicate struct field 'a'" "${XC}" struct_duplicate.x)
file(WRITE "${work}/struct_const.x" "struct Item { const key: int32; } func main() { var item = Item(1); item.key = 2; }")
expect_command(1 "" "assignment target must be a mutable" "${XC}" struct_const.x)
file(WRITE "${work}/struct_nominal.x" "struct A { x: int32; } struct B { x: int32; } func main() { var n: A = B(42); }")
expect_command(1 "" "expected A, got B" "${XC}" struct_nominal.x)
file(WRITE "${work}/escape_analysis.x" [=[
struct Pair { first: int32; second: int32; }
var calls = 0;
func remember(n: int32) -> int32 { calls = calls * 10 + n; return n; }
func local_field() -> int32 {
	var pair = Pair(remember(4), remember(2));
	return pair.first * 10 + pair.second;
}
func main() -> int32 {
	var value = local_field();
	if (calls != 42) { return 0; }
	return value;
}
]=])
expect_command(0 "" "^$" "${XC}" escape_analysis.x)
expect_command(42 "" "^$" "${X}" run escape_analysis.xmod)

file(WRITE "${work}/generators.x" [=[
var events = 0;
func generator sequence(first: int32) -> int32 {
	events = events * 10 + 1;
	defer { events = events * 10 + 4; }
	try {
		foreach (n : first..first + 3) { yield n; }
	} finally { events = events * 10 + 3; }
}
func main() -> int32 {
	var generated: generator<int32> = sequence(20);
	if (events != 0 || typeof(generated) != "generator<int32>") { return 0; }
	var total = 0;
	outer: while (true) {
		foreach (n, index : generated) {
			total += n + index;
			if (index == 1) { break outer; }
		}
	}
	foreach (n : generated) { return 1; }
	if (events != 134) { return 0; }
	return total;
}
]=])
expect_command(0 "" "^$" "${XC}" generators.x)
expect_command(42 "" "^$" "${X}" run generators.xmod)

file(WRITE "${work}/generator_exceptions.x" [=[
var cleaned = false;
func generator failing() -> int32 {
	defer { cleaned = true; }
	yield 40;
	throw "failure";
}
func generator relay() -> int32 {
	foreach (n : failing()) { yield n; }
}
func main() -> int32 {
	var total = 0;
	try {
		foreach (n : relay()) { total += n; }
	} catch (error: string) {
		if (error == "failure" && cleaned) { return total + 2; }
	}
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" generator_exceptions.x)
expect_command(42 "" "^$" "${X}" run generator_exceptions.xmod)

file(WRITE "${work}/generator_gc.x" [=[
func generator words() -> string {
	foreach (n : 0..2000) {
		var text = $"word-{n}";
		yield text;
		if (text != $"word-{n}") { throw "lost suspended local"; }
	}
}
func main() -> int32 {
	var seen = 0;
	foreach (value, index : words()) {
		if (value != $"word-{index}") { return 0; }
		seen++;
	}
	if (seen == 2000) { return 42; }
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" generator_gc.x)
expect_command(42 "" "^$" "${X}" run generator_gc.xmod)

file(WRITE "${work}/generator_templates.x" [=[
template<T> func generator empty() -> T { return; }
template<T> func generator single(value: T) -> T { yield value; }
template<T> func count(values: generator<T>) -> int32 {
	var result = 0;
	foreach (item : values) { result++; }
	return result;
}
func main() -> int32 {
	var none: generator<int32> = empty();
	return 41 + count(none) + count(single("one"));
}
]=])
expect_command(0 "" "^$" "${XC}" generator_templates.x)
expect_command(42 "" "^$" "${X}" run generator_templates.xmod)

file(WRITE "${work}/generator_wrong_type.x" "func generator bad() -> int32 { yield true; } func main() {}")
expect_command(1 "" "expected int32, got bool" "${XC}" generator_wrong_type.x)
file(WRITE "${work}/generator_cleanup_yield.x" "func generator bad() -> int32 { defer { yield 1; } } func main() {}")
expect_command(1 "" "generator yield requires a value and must be outside a cleanup" "${XC}" generator_cleanup_yield.x)
file(WRITE "${work}/generator_await.x" "func async work() {} func generator bad() -> int32 { await work(); } func main() {}")
expect_command(1 "" "a generator cannot await a task" "${XC}" generator_await.x)

file(WRITE "${work}/dependencies/global_state.x" [=[
import "std.io" as io;
namespace state {
	public var counter: int32 = start();
	var secret = 1;
	func start() -> int32 { io.println("dependency"); return 38; }
	public func increment() { counter += secret; }
}
]=])
file(WRITE "${work}/globals.x" [=[
import "./dependencies/global_state.x" as dep;
import "./dependencies/global_state.x" as same;
import "std.io" as io;

class Key {}
var const key: Key = Key();
var const counts = [dep.state.counter];
namespace main_state {
	var value = init();
	func init() -> int32 { io.println("root"); return dep.state.counter; }
	func read() -> int32 { return value; }
}
func main() -> int32 {
	var value = 0;
	value++;
	same.state.counter += value;
	dep.state.increment();
	counts[0]++;
	if (key == null || counts[0] != 39 || main_state.read() != 38) { return 0; }
	return same.state.counter + 2;
}
]=])
expect_command(0 "" "^$" "${XC}" globals.x)
expect_command(42 "dependency\nroot\n" "^$" "${X}" run globals.xmod)

file(WRITE "${work}/private_global.x" [=[
import "./dependencies/global_state.x" as dep;
func main() -> int32 { return dep.state.secret; }
]=])
expect_command(1 "" "global variable 'dep.state.secret' is private" "${XC}" private_global.x)

file(WRITE "${work}/const_global.x" "var const value = 1; func main() { value = 2; }")
expect_command(1 "" "assignment target must be a mutable variable" "${XC}" const_global.x)

file(WRITE "${work}/forward_global.x" "var first = second; var second: int32 = 2; func main() {}")
expect_command(0 "" "^$" "${XC}" forward_global.x)
expect_command(1 "" "read of uninitialized global variable" "${X}" run forward_global.xmod)

file(WRITE "${work}/exceptions.x" [=[
import "std.io" as io;

interface Problem { func code() -> int32; }
class Error : Problem { public func code() -> int32 { return 42; } }

func crash() -> int32 {
	defer { io.println("function defer"); }
	throw Error();
}

func test() -> int32 {
	try {
		try {
			defer { io.println("try defer"); }
			return crash();
		} catch (n: int32) {
			return n;
		} catch (p: Problem) {
			if (p.code() != 42) { return 0; }
			defer { io.println("catch defer"); }
			throw;
		} finally {
			io.println("inner finally");
		}
	} catch (err: Error) {
		return err.code();
	} finally {
		io.println("outer finally");
	}
}

func main() -> int32 {
	var result = 0;
	for (var i = 0; i < 3; i++) {
		try {
			if (i == 0) continue;
			if (i == 1) {
				try { throw "original"; }
				finally {
					try { throw 1; }
					catch (: int32) { io.println("cleanup caught"); }
					throw "replacement";
				}
			}
			break;
		} catch (text: string) {
			if (text == "replacement") { result = test(); }
		} finally {
			io.println("loop finally");
		}
	}
	try { throw [1]; } catch { return result; }
}
]=])
expect_command(0 "" "^$" "${XC}" exceptions.x)
expect_command(42 "loop finally\ncleanup caught\nfunction defer\ntry defer\ncatch defer\ninner finally\nouter finally\nloop finally\nloop finally\n" "^$" "${X}" run exceptions.xmod)

file(WRITE "${work}/uncaught.x" [=[
import "std.io" as io;
func main() { defer { io.println("cleanup"); } throw "failed"; }
]=])
expect_command(0 "" "^$" "${XC}" uncaught.x)
expect_command(1 "cleanup\n" "uncaught exception: failed" "${X}" run uncaught.xmod)

file(WRITE "${work}/unhandled_try.x" "func main() { try {} }")
expect_command(1 "" "requires a catch or finally block" "${XC}" unhandled_try.x)

file(WRITE "${work}/misplaced_rethrow.x" "func main() { throw; }")
expect_command(1 "" "requires a catch block" "${XC}" misplaced_rethrow.x)

file(WRITE "${work}/catch_order.x" "func main() { try {} catch {} catch (n: int32) {} }")
expect_command(1 "" "catch-all must be the last" "${XC}" catch_order.x)

file(WRITE "${work}/tuples.x" [=[
using Pair = (int32, bool);
var calls = 0;

class Holder { public var pair: Pair = (0, false); }

func pair() -> int32, bool {
	calls++;
	return 42, true;
}

func identity(value: (Pair, string), unused: int32) -> (Pair, string) { return value; }

func main() -> int32 {
	var holder = Holder();
	holder.pair = pair();
	var inner: Pair = (0, false);
	var text = "";
	tuple(inner, text) = identity((holder.pair, "yes"), 0);
	var values = [0, 0];
	var i = 0;
	var okay = false;
	tuple(values[i++], okay) = inner;
	try {
		throw (inner, text);
	} catch (nested: (Pair, string)) {
		if (nested != ((42, true), "yes") || calls != 1 || i != 1 || !okay) { return 0; }
	}
	values[1] = 40;
	tuple(values[0], values[1]) = (values[1], values[0]);
	return values[1];
}
]=])
expect_command(0 "" "^$" "${XC}" tuples.x)
expect_command(42 "" "^$" "${X}" run tuples.xmod)

file(WRITE "${work}/tuple_arity.x" "func pair() -> int32, bool { return 1, false, 3; } func main() {}")
expect_command(1 "" "tuple has the wrong number of elements" "${XC}" tuple_arity.x)

file(WRITE "${work}/tuple_const.x" "func main() { var const a = 1; var b = false; tuple(a, b) = (2, true); }")
expect_command(1 "" "tuple assignment requires a mutable target" "${XC}" tuple_const.x)

file(WRITE "${work}/tuple_mismatch.x" "func main() { var a = 1; var b = false; tuple(a, b) = (true, 2); }")
expect_command(1 "" "expected int32, got bool" "${XC}" tuple_mismatch.x)

file(WRITE "${work}/dependencies/operators.x" [=[
public class Number {
	public var value: int32;
	construct(value: int32) { this.value = value; }
	public operator +(other: Number) -> Number { return Number(this.value + other.value); }
	public operator +(delta: int32) -> Number { return Number(this.value + delta); }
	public operator -() -> Number { return Number(-this.value); }
	public operator <<(bits: int32) -> Number { return Number(this.value << bits); }
	public operator <(other: Number) -> bool { return this.value < other.value; }
}
public operator +(left: int32, right: Number) -> Number { return right + left; }
]=])
file(WRITE "${work}/operators.x" [=[
import "./dependencies/operators.x" as ops;
import "./dependencies/operators.x" as same;

enum Step { Two = 2 }
operator +(left: ops.Number, step: Step) -> ops.Number { return left + cast<int32>(step); }

func main() -> int32 {
	var first = ops.Number(9) + same.Number(10);
	var result = (2 + first) << 1;
	if (!(first < result) || (-result).value != -42) { return 0; }
	return (result + Step.Two).value - 2;
}
]=])
expect_command(0 "" "^$" "${XC}" operators.x)
expect_command(42 "" "^$" "${X}" run operators.xmod)

file(WRITE "${work}/private_operator.x" [=[
class Number { operator -() -> int32 { return 1; } }
func main() -> int32 { return -Number(); }
]=])
expect_command(1 "" "member 'Number.operator -' is not accessible" "${XC}" private_operator.x)

file(WRITE "${work}/operator_comparison_result.x" [=[
class Number { public operator ==(other: Number) -> int32 { return 1; } }
func main() {}
]=])
expect_command(1 "" "expected bool, got int32" "${XC}" operator_comparison_result.x)

file(WRITE "${work}/operator_scalar_override.x" [=[
operator +(a: int32, b: int32) -> int32 { return a - b; }
func main() {}
]=])
expect_command(1 "" "a module operator requires a class, interface or enum parameter" "${XC}" operator_scalar_override.x)

file(WRITE "${work}/dependencies/callbacks.x" [=[
public func adjust(n: int32) -> int32 { return n + 1; }
public func adjust(n: bool) -> bool { return !n; }
]=])
file(WRITE "${work}/closures.x" [=[
import "./dependencies/callbacks.x" as lib;

using Handler = func(int32) -> int32;
var const next: Handler = lib.adjust;
var calls = [0];

class Holder { public var invoke: Handler = next; }

func make(offset: int32) -> Handler {
	var state = calls;
	var fn = func([offset, state], n: int32) -> int32 {
		var nested = func([offset], step: int32) -> int32 { return offset + step; };
		state[0]++;
		return nested(n);
	};
	offset = 0;
	return fn;
}

func apply(cb: func(int32) -> int32, n: int32) -> int32 { return cb(n); }

func main() -> int32 {
	var hold = Holder();
	if (hold.invoke(0) != 1 || next(2) != 3) { return 0; }
	var fn = make(39);
	hold.invoke = fn;
	var result = apply(hold.invoke, next(1));
	var answer = make(result)(calls[0]);
	if (calls[0] != 2) { return 0; }
	func() { calls[0]++; }();
	return answer;
}
]=])
expect_command(0 "" "^$" "${XC}" closures.x)
expect_command(42 "" "^$" "${X}" run closures.xmod)

file(WRITE "${work}/mutable_capture.x" [=[
func main() {
	var n = 1;
	var f = func([n]) { n++; };
}
]=])
expect_command(1 "" "requires a mutable variable" "${XC}" mutable_capture.x)

file(WRITE "${work}/missing_capture.x" [=[
func main() {
	var n = 1;
	var f = func() -> int32 { return n; };
}
]=])
expect_command(1 "" "unknown variable 'n'" "${XC}" missing_capture.x)

file(WRITE "${work}/ambiguous_function_value.x" [=[
import "./dependencies/callbacks.x" as lib;
func main() { var f = lib.adjust; }
]=])
expect_command(1 "" "requires an unambiguous signature" "${XC}" ambiguous_function_value.x)

file(WRITE "${work}/indirect_call_type.x" [=[
func main() {
	var f = func(n: int32) -> int32 { return n; };
	f(true);
}
]=])
expect_command(1 "" "expected int32, got bool" "${XC}" indirect_call_type.x)

file(WRITE "${work}/closure_nesting.x" [=[
func main() {
	var pair = (func() {}, false);
	for (var i = 0; i < 5000; i++) {
		var f = func([pair]) {};
		pair = (f, true);
	}
}
]=])
expect_command(0 "" "^$" "${XC}" closure_nesting.x)
expect_command(0 "" "^$" "${X}" run closure_nesting.xmod)

file(WRITE "${work}/dependencies/typed_arrays.x" [=[
public namespace model {
	public interface Value { func read() -> int32; }
	public class Item : Value {
		public func read() -> int32 { return 40; }
	}
	public enum State { Ready = 1 }
	public func read(items: Value[]) -> int32 { return items[0].read(); }
}
]=])
file(WRITE "${work}/typed_arrays.x" [=[
import "./dependencies/typed_arrays.x" as lib;

using Callback = func() -> int32;
using Pair = (lib.model.State, int32);

func main() -> int32 {
	var items = new lib.model.Value[](2);
	if (items[0] != null) { return 0; }
	items[0] = lib.model.Item();
	var states: lib.model.State[] = [lib.model.State.Ready];
	var pairs: Pair[] = [(states[0], lib.model.read(items))];
	var matrix: int32[][] = [[1, 2], [3], []];
	var outer = new int32[][](1);
	outer[0] = matrix[0];
	outer[0][0] += 1;
	var sum = 0;
	foreach (row : matrix) { sum += len(row); }
	if (matrix[0][0] != 2 || sum != 3) { return 0; }
	var callbacks = new Callback[](1);
	var callback = func([callbacks, pairs]) -> int32 {
		var state = lib.model.State.Ready;
		var n = 0;
		tuple(state, n) = pairs[0];
		return cast<int32>(state) + n + len(callbacks);
	};
	callbacks[0] = callback;
	return callbacks[0]();
}
]=])
expect_command(0 "" "^$" "${XC}" typed_arrays.x)
expect_command(42 "" "^$" "${X}" run typed_arrays.xmod)

file(WRITE "${work}/uninitialized_nested_array.x" "func main() -> int32 { var a = new int32[][](1); return len(a[0]); }")
expect_command(0 "" "^$" "${XC}" uninitialized_nested_array.x)
expect_command(1 "" "read of uninitialized array element" "${X}" run uninitialized_nested_array.xmod)

file(WRITE "${work}/invariant_array.x" "class A {} class B : A {} func main() { var bases: A[] = [A()]; var derived = [B()]; bases = derived; }")
expect_command(1 "" "expected A\\[\\], got B" "${XC}" invariant_array.x)

file(WRITE "${work}/dependencies/identical_type_name.x" "public class Item {}")
file(WRITE "${work}/foreign_array_types.x" [=[
import "./dependencies/identical_type_name.x" as other;
class Item {}
func main() { var a = [Item()]; var b = [other.Item()]; a = b; }
]=])
expect_command(1 "" "incompatible declarations of type" "${XC}" foreign_array_types.x)

file(WRITE "${work}/integer_widths.x" [=[
using Large = uint64;
var const maximum: Large = 18446744073709551615;
var const minimum: int64 = -9223372036854775808;
class Numbers { public var small: int8; public var wide: uint32; }
func pick(n: int8) -> int32 { return 0; }
func pick(n: int32) -> int32 { return n; }
func accept(n: int16) -> int32 { return cast<int32>(n); }

func main() -> int32 {
	var n = Numbers();
	if (n.small != 0 || n.wide != 0) { return 0; }
	n.small = -128;
	n.small++;
	if (n.small != -127 || (n.small >> 1) != -64) { return 0; }
	var u8: uint8 = 255;
	var u16: uint16 = 65535;
	var b: byte = ~0;
	var u32: uint32 = 4294967295;
	if ((u8 & 15) != 15 || (u16 ^ 65534) != 1 || b != 255 || u32 / 3 != 1431655765) { return 0; }
	if (maximum / 3 != 6148914691236517205 || maximum % 3 != 0) { return 0; }
	if (minimum / 2 != -4611686018427387904 || minimum % -1 != 0 || 1 < minimum) { return 0; }
	var samples = new int64[](2);
	samples[1] = (40 + 1) + 1;
	var total: int64 = 0;
	foreach (item : samples) { total += item; }
	switch (total) {
		case 42: return accept(40) + pick(2);
		default: return 0;
	}
}
]=])
expect_command(0 "" "^$" "${XC}" integer_widths.x)
expect_command(42 "" "^$" "${X}" run integer_widths.xmod)

file(WRITE "${work}/integer_literal_range.x" "func main() { var x: int8 = 128; }")
expect_command(1 "" "integer literal is out of range for int8" "${XC}" integer_literal_range.x)

file(WRITE "${work}/integer_add_overflow.x" "func main() { var x: uint64 = 18446744073709551615; x++; }")
expect_command(0 "" "^$" "${XC}" integer_add_overflow.x)
expect_command(1 "" "uint64 arithmetic overflow" "${X}" run integer_add_overflow.xmod)

file(WRITE "${work}/integer_mul_overflow.x" "func main() { var x: int64 = -4611686018427387904; x *= -3; }")
expect_command(0 "" "^$" "${XC}" integer_mul_overflow.x)
expect_command(1 "" "int64 arithmetic overflow" "${X}" run integer_mul_overflow.xmod)

file(WRITE "${work}/integer_div_overflow.x" "func main() { var x: int64 = -9223372036854775808; x /= -1; }")
expect_command(0 "" "^$" "${XC}" integer_div_overflow.x)
expect_command(1 "" "int64 arithmetic overflow" "${X}" run integer_div_overflow.xmod)

file(WRITE "${work}/integer_cast_overflow.x" "func main() { var x: int16 = -1; var n = cast<uint16>(x); }")
expect_command(0 "" "^$" "${XC}" integer_cast_overflow.x)
expect_command(1 "" "uint16 arithmetic overflow" "${X}" run integer_cast_overflow.xmod)

file(WRITE "${work}/integer_shift_width.x" "func main() { var x: uint8 = 1; x <<= 8; }")
expect_command(0 "" "^$" "${XC}" integer_shift_width.x)
expect_command(1 "" "shift count is out of range for integer width" "${X}" run integer_shift_width.xmod)

file(WRITE "${work}/floating_widths.x" [=[
var const exact: float16 = 1.00048828125;
func size(n: float32) -> int32 { return cast<int32>(n); }
func which(n: float32) -> int32 { return 0; }
func which(n: float64) -> int32 { return cast<int32>(n); }
class Grid { public var cell: float16; }

func main() -> int32 {
	var grid = Grid();
	if (grid.cell != 0 || exact != 1.0 || -exact != -1.0) { return 0; }
	grid.cell += 0.000000059604644775390625;
	if (grid.cell == 0.0) { return 0; }
	var f: float32 = 16777217;
	var g: float32 = (2.0 + 2) / 2;
	if (f != 16777216 || g != 2 || 0.5 >= g) { return 0; }
	g++;
	var values: float64[] = [1e-3, 2E+1];
	var negative = cast<int64>(-3.9);
	var wide: uint64 = 16777219;
	if (negative != -3 || cast<float32>(wide) != 16777220 || values[0] + 1 != 1.001) { return 0; }
	return size(g) + which(values[1] + 19);
}
]=])
expect_command(0 "" "^$" "${XC}" floating_widths.x)
expect_command(42 "" "^$" "${X}" run floating_widths.xmod)

file(WRITE "${work}/float_literal_range.x" "func main() { var x: float16 = 65520.0; }")
expect_command(1 "" "floating-point literal is out of range for float16" "${XC}" float_literal_range.x)

file(WRITE "${work}/float_overflow.x" "func main() { var x: float32 = 3e38; x *= 2; }")
expect_command(0 "" "^$" "${XC}" float_overflow.x)
expect_command(1 "" "float32 arithmetic overflow" "${X}" run float_overflow.xmod)

file(WRITE "${work}/float_zero.x" "func main() { var x: float64 = 1.0; x /= -0.0; }")
expect_command(0 "" "^$" "${XC}" float_zero.x)
expect_command(1 "" "division by zero" "${X}" run float_zero.xmod)

file(WRITE "${work}/float_unsigned_range.x" "func main() { var n = cast<uint64>(18446744073709551616.0); }")
expect_command(0 "" "^$" "${XC}" float_unsigned_range.x)
expect_command(1 "" "uint64 arithmetic overflow" "${X}" run float_unsigned_range.xmod)

file(WRITE "${work}/float_exponent.x" "func main() { var n = 1e+; }")
expect_command(1 "" "expected digits in floating-point exponent" "${XC}" float_exponent.x)

file(WRITE "${work}/dynamic_objects.x" [=[
using Pair = (int32, bool);
using Callback = func(int32) -> int32;
namespace model {
	interface Readable { func read() -> int32; }
	class Base {}
	class Item : Base, Readable { public func read() -> int32 { return 40; } }
}
class Holder { public var data: object; }
enum Mode { Ready = 2 }
var data: object = Mode.Ready;
func echo(x: object) -> object { return x; }
func choose(n: object) -> int32 { return 0; }
func choose(n: int32) -> int32 { return n; }

func main() -> int32 {
	var h = Holder();
	if (typeof(h.data) != "null" || h.data is object || typeof(null) != "null") { return 0; }
	var item: model.Base = model.Item();
	h.data = echo(item);
	if (!(h.data is model.Readable) || typeof(h.data) != "model.Item") { return 0; }
	var reader = h.data as model.Readable;
	var values = new object[](4);
	values[0] = data;
	values[1] = (42, true);
	values[2] = func(n: int32) -> int32 { return n + 1; };
	values[3] = values;
	if (!(values[0] is Mode) || values[0] is int32 || typeof(values[0]) != "Mode") { return 0; }
	if (typeof(values[1]) != "(int32, bool)" || cast<Pair>(values[1]) != (42, true)) { return 0; }
	if (typeof(values[2]) != "func(int32) -> int32" || cast<Callback>(values[2])(1) != 2) { return 0; }
	if (!(values[3] is object[]) || typeof(values[3]) != "object[]" || values[3] != values) { return 0; }
	var v: object = 2;
	if (v != 2 || v == true || v as model.Readable != null || typeof(cast<uint64>(1)) != "uint64") { return 0; }
	try { throw v; } catch (thrown: object) {
		return reader.read() + choose(cast<int32>(thrown));
	}
}
]=])
expect_command(0 "" "^$" "${XC}" dynamic_objects.x)
expect_command(42 "" "^$" "${X}" run dynamic_objects.xmod)

file(WRITE "${work}/bad_dynamic_cast.x" "func main() { var x: object = true; var n = cast<int32>(x); }")
expect_command(0 "" "^$" "${XC}" bad_dynamic_cast.x)
expect_command(1 "" "object value does not match the requested cast type" "${X}" run bad_dynamic_cast.xmod)

file(WRITE "${work}/bad_dynamic_as.x" "func main() { var x: object = 1; var n = x as int32; }")
expect_command(1 "" "'as' requires a nullable object, class or interface target" "${XC}" bad_dynamic_as.x)

file(WRITE "${work}/reflect_void.x" "func f() {} func main() { var name = typeof(f()); }")
expect_command(1 "" "typeof requires a value" "${XC}" reflect_void.x)

file(WRITE "${work}/dependencies/function_templates.x" [=[
public namespace shared {
	public template<T> func repeat(value: T, count: int32) -> T[] {
		var result = new T[](count);
		for (var i = 0; i < count; i++) { result[i] = value; }
		return result;
	}
	template<T> func hidden(value: T) -> T { return value; }
}
]=])
file(WRITE "${work}/function_templates.x" [=[
import "./dependencies/function_templates.x" as dep;

template<T> func get(value: T, count: int32) -> T {
	if (count == 0) { return value; }
	return get<T>(value, count - 1);
}

template<T, U> func pair(first: T, second: U) -> T, U { return first, second; }

template<T> func snapshot(value: T) -> func() -> T {
	return func([value]) -> T { return value; };
}

func main() -> int32 {
	var n = 0;
	var flag = false;
	tuple(n, flag) = pair<int32, bool>(get<int32>(41, 2), get<bool>(true, 1));
	var callback = snapshot<int32>(n);
	var truth = snapshot<bool>(flag);
	var rows = dep.shared.repeat<int32[]>([1], 2);
	if (truth() && n < (42) && len(rows[0]) == 1 && get<int32>(n, 0) == 41) {
		return callback() + rows[1][0];
	}
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" function_templates.x)
expect_command(42 "" "^$" "${X}" run function_templates.xmod)

file(WRITE "${work}/private_function_template.x" [=[
import "./dependencies/function_templates.x" as dep;
func main() { dep.shared.hidden<int32>(0); }
]=])
expect_command(1 "" "function template 'dep.shared.hidden' is private" "${XC}" private_function_template.x)

file(WRITE "${work}/function_template_arity.x" [=[
template<T> func f(x: T) -> T { return x; }
func main() { f<int32, bool>(0); }
]=])
expect_command(1 "" "function template 'f' expects 1 type argument" "${XC}" function_template_arity.x)

file(WRITE "${work}/function_template_bad_type.x" [=[
template<T> func plus(x: T) -> T { return x + x; }
func main() { plus<bool>(true); }
]=])
expect_command(1 "" "expected int32, got bool" "${XC}" function_template_bad_type.x)

file(WRITE "${work}/dependencies/type_templates.x" [=[
public namespace model {
	public template<T> interface Reader { func read() -> T; }
	public template<T> interface Extended : Reader<T> { func other() -> T; }
	public template<T> class Box : Extended<T> {
		var value: T;
		public var next: Box<T>;
		construct(value: T) { this.value = value; }
		public func read() -> T { return this.value; }
		public func other() -> T { return this.value; }
		public func static make(value: T) -> Box<T> { return new Box<T>(value); }
	}
	template Hidden<T> {}
}
]=])
file(WRITE "${work}/type_templates.x" [=[
import "./dependencies/type_templates.x" as dep;
using IntBox = dep.model.Box<int32>;
using Reader = dep.model.Reader<int32>;

class Derived : dep.model.Box<int32> {
	construct(value: int32) { super(value); }
}

template Pair<A, B> {
	public var first: A;
	public var second: B;
	construct(first: A, second: B) { this.first = first; this.second = second; }
}

template<T> func wrap(value: T) -> dep.model.Box<T> {
	return dep.model.Box<T>(value);
}

func main() -> int32 {
	var box = IntBox.make(40);
	var late = wrap<bool>(true);
	var matrix = new dep.model.Box<int32>[](1);
	matrix[0] = Derived(1);
	var read: Reader = matrix[0];
	var mixed = new Pair<Reader, dep.model.Box<bool>>(box, late);
	var dynamic: object = mixed.second;
	if (!(dynamic is dep.model.Box<bool>) || dynamic is IntBox || mixed.second.next != null) { return 0; }
	if (typeof(dynamic) != "model.Box<bool>" || !mixed.second.read()) { return 0; }
	return mixed.first.read() + read.read() + matrix[0].other();
}
]=])
expect_command(0 "" "^$" "${XC}" type_templates.x)
expect_command(42 "" "^$" "${X}" run type_templates.xmod)

file(WRITE "${work}/private_type_template.x" [=[
import "./dependencies/type_templates.x" as dep;
func main() { var x = new dep.model.Hidden<int32>(); }
]=])
expect_command(1 "" "type template 'dep.model.Hidden' is private" "${XC}" private_type_template.x)

file(WRITE "${work}/different_template_types.x" [=[
template Box<T> {}
func main() { var a = Box<int32>(); a = Box<bool>(); }
]=])
expect_command(1 "" "expected Box<int32>, got Box<bool>" "${XC}" different_template_types.x)

file(WRITE "${work}/cyclic_generic_interface.x" [=[
template<T> interface Cycle : Cycle<T> {}
using Bad = Cycle<int32>;
func main() {}
]=])
expect_command(1 "" "cyclic interface inheritance" "${XC}" cyclic_generic_interface.x)

file(WRITE "${work}/infer_templates.x" [=[
import "./dependencies/type_templates.x" as dep;
import "./dependencies/function_templates.x" as util;

template<T> func read(item: dep.model.Reader<T>) -> T { return item.read(); }
template<T> func first(items: T[]) -> T { return items[0]; }
template<T> func apply(callback: func() -> T) -> T { return callback(); }
template<T, U> func unpack(pair: (T, U)) -> T {
	var result: T = first(util.shared.repeat(cast<T>(42), 1));
	var other: U = cast<U>(cast<object>(true));
	tuple(result, other) = pair;
	return result;
}
template<T> func unbox(value: object) -> T { return cast<T>(value); }
template<T> func select(n: T) -> int32 { return 1; }
func select(n: int32) -> int32 { return 2; }

func main() -> int32 {
	var box = dep.model.Box<int32>(39);
	var n: int32 = unbox(read(box));
	var pair = (n, true);
	var callback = func([pair]) -> int32 { return unpack(pair); };
	return apply(callback) + select(n) + select(true);
}
]=])
expect_command(0 "" "^$" "${XC}" infer_templates.x)
expect_command(42 "" "^$" "${X}" run infer_templates.xmod)

file(WRITE "${work}/conflicting_template_inference.x" [=[
template<T> func choose(a: T, b: T) -> T { return a; }
func main() { var x = choose(1, true); }
]=])
expect_command(1 "" "conflicting deductions for template parameter 'T'" "${XC}" conflicting_template_inference.x)

file(WRITE "${work}/missing_template_inference.x" [=[
template<T> func count(items: T[]) -> int32 { return len(items); }
func main() { var x = count([]); }
]=])
expect_command(1 "" "cannot infer type argument 'T' for 'count'" "${XC}" missing_template_inference.x)

# Declare the bounded types in an imported source so their names are resolved in the defining module.
file(WRITE "${work}/dependencies/template_bounds.x" [=[
public interface Sized { func size() -> int32; }
public template<V> interface Reader { func read() -> V; }
public template<T: Sized & Reader<V>, V> func sizeOf(value: T, witness: V) -> int32 {
	return value.size();
}
public template<T: Sized> class Holder {
	public var stored: T;
	construct(value: T) { this.stored = value; }
}
]=])
file(WRITE "${work}/template_bounds.x" [=[
import "./dependencies/template_bounds.x" as bounds;
func wrap(item: Child) -> bounds.Holder<Child> { return new bounds.Holder<Child>(item); }
class Base : bounds.Sized, bounds.Reader<int32> {
	public func size() -> int32 { return 21; }
	public func read() -> int32 { return 1; }
}
class Child : Base {}
func main() -> int32 {
	var box = wrap(new Child());
	return bounds.sizeOf(box.stored, 0) + bounds.sizeOf<Child, int32>(box.stored, 0);
}
]=])
expect_command(0 "" "^$" "${XC}" template_bounds.x)
expect_command(42 "" "^$" "${X}" run template_bounds.xmod)

file(WRITE "${work}/template_bound_unsatisfied.x" [=[
import "./dependencies/template_bounds.x" as bounds;
class Partial : bounds.Sized { public func size() -> int32 { return 42; } }
func main() -> int32 { return bounds.sizeOf(new Partial(), 0); }
]=])
expect_command(1 "" "type 'Partial' does not satisfy bound 'Reader<int32>'" "${XC}" --check template_bound_unsatisfied.x)

file(WRITE "${work}/template_bound_invalid_type.x" [=[
template<T: int32> class Broken {}
func bad() -> Broken<int32> { return new Broken<int32>(); }
func main() {}
]=])
expect_command(1 "" "template type bound must name a class or interface" "${XC}" --check template_bound_invalid_type.x)

file(WRITE "${work}/dynamic_fields.x" [=[
interface Item { func n() -> int32; }
class Value : Item { public func n() -> int32 { return 1; } }
class Parent { public var count: int32 = 1; protected var hidden: int32 = 42; }
class Record : Parent {
	public var value: Item;
	public var child: Record;
}

func main() -> int32 {
	var record = Record();
	var erased: object = record;
	if (erased.value != null || typeof(erased.count) != "int32") { return 0; }
	erased.count = 41;
	erased.value = Value();
	erased.child = Record();
	erased.child.count = 2;
	if (record.child.count != 2) { return 0; }
	erased.child = null;
	if (record.child != null) { return 0; }
	return cast<int32>(erased.count) + cast<Item>(erased.value).n();
}
]=])
expect_command(0 "" "^$" "${XC}" dynamic_fields.x)
expect_command(42 "" "^$" "${X}" run dynamic_fields.xmod)

file(WRITE "${work}/private_dynamic_field.x" "class C { var hidden: int32 = 42; } func main() { var c: object = C(); var x = c.hidden; }")
expect_command(0 "" "^$" "${XC}" private_dynamic_field.x)
expect_command(1 "" "no public instance field named 'hidden'" "${X}" run private_dynamic_field.xmod)

file(WRITE "${work}/const_dynamic_field.x" "class C { public var const v: int32 = 1; } func main() { var c: object = C(); c.v = 2; }")
expect_command(0 "" "^$" "${XC}" const_dynamic_field.x)
expect_command(1 "" "cannot overwrite a const field" "${X}" run const_dynamic_field.xmod)

file(WRITE "${work}/dynamic_field_type.x" "class C { public var v: int32 = 1; } func main() { var c: object = C(); c.v = true; }")
expect_command(0 "" "^$" "${XC}" dynamic_field_type.x)
expect_command(1 "" "value does not match the dynamic field type" "${X}" run dynamic_field_type.xmod)

file(WRITE "${work}/garbage_collection.x" [=[
class Cell {
	public var item: object;
	construct(item: object) { this.item = item; }
}

var const oldArray = new object[](2);
var const oldCell = Cell(null);

func churn(count: int32) {
	for (var i = 0; i < count; i++) {
		var cycle = new object[](40000);
		var node = Cell(cycle);
		var callback = func([node]) -> object { return node; };
		cycle[0] = (node, callback);
	}
}

func allocate_while_unwinding() {
	defer { churn(10); }
	throw ["x" + "lang"];
}

func main() -> int32 {
	churn(6);
	oldArray[0] = Cell(39);
	churn(2);
	var dynamicCell: object = oldCell;
	dynamicCell.item = Cell(2);
	churn(2);
	oldCell.item = Cell(cast<int32>(cast<Cell>(oldCell.item).item) + 1);
	churn(30);
	try {
		allocate_while_unwinding();
	} catch (message: string[]) {
		if (message[0] != "xlang") { return 0; }
	}
	var left = "xl" + "ang";
	var right = "v" + "m";
	churn(4);
	if (left + right != "xlangvm") { return 0; }
	return cast<int32>(cast<Cell>(oldArray[0]).item) + cast<int32>(cast<Cell>(oldCell.item).item);
}
]=])
expect_command(0 "" "^$" "${XC}" garbage_collection.x)
expect_command(42 "" "^$" "${X}" run garbage_collection.xmod)

file(WRITE "${work}/live_heap_limit.x" "func main() { var a = new int32[](600000); var b = new int32[](600000); }")
expect_command(0 "" "^$" "${XC}" live_heap_limit.x)
expect_command(1 "" "array allocation limit exceeded" "${X}" run live_heap_limit.xmod)

file(WRITE "${work}/cooperative_tasks.x" [=[
import "std.io" as io;
var order = "";

func async work(name: string, n: int32) -> int32 {
	order += name + "1";
	yield;
	order += name + "2";
	return n;
}

func async reject() -> int32 {
	defer { yield; }
	throw "failed";
}

func async observe(task: task<int32>) -> int32 {
	try { return await task; }
	catch (error: string) { if (error == "failed") { return 1; } }
	return 0;
}

func async finish_work() {
	yield;
	io.println("drained");
}

func async main() -> int32 {
	var a: task<int32> = work("a", 20);
	var b = work("b", 21);
	if (order != "" || typeof(a) != "task<int32>") { return 0; }
	var n = await a;
	n += await b;
	if (order != "a1b1a2b2" || await a != 20) { return 0; }
	var failed = reject();
	var first = observe(failed);
	var second = observe(failed);
	if (await second != 1) { return 0; }
	finish_work();
	return n + await first;
}
]=])
expect_command(0 "" "^$" "${XC}" cooperative_tasks.x)
expect_command(42 "drained\n" "^$" "${X}" run cooperative_tasks.xmod)

file(WRITE "${work}/task_gc.x" [=[
func async child() -> string {
	var name = "xl" + "ang";
	yield;
	return name + "!";
}
func async churn() {
	for (var i = 0; i < 28; i++) {
		var scratch = new object[](40000);
		scratch[0] = scratch;
	}
}
func async outer(task: task<string>) -> int32 {
	var name = "v" + "m";
	var scratch = churn();
	await scratch;
	if (name == "vm" && await task == "xlang!") { return 42; }
	return 0;
}
func main() -> int32 { return await outer(child()); }
]=])
expect_command(0 "" "^$" "${XC}" task_gc.x)
expect_command(42 "" "^$" "${X}" run task_gc.xmod)

file(WRITE "${work}/task_deadlock.x" [=[
var a: object = null;
var b: object = null;
func async wait_a() { await cast<task<void>>(a); }
func async wait_b() { await cast<task<void>>(b); }
func main() { a = wait_b(); b = wait_a(); }
]=])
expect_command(0 "" "^$" "${XC}" task_deadlock.x)
expect_command(1 "" "task deadlock" "${X}" run task_deadlock.xmod)

file(WRITE "${work}/unobserved_task.x" [=[
func async fail() { throw "unobserved"; }
func main() { fail(); }
]=])
expect_command(0 "" "^$" "${XC}" unobserved_task.x)
expect_command(1 "" "uncaught task exception: unobserved" "${X}" run unobserved_task.xmod)

file(WRITE "${work}/await_non_task.x" "func main() { await 42; }")
expect_command(1 "" "'await' requires a task" "${XC}" await_non_task.x)

file(WRITE "${work}/async_timers.x" [=[
import "std.async" as tasks;
import "std.io" as io;
var ran = false;

func async work() { ran = true; }
func async tail() {
	await tasks.sleep(0);
	io.println("timer finished");
}
func main() -> int32 {
	var later: task<void> = tasks.sleep(15);
	var immediate = tasks.sleep(0);
	work();
	await later;
	await immediate;
	if (!ran) { return 0; }
	tail();
	return 42;
}
]=])
expect_command(0 "" "^$" "${XC}" async_timers.x)
expect_command(42 "timer finished\n" "^$" "${X}" run async_timers.xmod)

file(WRITE "${work}/negative_timer.x" [=[
import "std.async" as tasks;
func main() { await tasks.sleep(-1); }
]=])
expect_command(0 "" "^$" "${XC}" negative_timer.x)
expect_command(1 "" "sleep duration cannot be negative" "${X}" run negative_timer.xmod)

file(WRITE "${work}/async_input.txt" "text read in background")
file(WRITE "${work}/async_empty.txt" "")
file(WRITE "${work}/async_files.x" [=[
import "std.async" as tasks;
import "std.io" as io;
var ran = false;

func async mark() { ran = true; }
func async tail() { io.println(await tasks.readText("async_input.txt")); }
func main() -> int32 {
	var text: task<string> = tasks.readText("async_" + "input.txt");
	var empty = tasks.readText("async_empty.txt");
	var clock = tasks.sleep(3);
	mark();
	if ((await text) != "text read in background" || !ran) { return 0; }
	await clock;
	if ((await empty) != "") { return 0; }
	try {
		await tasks.readText("async_missing_file.txt");
	} catch (error: string) {
		if (error == "") { return 0; }
		tail();
		return 42;
	}
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" async_files.x)
expect_command(42 "text read in background\n" "^$" "${X}" run async_files.xmod)

file(WRITE "${work}/unobserved_read.x" [=[
import "std.async" as tasks;
func main() { tasks.readText("async_missing_file.txt"); }
]=])
expect_command(0 "" "^$" "${XC}" unobserved_read.x)
expect_command(1 "" "uncaught task exception: async read failed" "${X}" run unobserved_read.xmod)

file(MAKE_DIRECTORY "${work}/async_write_directory")
file(WRITE "${work}/async_write.txt" "old contents")
file(WRITE "${work}/async_tail.txt" "old contents")
file(WRITE "${work}/async_write.x" [=[
import "std.async" as tasks;
var scheduled = false;
func async mark() { scheduled = true; }
func main() -> int32 {
	var writing: task<void> = tasks.writeText("async_write.txt", "first\nline");
	var reading = tasks.readText("async_write.txt");
	mark();
	await writing;
	if (!scheduled || (await reading) != "first\nline") { return 0; }
	await tasks.writeText("async_write.txt", "");
	if ((await tasks.readText("async_write.txt")) != "") { return 0; }
	try {
		await tasks.writeText("async_write_directory", "invalid");
	} catch (error: string) {
		if (error != "async write failed: expected a regular file destination") { return 0; }
		tasks.writeText("async_tail.txt", "after main");
		return 42;
	}
	return 0;
}
]=])
expect_command(0 "" "^$" "${XC}" async_write.x)
expect_command(42 "" "^$" "${X}" run async_write.xmod)
file(READ "${work}/async_tail.txt" completed_text)
if(NOT completed_text STREQUAL "after main" OR NOT IS_DIRECTORY "${work}/async_write_directory")
	message(FATAL_ERROR "Async file tasks failed to preserve the completed write or the existing directory")
endif()
file(WRITE "${work}/bad_write.x" [=[
import "std.async" as tasks;
func main() { tasks.writeText("async_tail.txt", 42); }
]=])
expect_command(1 "" "expected string, got int32" "${XC}" --check bad_write.x)
file(WRITE "${work}/async-generators.x" [=[
import "std.async" as tasks;
var events = "";
var blocked = false;
var cancelledCleanup = false;

func async generator values() -> int32 {
	defer { await tasks.sleep(1); events += "closed"; }
	events += "start ";
	await tasks.sleep(5);
	yield 20;
	yield;
	yield 22;
	throw "generator was not closed";
}
func async generator nested() -> int32 {
	foreach (value : values()) { yield value; }
}
func async observe() {
	while (events == "") { yield; }
	events += "observer ";
}
func async generator waitForCancellation() -> int32 {
	var delay = tasks.sleep(60000);
	defer {
		tasks.cancel(delay);
		cancelledCleanup = true;
	}
	blocked = true;
	await delay;
	yield 1;
}
func async consume() {
	foreach (value : waitForCancellation()) { return; }
}
func async main() -> int32 {
	var observer = observe();
	var result = 0;
	foreach (value : nested()) {
		result += value;
		if (result == 42) { break; }
	}
	await observer;
	if (events != "start observer closed") { return 1; }
	var consumer = consume();
	while (!blocked) { yield; }
	if (!tasks.cancel(consumer)) { return 2; }
	try { await consumer; return 3; } catch (error: string) {
		if (error != "task cancelled" || !cancelledCleanup) { return 4; }
	}
	return result;
}
]=])
expect_command(0 "" "^$" "${XC}" async-generators.x)
expect_command(42 "" "^$" "${X}" run async-generators.xmod)
