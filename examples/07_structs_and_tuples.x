import "std.io" as io;

struct Point {
	x: int32;
	y: int32;
}

func translated(point: Point, dx: int32, dy: int32) -> Point {
	point.x += dx;
	point.y += dy;
	return point;
}

func coordinates(point: Point) -> int32, int32 {
	return point.x, point.y;
}

func main() {
	var origin = Point(2, 3);
	var moved = translated(origin, 5, -1);
	var x = 0;
	var y = 0;
	tuple(x, y) = coordinates(moved);
	io.println($"Original: ({origin.x}, {origin.y})");
	io.println($"Translated: ({x}, {y})");
}
