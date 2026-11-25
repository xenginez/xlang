import "std.io" as io;

interface Named { func name() -> string; }
interface Rated { func rating() -> int32; }

class Candidate : Named, Rated {
	var label: string;
	var points: int32;

	construct(label: string, points: int32) {
		this.label = label;
		this.points = points;
	}

	public func name() -> string { return this.label; }
	public func rating() -> int32 { return this.points; }
}

template<T: Named & Rated> func winner(candidates: T[]) -> string {
	if (len(candidates) == 0) { throw "at least one candidate is required"; }
	var best = candidates[0];
	foreach (candidate : candidates) {
		if (candidate.rating() > best.rating()) { best = candidate; }
	}
	return $"{best.name()} ({best.rating()})";
}

func main() {
	var candidates = [Candidate("Willow", 31), Candidate("Cedar", 42), Candidate("Aspen", 38)];
	io.println("Winner: " + winner(candidates));
}
