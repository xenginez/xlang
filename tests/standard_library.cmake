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

file(WRITE "${work}/file_streams.x" [=[
import "./compiled/fs.xmod", type=module as fs;
func main() -> int32 {
	var path = "stream-中文.bin";
	if (!fs.isAbsolute(fs.absolute(path)) || fs.isAbsolute(path)) { return 1; }
	var writing = fs.openWrite(path);
	defer { writing.close(); }
	writing.write([0, 255]);
	writing.flush();
	if (fs.size(path) != 2) { return 2; }
	writing.close();
	if (!writing.closed()) { return 3; }
	var appending = fs.openAppend(path);
	appending.write([10, 13, 20]);
	appending.close();
	if (fs.name(fs.canonical(path)) != path) { return 4; }
	var reading = fs.openRead(path);
	defer { reading.close(); }
	if (reading.read(2)[1] != 255 || len(reading.read(8)) != 3 || len(reading.read(1)) != 0) { return 5; }
	reading.seek(1);
	if (reading.read(1)[0] != 255) { return 6; }
	try { reading.read(0); return 7; } catch (error: string) {}
	try { reading.seek(-1); return 8; } catch (error: string) {}
	reading.close();
	try { reading.read(1); return 9; } catch (error: string) {}
	if (!reading.closed() || !fs.remove(path)) { return 10; }
	try { fs.openRead(path); return 11; } catch (error: string) {}
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" file_streams.x)
expect_command(42 "^$" "^$" "${X}" run file_streams.xmod)

set(reload_fixture [=[
import "std.runtime" as runtime;
var count = @INITIAL@;
@EXTRA_GLOBAL@
func text() -> string { return "@TEXT@"; }
func next() -> int32 { count += 1; return count + @OFFSET@; }
func async pause() -> string {
	var saved = "@TEXT@";
	yield;
	@EXTRA_LOCAL@
	return saved + "@SUFFIX@";
}
func async main() -> int32 {
	var saved = text();
	var callback = next;
	if (callback() != 1 || runtime.reload("reload-original.xmod")) { return 1; }
	var suspended = pause();
	yield;
	try { runtime.reload("reload-bad.xmod"); return 2; } catch (error: string) {}
	try { runtime.reload("reload-broken.xmod"); return 3; } catch (error: string) {}
	if (text() != "old" || count != 1) { return 4; }
	if (!runtime.reload("reload-next.xmod") || runtime.reload("reload-next.xmod")) { return 5; }
	if (saved != "old" || text() != "new" || (await suspended) != "old frame") { return 6; }
	if ((await pause()) != "new body") { return 7; }
	return callback();
}
]=])
set(INITIAL 0)
set(TEXT old)
set(OFFSET 0)
set(SUFFIX " frame")
set(EXTRA_GLOBAL "")
set(EXTRA_LOCAL "")
string(CONFIGURE "${reload_fixture}" original_source @ONLY)
file(WRITE "${work}/reload-original.x" "${original_source}")
set(INITIAL 90)
set(TEXT new)
set(OFFSET 40)
set(SUFFIX " body")
set(EXTRA_LOCAL "var extra = 1;")
string(CONFIGURE "${reload_fixture}" next_source @ONLY)
file(WRITE "${work}/reload-next.x" "${next_source}")
set(EXTRA_GLOBAL "var incompatible = 1;")
string(CONFIGURE "${reload_fixture}" bad_source @ONLY)
file(WRITE "${work}/reload-bad.x" "${bad_source}")
file(WRITE "${work}/reload-broken.xmod" "damaged bytecode")
foreach(image IN ITEMS original next bad)
	expect_command(0 "^$" "^$" "${XC}" "reload-${image}.x")
endforeach()
expect_command(42 "^$" "^$" "${X}" run reload-original.xmod)
if(JIT)
	expect_command(42 "^$" "^$" "${X}" run --jit reload-original.xmod)
endif()

set(watched_reload_fixture [=[
import "std.runtime" as runtime;
import "std.fs" as fs;
import "std.async" as tasks;

var events = 0;
var applied = false;
var failure = "";
func code() -> int32 { return @CODE@; }
func notify(event: runtime.ReloadEvent) {
	events++;
	applied = event.changed;
	failure = event.error;
}
func async waitForEvent(count: int32) -> bool {
	for (var attempt = 0; attempt < 200 && events < count; attempt++) { await tasks.sleep(5); }
	return events >= count;
}
func async main() -> int32 {
	var path = "watched-target.xmod";
	if (fs.exists(path)) { fs.remove(path); }
	defer { if (fs.exists(path)) { fs.remove(path); } }
	var watching = runtime.watchReload(path, 3, notify);
	defer { tasks.cancel(watching); }
	await tasks.sleep(30);
	await fs.writeTextAsync("watched-unrelated.tmp", "ignore");
	fs.remove("watched-unrelated.tmp");
	await tasks.sleep(25);
	if (events != 0) { return 12; }
	await fs.writeTextAsync(path, "damaged image");
	if (!await waitForEvent(1) || applied || failure == "" || code() != 2) { return 1; }
	await fs.writeBytesAsync(path, await fs.readBytesAsync("watched-new.xmod"));
	for (var attempt = 0; attempt < 200 && code() != 42; attempt++) { await tasks.sleep(5); }
	if (code() != 42 || failure != "") { return 3; }
	if (!tasks.cancel(watching)) { return 4; }
	try { await watching; return 5; }
	catch (error: string) { if (error != "task cancelled") { return 6; } }
	return 42;
}
]=])
set(CODE 2)
string(CONFIGURE "${watched_reload_fixture}" watched_old @ONLY)
file(WRITE "${work}/watched-old.x" "${watched_old}")
set(CODE 42)
string(CONFIGURE "${watched_reload_fixture}" watched_new @ONLY)
file(WRITE "${work}/watched-new.x" "${watched_new}")
foreach(image IN ITEMS old new)
	expect_command(0 "^$" "^$" "${XC}" "watched-${image}.x")
endforeach()
expect_command(42 "^$" "^$" "${X}" run watched-old.xmod)

set(layout_fixture [=[
import "std.runtime" as runtime;
import "std.threading" as threading;
import "std.async" as tasks;

var baseline = 1;
var readerStarted = false;
var reloadFinished = false;
class Place {
	@FIELDS@
	public var link: Place;
	construct(left: int32, right: int32) {
		this.left = left;
		this.right = right;
		this.link = null;
		@INITIALIZE@
	}
}
func read(place: Place) -> int32 { return @READ@; }
func async paused(place: Place) -> int32 {
	await tasks.sleep(10);
	return place.left * 10 + place.right;
}
func async main() -> int32 {
	var place = Place(11, 7);
	var other = Place(3, 4);
	place.link = other;
	other.link = place;
	var alias: object = place;
	var channel = threading.openChannel(1);
	defer { threading.close(channel); }
	await threading.send(channel, place);
	var oldFrame = paused(place);
	var reader = threading.spawnShared<int32>(func([place]) -> int32 {
		readerStarted = true;
		var total = 0;
		for (var i = 0; i < 30000; i++) { total += place.left * 10 + place.right; }
		while (!reloadFinished) { await tasks.sleep(1); }
		return total + place.left * 10 + place.right;
	});
	while (!readerStarted) { await tasks.sleep(1); }
	if (read(place) != 18) { return 1; }
	if (!runtime.reload("layout-new.xmod") || runtime.reload("layout-new.xmod")) { return 2; }
	reloadFinished = true;
	if (cast<Place>(alias) != place || place.link != other || other.link != place || read(place) != 117) { return 3; }
	if (cast<int32>(alias.bonus) != 0) { return 4; }
	alias.bonus = 3;
	if (read(place) != 120 || read(Place(3, 4)) != 43) { return 5; }
	var oldGraph = cast<Place>(await threading.receive(channel));
	if (oldGraph == place || oldGraph.link.link != oldGraph || read(oldGraph) != 117) { return 6; }
	if (await oldFrame != 117 || baseline != 1) { return 7; }
	if (await reader != 3510117) { return 9; }
	if (!runtime.reload("layout-old.xmod") || read(place) != 18) { return 8; }
	return 42;
}
]=])
set(FIELDS "public var left: int32; public var right: int32;")
set(INITIALIZE "")
set(READ "place.left + place.right")
string(CONFIGURE "${layout_fixture}" layout_old @ONLY)
file(WRITE "${work}/layout-old.x" "${layout_old}")
set(FIELDS "public var right: int32; public var bonus: int32; public var left: int32;")
set(INITIALIZE "this.bonus = 9;")
set(READ "place.left * 10 + place.right + place.bonus")
string(CONFIGURE "${layout_fixture}" layout_new @ONLY)
file(WRITE "${work}/layout-new.x" "${layout_new}")
foreach(image IN ITEMS old new)
	expect_command(0 "^$" "^$" "${XC}" "layout-${image}.x")
endforeach()
expect_command(42 "^$" "^$" "${X}" run layout-old.xmod)
if(JIT)
	expect_command(42 "^$" "^$" "${X}" run --jit layout-old.xmod)
endif()

set(field_revision [=[
import "std.runtime" as runtime;
import "std.async" as tasks;
import "std.threading" as threading;

class Item {
	public var code: @FIELD_TYPE@;
	public var number: int32;
	@REMOVED_FIELD@
	construct(value: int32) {
		this.code = @INITIAL_CODE@;
		this.number = value;
		@INITIAL_REMOVED@
	}
}

func read(item: Item) -> int32 { return cast<int32>(item.code) + item.number; }
func async readLater(item: Item) -> int32 {
	await tasks.sleep(15);
	return @SUSPENDED_READ@;
}

func async main() -> int32 {
	var item = Item(5);
	var alias: object = item;
	var channel = threading.openChannel(1);
	defer { threading.close(channel); }
	await threading.send(channel, item);
	var oldFrame = readLater(item);
	yield;
	if (read(item) != 42 || !runtime.reload("fields-new.xmod")) { return 1; }
	if (read(item) != 5 || cast<int64>(alias.code) != 0 || read(Item(5)) != 105) { return 2; }
	var transferred = cast<Item>(await threading.receive(channel));
	if (read(transferred) != 5) { return 3; }
	if (await oldFrame != 42) { return 4; }
	alias.code = cast<int64>(37);
	var newFrame = readLater(item);
	yield;
	if (!runtime.reload("fields-old.xmod") || read(item) != 5) { return 5; }
	return await newFrame;
}
]=])
set(FIELD_TYPE int32)
set(REMOVED_FIELD "public var previous: Item;")
set(INITIAL_CODE 37)
set(INITIAL_REMOVED "this.previous = this;")
set(SUSPENDED_READ "item.previous.number + item.code")
string(CONFIGURE "${field_revision}" fields_old @ONLY)
file(WRITE "${work}/fields-old.x" "${fields_old}")
set(FIELD_TYPE int64)
set(REMOVED_FIELD "")
set(INITIAL_CODE 100)
set(INITIAL_REMOVED "")
set(SUSPENDED_READ "cast<int32>(item.code) + item.number")
string(CONFIGURE "${field_revision}" fields_new @ONLY)
file(WRITE "${work}/fields-new.x" "${fields_new}")
foreach(image IN ITEMS old new)
	expect_command(0 "^$" "^$" "${XC}" "fields-${image}.x")
endforeach()
expect_command(42 "^$" "^$" "${X}" run fields-old.xmod)
if(JIT)
	expect_command(42 "^$" "^$" "${X}" run --jit fields-old.xmod)
endif()

file(WRITE "${work}/gc-stats.x" [=[
import "std.runtime" as runtime;
func main() -> int32 {
	var before = runtime.collectionStats();
	var slices = runtime.compactionSlices();
	var kept = new byte[](700);
	kept[699] = 42;
	for (var i = 0; i < 100; i++) {
		var garbage = new byte[](256);
		garbage[0] = cast<byte>(i);
	}
	var after = runtime.collectionStats();
	if (after.minorCollections <= before.minorCollections || after.fullCollections <= before.fullCollections ||
		after.reclaimedNodes <= before.reclaimedNodes || after.relocatedNodes <= before.relocatedNodes ||
		after.relocatedBytes <= before.relocatedBytes || after.markSlices < after.minorCollections + after.fullCollections ||
		after.oldNodes < 1 || after.maxPauseNanoseconds < after.lastPauseNanoseconds ||
		runtime.compactionSlices() <= slices) { return 1; }
	return cast<int32>(kept[699]);
}
]=])
expect_command(0 "^$" "^$" "${XC}" gc-stats.x)
expect_command(42 "^$" "^$" "${X}" run gc-stats.xmod)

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

file(WRITE "${work}/datagram.x" [=[
import "./compiled/net.xmod", type=module as net;
func main() -> int32 {
	if (len(net.resolve("localhost")) == 0 || net.resolve("127.0.0.1")[0] != "127.0.0.1") { return 1; }
	var listener = net.listen("127.0.0.1", 0);
	defer { listener.close(); }
	var client = net.connect("localhost", listener.localPort());
	defer { client.close(); }
	var accepted = listener.accept();
	defer { accepted.close(); }
	var receiver = net.bindUdp("127.0.0.1", 0);
	defer { receiver.close(); }
	var sender = net.bindUdp("127.0.0.1", 0);
	defer { sender.close(); }
	sender.sendTo(net.Endpoint("127.0.0.1", receiver.localPort()), [0, 255, 42]);
	var packet = receiver.receive();
	if (len(packet.data) != 3 || packet.data[0] != 0 || packet.data[1] != 255 ||
		packet.peer.address != "127.0.0.1" || packet.peer.port != sender.localPort()) { return 2; }
	receiver.sendTo(packet.peer, []);
	var reply = sender.receive();
	if (len(reply.data) != 0 || reply.peer.port != receiver.localPort()) { return 3; }
	sender.setTimeout(5);
	try { sender.receive(); return 4; } catch (error: string) {
		if (error != "UDP operation timed out") { return 5; }
	}
	try { sender.sendTo(net.Endpoint("127.0.0.1", 0), []); return 6; } catch (error: string) {}
	sender.close();
	if (!sender.closed()) { return 7; }
	try { sender.receive(); return 8; } catch (error: string) {}
	return cast<int32>(packet.data[2]);
}
]=])
expect_command(0 "^$" "^$" "${XC}" datagram.x)
expect_command(42 "^$" "^$" "${X}" run datagram.xmod)

file(WRITE "${work}/async_net.x" [=[
import "./compiled/net.xmod", type=module as net;
import "std.async" as tasks;
func async main() -> int32 {
	var listener = net.listen("127.0.0.1", 0);
	defer { listener.close(); }
	var accepting = listener.acceptAsync();
	await tasks.sleep(3);
	var lookup = net.resolveAsync("localhost");
	var client = await net.connectAsync("localhost", listener.localPort());
	defer { client.close(); }
	if (len(await lookup) == 0) { return 18; }
	var stoppedLookup = net.resolveAsync("localhost");
	if (!tasks.cancel(stoppedLookup)) { return 19; }
	try { await stoppedLookup; return 20; } catch (error: string) {
		if (error != "task cancelled") { return 21; }
	}
	try { await net.connectAsync("localhost", 0); return 22; } catch (error: string) {
		if (error != "cannot connect to TCP port zero") { return 23; }
	}
	var server = await accepting;
	defer { server.close(); }
	var reading = server.receiveAsync(1);
	await tasks.sleep(3);
	var writing = client.sendAllAsync([42]);
	var overlapping = client.sendAllAsync([43]);
	try { client.shutdownWrite(); return 14; } catch (error: string) {}
	await writing;
	try { await overlapping; return 1; } catch (error: string) {
		if (error != "another TCP send is pending on this socket") { return 2; }
	}
	var data = await reading;
	if (len(data) != 1 || data[0] != 42) { return 3; }
	client.shutdownWrite();
	client.shutdownWrite();
	if (len(await server.receiveAsync(1)) != 0) { return 15; }
	try { await client.sendAllAsync([1]); return 16; } catch (error: string) {}
	await server.sendAllAsync([43]);
	if ((await client.receiveAsync(1))[0] != 43) { return 17; }
	client.setTimeout(5);
	try { await client.receiveAsync(1); return 4; } catch (error: string) {
		if (error != "TCP operation timed out") { return 5; }
	}
	client.setTimeout(1000);
	var pending = client.receiveAsync(1);
	client.close();
	try { await pending; return 6; } catch (error: string) {}
	server.close();
	var udp = net.bindUdp("127.0.0.1", 0);
	defer { udp.close(); }
	var receiving = udp.receiveAsync();
	await tasks.sleep(3);
	await udp.sendToAsync(net.Endpoint("127.0.0.1", udp.localPort()), []);
	var packet = await receiving;
	if (len(packet.data) != 0 || packet.peer.port != udp.localPort()) { return 8; }
	var abandoned = listener.acceptAsync();
	yield;
	var peer = net.connect("127.0.0.1", listener.localPort());
	defer { peer.close(); }
	yield;
	if (!tasks.cancel(abandoned)) { return 9; }
	try { await abandoned; return 10; } catch (error: string) {
		if (error != "task cancelled") { return 11; }
	}
	listener.setTimeout(100);
	try {
		var queued = listener.accept();
		queued.close();
	} catch (error: string) {
		if (error != "TCP operation timed out") { return 12; }
	}
	peer.setTimeout(1000);
	if (len(await peer.receiveAsync(1)) != 0) { return 13; }
	var abandonedDial = net.connectAsync("localhost", listener.localPort());
	yield;
	if (!tasks.cancel(abandonedDial)) { return 24; }
	try { await abandonedDial; return 25; } catch (error: string) {
		if (error != "task cancelled") { return 26; }
	}
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" async_net.x)
expect_command(42 "^$" "^$" "${X}" run async_net.xmod)

file(WRITE "${work}/channel.x" [=[
import "std.concurrent" as concurrent;
func async main() -> int32 {
	var channel = concurrent.Channel<string>(1);
	var first = channel.receive();
	var second = channel.receive();
	yield;
	if (!channel.trySend("a") || channel.trySend("b")) { return 1; }
	await channel.send("b");
	if (await first != "a" || await second != "b") { return 2; }
	await channel.send("c");
	var blockedSend = channel.send("d");
	yield;
	channel.close();
	channel.close();
	try { await blockedSend; return 3; } catch (error: string) {
		if (error != "channel is closed") { return 4; }
	}
	if (!channel.closed() || await channel.receive() != "c") { return 5; }
	try { await channel.receive(); return 6; } catch (error: string) {}
	var empty = concurrent.Channel<int32>(1);
	var blockedReceive = empty.receive();
	yield;
	empty.close();
	try { await blockedReceive; return 7; } catch (error: string) {}
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" channel.x)
expect_command(42 "^$" "^$" "${X}" run channel.xmod)

file(WRITE "${work}/cancel.x" [=[
import "std.async" as tasks;
import "std.concurrent" as concurrent;
var cleanup = 0;

func async waitForTimer(timer: task<void>) {
	defer { cleanup += 1; }
	try { await timer; } finally { cleanup += 2; }
}

func async main() -> int32 {
	var timer = tasks.sleep(60000);
	var worker = waitForTimer(timer);
	yield;
	if (!tasks.cancel(worker) || tasks.cancel(worker)) { return 1; }
	try { await worker; return 2; } catch (error: string) {
		if (error != "task cancelled") { return 3; }
	}
	if (cleanup != 3 || !tasks.cancel(timer) || tasks.cancel(timer)) { return 4; }
	try { await timer; return 5; } catch (error: string) {
		if (error != "task cancelled") { return 6; }
	}
	var queue = concurrent.Channel<int32>(1);
	var reading = queue.receive();
	yield;
	if (!tasks.cancel(reading)) { return 7; }
	var second = queue.receive();
	yield;
	await queue.send(42);
	return await second;
}
]=])
expect_command(0 "^$" "^$" "${XC}" cancel.x)
expect_command(42 "^$" "^$" "${X}" run cancel.xmod)

file(WRITE "${work}/parallel-dependency.x" [=[
var counter = 8;
public func next() -> int32 { counter++; return counter; }
]=])
expect_command(0 "^$" "^$" "${XC}" --library parallel-dependency.x)
file(REMOVE "${work}/parallel-started" "${work}/parallel-cleaned"
	"${work}/parallel-first" "${work}/parallel-second" "${work}/parallel-waiting" "${work}/parallel-waited")
file(WRITE "${work}/parallel.x" [=[
import "./parallel-dependency.xmod", type=module as dependency;
import "std.threading" as threading;
import "std.concurrent" as concurrent;
import "std.async" as tasks;
import "std.fs" as fs;

var visits = dependency.next();
enum Failure { Example }
class State {
	public var links: object[];
	public var number: int32;
	construct(number: int32) { this.number = number; }
	public func virtual read() -> int32 { return this.number; }
}
class AdjustedState : State {
	construct(number: int32) { super(number); }
	public func override read() -> int32 { return this.number + 1; }
}
struct Packet {
	thread: int64;
	copied: int32[];
	alias: int32[];
	globalValue: int32;
	dependencyValue: int32;
}

func raiseFailure() -> int32 { throw Failure.Example; }
func callbackPlaceholder() -> bool { return false; }

func untilCancelled() {
	defer { fs.writeText("parallel-cleaned", "done"); }
	fs.writeText("parallel-started", "running");
	while (true) {}
}

func untilTimerCancelled() {
	defer { fs.writeText("parallel-waited", "done"); }
	fs.writeText("parallel-waiting", "waiting");
	await tasks.sleep(60000);
}

func waitForFile(path: string) {
	for (var attempt = 0; attempt < 2000; attempt++) {
		if (fs.exists(path)) { return; }
		await tasks.sleep(1);
	}
	throw "parallel rendezvous timed out";
}

func rendezvous(own: string, peer: string) -> int64 {
	fs.writeText(own, "running");
	waitForFile(peer);
	return threading.currentId();
}

func async main() -> int32 {
	var mainThread = threading.currentId();
	var input = [10, 20];
	var alias = input;
	visits = 100;
	if (dependency.next() != 10) { return 1; }
	var pending = threading.spawn<Packet>(func([input, alias]) -> Packet {
		input[0] = 42;
		if (alias[0] != 42) { throw "lost alias in worker"; }
		visits++;
		return Packet(threading.currentId(), input, alias, visits, dependency.next());
	});
	input[0] = 99;
	var packet = await pending;
	if (packet.thread == mainThread || input[0] != 99 || packet.copied[0] != 42 ||
		packet.copied != packet.alias || packet.globalValue != 10 || packet.dependencyValue != 10 ||
		visits != 100 || dependency.next() != 11) { return 2; }

	try { await threading.spawn<int32>(raiseFailure); return 3; } catch (error: Failure) {
		if (error != Failure.Example) { return 4; }
	}
	var state: State = new AdjustedState(39);
	var cycle: object[] = [null, null, null];
	cycle[0] = cycle;
	cycle[1] = state;
	state.links = cycle;
	var callback = func([cycle]) -> bool { return cast<object[]>(cycle[0]) == cycle; };
	cycle[2] = (state, callback);
	var copied = await threading.spawn<State>(func([state, cycle]) -> State {
		if (state.links != cycle || cast<State>(cycle[1]) != state) { throw "worker lost its captured graph"; }
		return await threading.spawn<State>(func([state]) -> State {
			var links = state.links;
			if (cast<object[]>(links[0]) != links || cast<State>(links[1]) != state) { throw "child lost its captured graph"; }
			var pair = cast<(State, func() -> bool)>(links[2]);
			var original: State = null;
			var check: func() -> bool = callbackPlaceholder;
			tuple(original, check) = pair;
			if (original != state || !check()) { throw "child lost its tuple or closure cycle"; }
			state.number += 2;
			return state;
		});
	});
	if (state.number != 39 || copied == state || copied.read() != 42 ||
		cast<State>(copied.links[1]) != copied || cast<object[]>(copied.links[0]) != copied.links) { return 5; }
	var channel = threading.openChannel(1);
	await threading.send(channel, copied);
	var received = cast<State>(await threading.receive(channel));
	if (received == copied || received.read() != 42 || cast<State>(received.links[1]) != received) { return 8; }
	try {
		await threading.spawn<int32>(func([copied]) -> int32 { throw copied; });
		return 6;
	} catch (error: State) {
		if (error == copied || error.read() != 42 || cast<State>(error.links[1]) != error) { return 7; }
	}

	var mapped = await concurrent.parallelMapOrdered<int32, int32>([1, 2, 3, 4, 5, 6, 7, 8, 9],
		func(n: int32) -> int32 {
			return await threading.spawn<int32>(func([n]) -> int32 { return n * n; });
		});
	foreach (number, index : mapped) {
		if (number != (index + 1) * (index + 1)) { return 9; }
	}
	var labels = new string[](4096);
	for (var i = 0; i < len(labels); i++) { labels[i] = $"label {i}"; }
	var copiedLabels = await threading.spawn<string[]>(func([labels]) -> string[] {
		labels[0] = "worker";
		return labels;
	});
	if (labels[0] != "label 0" || copiedLabels[0] != "worker" || copiedLabels[4095] != "label 4095") { return 15; }
	if (threading.hardwareConcurrency() >= 2) {
		var first = threading.spawn<int64>(func() -> int64 { return rendezvous("parallel-first", "parallel-second"); });
		var second = threading.spawn<int64>(func() -> int64 { return rendezvous("parallel-second", "parallel-first"); });
		if (await first == await second) { return 10; }
	}

	var cancelled = threading.spawn(untilCancelled);
	waitForFile("parallel-started");
	if (!tasks.cancel(cancelled) || tasks.cancel(cancelled)) { return 11; }
	try { await cancelled; return 12; } catch (error: string) {
		if (error != "task cancelled") { return 13; }
	}
	waitForFile("parallel-cleaned");
	if (fs.readText("parallel-cleaned") != "done") { return 14; }
	var waiting = threading.spawn(untilTimerCancelled);
	waitForFile("parallel-waiting");
	if (!tasks.cancel(waiting)) { return 16; }
	try { await waiting; return 17; } catch (error: string) {
		if (error != "task cancelled") { return 18; }
	}
	waitForFile("parallel-waited");
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" parallel.x)
expect_command(42 "^$" "^$" "${X}" run parallel.xmod)

file(WRITE "${work}/parallel-startup.x" [=[
import "std.async" as tasks;
import "std.threading" as threading;
var deadline = tasks.sleep(60000);
func cancelLocalDeadline() -> bool { return tasks.cancel(deadline); }
func main() -> int32 {
	if (!tasks.cancel(deadline)) { return 1; }
	if (!(await threading.spawn<bool>(cancelLocalDeadline))) { return 2; }
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" parallel-startup.x)
expect_command(42 "^$" "^$" "${X}" run parallel-startup.xmod)

file(WRITE "${work}/parallel-shared.x" [=[
import "std.threading" as threading;
import "std.concurrent" as concurrent;
import "std.async" as tasks;

func async main() -> int32 {
	var inbox = threading.openChannel(1);
	var outbox = threading.openChannel(1);
	var counter = threading.atomicInt64(0);
	var worker = threading.spawn<int64>(func([inbox, outbox, counter]) -> int64 {
		var data = cast<int32[]>(await threading.receive(inbox));
		data[0] += 1;
		await threading.send(outbox, data);
		return threading.fetchAdd(counter, 4);
	});
	var original = [41, 2];
	var sent = threading.send(inbox, original);
	original[0] = 99;
	await sent;
	var result = cast<int32[]>(await threading.receive(outbox));
	if (result[0] != 42 || original[0] != 99 || await worker != 0 || threading.load(counter) != 4) { return 1; }
	var work = await concurrent.parallelMapOrdered<int32, int32>([1, 2, 3, 4, 5, 6, 7, 8, 9],
		func([counter], value: int32) -> int32 { threading.fetchAdd(counter, 1); return value; });
	if (work[8] != 9 || !threading.compareExchange(counter, 13, 42)) { return 2; }
	if (threading.compareExchange(counter, 13, 99) || threading.load(counter) != 42) { return 3; }
	threading.store(counter, 9223372036854775807);
	try { threading.fetchAdd(counter, 1); return 4; } catch (error: string) {
		if (error != "parallel atomic int64 arithmetic overflow") { return 5; }
	}

	await threading.send(inbox, 11);
	var blocked = threading.send(inbox, 12);
	if (!tasks.cancel(blocked)) { return 6; }
	try { await blocked; return 7; } catch (error: string) {}
	var rejected = threading.send(inbox, 13);
	threading.close(inbox);
	try { await rejected; return 8; } catch (error: string) {
		if (error != "parallel channel is closed") { return 9; }
	}
	if (cast<int32>(await threading.receive(inbox)) != 11) { return 10; }
	try { await threading.receive(inbox); return 11; } catch (error: string) {}
	try { threading.send(outbox, outbox); return 12; } catch (error: string) {
		if (error != "parallel channel messages cannot contain channel handles") { return 13; }
	}

	var entered = threading.openChannel(1);
	var finished = threading.openChannel(1);
	var waiting = threading.spawn(func([outbox, entered, finished]) {
		await threading.spawn(func([outbox, entered, finished]) {
			defer { await threading.send(finished, true); }
			await threading.send(entered, true);
			await threading.receive(outbox);
		});
	});
	await threading.receive(entered);
	if (!tasks.cancel(waiting)) { return 14; }
	try { await waiting; return 15; } catch (error: string) {}
	await threading.receive(finished);
	await threading.send(outbox, 42);
	return cast<int32>(await threading.receive(outbox));
}
]=])
expect_command(0 "^$" "^$" "${XC}" parallel-shared.x)
expect_command(42 "^$" "^$" "${X}" run parallel-shared.xmod)

file(WRITE "${work}/shared-vm.x" [=[
import "std.internal" as host;
import "std.threading" as threading;
import "std.async" as tasks;
import "std.sync" as sync;
import "std.runtime" as runtime;

var thread_local completed = 0;
var lock = sync.Mutex();
var started = false;
var cleaned = false;

class State {
	public var link: State;
	public var count: int32 = 0;
}

func compute() -> int32 {
	var ticks: int64 = 0;
	var scale = 0.0;
	var cycle = 0;
	for (var i = 0; i < 40000; i++) {
		ticks += 2;
		scale += 0.25;
		cycle = (cycle + 1) % 97;
	}
	if (ticks != 80000 || scale != 10000.0 || cycle != 36) { throw "incorrect local arithmetic"; }
	return 20;
}

func runUntilCancelled() {
	defer { cleaned = true; }
	started = true;
	var n = 0;
	while (n >= 0) { n = (n + 1) % 127; }
}

func setCompleted(value: int32) { completed = value; }

func async main() -> int32 {
	var state = State();
	state.link = state;
	var waiting = threading.spawnShared<int32>(func() -> int32 {
		var observed = completed;
		while (observed < 1) { observed = completed; }
		return observed;
	});
	setCompleted(3);
	if (await waiting != 3) { return 9; }
	var beforeGlobal = threading.sharedInstructions();
	if (await threading.spawnShared<int32>(func() -> int32 { return completed; }) != 3 ||
		threading.sharedInstructions() == beforeGlobal) { return 10; }
	setCompleted(0);
	var beforeRead = threading.sharedInstructions();
	if (await threading.spawnShared<int32>(func([state]) -> int32 { return state.count; }) != 0 ||
		threading.sharedInstructions() - beforeRead < 2) { return 7; }
	var atomic = threading.atomicInt64(0);
	var handle = atomic.handle;
	var amount: int64 = 1;
	var beforeAtomic = threading.sharedInstructions();
	var firstAdd = threading.spawnShared<int64>(func([handle, amount]) -> int64 {
		return host.parallelAtomicAdd(handle, amount);
	});
	if (await firstAdd != 0 || threading.load(atomic) != 1 ||
		threading.sharedInstructions() - beforeAtomic < 3) { return 11; }
	var add = func([atomic]) {
		for (var i = 0; i < 1000; i++) { threading.fetchAdd(atomic, 1); }
	};
	var add1 = threading.spawnShared(add);
	var add2 = threading.spawnShared(add);
	await add1;
	await add2;
	if (threading.load(atomic) != 2001) { return 12; }
	threading.store(atomic, 9223372036854775807);
	try {
		await threading.spawnShared<int64>(func([atomic]) -> int64 { return threading.fetchAdd(atomic, 1); });
		return 13;
	} catch (error: string) {
		if (error != "parallel atomic int64 arithmetic overflow") { return 14; }
	}
	var first = threading.spawnShared<State>(func([state]) -> State {
		var contribution = compute();
		await sync.acquire(lock);
		defer { lock.release(); }
		state.count += contribution;
		completed++;
		return state;
	});
	var second = threading.spawnShared<State>(func([state]) -> State {
		var contribution = await threading.spawnShared<int32>(compute);
		await sync.acquire(lock);
		defer { lock.release(); }
		state.link.count += contribution;
		completed++;
		return state.link;
	});

	await tasks.sleep(0);
	var text = "";
	for (var i = 0; i < 16000; i++) { text = $"temporary {i}"; }
	var a = await first;
	var b = await second;
	if (a != state || b != state || state.link != state || state.count != 40 ||
		completed != 2 || threading.sharedInstructions() < 100000 || text != "temporary 15999") { return 1; }

	var holder = [state];
	var numbers = [1, 2, 3];
	var pair = (4, 5);
	var reading = threading.spawnShared<int32>(func([holder, numbers, pair, state]) -> int32 {
		var linked = holder[0];
		if (linked != state) { throw "lost shared array reference"; }
		var left = 0;
		var right = 0;
		tuple(left, right) = pair;
		var sum = 0;
		for (var i = 0; i < 24000; i++) { sum += numbers[i % len(numbers)] + linked.count + left + right; }
		return sum;
	});
	var gcBefore = runtime.compactionSlices();
	await tasks.sleep(0);
	for (var i = 0; i < 12000; i++) { text = $"more temporary data {i}"; }
	if (await reading != 1224000 || runtime.compactionSlices() <= gcBefore) { return 8; }

	try { await threading.spawnShared(func([state]) { throw state; }); return 2; }
	catch (error: State) { if (error != state) { return 3; } }

	var spinning = threading.spawnShared(runUntilCancelled);
	while (!started) { await tasks.sleep(1); }
	var before = threading.sharedInstructions();
	while (threading.sharedInstructions() == before) { await tasks.sleep(1); }
	if (!tasks.cancel(spinning) || tasks.cancel(spinning)) { return 4; }
	try { await spinning; return 5; }
	catch (error: string) { if (error != "task cancelled" || !cleaned) { return 6; } }
	return state.count + completed;
}
]=])
expect_command(0 "^$" "^$" "${XC}" shared-vm.x)
expect_command(42 "^$" "^$" "${X}" run shared-vm.xmod)
if(JIT)
	expect_command(42 "^$" "^$" "${X}" run --jit shared-vm.xmod)
endif()

file(WRITE "${work}/preemption.x" [=[
import "std.threading" as threading;
import "std.concurrent" as concurrent;
import "std.sync" as sync;
var entered = false;
var progressed = false;
var inside = false;
var completed = 0;

func async announce() {
	while (!entered) { yield; }
	progressed = true;
}

func generator produce() -> int32 {
	entered = true;
	for (var i = 0; i < 100 && !progressed; i++) {}
	yield progressed ? 42 : -1;
}

func async useLock(lock: sync.Mutex) {
	await sync.acquire(lock);
	defer { lock.release(); }
	if (inside) { throw "lock admitted two tasks"; }
	inside = true;
	for (var i = 0; i < 30; i++) { completed++; }
	inside = false;
}

func async main() -> int32 {
	threading.setTaskQuantum(1);
	var announced = announce();
	var result = 0;
	foreach (value : produce()) { result = value; }
	await announced;
	if (result != 42) { return 1; }
	var channel = concurrent.Channel<int32>(1);
	var first = channel.receive();
	var second = channel.receive();
	await channel.send(20);
	await channel.send(22);
	if (await first + await second != 42) { return 2; }
	var lock = sync.Mutex();
	var a = useLock(lock);
	var b = useLock(lock);
	await a;
	await b;
	if (completed != 60) { return 3; }
	threading.setTaskQuantum(0);
	return result;
}
]=])
expect_command(0 "^$" "^$" "${XC}" preemption.x)
expect_command(42 "^$" "^$" "${X}" run preemption.xmod)

file(WRITE "${work}/text.x" [=[
import "./compiled/text.xmod", type=module as text;
func main() -> int32 {
	var parts = text.split("|文||😀|", "|");
	if (len(parts) != 5 || parts[0] != "" || parts[1] != "文" || parts[2] != "" ||
		parts[3] != "😀" || parts[4] != "") { return 1; }
	if (text.join(parts, "|") != "|文||😀|" || text.join([], "|") != "") { return 2; }
	if (text.find("文😀", "😀") != 3 || text.find("文", "x") != -1 || !text.contains("文", "文")) { return 3; }
	if (!text.startsWith("文😀", "文") || !text.endsWith("文😀", "😀") || text.endsWith("文😀", "文")) { return 4; }
	if (text.trimAscii(" \t文 \n") != "文" || text.trimAscii("\r\t") != "" ||
		text.trimAscii("　文　") != "　文　") { return 5; }
	try { text.split("abc", ""); return 6; } catch (error: string) {}
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" text.x)
expect_command(42 "^$" "^$" "${X}" run text.xmod)

if(HTTP)
	file(WRITE "${work}/http.x" [=[
import "./compiled/http.xmod", type=module as http;
import "std.net" as net;
import "std.encoding" as encoding;
import "std.text" as text;
import "std.async" as tasks;

func readRequest(client: net.TcpSocket, expected: string, size: int32) {
	var request = "";
	var end = -1;
	while (end < 0 || len(encoding.bytes(request)) < end + 4 + size) {
		var part = await client.receiveAsync(4096);
		if (len(part) == 0) { throw "request ended early"; }
		request += encoding.decodeUtf8(part);
		end = text.find(request, "\r\n\r\n");
	}
	if (!text.startsWith(request, expected)) { throw "unexpected HTTP request"; }
	if (size != 0) {
		var bytes = encoding.bytes(request);
		if (!text.contains(request, "X-Token: sample\r\n") || bytes[end + 4] != 65 ||
			bytes[end + 5] != 0 || bytes[end + 6] != 66) { throw "wrong request body or headers"; }
	}
}

func async reply(listener: net.TcpSocket, expected: string, response: string) {
	var client = await listener.acceptAsync();
	defer { client.close(); }
	readRequest(client, expected, 0);
	await client.sendAllAsync(encoding.encodeUtf8(response));
}

func async postReply(listener: net.TcpSocket) {
	var client = await listener.acceptAsync();
	defer { client.close(); }
	readRequest(client, "POST /echo HTTP/", 3);
	await client.sendAllAsync(encoding.encodeUtf8("HTTP/1.1 103 Early Hints\r\nLink: /unused\r\n\r\n" +
		"HTTP/1.1 201 Created\r\nTransfer-Encoding: chunked\r\nX-Repeat: one\r\nX-Repeat: two\r\n" +
		"Connection: close\r\n\r\n3\r\n"));
	await client.sendAllAsync([42, 0, 255]);
	await client.sendAllAsync(encoding.encodeUtf8("\r\n0\r\nX-Trailer: final\r\n\r\n"));
}

func async main() -> int32 {
	if (!http.available()) { return 1; }
	var listener = net.listen("127.0.0.1", 0);
	defer { listener.close(); }
	var url = $"http://127.0.0.1:{listener.localPort()}/echo";
	var server = postReply(listener);
	var pending = http.sendAsync(http.Request("POST", url, [http.Header("X-Token", "sample")], [65, 0, 66]));
	var result = await pending;
	await server;
	if (result.status != 201 || len(result.body) != 3 || result.body[0] != 42 ||
		result.body[1] != 0 || result.body[2] != 255) { return 2; }
	var repeated = new string[](2);
	var index = 0;
	foreach (header : result.headers) {
		if (header.name == "link" || header.name == "x-trailer") { return 3; }
		if (header.name == "x-repeat") { repeated[index] = header.value; index++; }
	}
	if (index != 2 || repeated[0] != "one" || repeated[1] != "two") { return 4; }

	var redirect = reply(listener, "GET /echo HTTP/", "HTTP/1.1 302 Found\r\n" +
		"Location: /next\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
	if (http.get(url).status != 302) { return 5; }
	await redirect;
	var head = reply(listener, "HEAD /echo HTTP/", "HTTP/1.1 404 Not Found\r\n" +
		"Content-Length: 9\r\nConnection: close\r\n\r\n");
	var headResult = http.send(http.Request("HEAD", url, [], []));
	if (headResult.status != 404 || len(headResult.body) != 0) { return 6; }
	await head;

	var tooLarge = reply(listener, "GET /echo HTTP/", "HTTP/1.1 200 OK\r\n" +
		"Content-Length: 1048577\r\nConnection: close\r\n\r\n");
	try { http.get(url); return 7; } catch (error: string) {
		if (error != "HTTP response body exceeds 1 MiB") { return 8; }
	}
	await tooLarge;
	try { http.get("file:///local"); return 9; } catch (error: string) {
		if (error != "HTTP URL must use http or https") { return 10; }
	}
	try {
		http.send(http.Request("GET", url, [http.Header("X-Bad", "value\r\nExtra: entry")], []));
		return 11;
	} catch (error: string) {
		if (error != "invalid HTTP request header") { return 12; }
	}

	var waiting = http.getAsync(url);
	await tasks.sleep(5);
	if (!tasks.cancel(waiting)) { return 13; }
	try { await waiting; return 14; } catch (error: string) {
		if (error != "task cancelled") { return 15; }
	}
	try { http.get(url, http.Options(30, "")); return 16; } catch (error: string) {
		if (error != "HTTP request timed out") { return 17; }
	}
	return 42;
}
]=])
	expect_command(0 "^$" "^$" "${XC}" http.x)
	expect_command(42 "^$" "^$" "${CMAKE_COMMAND}" -E env "NO_PROXY=127.0.0.1" "${X}" run http.xmod)
else()
	file(WRITE "${work}/http-disabled.x" [=[
import "std.http" as http;
import "std.net" as net;
func main() -> int32 {
	if (http.available() || net.tlsAvailable()) { return 1; }
	try { http.get("http://127.0.0.1"); } catch (error: string) {
		if (error != "HTTP support is disabled in this xlang build") { return 2; }
		try { net.connectTls("localhost", 443); } catch (error: string) {
			if (error == "TLS support is disabled in this xlang build") { return 42; }
		}
	}
	return 3;
}
]=])
	expect_command(0 "^$" "^$" "${XC}" http-disabled.x)
	expect_command(42 "^$" "^$" "${X}" run http-disabled.xmod)
endif()

file(MAKE_DIRECTORY "${work}/stdlib-override")
file(WRITE "${work}/stdlib-override/numeric.x" "public func answer() -> int32 { return 42; }")
file(WRITE "${work}/override.x" [=[
import "std.numeric" as math;
func main() -> int32 { return math.answer(); }
]=])
expect_command(0 "^$" "^$" "${CMAKE_COMMAND}" -E env "XLANG_STDLIB_DIR=${work}/stdlib-override" "${XC}" override.x)
expect_command(42 "^$" "^$" "${CMAKE_COMMAND}" -E env "XLANG_STDLIB_DIR=${work}/absent" "${X}" run override.xmod)

if(CMAKE_HOST_WIN32 OR CMAKE_HOST_SYSTEM_NAME MATCHES "^(Linux|Darwin)$")
	set(installed "${work}/relocated")
	file(MAKE_DIRECTORY "${installed}/bin" "${installed}/lib/xlang")
	get_filename_component(compiler_name "${XC}" NAME)
	file(COPY "${XC}" DESTINATION "${installed}/bin")
	if(CMAKE_HOST_WIN32)
		get_filename_component(compiler_dir "${XC}" DIRECTORY)
		file(GLOB compiler_dlls "${compiler_dir}/*.dll")
		if(compiler_dlls)
			file(COPY ${compiler_dlls} DESTINATION "${installed}/bin")
		endif()
	endif()
	file(COPY "${work}/stdlib-override/numeric.x" DESTINATION "${installed}/lib/xlang")
	expect_command(0 "^$" "^$" "${CMAKE_COMMAND}" -E env --unset=XLANG_STDLIB_DIR
		"${installed}/bin/${compiler_name}" override.x -o relocated.xmod)
	expect_command(42 "^$" "^$" "${X}" run relocated.xmod)
endif()

file(REMOVE "${work}/watch-target")
file(WRITE "${work}/async-files.x" [=[
import "std.fs" as fs;
var changes = 0;

func async changeFile() {
	await fs.writeTextAsync("watch-target", "created");
	while (changes < 1) { yield; }
	await fs.writeTextAsync("watch-target", "updated with more bytes");
	while (changes < 2) { yield; }
	fs.remove("watch-target");
}

func async main() -> int32 {
	var data: byte[] = [0, 7, 255];
	var storing = fs.writeBytesAsync("typed-async.bin", data);
	data[1] = 99;
	await storing;
	var stored = await fs.readBytesAsync("typed-async.bin");
	if (len(stored) != 3 || stored[0] != 0 || stored[1] != 7 || stored[2] != 255) { return 1; }

	var writer = fs.openWrite("async-stream.bin");
	var writingFirst = writer.writeAsync([12, 34]);
	var writingLast = writer.writeAsync([56]);
	var flush = writer.flushAsync();
	writer.close();
	await writingFirst;
	await writingLast;
	await flush;
	var reader = fs.openRead("async-stream.bin");
	var partial = reader.readAsync(2);
	var reset = reader.seekAsync(0);
	var whole = reader.readAsync(10);
	reader.close();
	var part = await partial;
	await reset;
	var all = await whole;
	if (len(part) != 2 || part[0] != 12 || part[1] != 34 ||
		len(all) != 3 || all[0] != 12 || all[2] != 56) { return 2; }

	var changing = changeFile();
	foreach (event : fs.watch("watch-target", 1)) {
		if (event.path != "watch-target") { return 3; }
		if (changes == 0 && event.kind != fs.ChangeKind.Created) { return 4; }
		if (changes == 1 && event.kind != fs.ChangeKind.Modified) { return 5; }
		if (changes == 2 && event.kind != fs.ChangeKind.Deleted) { return 6; }
		changes++;
		if (changes == 3) { break; }
	}
	await changing;
	try {
		await fs.readBytesAsync("watch-target");
		return 7;
	} catch (error: string) {}
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" async-files.x)
expect_command(42 "^$" "^$" "${X}" run async-files.xmod)

file(WRITE "${work}/calendar.x" [=[
import "std.time" as time;
func main() -> int32 {
	var epoch = time.fromUnixMilliseconds(0, 0);
	if (epoch != time.DateTime(1970, 1, 1, 0, 0, 0, 0, 0) || time.weekday(epoch) != 4) { return 1; }
	var previous = time.fromUnixMilliseconds(-1, 0);
	if (previous != time.DateTime(1969, 12, 31, 23, 59, 59, 999, 0) || time.weekday(previous) != 3) { return 2; }
	var east = time.fromUnixMilliseconds(-1, 480);
	if (east != time.DateTime(1970, 1, 1, 7, 59, 59, 999, 480) || time.toUnixMilliseconds(east) != -1) { return 3; }
	var leap = time.DateTime(2000, 2, 28, 12, 30, 0, 0, -300);
	if (time.addDays(leap, 1).day != 29 || time.addDays(leap, 2).month != 3 ||
		time.isLeapYear(1900) || !time.isLeapYear(2000) || time.daysInMonth(2100, 2) != 28) { return 4; }
	var youngest: int64 = -9223372036854775808;
	var oldest: int64 = 9223372036854775807;
	if (time.toUnixMilliseconds(time.fromUnixMilliseconds(youngest, -1439)) != youngest ||
		time.toUnixMilliseconds(time.fromUnixMilliseconds(oldest, 1439)) != oldest) { return 5; }
	try { time.toUnixMilliseconds(time.DateTime(1900, 2, 29, 0, 0, 0, 0, 0)); return 6; }
	catch (error: string) { if (error != "invalid calendar day") { return 7; } }
	try { time.fromUnixMilliseconds(0, 1440); return 8; } catch (error: string) {}
	try { time.toUnixMilliseconds(time.DateTime(2147483647, 1, 1, 0, 0, 0, 0, 0)); return 9; }
	catch (error: string) { if (error != "calendar time exceeds Unix timestamp range") { return 10; } }
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" calendar.x)
expect_command(42 "^$" "^$" "${X}" run calendar.xmod)

file(WRITE "${work}/time_zones.x" [=[
import "./compiled/time.xmod", type=module as time;
func main() -> int32 {
	var local = time.LocalDateTime(1969, 12, 31, 23, 59, 59, 999);
	var utc = time.zonedFromLocal(local, "Etc/UTC");
	if (utc.local != local || utc.unixMilliseconds != -1 || utc.offsetSeconds != 0) { return 1; }
	if (!time.timeZonesAvailable()) { return 42; }
	var fall = time.LocalDateTime(2024, 11, 3, 1, 30, 0, 123);
	var first = time.zonedFromLocal(fall, "America/New_York", time.LocalTimeChoice.Earlier);
	var second = time.zonedFromLocal(fall, "America/New_York", time.LocalTimeChoice.Later);
	if (first.unixMilliseconds != 1730611800123 || first.offsetSeconds != -14400 || first.local != fall) { return 2; }
	if (second.unixMilliseconds != 1730615400123 || second.offsetSeconds != -18000 || second.local != fall) { return 3; }
	if (time.zonedFromUnixMilliseconds(second.unixMilliseconds, second.zone) != second) { return 4; }
	try { time.zonedFromLocal(fall, "America/New_York"); return 5; }
	catch (error: string) { if (error != "local time is ambiguous in time zone: America/New_York") { return 6; } }
	var gap = time.LocalDateTime(2024, 3, 10, 2, 30, 0, 0);
	try { time.zonedFromLocal(gap, "America/New_York", time.LocalTimeChoice.Later); return 7; }
	catch (error: string) { if (error != "local time does not exist in time zone: America/New_York") { return 8; } }
	var other = time.zonedFromUnixMilliseconds(1704067200000, "Asia/Kathmandu");
	if (other.local != time.LocalDateTime(2024, 1, 1, 5, 45, 0, 0) || other.offsetSeconds != 20700) { return 9; }
	try { time.zonedFromUnixMilliseconds(0, "Missing/Zone"); return 10; }
	catch (error: string) { if (error != "unknown IANA time zone: Missing/Zone") { return 11; } }
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" time_zones.x)
expect_command(42 "^$" "^$" "${X}" run time_zones.xmod)

file(MAKE_DIRECTORY "${work}/watch-native")
file(REMOVE "${work}/watch-native/文.tmp" "${work}/watch-native/generator.tmp")
file(WRITE "${work}/native_watch.x" [=[
import "std.fs" as fs;
import "std.async" as tasks;

func async createLater() {
	await tasks.sleep(100);
	fs.writeText("watch-native/generator.tmp", "ready");
}

func async main() -> int32 {
	if (!fs.directoryWatchAvailable()) { return 42; }
	var watcher = fs.openDirectoryWatcher("watch-native");
	defer { watcher.close(); }
	var path = fs.join("watch-native", "文.tmp");
	fs.writeText(path, "created and deleted between polls");
	if (!fs.remove(path)) { return 1; }
	var created = false;
	var deleted = false;
	foreach (attempt : 0..200) {
		foreach (event : watcher.poll()) {
			if (event.path != path) { continue; }
			if (event.kind == fs.ChangeKind.Created) { created = true; }
			if (event.kind == fs.ChangeKind.Deleted) { deleted = true; }
		}
		if (created && deleted) { break; }
		await tasks.sleep(5);
	}
	if (!created || !deleted) { return 2; }
	watcher.close();
	if (!watcher.closed()) { return 3; }
	try { watcher.poll(); return 4; }
	catch (error: string) { if (error != "directory watcher is closed or invalid") { return 5; } }
	var producer = createLater();
	foreach (event : fs.watchDirectory("watch-native", 5)) {
		if (event.kind != fs.ChangeKind.Created || fs.name(event.path) != "generator.tmp") { continue; }
		await producer;
		return 42;
	}
	return 6;
}
]=])
expect_command(0 "^$" "^$" "${XC}" native_watch.x)
expect_command(42 "^$" "^$" "${X}" run native_watch.xmod)

file(MAKE_DIRECTORY "${work}/watch-file")
file(REMOVE "${work}/watch-file/监听.tmp" "${work}/watch-file/sibling.tmp" "${work}/watch-file/staging.tmp")
file(TO_CMAKE_PATH "${CMAKE_COMMAND}" cmake_executable)
set(native_file_watch [=[
import "std.fs" as fs;
import "std.async" as tasks;
import "std.processing" as process;

func rename(source: string, target: string) {
	if (process.run("@cmake_executable@", ["-E", "rename", source, target]) != 0) { throw "rename failed"; }
}

func async replaceLater(staged: string, target: string) {
	await tasks.sleep(35);
	rename(staged, target);
}

func async main() -> int32 {
	if (!fs.directoryWatchAvailable()) { return 42; }
	var target = "watch-file/监听.tmp";
	var sibling = "watch-file/sibling.tmp";
	var staged = "watch-file/staging.tmp";
	var watcher = fs.openFileWatcher(target);
	defer { watcher.close(); }
	fs.writeText(sibling, "unrelated");
	fs.writeText(staged, "new content");
	rename(staged, target);
	fs.writeText(target, "modified");
	rename(target, staged);
	var created = false;
	var deleted = false;
	foreach (attempt : 0..200) {
		foreach (event : watcher.poll()) {
			if (event.path != target) { return 1; }
			if (event.kind == fs.ChangeKind.Created) { created = true; }
			if (event.kind == fs.ChangeKind.Deleted) { deleted = true; }
		}
		if (created && deleted) { break; }
		await tasks.sleep(5);
	}
	if (!created || !deleted) { return 2; }
	watcher.close();
	if (!watcher.closed()) { return 3; }
	var producer = replaceLater(staged, target);
	foreach (event : fs.watchFileEvents(target, 5)) {
		if (event.path != target) { return 4; }
		if (event.kind == fs.ChangeKind.Created) { break; }
	}
	await producer;
	return 42;
}
]=])
string(CONFIGURE "${native_file_watch}" native_file_watch @ONLY)
file(WRITE "${work}/native_file_watch.x" "${native_file_watch}")
expect_command(0 "^$" "^$" "${XC}" native_file_watch.x)
expect_command(42 "^$" "^$" "${X}" run native_file_watch.xmod)

file(MAKE_DIRECTORY "${work}/watch-tree/existing/nested")
file(REMOVE
	"${work}/watch-tree/existing/nested/child.tmp"
	"${work}/watch-tree/added/first.tmp"
	"${work}/watch-tree/moved/first.tmp"
	"${work}/watch-tree/moved/second.tmp")
set(native_tree_watch [=[
import "std.fs" as fs;
import "std.async" as tasks;
import "std.processing" as process;

func async find(watcher: fs.DirectoryWatcher, path: string, kind: fs.ChangeKind) -> bool {
	foreach (attempt : 0..200) {
		foreach (event : watcher.poll()) {
			if (event.path == path && event.kind == kind) { return true; }
		}
		await tasks.sleep(5);
	}
	return false;
}

func async main() -> int32 {
	if (!fs.directoryWatchAvailable()) { return 42; }
	var root = "watch-tree";
	var deep = fs.join(fs.join(fs.join(root, "existing"), "nested"), "child.tmp");
	var added = fs.join(root, "added");
	var moved = fs.join(root, "moved");
	if (fs.isDirectory(added)) { fs.remove(added); }
	if (fs.isDirectory(moved)) { fs.remove(moved); }
	var tree = fs.openDirectoryWatcher(root, true);
	defer { tree.close(); }
	var immediate = fs.openDirectoryWatcher(root);
	defer { immediate.close(); }
	fs.writeText(deep, "child");
	if (!await find(tree, deep, fs.ChangeKind.Created)) { return 1; }
	foreach (event : immediate.poll()) { if (event.path == deep) { return 2; } }
	fs.createDirectories(added);
	if (!await find(tree, added, fs.ChangeKind.Created)) { return 3; }
	var first = fs.join(added, "first.tmp");
	fs.writeText(first, "first");
	if (!await find(tree, first, fs.ChangeKind.Created)) { return 4; }
	if (process.run("@cmake_executable@", ["-E", "rename", added, moved]) != 0) { return 5; }
	if (!await find(tree, moved, fs.ChangeKind.Created)) { return 6; }
	var second = fs.join(moved, "second.tmp");
	fs.writeText(second, "second");
	if (!await find(tree, second, fs.ChangeKind.Created)) { return 7; }
	fs.remove(second);
	if (!await find(tree, second, fs.ChangeKind.Deleted)) { return 8; }
	fs.remove(fs.join(moved, "first.tmp"));
	fs.remove(moved);
	return 42;
}
]=])
string(CONFIGURE "${native_tree_watch}" native_tree_watch @ONLY)
file(WRITE "${work}/native_tree_watch.x" "${native_tree_watch}")
expect_command(0 "^$" "^$" "${XC}" native_tree_watch.x)
expect_command(42 "^$" "^$" "${X}" run native_tree_watch.xmod)

if(DEFINED PROCESS_FIXTURE)
	file(TO_CMAKE_PATH "${PROCESS_FIXTURE}" executable)
	set(process_fixture [=[
import "std.processing" as processing;
func matches(result: processing.ProcessResult) -> bool {
	return result.status == 7 && len(result.standardOutput) == 131072 &&
		result.standardOutput[0] == 0 && result.standardOutput[1] == 255 &&
		result.standardOutput[131071] == 42 && len(result.standardError) == 131072 &&
		result.standardError[0] == 165 && result.standardError[131071] == 165;
}
func async main() -> int32 {
	var executable = "@executable@";
	var arguments = ["spaced \"argument\"\\"];
	var input = new byte[](131072);
	input[1] = 255;
	input[131071] = 42;
	if (!matches(processing.capture(executable, arguments, input))) { return 1; }
	var pending = processing.captureAsync(executable, arguments, input);
	input[1] = 0;
	if (!matches(await pending)) { return 2; }
	try { processing.capture("", [], []); return 3; }
	catch (error: string) { if (error != "invalid process executable path") { return 4; } }
	return 42;
}
]=])
	string(CONFIGURE "${process_fixture}" process_test @ONLY)
	file(WRITE "${work}/process-pipes.x" "${process_test}")
	expect_command(0 "^$" "^$" "${XC}" process-pipes.x)
	expect_command(42 "^$" "^$" "${X}" run process-pipes.xmod)
	set(process_stream [=[
import "std.processing" as processing;
import "std.async" as tasks;

func async output(child: processing.ChildProcess) -> bool {
	var total = 0;
	var marked = 0;
	while (true) {
		var block = await child.readOutput(65536);
		if (len(block) == 0) { break; }
		var offset = total % 131072;
		var marker = (131073 - offset) % 131072;
		if (marker < len(block)) {
			if (block[marker] != 255) { return false; }
			marked++;
		}
		total += len(block);
	}
	return total == 1179648 && marked == 9;
}

func async errors(child: processing.ChildProcess) -> bool {
	var total = 0;
	while (true) {
		var block = await child.readError(8192);
		if (len(block) == 0) { break; }
		if (block[0] != 165 || block[len(block) - 1] != 165) { return false; }
		total += len(block);
	}
	return total == 131072;
}

func async main() -> int32 {
	var arguments = ["spaced \"argument\"\\"];
	var child = processing.spawn("@executable@", arguments);
	defer { child.close(); }
	var cancelled = child.readOutput(7);
	await tasks.sleep(10);
	try { await child.readOutput(7); return 1; }
	catch (error: string) { if (error != "another operation is pending on the process pipe") { return 2; } }
	if (!tasks.cancel(cancelled)) { return 3; }
	try { await cancelled; return 4; }
	catch (error: string) { if (error != "task cancelled") { return 5; } }
	var stdout = output(child);
	var stderr = errors(child);
	var exiting = child.wait();
	var data = new byte[](131072);
	data[1] = 255;
	var writing = child.writeInput(data);
	try { child.closeInput(); return 6; }
	catch (error: string) { if (error != "process input write is pending") { return 7; } }
	await writing;
	foreach (part : 0..8) { await child.writeInput(data); }
	child.closeInput();
	if (!(await stdout) || !(await stderr) || (await exiting) != 7) { return 8; }
	if (await child.wait() != 7 || child.terminate()) { return 9; }
	try { await child.writeInput([42]); return 10; }
	catch (error: string) { if (error != "process input pipe is closed") { return 11; } }
	child.close();
	if (!child.closed()) { return 12; }
	var stopped = processing.spawn("@executable@", arguments);
	defer { stopped.close(); }
	if (!stopped.terminate() || await stopped.wait() == 7) { return 13; }
	var closing = processing.spawn("@executable@", arguments);
	var pending = closing.readOutput(13);
	await tasks.sleep(5);
	closing.close();
	try { await pending; return 14; }
	catch (error: string) { if (error != "child process is closed or invalid") { return 15; } }
	return 42;
}
]=])
	string(CONFIGURE "${process_stream}" process_test @ONLY)
	file(WRITE "${work}/process-stream.x" "${process_test}")
	expect_command(0 "^$" "^$" "${XC}" process-stream.x)
	expect_command(42 "^$" "^$" "${X}" run process-stream.xmod)
endif()

file(WRITE "${work}/http-server.x" [=[
import "./compiled/http.xmod", type=module as http;
import "std.net" as net;
import "std.encoding" as encoding;
import "std.text" as text;

func async service(server: http.Server) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	if (request.method() != "POST" || request.target() != "/stream" || request.header("x-tag") != "stream") { return 1; }
	var value = "";
	while (true) {
		var part = await request.read(2);
		if (len(part) == 0) { break; }
		value += encoding.decodeUtf8(part);
	}
	if (value != "abcdef" || len(await request.read(1)) != 0) { return 2; }
	var response = await request.startResponse(200, "OK", [http.Header("X-Stream", "yes")], -1);
	defer { response.close(); }
	await response.write(encoding.bytes("ab"));
	await response.write(encoding.bytes("cdef"));
	await response.finish();
	return 42;
}

func async fixed(server: http.Server) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	if (request.target() != "/fixed") { return 3; }
	var value = "";
	while (true) {
		var part = await request.read(4);
		if (len(part) == 0) { break; }
		value += encoding.decodeUtf8(part);
	}
	if (value != "test!") { return 4; }
	try {
		await request.startResponse(200, "OK", [http.Header("X-Test", "bad\r\n")], 0);
		return 5;
	} catch (error: string) {
		if (error != "invalid HTTP response header") { return 6; }
	}
	var response = await request.startResponse(201, "Created", [], 3);
	defer { response.close(); }
	await response.write(encoding.bytes("end"));
	await response.finish();
	return 42;
}

func async readAll(socket: net.TcpSocket) -> string {
	var result = "";
	while (true) {
		var part = await socket.receiveAsync(1024);
		if (len(part) == 0) { break; }
		result += encoding.decodeUtf8(part);
	}
	return result;
}

func async readInitial(socket: net.TcpSocket) -> string {
	var count = 0;
	var result = "";
	while (count < 25) {
		var part = await socket.receiveAsync(25 - count);
		if (len(part) == 0) { break; }
		count += len(part);
		result += encoding.decodeUtf8(part);
	}
	return result;
}

func async main() -> int32 {
	var server = http.listen("127.0.0.1", 0);
	defer { server.close(); }
	var handling = service(server);
	var socket = await net.connectAsync("127.0.0.1", server.port());
	defer { socket.close(); }
	socket.setTimeout(5000);
	await socket.sendAllAsync(encoding.bytes("POST /stream HTTP/1.1\r\nHost: localhost\r"));
	await socket.sendAllAsync(encoding.bytes("\nTransfer-Encoding: chunked\r\nX-Tag: stream\r\n\r\n3\r\nab"));
	await socket.sendAllAsync(encoding.bytes("c\r\n3;id=1\r\ndef\r\n0\r\nX-Trailer: value\r\n\r\n"));
	var result = await readAll(socket);
	if (!text.startsWith(result, "HTTP/1.1 200 OK\r\n") ||
		!text.contains(result, "Transfer-Encoding: chunked\r\n") ||
		!text.endsWith(result, "\r\nX-Stream: yes\r\n\r\n2\r\nab\r\n4\r\ncdef\r\n0\r\n\r\n")) { return 7; }
	if (await handling != 42) { return 8; }

	var other = await net.connectAsync("127.0.0.1", server.port());
	defer { other.close(); }
	other.setTimeout(5000);
	var processing = fixed(server);
	await other.sendAllAsync(encoding.bytes("POST /fixed HTTP/1.1\r\nHost: localhost\r\nContent-Length: 5\r\nExpect: 100-continue\r\n\r\n"));
	if (await readInitial(other) != "HTTP/1.1 100 Continue\r\n\r\n") { return 9; }
	await other.sendAllAsync(encoding.bytes("test!"));
	var created = await readAll(other);
	if (created != "HTTP/1.1 201 Created\r\nConnection: close\r\nContent-Length: 3\r\n\r\nend" ||
		await processing != 42) { return 10; }

	var bad = await net.connectAsync("127.0.0.1", server.port());
	defer { bad.close(); }
	bad.setTimeout(5000);
	var rejected = server.accept(5000);
	await bad.sendAllAsync(encoding.bytes("POST /bad HTTP/1.1\r\nHost: localhost\r\nContent-Length: 4\r\nTransfer-Encoding: chunked\r\n\r\n"));
	if (!text.startsWith(await readAll(bad), "HTTP/1.1 400 Bad Request\r\n")) { return 11; }
	try { await rejected; return 12; }
	catch (error: string) { if (error != "invalid HTTP transfer coding") { return 13; } }
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" http-server.x)
expect_command(42 "^$" "^$" "${X}" run http-server.xmod)

file(WRITE "${work}/websocket.x" [=[
import "./compiled/http.xmod", type=module as http;
import "std.net" as net;
import "std.encoding" as encoding;
import "std.text" as text;

func async exact(socket: net.TcpSocket, size: int32) -> byte[] {
	var result = new byte[](size);
	var offset = 0;
	while (offset < size) {
		var part = await socket.receiveAsync(size - offset);
		if (len(part) == 0) { throw "unexpected WebSocket EOF"; }
		foreach (unit, index : part) { result[offset + index] = unit; }
		offset += len(part);
	}
	return result;
}

func async opening(socket: net.TcpSocket) -> string {
	var head = "";
	while (!text.endsWith(head, "\r\n\r\n")) { head += encoding.decodeUtf8(await exact(socket, 1)); }
	return head;
}

func async serve(server: http.Server) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	try { await request.upgradeWebSocket("absent"); return 1; }
	catch (error: string) { if (error != "WebSocket subprotocol was not requested") { return 2; } }
	var ws = await request.upgradeWebSocket("test");
	defer { ws.abort(); }
	request.close();
	if (ws.subprotocol() != "test") { return 3; }
	var message = await ws.receive();
	if (message.opcode != 1 || encoding.decodeUtf8(message.data) != "你好") { return 4; }
	await ws.sendText("welcome");
	var binary = new byte[](130);
	binary[0] = 255;
	binary[129] = 42;
	await ws.sendBinary(binary);
	await ws.close(1000, "done");
	var closed = await ws.receive();
	if (closed.opcode != 8 || len(closed.data) != 2 || closed.data[0] != 3 || closed.data[1] != 232) { return 5; }
	return 42;
}

func async rejectUnmasked(server: http.Server) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	var ws = await request.upgradeWebSocket("");
	defer { ws.abort(); }
	try { await ws.receive(); return 6; }
	catch (error: string) { return error == "invalid WebSocket frame" ? 42 : 7; }
}

func async rejectText(server: http.Server) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	var ws = await request.upgradeWebSocket("");
	defer { ws.abort(); }
	try { await ws.receive(); return 27; }
	catch (error: string) { return error == "invalid WebSocket message UTF-8" ? 42 : 28; }
}

func generator smallChunks() -> byte[] {
	yield [1, 2];
	yield [3, 4, 5];
}

func generator largeChunks() -> byte[] {
	var part = new byte[](32768);
	part[32767] = 255;
	foreach (index : 0..33) {
		part[0] = cast<byte>(index);
		yield part;
	}
}

func async streamMessages(server: http.Server) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	var ws = await request.upgradeWebSocket("");
	defer { ws.abort(); }
	var uploaded = 0;
	foreach (fragment : ws.receiveFragments()) {
		if (fragment.opcode != 2) { return 29; }
		foreach (unit : fragment.data) {
			uploaded++;
			if (cast<int32>(unit) != uploaded) { return 30; }
		}
	}
	if (uploaded != 5) { return 31; }
	var streaming = ws.sendBinaryStream(largeChunks());
	var following = ws.sendText("after");
	await streaming;
	await following;
	var closed = await ws.receive();
	return closed.opcode == 8 ? 42 : 32;
}

func async streamSingleFrame(server: http.Server) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	var ws = await request.upgradeWebSocket("");
	defer { ws.abort(); }
	var total = 0;
	var pieces = 0;
	foreach (fragment : ws.receiveFragments()) {
		if (fragment.opcode != 2 || len(fragment.data) > 65536 || len(fragment.data) % 32768 != 0) { return 40; }
		foreach (index : 0..len(fragment.data) / 32768) {
			var offset = index * 32768;
			if (cast<int32>(fragment.data[offset]) != pieces || fragment.data[offset + 32767] != 255) { return 41; }
			pieces++;
		}
		total += len(fragment.data);
		if (fragment.finalFragment != (total == 1081344)) { return 43; }
	}
	return total == 1081344 && pieces == 33 ? 42 : 44;
}

func async echoClient(server: http.Server) -> int32 {
	var request = await server.accept(5000);
	defer { request.close(); }
	if (request.target() != "/echo?key=value" || request.header("X-Client") != "loopback") { return 17; }
	var ws = await request.upgradeWebSocket("echo");
	defer { ws.abort(); }
	var greeting = await ws.receive();
	if (greeting.opcode != 1 || encoding.decodeUtf8(greeting.data) != "你好") { return 18; }
	await ws.sendText("你好");
	var binary = await ws.receive();
	if (binary.opcode != 2 || len(binary.data) != 130 || binary.data[129] != 255) { return 19; }
	await ws.sendBinary(binary.data);
	var goodbye = await ws.receive();
	return goodbye.opcode == 8 ? 42 : 20;
}

func async invalidAccept(server: net.TcpSocket) {
	server.setTimeout(5000);
	var socket = await server.acceptAsync();
	defer { socket.close(); }
	socket.setTimeout(5000);
	await opening(socket);
	await socket.sendAllAsync(encoding.bytes("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n" +
		"Connection: Upgrade\r\nSec-WebSocket-Accept: incorrect\r\n\r\n"));
}

func async main() -> int32 {
	var server = http.listen("127.0.0.1", 0);
	defer { server.close(); }
	var service = serve(server);
	var socket = await net.connectAsync("127.0.0.1", server.port());
	defer { socket.close(); }
	socket.setTimeout(5000);
	var request = "GET /chat HTTP/1.1\r\nHost: localhost\r\nConnection: keep-alive, Upgrade\r\nUpgrade: websocket\r\n" +
		"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: test, other\r\n\r\n";
	var head = encoding.bytes(request);
	var payload: byte[] = [
		1, 130, 1, 2, 3, 4, 229, 191,
		137, 129, 1, 2, 3, 4, 113,
		128, 132, 1, 2, 3, 4, 161, 231, 166, 185
	];
	var pipeline = new byte[](len(head) + len(payload));
	foreach (unit, index : head) { pipeline[index] = unit; }
	foreach (unit, index : payload) { pipeline[len(head) + index] = unit; }
	await socket.sendAllAsync(pipeline);
	var switched = await opening(socket);
	if (switched != "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" +
		"Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\nSec-WebSocket-Protocol: test\r\n\r\n") { return 8; }
	var pong = await exact(socket, 3);
	if (pong[0] != 138 || pong[1] != 1 || pong[2] != 112) { return 9; }
	var prefix = await exact(socket, 2);
	if (prefix[0] != 129 || prefix[1] != 7 || encoding.decodeUtf8(await exact(socket, 7)) != "welcome") { return 10; }
	var extended = await exact(socket, 4);
	if (extended[0] != 130 || extended[1] != 126 || extended[2] != 0 || extended[3] != 130) { return 11; }
	var binary = await exact(socket, 130);
	if (binary[0] != 255 || binary[129] != 42) { return 12; }
	var closed = await exact(socket, 4);
	if (closed[0] != 136 || closed[1] != 6 || closed[2] != 3 || closed[3] != 232 ||
		encoding.decodeUtf8(await exact(socket, 4)) != "done") { return 13; }
	await socket.sendAllAsync([136, 130, 1, 2, 3, 4, 2, 234]);
	if (await service != 42) { return 14; }

	var rejecting = rejectUnmasked(server);
	var invalid = await net.connectAsync("127.0.0.1", server.port());
	defer { invalid.close(); }
	invalid.setTimeout(5000);
	await invalid.sendAllAsync(head);
	if (!text.startsWith(await opening(invalid), "HTTP/1.1 101 ")) { return 15; }
	await invalid.sendAllAsync([129, 1, 65]);
	var protocolError = await exact(invalid, 4);
	if (protocolError[0] != 136 || protocolError[1] != 2 || protocolError[2] != 3 || protocolError[3] != 234 ||
		await rejecting != 42) { return 16; }
	var rejectingText = rejectText(server);
	var badText = await net.connectAsync("127.0.0.1", server.port());
	defer { badText.close(); }
	badText.setTimeout(5000);
	await badText.sendAllAsync(head);
	await opening(badText);
	await badText.sendAllAsync([1, 129, 1, 2, 3, 4, 229, 128, 129, 1, 2, 3, 4, 64]);
	var encodingError = await exact(badText, 4);
	if (encodingError[0] != 136 || encodingError[1] != 2 || encodingError[2] != 3 || encodingError[3] != 239 ||
		await rejectingText != 42) { return 33; }
	var echo = echoClient(server);
	var url = $"ws://127.0.0.1:{server.port()}/echo?key=value";
	var client = await http.connectWebSocket(url, "echo", [http.Header("X-Client", "loopback")], http.Options(5000, ""));
	defer { client.abort(); }
	if (client.subprotocol() != "echo") { return 21; }
	await client.sendText("你好");
	var textEcho = await client.receive();
	if (textEcho.opcode != 1 || encoding.decodeUtf8(textEcho.data) != "你好") { return 22; }
	var sent = new byte[](130);
	sent[129] = 255;
	await client.sendBinary(sent);
	var echoed = await client.receive();
	if (echoed.opcode != 2 || len(echoed.data) != 130 || echoed.data[129] != 255) { return 23; }
	await client.close(1000, "done");
	var returnedClose = await client.receive();
	if (returnedClose.opcode != 8 || await echo != 42) { return 24; }
	var streaming = streamMessages(server);
	var streamed = await http.connectWebSocket($"ws://127.0.0.1:{server.port()}/stream", "");
	defer { streamed.abort(); }
	await streamed.sendBinaryStream(smallChunks());
	var parts = 0;
	var finished = false;
	foreach (fragment : streamed.receiveFragments()) {
		if (fragment.opcode != 2 || finished) { return 34; }
		if (fragment.finalFragment) {
			if (len(fragment.data) != 0) { return 35; }
			finished = true;
		} else {
			if (len(fragment.data) != 32768 || cast<int32>(fragment.data[0]) != parts || fragment.data[32767] != 255) { return 36; }
			parts++;
		}
	}
	if (parts != 33 || !finished) { return 37; }
	var following = await streamed.receive();
	if (following.opcode != 1 || encoding.decodeUtf8(following.data) != "after") { return 38; }
	await streamed.close(1000, "");
	var streamClose = await streamed.receive();
	if (streamClose.opcode != 8 || await streaming != 42) { return 39; }
	var singleFrame = streamSingleFrame(server);
	var sender = await net.connectAsync("127.0.0.1", server.port());
	defer { sender.close(); }
	sender.setTimeout(5000);
	await sender.sendAllAsync(head);
	await opening(sender);
	// One masked binary frame of 1,081,344 bytes.
	await sender.sendAllAsync([130, 255, 0, 0, 0, 0, 0, 16, 128, 0, 4, 4, 4, 4]);
	var wire = new byte[](32768);
	wire[32767] = 251;
	foreach (part : 0..33) {
		wire[0] = cast<byte>(part ^ 4);
		await sender.sendAllAsync(wire);
	}
	if (await singleFrame != 42) { return 45; }
	var raw = net.listen("127.0.0.1", 0);
	defer { raw.close(); }
	var wrong = invalidAccept(raw);
	try { await http.connectWebSocket($"ws://127.0.0.1:{raw.localPort()}/"); return 25; }
	catch (error: string) { if (error != "invalid WebSocket accept header") { return 26; } }
	await wrong;
	return 42;
}
]=])
expect_command(0 "^$" "^$" "${XC}" websocket.x)
expect_command(42 "^$" "^$" "${X}" run websocket.xmod)

expect_command(0 "^$" "^$" "${XC}" "${CMAKE_CURRENT_LIST_DIR}/http_stream.x" -o http_stream.xmod)
expect_command(42 "^$" "^$" "${X}" run http_stream.xmod)
