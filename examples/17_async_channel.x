import "std.concurrent" as concurrent;
import "std.io" as io;

func async produce(channel: concurrent.Channel<string>) {
	defer { channel.close(); }
	foreach (message : ["red", "green", "blue"]) {
		await channel.send(message);
	}
}

func async main() {
	var channel = concurrent.Channel<string>(1);
	var producer = produce(channel);
	foreach (index : 1..=3) {
		var message = await channel.receive();
		io.println($"{index}: {message}");
	}
	await producer;
}
