public struct Quote {
	subtotal: int32;
	shipping: int32;
}

public var const freeShippingMinimum = 50;

public func makeQuote(quantity: int32, unitPrice: int32) -> Quote {
	if (quantity < 1 || unitPrice < 0) { throw "invalid quote request"; }
	var subtotal = quantity * unitPrice;
	return Quote(subtotal, subtotal >= freeShippingMinimum ? 0 : 6);
}
