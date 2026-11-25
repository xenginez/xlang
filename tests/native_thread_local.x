import "std.async" as tasks;

var thread_local count = 2;
var const thread_local expected = 42;

func async update(amount: int32) -> int32 {
	yield;
	count += amount;
	return count;
}

func read() -> int32 { return count; }

func async main() -> int32 {
	if (read() != 2) { return 1; }
	if (await update(10) != 12 || read() != 12) { return 2; }
	var first = update(10);
	var second = update(20);
	await tasks.sleep(1);
	await first;
	await second;
	if (count != expected) { return 3; }
	return read();
}
