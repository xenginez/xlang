import "std.io" as io;

class Status {
	public var count: int32;
	construct(count: int32) { this.count = count; }
}

func describe(value: object) -> string {
	if (value is string) { return "message=" + cast<string>(value); }
	if (value is int32) { return $"number={cast<int32>(value)}"; }
	var status = value as Status;
	if (status != null) {
		value.count = status.count + 1;
		return $"updated count={cast<int32>(value.count)}";
	}
	return "other type=" + typeof(value);
}

func main() {
	var values: object[] = ["ready", 42, new Status(6), null];
	foreach (item : values) { io.println(describe(item)); }
}
