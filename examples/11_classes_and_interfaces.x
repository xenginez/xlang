import "std.io" as io;

interface Priced {
	func total() -> int32;
}

class Ticket : Priced {
	var price: int32;

	construct(price: int32) {
		this.price = price;
	}

	public func virtual total() -> int32 {
		return this.price;
	}
}

class WeekendTicket : Ticket {
	var surcharge: int32;

	construct(price: int32, surcharge: int32) {
		super(price);
		this.surcharge = surcharge;
	}

	public func override total() -> int32 {
		return base.total() + this.surcharge;
	}
}

func showPrice(label: string, ticket: Priced) {
	io.println($"{label}: {ticket.total()}");
}

func main() {
	showPrice("Weekday", new Ticket(30));
	showPrice("Weekend", new WeekendTicket(30, 12));
}
