import "std.io" as io;
import "std.text" as text;

func sortRange(values: int32[], scratch: int32[], start: int32, end: int32) {
	if (end - start < 2) {
		return;
	}
	var middle = start + (end - start) / 2;
	sortRange(values, scratch, start, middle);
	sortRange(values, scratch, middle, end);
	var left = start;
	var right = middle;
	for (var output = start; output < end; output++) {
		if (left < middle && (right == end || values[left] <= values[right])) {
			scratch[output] = values[left];
			left++;
		} else {
			scratch[output] = values[right];
			right++;
		}
	}
	foreach (index : start..end) {
		values[index] = scratch[index];
	}
}

func main() {
	var values = [8, -2, 7, 3, 7, 0];
	sortRange(values, new int32[](len(values)), 0, len(values));
	var labels = new string[](len(values));
	foreach (value, index : values) {
		labels[index] = $"{value}";
	}
	io.println(text.join(labels, ", "));
}
