import "std.io" as io;

func main() {
	var scores = [7, 10, 5, 8];
	var shared = scores;
	shared[2] = 9;
	var total = 0;
	foreach (score, index : scores) {
		io.println($"scores[{index}] = {score}");
		total += score;
	}
	io.println($"Total of {len(scores)} scores: {total}");
}
