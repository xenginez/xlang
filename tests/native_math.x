import "std.numeric" as math;

func main() -> int32 {
	var total = math.pow(2.0, 3.0) + math.sqrt(81.0) + math.floor(5.75) + math.ceil(6.25) + math.round(12.5);
	if (math.abs(math.log(math.exp(3.0)) - 3.0) > 0.00000001 || math.round(-1.5) != -2.0) { return 1; }
	try { math.sqrt(-1.0); return 2; }
	catch (error: string) { if (error != "numeric result is outside the finite float64 domain") { return 3; } }
	try { math.exp(1000.0); return 4; }
	catch (error: string) { if (error != "numeric result is outside the finite float64 domain") { return 5; } }
	return cast<int32>(total);
}
