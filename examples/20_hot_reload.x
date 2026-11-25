import "std.io" as io;
import "std.runtime" as runtime;

var total = 0;

func nextTotal() -> int32 {
	total += 1;
	return total;
}

func main() {
	io.println($"Before reload: {nextTotal()}");
	if (!runtime.reload("20_hot_reload_next.xmod")) {
		throw "expected an updated module";
	}
	io.println($"After reload: {nextTotal()}");
}
