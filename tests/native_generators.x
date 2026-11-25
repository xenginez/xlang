import "std.async" as tasks;

var closed = 0;

func generator integers(first: int32) -> int32 {
	defer { closed += 1; }
	yield first;
	yield first + 2;
	yield first + 4;
}

func async generator nested() -> int32 {
	defer {
		await tasks.sleep(1);
		closed += 10;
	}
	await tasks.sleep(1);
	foreach (value : integers(20)) { yield value; }
}

func generator failing() -> string {
	defer { closed += 100; }
	yield "first";
	throw "producer failed";
}

func async main() -> int32 {
	var unused = integers(100);
	var total = 0;
	foreach (value : nested()) {
		total += value;
		if (total == 42) { break; }
	}
	if (closed != 11 || total != 42) { return 1; }
	var complete = 0;
	foreach (value : integers(1)) { complete += value; }
	if (closed != 12 || complete != 9) { return 2; }
	var followed = false;
	try {
		foreach (value : failing()) { followed = value == "first"; }
		return 3;
	} catch (error: string) {
		if (error != "producer failed" || !followed || closed != 112) { return 4; }
	}
	return total;
}
