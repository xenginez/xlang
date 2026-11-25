import "std.io" as io;

func main() {
	var const priceInCents: int64 = 1250;
	var const quantity: int32 = 3;
	var subtotal = priceInCents * cast<int64>(quantity);
	var dollars = cast<float64>(subtotal) / 100.0;
	io.println($"{quantity} items cost {subtotal} cents");
	io.println($"Total in dollars: {dollars}");
}
