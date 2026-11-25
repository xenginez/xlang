import "catalog", type=package as catalog;
import "std.io" as io;

func main() {
	var quote: catalog.Quote = catalog.makeQuote(3, 12);
	io.println($"Subtotal: {quote.subtotal}, shipping: {quote.shipping}");
	io.println($"Total: {quote.subtotal + quote.shipping}");
	io.println($"Free shipping from: {catalog.freeShippingMinimum}");
}
