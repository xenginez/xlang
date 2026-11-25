import "std.io" as io;
import "std.threading" as threading;

var started = false;
var finished = false;

func async compute() -> int32 {
	started = true;
	var total = 0;
	foreach (index : 0..5000) { total += index; }
	finished = true;
	return total;
}

func async observe() -> bool {
	while (!started) { yield; }
	return !finished;
}

func async main() {
	threading.setTaskQuantum(32);
	defer { threading.setTaskQuantum(0); }
	var calculation = compute();
	var observation = observe();
	var observedDuringCompute = await observation;
	var total = await calculation;
	io.println($"Observer ran during compute: {observedDuringCompute}");
	io.println($"Sum: {total}");
}
