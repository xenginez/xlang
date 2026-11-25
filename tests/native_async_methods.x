import "std.async" as tasks;

interface Reader { func async calculate(input: int32) -> int32; }

class Basic : Reader {
	public func async virtual calculate(input: int32) -> int32 {
		await tasks.sleep(1);
		return input + 2;
	}
}

class Scaled : Basic {
	public func async override calculate(input: int32) -> int32 {
		if (input < 0) { throw "invalid input"; }
		yield;
		return await base.calculate(input) * 2;
	}
}

func async main() -> int32 {
	var basic = Basic();
	var scaled: Basic = Scaled();
	var indirect: Reader = scaled;
	var direct = basic.calculate(4);
	var virtualTask = scaled.calculate(8);
	var interfaceTask = indirect.calculate(6);
	try { await indirect.calculate(-1); return 1; }
	catch (error: string) { if (error != "invalid input") { return 2; } }
	return await direct + await virtualTask + await interfaceTask;
}
