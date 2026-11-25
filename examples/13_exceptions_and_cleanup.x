import "std.io" as io;

func reserve(quantity: int32) {
	defer { io.println("Reservation scope closed"); }
	if (quantity <= 0) {
		throw "quantity must be positive";
	}
	io.println($"Reserved {quantity} items");
}

func main() {
	try {
		reserve(0);
	} catch (error: string) {
		io.println($"Rejected: {error}");
	} finally {
		io.println("Reservation attempt finished");
	}
}
