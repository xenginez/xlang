import "std.encoding" as encoding;
import "std.io" as io;

public func format(pattern: string, values: string[]) -> string {
	var data = encoding.encodeUtf8(pattern);
	var result = io.TextBuffer();
	var start = 0;
	var index = 0;
	var argument = 0;
	while (index < len(data)) {
		var ch = cast<int32>(data[index]);
		if (ch != 123 && ch != 125) { index++; continue; }
		result.write(encoding.byteSlice(data, start, index));
		if (index + 1 == len(data)) { throw "unmatched format brace"; }
		var next = cast<int32>(data[index + 1]);
		if (next == ch) {
			result.write(ch == 123 ? "{" : "}");
		} else if (ch == 123 && next == 125) {
			if (argument == len(values)) { throw "too few format arguments"; }
			result.write(values[argument]);
			argument++;
		} else {
			throw "invalid format placeholder";
		}
		index += 2;
		start = index;
	}
	if (argument != len(values)) { throw "too many format arguments"; }
	result.write(encoding.byteSlice(data, start, len(data)));
	return result.contents();
}

public func print(pattern: string, values: string[]) { io.print(format(pattern, values)); }
public func println(pattern: string, values: string[]) { io.println(format(pattern, values)); }
