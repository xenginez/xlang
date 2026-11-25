import "./support/geometry.x" as geometry;
import "std.io" as io;

func main() {
	var width = 6;
	var height = 7;
	io.println($"Area: {geometry.rectangle.area(width, height)}");
	io.println($"Perimeter: {geometry.rectangle.perimeter(width, height)}");
}
