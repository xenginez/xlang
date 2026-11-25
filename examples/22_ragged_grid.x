import "std.io" as io;

func locate(grid: int32[][], target: int32) -> int32, int32 {
	var foundRow = -1;
	var foundColumn = -1;
	rows: foreach (row, rowIndex : grid) {
		foreach (value, column : row) {
			if (value == target) {
				foundRow = rowIndex;
				foundColumn = column;
				break rows;
			}
		}
	}
	return foundRow, foundColumn;
}

func main() {
	var grid: int32[][] = [[3, 8, 11], [], [7, 42], [42]];
	var row = 0;
	var column = 0;
	tuple(row, column) = locate(grid, 42);
	io.println($"First 42 at row {row}, column {column}");
	tuple(row, column) = locate(grid, 99);
	io.println($"Missing target: ({row}, {column})");
}
