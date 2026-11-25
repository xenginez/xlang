import "std.io" as io;

struct Summary {
	total: int32;
	count: int32;
}

var readings = [8, 13, 21];

func sumFrom(values: int32[], index: int32) -> int32 {
	if (index == len(values)) { return 0; }
	return values[index] + sumFrom(values, index + 1);
}

func summarize(values: int32[]) -> Summary {
	return Summary(sumFrom(values, 0), len(values));
}

func main() -> int32 {
	var result = summarize(readings);
	if (result.total != 42 || result.count != 3) { return 1; }
	io.println("Total: 42 from 3 readings");
	return 0;
}
