import "std.container" as container;
import "std.encoding" as encoding;
import "std.regex" as regex;
import "std.text" as text;

public struct Reading {
	sensor: string;
	degrees: int32;
}

public struct Parsed {
	readings: Reading[];
	rejected: int32;
}

func readDegrees(token: string) -> int32, bool {
	var bytes = encoding.bytes(token);
	if (len(bytes) == 0) { return 0, false; }
	var negative = bytes[0] == 45;
	var firstDigit = negative ? 1 : 0;
	var digits = len(bytes) - firstDigit;
	if (digits == 0 || digits > 4) { return 0, false; }
	var value = 0;
	foreach (index : firstDigit..len(bytes)) {
		var digit = cast<int32>(bytes[index]) - 48;
		if (digit < 0 || digit > 9) { return 0, false; }
		value = value * 10 + digit;
	}
	if (value > 1000) { return 0, false; }
	return (negative ? -value : value), true;
}

public func parse(contents: string) -> Parsed {
	var readings = container.List<Reading>();
	var rejected = 0;
	foreach (raw : text.split(contents, "\n")) {
		var line = text.trimAscii(raw);
		if (line == "" || text.startsWith(line, "#")) { continue; }
		var parts = text.split(line, "|");
		if (len(parts) != 2) { rejected++; continue; }
		var sensor = text.trimAscii(parts[0]);
		var degrees = 0;
		var valid = false;
		tuple(degrees, valid) = readDegrees(text.trimAscii(parts[1]));
		if (!valid || !regex.matches("[a-z][a-z0-9-]*", sensor)) {
			rejected++;
			continue;
		}
		readings.push(Reading(sensor, degrees));
	}
	return Parsed(readings.toArray(), rejected);
}
