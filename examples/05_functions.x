import "std.io" as io;

func gcd(left: int32, right: int32) -> int32 {
	var a = left;
	var b = right;
	while (b != 0) {
		var remainder = a % b;
		a = b;
		b = remainder;
	}
	return a;
}

func factorial(n: int32) -> int32 {
	if (n <= 1) {
		return 1;
	}
	return n * factorial(n - 1);
}

func main() {
	io.println($"gcd(84, 63) = {gcd(84, 63)}");
	io.println($"5! = {factorial(5)}");
}
