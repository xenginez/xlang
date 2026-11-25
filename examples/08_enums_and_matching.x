import "std.io" as io;

enum Delivery { Pending, Shipped, Delivered }

func statusText(status: Delivery) -> string {
	switch (status) {
	case Delivery.Pending: return "pending";
	case Delivery.Shipped: return "shipped";
	default: return "delivered";
	}
}

func shippingBand(weight: int32) -> string {
	return match (weight) {
		0..=2 => "light",
		var n if n <= 10 && n > 2 => "standard",
		_ => "outside the standard range"
	};
}

func main() {
	io.println($"Order: {statusText(Delivery.Shipped)}");
	io.println($"3 kg parcel: {shippingBand(3)}");
}
