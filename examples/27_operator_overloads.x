import "std.io" as io;

class Duration {
	var seconds: int32;

	construct(seconds: int32) { this.seconds = seconds; }
	public func totalSeconds() -> int32 { return this.seconds; }

	public operator +(other: Duration) -> Duration {
		return Duration(this.seconds + other.seconds);
	}
	public operator -(other: Duration) -> Duration {
		return Duration(this.seconds - other.seconds);
	}
	public operator <(other: Duration) -> bool {
		return this.seconds < other.seconds;
	}
}

func main() {
	var effort = Duration(70) + Duration(90) - Duration(25);
	var budget = Duration(180);
	io.println($"Total seconds: {effort.totalSeconds()}");
	io.println($"Within budget: {effort < budget}");
}
