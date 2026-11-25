import "std.concurrent" as concurrent;
import "std.io" as io;
import "std.sync" as sync;

var active = 0;
var peak = 0;

func async square(permits: sync.Semaphore, value: int32) -> int32 {
	await sync.acquire(permits);
	active++;
	if (active > peak) { peak = active; }
	defer {
		active--;
		permits.release();
	}
	yield;
	return value * value;
}

func async main() {
	var permits = sync.Semaphore(2);
	var pending = [square(permits, 2), square(permits, 3), square(permits, 4), square(permits, 5)];
	var results = await concurrent.join(pending);
	var total = 0;
	foreach (result : results) { total += result; }
	io.println($"Peak running jobs: {peak}");
	io.println($"Sum of squares: {total}");
}
