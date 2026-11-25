import "std.io" as io;

class Node {
	public var number: int32;
	public var next: Node;
	public var ballast: object;
	construct(number: int32) { this.number = number; }
}

func cycle(number: int32) -> Node {
	var first = new Node(number);
	var second = new Node(number + 1);
	first.next = second;
	second.next = first;
	return first;
}

func discardCycle(number: int32) {
	var abandoned = cycle(number);
	var storage = new object[](8192);
	storage[0] = abandoned;
	abandoned.ballast = storage;
}

func captureReachable() -> func() -> int32 {
	var retained = cycle(41);
	return func([retained]) -> int32 {
		if (retained.next.next != retained) { throw "cycle identity changed"; }
		return retained.next.number;
	};
}

func main() {
	var getNumber = captureReachable();
	foreach (index : 0..160) { discardCycle(index); }
	io.println($"Reachable cycle still returns: {getNumber()}");
}
