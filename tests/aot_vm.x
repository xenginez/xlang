import "std.fs" as fs;
import "std.async" as tasks;
import "std.io" as io;

func calculate(value: int32) -> int32 { return value * 7; }

class Box {
	var content: int32;
	construct(content: int32) { this.content = content; }
	public func get() -> int32 { return this.content; }
}

func async main() -> int32 {
	var box = Box(calculate(6));
	var path = "aot-vm-data.tmp";
	defer { fs.remove(path); }
	await fs.writeTextAsync(path, $"embedded VM {box.get()}");
	await tasks.sleep(1);
	try {
		throw await fs.readTextAsync(path);
	} catch (line: string) {
		if (line != "embedded VM 42") { return 1; }
		io.println(line);
	}
	return 0;
}
