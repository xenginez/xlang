import "std.io" as io;

template<T> func firstOr(values: T[], fallback: T) -> T {
	if (len(values) == 0) {
		return fallback;
	}
	return values[0];
}

func main() {
	var noNames: string[] = [];
	io.println($"First number: {firstOr([42, 7], 0)}");
	io.println($"First name: {firstOr<string>(noNames, "guest")}");
}
