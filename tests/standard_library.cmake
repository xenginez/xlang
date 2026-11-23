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

file(GLOB sources LIST_DIRECTORIES false "${LIB}/*.x")
foreach(source IN LISTS sources)
	get_filename_component(module "${source}" NAME_WE)
	expect_command(0 "^$" "^$" "${XC}" --library "${source}" -o "compiled/${module}.xmod")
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

file(WRITE "${work}/collections.x" [=[
import "std.container" as containers;
import "./compiled/json.xmod", type=module as json;
func main() -> int32 {
	var list = containers.List<int32>();
	foreach (index : 0..32) { list.push(index); }
	if (list.removeAt(8) != 8 || list.pop() != 31 || list.get(8) != 9) { return 1; }
	var copy = list.toArray();
	list.set(0, 42);
	if (copy[0] != 0) { return 2; }
	var fifo = containers.Queue<string>();
	fifo.enqueue("first");
	fifo.enqueue("second");
	if (fifo.peek() != "first" || fifo.dequeue() != "first" || fifo.dequeue() != "second") { return 3; }
	var stack = containers.Stack<int32>();
	stack.push(40);
	stack.push(42);
	if (stack.pop() != 42 || stack.peek() != 40) { return 4; }
	var map = containers.StringMap<int32>();
	map.set("a", 1);
	map.set("b", 2);
	map.set("a", 42);
	if (map.keyAt(0) != "a" || map.get("a") != 42 || !map.remove("b") || map.contains("b")) { return 5; }

	var tree = json.parse('{"message":"\\uD83D\\uDE00","items":[true,null,-1.25e+7],"escape":"a\\n\\"b"}');
	if (!tree.get("items").at(0).asBoolean() || tree.get("items").at(1).kind() != json.Kind.Null ||
		tree.get("items").at(2).numberText() != "-1.25e+7" || tree.get("message").asString() != "😀") { return 6; }
	var decoded = json.parse(json.encode(tree));
	if (decoded.get("escape").asString() != "a\n\"b" || decoded.keyAt(0) != "message") { return 7; }
	foreach (invalid : ["01", "[1,]", '{"a":1,"a":2}', '"\\uD800"', "true false"]) {
		try { json.parse(invalid); return 8; } catch (error: string) {}
	}
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" collections.x)
expect_command(42 "^$" "^$" "${X}" run collections.xmod)

file(WRITE "${work}/patterns.x" [=[
import "std.regex" as regex;
func main() -> int32 {
	if (!regex.matches("^(猫|😀)+[a-z]?[0-9]+$", "猫😀b42")) { return 1; }
	if (!regex.matches("\\w+\\s+\\d+", "value 42") || regex.matches("a+", "ba")) { return 2; }
	if (regex.search("😀", "猫😀") != 3 || regex.search("z", "a") != -1) { return 3; }
	if (regex.replaceAll("a*", "猫a😀", ".") != ".猫..😀.") { return 4; }
	if (regex.replaceAll("(x|xy)", "xyx", "$") != "$$") { return 5; }
	try { regex.matches("[z-a]", "x"); return 6; } catch (error: string) {}
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" patterns.x)
expect_command(42 "^$" "^$" "${X}" run patterns.xmod)

file(WRITE "${work}/tasks.x" [=[
import "std.sync" as sync;
import "std.concurrent" as concurrent;
var active = false;
var total = 0;
func async worker(lock: sync.Mutex, done: sync.CountDownLatch, n: int32) {
	await sync.acquire(lock);
	defer { lock.release(); }
	if (active) { throw "mutex admitted two active tasks"; }
	active = true;
	yield;
	total += n;
	active = false;
	done.countDown();
}
func main() -> int32 {
	var lock = sync.Mutex();
	var done = sync.CountDownLatch(2);
	var first = worker(lock, done, 10);
	var second = worker(lock, done, 11);
	await sync.wait(done);
	await first;
	await second;
	var results = await concurrent.mapOrdered<int32, int32>([total, 1], func(n: int32) -> int32 { return n * 2; });
	if (len(results) != 2 || results[1] != 2) { return 1; }
	var sem = sync.Semaphore(1);
	await sync.acquire(sem);
	if (sem.tryAcquire() || sem.available() != 0) { return 2; }
	sem.release();
	try { sem.release(); return 3; } catch (error: string) {}
	return results[0];
}
]=])
expect_command(0 "^$" "^$" "${XC}" tasks.x)
expect_command(42 "^$" "^$" "${X}" run tasks.xmod)

file(WRITE "${work}/child process.x" "func main() -> int32 { return 42; }")
expect_command(0 "^$" "^$" "${XC}" "child process.x")
file(WRITE "${work}/system.x" [=[
import "./compiled/fs.xmod", type=module as fs;
import "std.os" as os;
import "std.time" as time;
import "std.threading" as threading;
import "std.processing" as processing;
func main() -> int32 {
	var directory = "system-api";
	fs.createDirectories(directory);
	var text = fs.join(directory, "中文.txt");
	var data = fs.join(directory, "binary");
	fs.writeText(text, "旧值");
	fs.writeText(text, "你好");
	fs.writeBytes(data, [0, 255, 10]);
	if (!fs.isDirectory(directory) || !fs.isFile(text) || !fs.exists(data) || fs.size(text) != 6) { return 1; }
	var names = fs.list(directory);
	if (len(names) != 2 || names[0] != "binary" || names[1] != "中文.txt") { return 2; }
	if (fs.readText(text) != "你好" || fs.readBytes(data)[1] != 255) { return 3; }
	if (fs.normalize("./system-api/../same") != "same" || fs.name(text) != "中文.txt" ||
		fs.extension(text) != ".txt" || fs.parent(text) != directory) { return 4; }
	try { fs.readText(data); return 5; } catch (error: string) {}
	if (!fs.remove(text) || !fs.remove(data) || !fs.remove(directory)) { return 6; }
	if (os.platform() == "" || os.architecture() == "" || os.currentDirectory() == "" ||
		!os.hasEnv("XLANG_TEST_EXECUTABLE") || processing.currentId() <= 0) { return 7; }
	if (threading.currentId() <= 0 || threading.hardwareConcurrency() < 1 ||
		time.unixMilliseconds() <= 0 || time.secondsToMilliseconds(2) != 2000) { return 8; }
	var before = time.monotonicNanoseconds();
	await threading.yieldNow();
	await time.sleep(2);
	if (time.monotonicNanoseconds() <= before) { return 9; }
	try { processing.run("./unavailable-child-xlang", []); return 10; } catch (error: string) {}
	return processing.run(os.getEnv("XLANG_TEST_EXECUTABLE"), ["run", "child process.xmod"]);
}
]=])
expect_command(0 "^$" "^$" "${XC}" system.x)
expect_command(42 "^$" "^$" "${CMAKE_COMMAND}" -E env "XLANG_TEST_EXECUTABLE=${X}" "${X}" run system.xmod)

file(WRITE "${work}/read_line.x" [=[
import "std.io" as io;
func main() -> int32 {
	if (io.readLine() != "first" || io.readLine() != "") { return 1; }
	try { io.readLine(); } catch (error: string) { return 42; }
	return 0;
}
]=])
expect_command(0 "^$" "^$" "${XC}" read_line.x)
file(WRITE "${work}/input.txt" "first\n\n")
execute_process(COMMAND "${X}" run read_line.xmod WORKING_DIRECTORY "${work}"
	INPUT_FILE "${work}/input.txt" RESULT_VARIABLE code ERROR_VARIABLE error TIMEOUT 20)
if(NOT code STREQUAL "42" OR error)
	message(FATAL_ERROR "Unexpected line input result ${code}: ${error}")
endif()

file(WRITE "${work}/tcp.x" [=[
import "./compiled/net.xmod", type=module as net;
import "std.encoding" as encoding;
func main() -> int32 {
	var listener = net.listen("127.0.0.1", 0);
	defer { listener.close(); }
	var port = listener.localPort();
	if (port <= 0) { return 1; }
	var client = net.connect("127.0.0.1", port, 1000);
	defer { client.close(); }
	var server = listener.accept();
	defer { server.close(); }
	server.setTimeout(5);
	try { server.receive(1); return 2; } catch (error: string) {
		if (error != "TCP operation timed out") { return 3; }
	}
	server.setTimeout(1000);
	client.sendAll([65, 0]);
	client.sendAll([255, 10]);
	var data = server.receiveExactly(4);
	if (data[0] != 65 || data[1] != 0 || data[2] != 255 || data[3] != 10) { return 4; }
	server.sendAll(encoding.encodeUtf8("你好"));
	if (encoding.decodeUtf8(client.receiveExactly(6)) != "你好") { return 5; }
	server.close();
	if (len(client.receive(8)) != 0 || !server.closed()) { return 6; }
	try { server.sendAll([1]); return 7; } catch (error: string) {}
	try { net.connect("invalid address", port); return 8; } catch (error: string) {}
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" tcp.x)
expect_command(42 "^$" "^$" "${X}" run tcp.xmod)

file(MAKE_DIRECTORY "${work}/stdlib-override")
file(WRITE "${work}/stdlib-override/numeric.x" "public func answer() -> int32 { return 42; }")
file(WRITE "${work}/override.x" [=[
import "std.numeric" as math;
func main() -> int32 { return math.answer(); }
]=])
expect_command(0 "^$" "^$" "${CMAKE_COMMAND}" -E env "XLANG_STDLIB_DIR=${work}/stdlib-override" "${XC}" override.x)
expect_command(42 "^$" "^$" "${CMAKE_COMMAND}" -E env "XLANG_STDLIB_DIR=${work}/absent" "${X}" run override.xmod)
