import "std.container" as container;
import "std.io" as io;
import "std.regex" as regex;
import "std.text" as text;

func main() {
	var lines = ["INFO: started", " WARN: retry ", "ERROR: dropped", "not a log line", "WARN: queued"];
	var totals = container.StringMap<int32>();
	var rejected = 0;
	foreach (line : lines) {
		var trimmed = text.trimAscii(line);
		if (!regex.matches("(INFO|WARN|ERROR): .+", trimmed)) {
			rejected++;
			continue;
		}
		var level = text.split(trimmed, ": ")[0];
		var previous = totals.contains(level) ? totals.get(level) : 0;
		totals.set(level, previous + 1);
	}
	foreach (index : 0..totals.length()) {
		var level = totals.keyAt(index);
		io.println($"{level}: {totals.get(level)}");
	}
	io.println($"Malformed: {rejected}");
}
