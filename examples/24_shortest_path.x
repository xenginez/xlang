import "std.container" as container;
import "std.io" as io;
import "std.text" as text;

func shortestPath(graph: int32[][], start: int32, goal: int32) -> int32[] {
	var previous = new int32[](len(graph));
	foreach (index : 0..len(previous)) { previous[index] = -1; }
	var pending = container.Queue<int32>();
	previous[start] = start;
	pending.enqueue(start);
	while (!pending.empty()) {
		var current = pending.dequeue();
		if (current == goal) { break; }
		foreach (neighbor : graph[current]) {
			if (previous[neighbor] == -1) {
				previous[neighbor] = current;
				pending.enqueue(neighbor);
			}
		}
	}
	if (previous[goal] == -1) { return []; }
	var path = container.Stack<int32>();
	var vertex = goal;
	while (vertex != start) {
		path.push(vertex);
		vertex = previous[vertex];
	}
	path.push(start);
	var ordered = new int32[](path.length());
	foreach (index : 0..len(ordered)) { ordered[index] = path.pop(); }
	return ordered;
}

func main() {
	var graph: int32[][] = [[1, 2], [0, 3], [0, 4], [1, 5], [2, 5], [3, 4], []];
	var path = shortestPath(graph, 0, 5);
	var stops = new string[](len(path));
	foreach (vertex, index : path) { stops[index] = $"{vertex}"; }
	io.println("Shortest path: " + text.join(stops, " -> "));
	io.println($"Path to isolated vertex has {len(shortestPath(graph, 0, 6))} stops");
}
