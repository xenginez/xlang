import "std.io" as io;

func main() {
	var score = 86;
	var grade = "C";
	if (score >= 90) {
		grade = "A";
	} else if (score >= 80) {
		grade = "B";
	}
	io.println($"Score {score}: grade {grade}");
}
