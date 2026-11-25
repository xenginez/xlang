import "std.io" as io;
import "std.runtime" as runtime;

// Keep the declarations compatible. Both the initializer and the increment change.
var total = 99;

func nextTotal() -> int32 {
	total += 41;
	return total;
}

func main() {
	io.println($"Before reload: {nextTotal()}");
	if (!runtime.reload("20_hot_reload_next.xmod")) {
		throw "expected an updated module";
	}
	io.println($"After reload: {nextTotal()}");
}
