import "std.internal" as host;

public func bytes(text: string) -> byte[] { return host.toBytes(text); }

func continuation(value: int32) -> bool { return value >= 128 && value <= 191; }

func width(data: byte[], start: int32) -> int32 {
	var first = cast<int32>(data[start]);
	if (first < 128) { return 1; }
	var count = 0;
	if (first >= 194 && first <= 223) { count = 2; }
	if (first >= 224 && first <= 239) { count = 3; }
	if (first >= 240 && first <= 244) { count = 4; }
	if (count == 0 || count > len(data) - start) { throw "invalid UTF-8"; }
	var second = cast<int32>(data[start + 1]);
	if ((first == 224 && second < 160) || (first == 237 && second > 159) ||
		(first == 240 && second < 144) || (first == 244 && second > 143)) {
		throw "invalid UTF-8";
	}
	foreach (offset : 1..count) {
		if (!continuation(cast<int32>(data[start + offset]))) { throw "invalid UTF-8"; }
	}
	return count;
}

func count(data: byte[]) -> int32 {
	var start = 0;
	var length = 0;
	while (start < len(data)) { start += width(data, start); length++; }
	return length;
}

public func isUtf8(data: byte[]) -> bool {
	try { count(data); return true; } catch { return false; }
}

public func decodeUtf8(data: byte[]) -> string {
	count(data);
	return host.fromBytes(data);
}

public func encodeUtf8(text: string) -> byte[] {
	var data = bytes(text);
	count(data);
	return data;
}

public func codePointCount(text: string) -> int32 { return count(bytes(text)); }

public func codePoints(text: string) -> int32[] {
	var data = bytes(text);
	var result = new int32[](count(data));
	var start = 0;
	foreach (i : 0..len(result)) {
		var length = width(data, start);
		var initial = cast<int32>(data[start]);
		var point = initial;
		if (length > 1) {
			point = initial & (127 >> length);
			foreach (offset : 1..length) {
				point = (point << 6) | (cast<int32>(data[start + offset]) & 63);
			}
		}
		result[i] = point;
		start += length;
	}
	return result;
}

func encodedWidth(point: int32) -> int32 {
	if (point < 0 || point > 1114111 || (point >= 55296 && point <= 57343)) {
		throw "invalid Unicode scalar";
	}
	if (point < 128) { return 1; }
	if (point < 2048) { return 2; }
	if (point < 65536) { return 3; }
	return 4;
}

public func fromCodePoints(points: int32[]) -> string {
	var total = 0;
	foreach (point : points) { total += encodedWidth(point); }
	var data = new byte[](total);
	var start = 0;
	foreach (point : points) {
		var length = encodedWidth(point);
		if (length == 1) { data[start] = cast<byte>(point); }
		else {
			var tail = point;
			for (var j = length - 1; j > 0; j--) {
				var unit = 128 | (tail & 63);
				data[start + j] = cast<byte>(unit);
				tail >>= 6;
			}
			var lead = (256 - (256 >> length)) | tail;
			data[start] = cast<byte>(lead);
		}
		start += length;
	}
	return host.fromBytes(data);
}

public func byteSlice(data: byte[], start: int32, end: int32) -> string {
	if (start < 0 || end < start || end > len(data)) { throw "invalid byte slice bounds"; }
	var result = new byte[](end - start);
	foreach (i : 0..len(result)) { result[i] = data[start + i]; }
	return decodeUtf8(result);
}
