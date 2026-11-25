import "std.io" as io;

func main() {
	var total = 0;
	foreach (number : 1..=10) {
		if (number % 2 != 0) {
			continue;
		}
		total += number;
	}
	io.println($"Sum of even numbers from 1 to 10: {total}");
}
