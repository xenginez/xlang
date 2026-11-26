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

if(WIN32 OR APPLE OR CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
	file(WRITE "${work}/target_library.x" [=[
public using Result = int32;
public func selected() -> Result { return 42; }
]=])
	file(WRITE "${work}/target_client.x" [=[
import "./unavailable.xmod", type=module, platform=web as target;
import "./target_library.xmod", type=module, platform=windows|linux|macos as target;
func main() -> target.Result { return target.selected(); }
]=])
	expect_command(0 "" "^$" "${XC}" --library target_library.x)
	expect_command(0 "" "^$" "${XC}" target_client.x)
	expect_command(42 "" "^$" "${X}" run target_client.xmod)
	file(WRITE "${work}/target_duplicate.x" [=[
import "./target_library.xmod", type=module as target;
import "./target_library.xmod", type=module, platform=windows|linux|macos as target;
func main() {}
]=])
	expect_command(1 "" "duplicate import alias 'target'" "${XC}" --check target_duplicate.x)
endif()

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
	await tasks.writeText("linked-output.txt", await tasks.readText("linked-input.txt"));
	if ((await tasks.readText("linked-output.txt")) == "linked module") { return next; }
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
foreach(module IN ITEMS shared parts/left parts/right)
	configure_file("${work}/libs/${module}.xmod" "${work}/run/libs/${module}.xmod" COPYONLY)
endforeach()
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

configure_file("${work}/run/app.xmod" "${work}/missing/app.xmod" COPYONLY)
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

file(MAKE_DIRECTORY "${work}/aggregate")
file(WRITE "${work}/aggregate/lib.x" [=[
using Vector = int32[];
public var const numbers: Vector = [1, 2];
public func read() -> int32 { return numbers[0]; }
public func update(items: Vector, n: int32) -> Vector, bool {
	items[0] += n;
	return items, true;
}
public func unpack(pair: (int32[][], bool)) -> int32[][] {
	var grid: int32[][] = [];
	var enabled = false;
	tuple(grid, enabled) = pair;
	if (enabled) { return grid; }
	return [];
}
class Marker {}
public func marker() -> object { return new Marker(); }
public func accepts(value: object) -> bool { return value is Marker; }
]=])
file(WRITE "${work}/aggregate/other.x" [=[
class Marker {}
public func marker() -> object { return new Marker(); }
]=])
file(WRITE "${work}/aggregate/app.x" [=[
import "./lib.xmod", type=module as lib;
import "./other.xmod", type=module as other;
func main() -> int32 {
	if (!lib.accepts(lib.marker()) || lib.accepts(other.marker())) { return 0; }
	lib.numbers[0] = 20;
	if (lib.read() != 20) { return 0; }
	var input: int32[] = [1];
	var output = lib.update(input, lib.numbers[0]);
	if (output != (input, true) || input[0] != 21) { return 0; }
	var nested: int32[][] = [input, lib.numbers];
	var roundtrip = lib.unpack((nested, true));
	var boxed: object = roundtrip;
	if (!(boxed is int32[][]) || roundtrip != nested) { return 0; }
	return roundtrip[0][0] + input[0];
}
]=])
expect_command(0 "" "^$" "${XC}" --library aggregate/lib.x)
expect_command(0 "" "^$" "${XC}" --library aggregate/other.x)
expect_command(0 "" "^$" "${XC}" aggregate/app.x)
expect_command(42 "" "^$" "${X}" run aggregate/app.xmod)

file(WRITE "${work}/aggregate/shape.x" "public func read() -> (int32[], bool) { return ([42], true); }")
file(WRITE "${work}/aggregate/shape_app.x" [=[
import "./shape.xmod", type=module as shape;
func main() { shape.read(); }
]=])
expect_command(0 "" "^$" "${XC}" --library aggregate/shape.x)
expect_command(0 "" "^$" "${XC}" aggregate/shape_app.x)
file(WRITE "${work}/aggregate/shape.x" "public func read() -> (int32[], int32) { return ([42], 1); }")
expect_command(0 "" "^$" "${XC}" --library aggregate/shape.x)
expect_command(1 "" "no compatible export for 'read'" "${X}" run aggregate/shape_app.xmod)

file(MAKE_DIRECTORY "${work}/callable")
file(WRITE "${work}/callable/lib.x" [=[
using Handler = func(int32) -> int32;
public func callback(offset: int32) -> Handler {
	return func([offset], n: int32) -> int32 { return n + offset; };
}
public var handler: Handler = callback(1);
public func apply(input: Handler, n: int32) -> int32 { return input(n); }
public func join(pending: task<int32>) -> int32 { return await pending; }
public func forward(pending: task<void>) -> task<void> { return pending; }
public func launch() -> task<int32> { return delayed(); }
func async delayed() -> int32 { yield; return 2; }
]=])
file(WRITE "${work}/callable/app.x" [=[
import "./lib.xmod", type=module as lib;
var marked = false;
func async mark() { yield; marked = true; }
func async local() -> int32 { yield; return 4; }
func main() -> int32 {
	var increment = lib.callback(6);
	var pending: task<int32> = local();
	var boxed: object = increment;
	if (!(boxed is func(int32) -> int32) || lib.apply(increment, 5) != 11) { return 0; }
	lib.handler = increment;
	await lib.forward(mark());
	if (!marked) { return 0; }
	return lib.handler(30) + lib.join(pending) + lib.join(lib.launch());
}
]=])
expect_command(0 "" "^$" "${XC}" --library callable/lib.x)
expect_command(0 "" "^$" "${XC}" callable/app.x)
expect_command(42 "" "^$" "${X}" run callable/app.xmod)

file(MAKE_DIRECTORY "${work}/aliases")
file(WRITE "${work}/aliases/base.x" [=[
namespace api {
	public using Pair = (int32[], bool);
	public using Reader = func(Pair) -> int32;
	public using Done = void;
	using Hidden = int32;
}
]=])
file(WRITE "${work}/aliases/bridge.x" [=[
import "./base.xmod", type=module as shared;
public using Payload = shared.api.Pair;
public func payload() -> Payload { return ([42], true); }
]=])
file(WRITE "${work}/aliases/app.x" [=[
import "./base.xmod", type=module as shared;
import "./bridge.xmod", type=module as bridge;
using Local = bridge.Payload;
func finish() -> shared.api.Done {}
func unwrap(value: Local) -> int32 {
	var numbers: int32[] = [];
	var enabled = false;
	tuple(numbers, enabled) = value;
	if (enabled) { return numbers[0]; }
	return 0;
}
func main() -> int32 {
	var f: shared.api.Reader = unwrap;
	var payload: shared.api.Pair = bridge.payload();
	finish();
	return f(payload);
}
]=])
expect_command(0 "" "^$" "${XC}" --library aliases/base.x)
expect_command(0 "" "^$" "${XC}" --library aliases/bridge.x)
expect_command(0 "" "^$" "${XC}" aliases/app.x)
expect_command(42 "" "^$" "${X}" run aliases/app.xmod)

file(WRITE "${work}/aliases/private.x" [=[
import "./base.xmod", type=module as shared;
func main() { var value: shared.api.Hidden = 42; }
]=])
expect_command(1 "" "unknown type 'shared.api.Hidden'" "${XC}" --check aliases/private.x)

file(MAKE_DIRECTORY "${work}/enums/model" "${work}/enums/bridge" "${work}/enum_run/model" "${work}/enum_run/bridge")
file(WRITE "${work}/enums/model/types.x" [=[
namespace types {
	public enum State { Ready = 20, Active, Alias = Active }
	public using Current = State;
	public var state: State = State.Ready;
	public func echo(value: State) -> State { return value; }
}
]=])
file(WRITE "${work}/enums/other.x" [=[
namespace types { public enum State { Ready = 20, Active, Alias = Active } }
]=])
file(WRITE "${work}/enums/bridge/api.x" [=[
import "../model/types.xmod", type=module as model;
public using Kind = model.types.State;
public func pair(value: Kind) -> Kind, bool {
	model.types.state = value;
	return model.types.echo(value), true;
}
]=])
file(WRITE "${work}/enums/app.x" [=[
import "./bridge/api.xmod", type=module as service;
import "./model/types.xmod", type=module as model;
import "./other.xmod", type=module as other;
func main() -> int32 {
	var candidate: service.Kind = model.types.State.Active;
	var different: object = other.types.State.Active;
	if (different is service.Kind) { return 0; }
	var result: (model.types.Current, bool) = service.pair(candidate);
	if (result != (model.types.State.Alias, true)) { return 0; }
	var boxed: object = model.types.state;
	if (!(boxed is service.Kind) || typeof(boxed) != "types.State") { return 0; }
	return cast<int32>(cast<service.Kind>(boxed)) * 2;
}
]=])
expect_command(0 "" "^$" "${XC}" --library enums/model/types.x)
expect_command(0 "" "^$" "${XC}" --library enums/other.x)
expect_command(0 "" "^$" "${XC}" --library enums/bridge/api.x)
expect_command(0 "" "^$" "${XC}" enums/app.x -o enum_run/app.xmod)
foreach(module IN ITEMS model/types bridge/api other)
	configure_file("${work}/enums/${module}.xmod" "${work}/enum_run/${module}.xmod" COPYONLY)
endforeach()
expect_command(42 "" "^$" "${X}" run enum_run/app.xmod)

file(WRITE "${work}/enums/bridge_only.x" [=[
import "./bridge/api.xmod", type=module as service;
func main() -> int32 { return cast<int32>(service.Kind.Active); }
]=])
expect_command(0 "" "^$" "${XC}" enums/bridge_only.x -o enum_run/bridge_only.xmod)
expect_command(21 "" "^$" "${X}" run enum_run/bridge_only.xmod)
expect_command(1 "" "output path refers to an imported library module" "${XC}" enums/bridge_only.x -o enums/model/types.xmod)

file(WRITE "${work}/enums/type_only.x" [=[
import "./model/types.xmod", type=module as model;
func main() -> int32 { return cast<int32>(model.types.State.Active); }
]=])
expect_command(0 "" "^$" "${XC}" enums/type_only.x -o enum_run/type_only.xmod)
expect_command(21 "" "^$" "${X}" run enum_run/type_only.xmod)
file(WRITE "${work}/enums/replacement.x" [=[
namespace types { public enum State { Ready = 20, Active, Renamed = Active } }
]=])
expect_command(0 "" "^$" "${XC}" --library enums/replacement.x -o enum_run/model/types.xmod)
expect_command(1 "" "no compatible enum export for 'types.State'" "${X}" run enum_run/type_only.xmod)

file(MAKE_DIRECTORY "${work}/interfaces")
file(WRITE "${work}/interfaces/model.x" [=[
interface Internal { func id() -> int32; }
public interface View : Internal {
	func read(n: int32) -> int32;
	func peer() -> View;
}
class Model : View {
	public func id() -> int32 { return 5; }
	public func read(n: int32) -> int32 { return n + 1; }
	public func peer() -> View { return this; }
}
public func sample() -> View { return new Model(); }
public func use(view: View) -> int32 { return view.peer().read(view.id()); }
]=])
file(WRITE "${work}/interfaces/bridge.x" [=[
import "./model.xmod", type=module as model;
public interface Extended : model.View { func bonus() -> int32; }
public using Reading = model.View;
public func run(view: Extended) -> int32 { return model.use(view) + view.bonus(); }
]=])
file(WRITE "${work}/interfaces/other.x" [=[
interface Internal { func id() -> int32; }
public interface View : Internal {
	func read(n: int32) -> int32;
	func peer() -> View;
}
]=])
file(WRITE "${work}/interfaces/app.x" [=[
import "./bridge.xmod", type=module as bridge;
import "./model.xmod", type=module as model;
import "./other.xmod", type=module as other;
class Local : bridge.Extended {
	public func id() -> int32 { return 10; }
	public func read(n: int32) -> int32 { return n + 20; }
	public func peer() -> bridge.Reading { return this; }
	public func bonus() -> int32 { return 12; }
}
func main() -> int32 {
	var value: bridge.Extended = new Local();
	var boxed: object = value;
	if (!(boxed is bridge.Reading) || boxed is other.View) { return 0; }
	if (model.sample().peer().read(5) != 6) { return 0; }
	return bridge.run(value);
}
]=])
expect_command(0 "" "^$" "${XC}" --library interfaces/model.x)
expect_command(0 "" "^$" "${XC}" --library interfaces/bridge.x)
expect_command(0 "" "^$" "${XC}" --library interfaces/other.x)
expect_command(0 "" "^$" "${XC}" interfaces/app.x)
expect_command(42 "" "^$" "${X}" run interfaces/app.xmod)

file(WRITE "${work}/interfaces/contract.x" "public interface Contract { func get() -> int32; }")
file(WRITE "${work}/interfaces/type_only.x" [=[
import "./contract.xmod", type=module as api;
func main() { var value: api.Contract = null; }
]=])
expect_command(0 "" "^$" "${XC}" --library interfaces/contract.x)
expect_command(0 "" "^$" "${XC}" interfaces/type_only.x)
expect_command(0 "" "^$" "${X}" run interfaces/type_only.xmod)
file(WRITE "${work}/interfaces/contract.x" "public interface Contract { func get() -> bool; }")
expect_command(0 "" "^$" "${XC}" --library interfaces/contract.x)
expect_command(1 "" "no compatible interface export for 'Contract'" "${X}" run interfaces/type_only.xmod)

file(MAKE_DIRECTORY "${work}/classes" "${work}/class_deploy")
file(WRITE "${work}/classes/model.x" [=[
public interface Value { func value() -> int32; }
enum State { Initial = 2 }
class Storage {
	private var scratch: State = State.Initial;
	protected var offset: int32;
	protected construct(n: int32) { this.offset = n + 1; }
	protected func seed() -> int32 { return this.offset + cast<int32>(this.scratch); }
}
public abstract class Counter : Storage, Value {
	public var count: int32;
	public var const key: int32 = 2;
	protected construct(n: int32) { super(n); this.count = n; }
	public func abstract value() -> int32;
	protected func virtual bonus() -> int32 { return this.seed(); }
	public func total() -> int32 { return this.value() + this.bonus() + this.key; }
	public func static create(n: int32) -> Counter { return new Fixed(n); }
}
class Fixed : Counter {
	construct(n: int32) { super(n); }
	public func override value() -> int32 { return this.count; }
}
public final class Token {
	public var amount: int32;
	construct(n: int32) { this.amount = n; }
	public operator +(other: Token) -> int32 { return this.amount + other.amount; }
}
template<T> class Box {
	public var value: T;
	construct(value: T) { this.value = value; }
}
public using IntBox = Box<int32>;
public func sum(value: Counter) -> int32 { return value.total(); }
]=])
file(WRITE "${work}/classes/bridge.x" [=[
import "./model.xmod", type=module as model;
public class Derived : model.Counter {
	construct(n: int32) { super(n); }
	public func override value() -> int32 { return this.count + this.offset; }
	protected func override bonus() -> int32 { return base.bonus() + 1; }
}
]=])
file(WRITE "${work}/classes/app.x" [=[
import "./model.xmod", type=module as model;
import "./bridge.xmod", type=module as bridge;
class Local : bridge.Derived {
	public var extra: int32 = 2;
	construct(n: int32) { super(n); }
	public func override value() -> int32 { return base.value() + this.extra; }
}
func main() -> int32 {
	var initialized = model.Counter.create(3);
	if (initialized.total() != 11 || initialized.key != 2) { return 0; }
	var objectValue: object = new model.Token(4);
	if (cast<int32>(objectValue.amount) != 4) { return 0; }
	if (new model.Token(4) + new model.Token(5) != 9) { return 0; }
	var item: model.Counter = new Local(10);
	item.count += 3;
	var view: model.Value = item;
	if (view.value() != 26 || !((item as bridge.Derived) is bridge.Derived)) { return 0; }
	var result = new model.IntBox(model.sum(item));
	return result.value;
}
]=])
file(WRITE "${work}/classes/bridge_client.x" [=[
import "./bridge.xmod", type=module as bridge;
func main() -> int32 { return new bridge.Derived(10).total() + 5; }
]=])
expect_command(0 "" "^$" "${XC}" --library classes/model.x)
expect_command(0 "" "^$" "${XC}" --library classes/bridge.x)
expect_command(0 "" "^$" "${XC}" classes/app.x -o class_deploy/app.xmod)
expect_command(0 "" "^$" "${XC}" classes/bridge_client.x -o class_deploy/bridge_client.xmod)
foreach(module IN ITEMS model bridge)
	configure_file("${work}/classes/${module}.xmod" "${work}/class_deploy/${module}.xmod" COPYONLY)
endforeach()
expect_command(42 "" "^$" "${X}" run class_deploy/app.xmod)
expect_command(42 "" "^$" "${X}" run class_deploy/bridge_client.xmod)

file(WRITE "${work}/classes/private.x" [=[
import "./model.xmod", type=module as model;
func main() { var value = model.Counter.create(1).scratch; }
]=])
expect_command(1 "" "member 'Storage.scratch' is not accessible" "${XC}" --check classes/private.x)

file(WRITE "${work}/classes/const.x" [=[
import "./model.xmod", type=module as model;
func main() { var value = model.Counter.create(1); value.key = 0; }
]=])
expect_command(1 "" "assignment target must be a mutable" "${XC}" --check classes/const.x)

file(WRITE "${work}/classes/final.x" [=[
import "./model.xmod", type=module as model;
class Invalid : model.Token {}
func main() {}
]=])
expect_command(1 "" "cannot inherit a final class" "${XC}" --check classes/final.x)

file(WRITE "${work}/classes/abstract.x" [=[
import "./model.xmod", type=module as model;
func main() { var value = new model.Counter(1); }
]=])
expect_command(1 "" "cannot instantiate abstract class 'Counter'" "${XC}" --check classes/abstract.x)

file(WRITE "${work}/classes/record.x" "public class Data { public var value: int32; }")
file(WRITE "${work}/classes/client.x" [=[
import "./record.xmod", type=module as record;
func main() { var data = new record.Data(); }
]=])
expect_command(0 "" "^$" "${XC}" --library classes/record.x)
expect_command(0 "" "^$" "${XC}" classes/client.x)
expect_command(0 "" "^$" "${X}" run classes/client.xmod)
file(WRITE "${work}/classes/record.x" "public class Data { public var value: bool; }")
expect_command(0 "" "^$" "${XC}" --library classes/record.x)
expect_command(1 "" "no compatible class export for 'Data'" "${X}" run classes/client.xmod)

file(MAKE_DIRECTORY "${work}/structs")
file(WRITE "${work}/structs/model.x" [=[
public struct Counter { count: int32; const limit: int32; }
public func make() -> Counter { return Counter(40, 42); }
public func completed(counter: Counter) -> bool { return counter.count == counter.limit; }
]=])
file(WRITE "${work}/structs/client.x" [=[
import "./model.xmod", type=module as model;
func main() -> int32 {
	var value = model.make();
	var copied: model.Counter = model.Counter(value.count, value.limit);
	copied.count += 2;
	if (value.count == 40 && model.completed(copied)) { return copied.count; }
	return 0;
}
]=])
file(WRITE "${work}/structs/type_only.x" [=[
import "./model.xmod", type=module as model;
func main() -> int32 { return model.Counter(42, 42).count; }
]=])
expect_command(0 "" "^$" "${XC}" --library structs/model.x)
expect_command(0 "" "^$" "${XC}" structs/client.x)
expect_command(42 "" "^$" "${X}" run structs/client.xmod)
expect_command(0 "" "^$" "${XC}" structs/type_only.x)
expect_command(42 "" "^$" "${X}" run structs/type_only.xmod)
file(WRITE "${work}/structs/model.x" "public struct Counter { const limit: int32; count: int32; }")
expect_command(0 "" "^$" "${XC}" --library structs/model.x)
expect_command(1 "" "no compatible struct export for 'Counter'" "${X}" run structs/type_only.xmod)

file(MAKE_DIRECTORY "${work}/generators")
file(WRITE "${work}/generators/lib.x" [=[
import "std.async" as tasks;
public func generator numbers(n: int32) -> int32 { yield n; yield n + 2; }
public func async generator delayed(n: int32) -> int32 { await tasks.sleep(1); yield n; }
]=])
file(WRITE "${work}/generators/app.x" [=[
import "./lib.xmod", type=module as lib;
func main() -> int32 {
	var values: generator<int32> = lib.numbers(20);
	var total = 0;
	foreach (n : values) { total += n; }
	return total;
}
]=])
expect_command(0 "" "^$" "${XC}" --library generators/lib.x)
expect_command(0 "" "^$" "${XC}" generators/app.x)
expect_command(42 "" "^$" "${X}" run generators/app.xmod)
file(WRITE "${work}/generators/async.x" [=[
import "./lib.xmod", type=module as lib;
func main() -> int32 {
	var result = 0;
	foreach (value : lib.delayed(42)) { result += value; }
	return result;
}
]=])
expect_command(0 "" "^$" "${XC}" generators/async.x)
expect_command(42 "" "^$" "${X}" run generators/async.xmod)

file(MAKE_DIRECTORY "${work}/versions")
file(WRITE "${work}/versions/lib.x" "public func answer() -> int32 { return 42; }")
file(WRITE "${work}/versions/app.x" [=[
import "./lib.xmod", type=module, version=">=1.4.0-rc.2,<1.4.0" as lib;
func main() -> int32 { return lib.answer(); }
]=])
expect_command(0 "" "^$" "${XC}" --library --library-version 1.4.0-rc.10+build.2 versions/lib.x)
expect_command(0 "" "^$" "${XC}" versions/app.x)
expect_command(42 "" "^$" "${X}" run versions/app.xmod)
expect_command(0 "" "^$" "${XC}" --library --library-version 1.4.0 versions/lib.x)
expect_command(1 "" "requires version .*found '1.4.0'" "${XC}" --check versions/app.x)
expect_command(1 "" "requires version .*found '1.4.0'" "${X}" run versions/app.xmod)
expect_command(0 "" "^$" "${XC}" --library versions/lib.x)
expect_command(1 "" "found 'unversioned'" "${X}" run versions/app.xmod)

file(MAKE_DIRECTORY "${work}/templates" "${work}/template-deploy")
file(WRITE "${work}/templates/lib.x" [=[
var count = 0;
public interface Readable { func read() -> int32; }
namespace api {
	public func next() -> int32 { count++; return count; }
	template<T> func partner(value: T) -> T { return value; }
	/*模板*/ public template<T> func publish(value: T) -> T, int32 {
		return partner(value), next();
	}
	public template<T> class Box : Readable {
		public var value: T;
		construct(value: T) { this.value = value; }
		public func read() -> int32 { return next(); }
	}
}
public template<T: Readable> func consume(value: T) -> int32 { return value.read(); }
]=])
expect_command(0 "" "^$" "${XC}" --library templates/lib.x)
file(COPY "${work}/templates/lib.xmod" DESTINATION "${work}/template-deploy")
file(WRITE "${work}/template-deploy/app.x" [=[
import "./lib.xmod", type=module as lib;
func main() -> int32 {
	if (lib.api.next() != 1) { return 1; }
	var first = lib.api.publish("你好");
	var label = "";
	var tick = 0;
	tuple(label, tick) = first;
	if (label != "你好" || tick != 2) { return 2; }
	var item: lib.api.Box<int32> = new lib.api.Box<int32>(39);
	if (lib.consume(item) != 3) { return 3; }
	return item.value + 3;
}
]=])
expect_command(0 "" "^$" "${XC}" template-deploy/app.x)
expect_command(42 "" "^$" "${X}" run template-deploy/app.xmod)
file(WRITE "${work}/template-deploy/private.x" [=[
import "./lib.xmod", type=module as lib;
func main() -> int32 { return lib.api.partner<int32>(42); }
]=])
expect_command(1 "" "private to its source module" "${XC}" --check template-deploy/private.x)

file(WRITE "${work}/async-methods-lib.x" [=[
public interface Service {
	func async compute(input: int32) -> int32;
}
public abstract class BaseService : Service {
	public func async abstract compute(input: int32) -> int32;
	public func async virtual adjust(input: int32) -> int32 {
		yield;
		return input + 1;
	}
}
]=])
expect_command(0 "" "^$" "${XC}" --library async-methods-lib.x)
file(WRITE "${work}/async-methods.x" [=[
import "./async-methods-lib.xmod", type=module as library;
class Worker : library.BaseService {
	public func async override compute(input: int32) -> int32 {
		var preliminary = await base.adjust(input);
		return await this.adjust(preliminary);
	}
	public func async override adjust(input: int32) -> int32 { return input + 2; }
}
func async main() -> int32 {
	var worker = Worker();
	var baseService: library.BaseService = worker;
	var service: library.Service = worker;
	var interfaceResult = service.compute(17);
	var virtualResult = baseService.compute(19);
	var directResult = worker.adjust(1);
	if (await directResult != 3) { return 1; }
	return await interfaceResult + await virtualResult;
}
]=])
expect_command(0 "" "^$" "${XC}" async-methods.x)
expect_command(42 "" "^$" "${X}" run async-methods.xmod)
file(WRITE "${work}/wrong-async-method.x" [=[
import "./async-methods-lib.xmod", type=module as library;
class Worker : library.Service {
	public func compute(input: int32) -> int32 { return input; }
}
func main() {}
]=])
expect_command(1 "" "must implement public method" "${XC}" --check wrong-async-method.x)

file(WRITE "${work}/thread-vars-lib.x" [=[
public var thread_local count = 1;
public var const thread_local initial = 1;
public func next() -> int32 { count += 1; return count; }
]=])
expect_command(0 "" "^$" "${XC}" --library thread-vars-lib.x)
file(WRITE "${work}/thread-vars.x" [=[
import "./thread-vars-lib.xmod", type=module as library;
import "std.threading" as threading;
func async readOnWorker() -> int32 { return library.count; }
func async main() -> int32 {
	library.count = 40;
	if (await readOnWorker() != 40) { return 1; }
	var pending = threading.spawn<int32>(func() -> int32 {
		if (library.count != library.initial || library.next() != 2) { return 0; }
		return library.next();
	});
	if (await pending != 3 || library.count != 40) { return 2; }
	return library.next() + 1;
}
]=])
expect_command(0 "" "^$" "${XC}" thread-vars.x)
expect_command(42 "" "^$" "${X}" run thread-vars.xmod)
file(READ "${work}/thread-vars-lib.x" thread_library)
string(REPLACE "var thread_local count" "var count" thread_library "${thread_library}")
file(WRITE "${work}/thread-vars-plain.x" "${thread_library}")
expect_command(0 "" "^$" "${XC}" --library thread-vars-plain.x -o thread-vars-lib.xmod)
expect_command(1 "" "compatible global export" "${X}" run thread-vars.xmod)

if(HTTP)
	file(REMOVE "${work}/remote.port")
	file(WRITE "${work}/remote-binary-lib.x" [=[
public struct Sample { value: int32; }
var count = 40;
public func next() -> Sample { count++; return Sample(count); }
public template<T> func identity(value: T) -> T { return value; }
]=])
	expect_command(0 "" "^$" "${XC}" --library --library-version 1.2.3 remote-binary-lib.x)
	file(WRITE "${work}/remote-binary-parent.x" [=[
import "./remote-binary-lib.xmod", type=module, version=">=1.2.0,<2.0.0" as child;
public func forward() -> child.Sample { return child.next(); }
public template<T> func relay(value: T) -> T { return child.identity(value); }
]=])
	expect_command(0 "" "^$" "${XC}" --library remote-binary-parent.x)
	file(WRITE "${work}/remote-server.x" [=[
import "std.net" as net;
import "std.fs" as fs;
import "std.encoding" as encoding;
import "std.text" as text;
func serve(listener: net.TcpSocket, expected: string, status: string, headers: string, data: byte[], pendingFile: string) {
	var client = await listener.acceptAsync();
	defer { client.close(); }
	var request = "";
	while (text.find(request, "\r\n\r\n") < 0) {
		var part = await client.receiveAsync(4096);
		if (len(part) == 0) { throw "remote request ended early"; }
		request += encoding.decodeUtf8(part);
	}
	if (!text.startsWith(request, expected)) { throw $"unexpected remote request: {request}"; }
	if (pendingFile != "") { data = fs.readBytes(pendingFile); }
	await client.sendAllAsync(encoding.encodeUtf8($"HTTP/1.1 {status}\r\nConnection: close\r\nContent-Length: {len(data)}\r\n{headers}\r\n"));
	if (len(data) != 0) { await client.sendAllAsync(data); }
}
func respond(listener: net.TcpSocket, expected: string, status: string, headers: string, data: byte[]) {
	serve(listener, expected, status, headers, data, "");
}
func reply(listener: net.TcpSocket, expected: string, status: string, headers: string, body: string) {
	respond(listener, expected, status, headers, encoding.encodeUtf8(body));
}
func main() {
	var listener = net.listen("127.0.0.1", 0);
	defer { listener.close(); }
	fs.writeText("remote.port", $"{listener.localPort()}");
	reply(listener, "GET /redirect.x HTTP/", "302 Found", "Location: /nested/library.x\r\n", "");
	reply(listener, "GET /nested/library.x HTTP/", "200 OK", "",
		"import \"./detail.x\" as data; var calls = 0; public func next() -> int32 { calls++; return data.initial() + calls; }");
	reply(listener, "GET /nested/detail.x HTTP/", "200 OK", "", "public func initial() -> int32 { return 40; }");
	reply(listener, "GET /missing.x HTTP/", "404 Not Found", "", "");
	var binary = fs.readBytes("remote-binary-lib.xmod");
	respond(listener, "GET /binary-redirect.xmod HTTP/", "302 Found", "Location: /nested/library.xmod\r\n", []);
	respond(listener, "GET /nested/library.xmod HTTP/", "200 OK", "", binary);
	respond(listener, "GET /nested/library.xmod HTTP/", "200 OK", "", binary);
	respond(listener, "GET /nested/library.xmod HTTP/", "200 OK", "", binary);
	respond(listener, "GET /nested/library.xmod HTTP/", "200 OK", "", binary);
	respond(listener, "GET /graph.xmod HTTP/", "302 Found", "Location: /moved/remote-binary-parent.xmod\r\n", []);
	respond(listener, "GET /moved/remote-binary-parent.xmod HTTP/", "200 OK", "", fs.readBytes("remote-binary-parent.xmod"));
	respond(listener, "GET /moved/remote-binary-lib.xmod HTTP/", "200 OK", "", binary);
	respond(listener, "GET /moved/remote-binary-parent.xmod HTTP/", "200 OK", "", fs.readBytes("remote-binary-parent.xmod"));
	respond(listener, "GET /moved/remote-binary-lib.xmod HTTP/", "200 OK", "", binary);
	serve(listener, "GET /packaged.xmod HTTP/", "200 OK", "", [], "remote-binary-package.xmod");
	respond(listener, "GET /locked-library.xmod HTTP/", "200 OK", "", binary);
	respond(listener, "GET /locked-library.xmod HTTP/", "200 OK", "", binary);
	respond(listener, "GET /locked-library.xmod HTTP/", "200 OK", "", fs.readBytes("remote-binary-parent.xmod"));
}
]=])
	expect_command(0 "" "^$" "${XC}" remote-server.x)
	file(WRITE "${work}/remote-client.cmake" [=[
foreach(attempt RANGE 0 300)
	if(EXISTS "${WORK}/remote.port")
		file(READ "${WORK}/remote.port" port)
		if(port MATCHES "^[0-9]+$")
			break()
		endif()
	endif()
	execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 0.02)
endforeach()
if(NOT port MATCHES "^[0-9]+$")
	message(FATAL_ERROR "No port for remote import fixture")
endif()
set(ENV{NO_PROXY} "127.0.0.1")
file(WRITE "${WORK}/remote-app.x" "
import \"http://127.0.0.1:${port}/redirect.x\" as first;
import \"http://127.0.0.1:${port}/nested/library.x\" as second;
func main() -> int32 {
	if (first.next() != 41) { return 1; }
	return second.next();
}")
execute_process(COMMAND "${XC}" remote-app.x WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE compiled)
if(NOT compiled STREQUAL "0")
	message(FATAL_ERROR "Remote source failed to compile")
endif()
execute_process(COMMAND "${X}" run remote-app.xmod WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE code)
if(NOT code STREQUAL "42")
	message(FATAL_ERROR "Remote source result was ${code}")
endif()
file(WRITE "${WORK}/remote-missing.x" "import \"http://127.0.0.1:${port}/missing.x\" as missing; func main() {}")
execute_process(COMMAND "${XC}" --check remote-missing.x WORKING_DIRECTORY "${WORK}"
	RESULT_VARIABLE missing ERROR_VARIABLE diagnostic)
if(NOT missing STREQUAL "1" OR NOT diagnostic MATCHES "remote source returned HTTP 404")
	message(FATAL_ERROR "Unexpected missing source result: ${missing}: ${diagnostic}")
endif()
file(SHA256 "${WORK}/remote-binary-lib.xmod" hash)
file(WRITE "${WORK}/remote-binary-app.x" "
import \"http://127.0.0.1:${port}/binary-redirect.xmod\", type=module, version=\">=1.2.0,<2.0.0\", hash=\"sha256:${hash}\" as first;
import \"http://127.0.0.1:${port}/nested/library.xmod\", type=module, hash=\"${hash}\" as second;
func main() -> int32 {
	var item: second.Sample = first.next();
	if (item.value != 41) { return 1; }
	return second.identity(second.next()).value;
}")
execute_process(COMMAND "${XC}" remote-binary-app.x WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE compiled)
if(NOT compiled STREQUAL "0")
	message(FATAL_ERROR "Remote binary module failed to compile")
endif()

string(REPEAT "0" 64 wrong_hash)
file(WRITE "${WORK}/remote-wrong-hash.x" "import \"http://127.0.0.1:${port}/nested/library.xmod\", type=module, hash=\"${wrong_hash}\" as lib; func main() {}")
execute_process(COMMAND "${XC}" --check remote-wrong-hash.x WORKING_DIRECTORY "${WORK}"
	RESULT_VARIABLE rejected ERROR_VARIABLE diagnostic)
if(NOT rejected STREQUAL "1" OR NOT diagnostic MATCHES "SHA-256 mismatch")
	message(FATAL_ERROR "Unexpected wrong binary hash result: ${rejected}: ${diagnostic}")
endif()
file(WRITE "${WORK}/remote-wrong-version.x" "import \"http://127.0.0.1:${port}/nested/library.xmod\", type=module, version=\">=2.0.0\" as lib; func main() {}")
execute_process(COMMAND "${XC}" --check remote-wrong-version.x WORKING_DIRECTORY "${WORK}"
	RESULT_VARIABLE rejected ERROR_VARIABLE diagnostic)
if(NOT rejected STREQUAL "1" OR NOT diagnostic MATCHES "library requires version")
	message(FATAL_ERROR "Unexpected wrong binary version result: ${rejected}: ${diagnostic}")
endif()

file(WRITE "${WORK}/remote-package.x" "import \"library\", type=package as lib; func main() -> int32 { return lib.next().value + 1; }")
file(WRITE "${WORK}/remote-package.xproj" "
[project]
name = \"remote-package\"
sources = \".\"
root = \"remote-package.x\"
[build]
output = \"published/remote-package.xmod\"
[dependencies]
library = {url = \"http://127.0.0.1:${port}/nested/library.xmod\", version = \">=1.0.0,<2.0.0\", hash = \"${hash}\"}
")
execute_process(COMMAND "${XB}" build remote-package.xproj WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE built)
if(NOT built STREQUAL "0")
	message(FATAL_ERROR "Remote URL package failed to build")
endif()

file(WRITE "${WORK}/remote-graph.x" "
import \"http://127.0.0.1:${port}/graph.xmod\", type=module as parent;
import \"http://127.0.0.1:${port}/moved/remote-binary-lib.xmod\", type=module as child;
func main() -> int32 {
	var first: child.Sample = parent.forward();
	if (first.value != 41) { return 1; }
	return parent.relay(child.next()).value;
}")
execute_process(COMMAND "${XC}" remote-graph.x WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE compiled)
if(NOT compiled STREQUAL "0")
	message(FATAL_ERROR "Remote transitive modules failed to compile")
endif()

file(WRITE "${WORK}/remote-binary-package.x" "
import \"http://127.0.0.1:${port}/moved/remote-binary-parent.xmod\", type=module as parent;
public func next() -> int32 { return parent.forward().value; }
public template<T> func forward(value: T) -> T { return parent.relay(value); }
")
execute_process(COMMAND "${XC}" --library --library-version 2.0.0 remote-binary-package.x
	WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE compiled)
if(NOT compiled STREQUAL "0")
	message(FATAL_ERROR "Remote library package failed to compile")
endif()
file(SHA256 "${WORK}/remote-binary-package.xmod" packaged_hash)
file(WRITE "${WORK}/remote-bundled.x" "
import \"http://127.0.0.1:${port}/packaged.xmod\", type=module, version=\"2.0.0\", hash=\"${packaged_hash}\" as bundled;
func main() -> int32 {
	if (bundled.next() != 41) { return 1; }
	return bundled.forward(bundled.next());
}")
execute_process(COMMAND "${XC}" remote-bundled.x WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE compiled)
if(NOT compiled STREQUAL "0")
	message(FATAL_ERROR "Published library with its own embedded graph failed to compile")
endif()
file(MAKE_DIRECTORY "${WORK}/installed")
file(COPY "${WORK}/remote-binary-package.xmod" DESTINATION "${WORK}/installed")
file(WRITE "${WORK}/local-bundled.x" [==[
import "./installed/remote-binary-package.xmod", type=module as bundled;
func main() -> int32 {
	if (bundled.next() != 41) { return 1; }
	return bundled.forward(bundled.next());
}
]==])
execute_process(COMMAND "${XC}" local-bundled.x WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE compiled)
if(NOT compiled STREQUAL "0")
	message(FATAL_ERROR "Local library with its own embedded graph failed to compile")
endif()
execute_process(COMMAND "${X}" run local-bundled.xmod WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE code)
if(NOT code STREQUAL "42")
	message(FATAL_ERROR "Local library with its own embedded graph returned ${code}")
endif()
file(MAKE_DIRECTORY "${WORK}/published")
file(COPY "${WORK}/remote-binary-app.xmod" "${WORK}/remote-graph.xmod" "${WORK}/remote-bundled.xmod" DESTINATION "${WORK}/published")
foreach(app IN ITEMS remote-binary-app remote-package remote-graph remote-bundled)
	execute_process(COMMAND "${X}" run "${app}.xmod" WORKING_DIRECTORY "${WORK}/published" RESULT_VARIABLE code)
	if(NOT code STREQUAL "42")
		message(FATAL_ERROR "Embedded binary application ${app} returned ${code}")
	endif()
endforeach()
file(WRITE "${WORK}/remote-locked.xproj" "
[project]
name = \"remote-locked\"
sources = \".\"
root = \"remote-package.x\"
[dependencies]
library = {url = \"http://127.0.0.1:${port}/locked-library.xmod\"}
")
execute_process(COMMAND "${XB}" build --write-lock remote-locked.xproj WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE locked)
if(NOT locked STREQUAL "0")
	message(FATAL_ERROR "Could not lock the remote library")
endif()
execute_process(COMMAND "${XB}" check --locked remote-locked.xproj WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE verified)
if(NOT verified STREQUAL "0")
	message(FATAL_ERROR "The remote library lock did not verify")
endif()
execute_process(COMMAND "${XB}" check --locked remote-locked.xproj WORKING_DIRECTORY "${WORK}"
	RESULT_VARIABLE rejected ERROR_VARIABLE diagnostic)
if(NOT rejected STREQUAL "1" OR NOT diagnostic MATCHES "dependency changed since it was locked: binary")
	message(FATAL_ERROR "A changed remote library passed the lock check: ${rejected}: ${diagnostic}")
endif()
]=])
	execute_process(
		COMMAND "${X}" run remote-server.xmod
		COMMAND "${CMAKE_COMMAND}" "-DWORK=${work}" "-DXC=${XC}" "-DXB=${XB}" "-DX=${X}" -P "${work}/remote-client.cmake"
		WORKING_DIRECTORY "${work}" RESULTS_VARIABLE remote_results ERROR_VARIABLE errors TIMEOUT 30)
	if(NOT remote_results STREQUAL "0;0")
		message(FATAL_ERROR "Remote import fixture failed: ${remote_results}\n${errors}")
	endif()
else()
	file(WRITE "${work}/remote-disabled.x" "import \"http://127.0.0.1/source.x\" as lib; func main() {}")
	expect_command(1 "" "remote source imports require a build with XLANG_ENABLE_HTTP" "${XC}" --check remote-disabled.x)
	file(WRITE "${work}/remote-binary-disabled.x" "import \"http://127.0.0.1/library.xmod\", type=module as lib; func main() {}")
	expect_command(1 "" "remote binary module imports require a build with XLANG_ENABLE_HTTP" "${XC}" --check remote-binary-disabled.x)
endif()
