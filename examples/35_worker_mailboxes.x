import "std.io" as io;
import "std.threading" as threading;

func async main() {
	var inbox = threading.openChannel(1);
	var outbox = threading.openChannel(1);
	defer { threading.close(inbox); threading.close(outbox); }
	var processed = threading.atomicInt64(0);
	var worker = threading.spawn<int32>(func([inbox, outbox, processed]) -> int32 {
		var received = cast<int32[]>(await threading.receive(inbox));
		var total = 0;
		foreach (number : received) {
			total += number;
			threading.fetchAdd(processed, 1);
		}
		await threading.send(outbox, total);
		return len(received);
	});
	var sent = [12, 14, 16];
	var sending = threading.send(inbox, sent);
	sent[0] = 100;
	await sending;
	var result = cast<int32>(await threading.receive(outbox));
	var count = await worker;
	io.println($"Worker snapshot sum: {result}");
	io.println($"Caller first value: {sent[0]}");
	io.println($"Items reported: {count}, atomic counter: {threading.load(processed)}");
}
