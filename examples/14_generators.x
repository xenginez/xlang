import "std.io" as io;

func generator evenNumbers(count: int32) -> int32 {
	defer { io.println("Generator closed"); }
	foreach (index : 1..=count) {
		yield index * 2;
	}
}

func main() {
	foreach (number : evenNumbers(10)) {
		io.println($"Next: {number}");
		if (number == 6) {
			break;
		}
	}
	io.println("Consumer finished");
}
