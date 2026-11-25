import "std.io" as io;

func makeAdder(offset: int32) -> func(int32) -> int32 {
	return func([offset], value: int32) -> int32 {
		return value + offset;
	};
}

func applyTwice(operation: func(int32) -> int32, input: int32) -> int32 {
	return operation(operation(input));
}

func main() {
	var addThree = makeAdder(3);
	io.println($"Add three twice to 10: {applyTwice(addThree, 10)}");
}
