import "std.concurrent" as concurrent;
import "std.io" as io;

func async main() {
	var input = [5, 2, 7, 3];
	var multiplier = 2;
	var output = await concurrent.parallelMapOrdered(input, func([multiplier], value: int32) -> int32 {
		return value * multiplier;
	});
	foreach (result, index : output) {
		io.println($"{input[index]} -> {result}");
	}
}
