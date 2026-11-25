import "std.async" as tasks;
import "std.concurrent" as concurrent;
import "std.io" as io;

func async waitForWork(events: concurrent.Channel<string>) {
	var timer = tasks.sleep(10000);
	defer {
		tasks.cancel(timer);
		io.println("Worker cleanup ran");
	}
	await events.send("worker started");
	await timer;
}

func async main() {
	var events = concurrent.Channel<string>(1);
	defer { events.close(); }
	var worker = waitForWork(events);
	io.println(await events.receive());
	if (!tasks.cancel(worker)) { throw "expected the worker to be pending"; }
	try {
		await worker;
		throw "expected cancellation";
	} catch (error: string) {
		if (error != "task cancelled") { throw; }
		io.println($"Supervisor received: {error}");
	}
}
