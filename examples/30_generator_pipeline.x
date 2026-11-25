import "std.io" as io;

func generator readings() -> int32 {
	defer { io.println("Reader closed"); }
	foreach (value : [8, 14, 11, 17, 19]) { yield value; }
}

func generator above(source: generator<int32>, floor: int32) -> int32 {
	foreach (value : source) {
		if (value > floor) { yield value; }
	}
}

func main() {
	var accepted = 0;
	foreach (value : above(readings(), 12)) {
		io.println($"Accepted: {value}");
		accepted++;
		if (accepted == 2) { break; }
	}
	io.println($"Accepted count: {accepted}");
}
