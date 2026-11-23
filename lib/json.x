import "std.container" as containers;
import "std.encoding" as encoding;
import "std.io" as io;

public enum Kind { Null, Boolean, Number, String, Array, Object }

public class Value {
	var tag: Kind;
	var raw: string;
	var flag: bool;
	var items: Value[];
	var names: string[];

	private construct(kind: Kind, raw: string, flag: bool, items: Value[], names: string[]) {
		this.tag = kind;
		this.raw = raw;
		this.flag = flag;
		this.items = items;
		this.names = names;
	}

	public func static nullValue() -> Value { return Value(Kind.Null, "", false, [], []); }
	public func static boolean(flag: bool) -> Value { return Value(Kind.Boolean, "", flag, [], []); }
	public func static text(text: string) -> Value {
		encoding.encodeUtf8(text);
		return Value(Kind.String, text, false, [], []);
	}
	public func static number(text: string) -> Value {
		var reader = Reader(encoding.bytes(text));
		reader.number();
		if (reader.peek() != -1) { throw "invalid JSON number"; }
		return Value(Kind.Number, text, false, [], []);
	}
	public func static array(items: Value[]) -> Value {
		var copy = new Value[](len(items));
		foreach (item, index : items) {
			if (item == null) { throw "use a JSON null value for array elements"; }
			copy[index] = item;
		}
		return Value(Kind.Array, "", false, copy, []);
	}
	public func static objectValue(names: string[], items: Value[]) -> Value {
		if (len(names) != len(items)) { throw "JSON object key/value count differs"; }
		var keys = new string[](len(names));
		var copy = new Value[](len(items));
		foreach (name, index : names) {
			encoding.encodeUtf8(name);
			foreach (previous : 0..index) {
				if (keys[previous] == name) { throw "duplicate JSON object key"; }
			}
			if (items[index] == null) { throw "use a JSON null value for object members"; }
			keys[index] = name;
			copy[index] = items[index];
		}
		return Value(Kind.Object, "", false, copy, keys);
	}

	public func kind() -> Kind { return this.tag; }
	public func asBoolean() -> bool {
		if (this.tag != Kind.Boolean) { throw "expected a JSON boolean"; }
		return this.flag;
	}
	public func asString() -> string {
		if (this.tag != Kind.String) { throw "expected a JSON string"; }
		return this.raw;
	}
	public func numberText() -> string {
		if (this.tag != Kind.Number) { throw "expected a JSON number"; }
		return this.raw;
	}
	public func length() -> int32 {
		if (this.tag != Kind.Array && this.tag != Kind.Object) { throw "expected a JSON collection"; }
		return len(this.items);
	}
	public func keyAt(index: int32) -> string {
		if (this.tag != Kind.Object || index < 0 || index >= len(this.names)) { throw "invalid JSON key index"; }
		return this.names[index];
	}
	public func at(index: int32) -> Value {
		if (index < 0 || index >= this.length()) { throw "invalid JSON value index"; }
		return this.items[index];
	}
	public func get(name: string) -> Value {
		if (this.tag != Kind.Object) { throw "expected a JSON object"; }
		foreach (key, index : this.names) {
			if (key == name) { return this.items[index]; }
		}
		throw "JSON object key was not found";
	}
	public func contains(name: string) -> bool {
		if (this.tag != Kind.Object) { throw "expected a JSON object"; }
		foreach (key : this.names) {
			if (key == name) { return true; }
		}
		return false;
	}
}

func digit(unit: int32) -> bool { return unit >= 48 && unit <= 57; }

class Reader {
	var data: byte[];
	var offset: int32 = 0;
	construct(data: byte[]) { this.data = data; }

	public func peek() -> int32 {
		return this.offset == len(this.data) ? -1 : cast<int32>(this.data[this.offset]);
	}
	func take(unit: int32) -> bool {
		if (this.peek() != unit) { return false; }
		this.offset++;
		return true;
	}
	func expect(unit: int32) {
		if (!this.take(unit)) { throw $"unexpected JSON token at byte {this.offset}"; }
	}
	public func whitespace() {
		while (true) {
			var unit = this.peek();
			if (unit != 9 && unit != 10 && unit != 13 && unit != 32) { return; }
			this.offset++;
		}
	}
	func literal(text: string) {
		foreach (unit : encoding.bytes(text)) { this.expect(cast<int32>(unit)); }
	}
	func digits() {
		if (!digit(this.peek())) { throw "expected JSON number digits"; }
		while (digit(this.peek())) { this.offset++; }
	}
	public func number() -> string {
		var start = this.offset;
		this.take(45);
		if (!this.take(48)) { this.digits(); }
		if (this.take(46)) { this.digits(); }
		if (this.take(101) || this.take(69)) {
			if (!this.take(43)) { this.take(45); }
			this.digits();
		}
		return encoding.byteSlice(this.data, start, this.offset);
	}
	func hex() -> int32 {
		var value = 0;
		foreach (index : 0..4) {
			var unit = this.peek();
			var nibble = -1;
			if (digit(unit)) { nibble = unit - 48; }
			else if (unit >= 65 && unit <= 70) { nibble = unit - 55; }
			else if (unit >= 97 && unit <= 102) { nibble = unit - 87; }
			if (nibble < 0) { throw "invalid JSON Unicode escape"; }
			value = value * 16 + nibble;
			this.offset++;
		}
		return value;
	}
	func escape() -> int32 {
		var unit = this.peek();
		if (unit < 0) { throw "unterminated JSON escape"; }
		this.offset++;
		switch (unit) {
			case 34, 47, 92: return unit;
			case 98: return 8;
			case 102: return 12;
			case 110: return 10;
			case 114: return 13;
			case 116: return 9;
			case 117:
				var point = this.hex();
				if (point >= 55296 && point <= 56319) {
					this.expect(92);
					this.expect(117);
					var low = this.hex();
					if (low < 56320 || low > 57343) { throw "invalid JSON surrogate pair"; }
					return 65536 + (point - 55296) * 1024 + low - 56320;
				}
				if (point >= 56320 && point <= 57343) { throw "unpaired JSON surrogate"; }
				return point;
		}
		throw "invalid JSON string escape";
	}
	func quoted() -> string {
		this.expect(34);
		var output = io.TextBuffer();
		var start = this.offset;
		while (true) {
			var unit = this.peek();
			if (unit < 32) { throw "unterminated JSON string or unescaped control character"; }
			if (unit == 34 || unit == 92) {
				output.write(encoding.byteSlice(this.data, start, this.offset));
				this.offset++;
				if (unit == 34) { return output.contents(); }
				output.write(encoding.fromCodePoints([this.escape()]));
				start = this.offset;
			} else { this.offset++; }
		}
		return "";
	}
	public func value(depth: int32) -> Value {
		if (depth > 128) { throw "JSON nesting limit exceeded"; }
		this.whitespace();
		switch (this.peek()) {
			case 110: this.literal("null"); return Value.nullValue();
			case 116: this.literal("true"); return Value.boolean(true);
			case 102: this.literal("false"); return Value.boolean(false);
			case 34: return Value.text(this.quoted());
			case 91: return this.array(depth);
			case 123: return this.objectValue(depth);
		}
		return Value.number(this.number());
	}
	func array(depth: int32) -> Value {
		this.expect(91);
		var items = containers.List<Value>();
		this.whitespace();
		if (!this.take(93)) {
			while (true) {
				items.push(this.value(depth + 1));
				this.whitespace();
				if (this.take(93)) { break; }
				this.expect(44);
			}
		}
		return Value.array(items.toArray());
	}
	func objectValue(depth: int32) -> Value {
		this.expect(123);
		var names = containers.List<string>();
		var items = containers.List<Value>();
		this.whitespace();
		if (!this.take(125)) {
			while (true) {
				this.whitespace();
				names.push(this.quoted());
				this.whitespace();
				this.expect(58);
				items.push(this.value(depth + 1));
				this.whitespace();
				if (this.take(125)) { break; }
				this.expect(44);
			}
		}
		return Value.objectValue(names.toArray(), items.toArray());
	}
}

public func parse(text: string) -> Value {
	var reader = Reader(encoding.encodeUtf8(text));
	var result = reader.value(0);
	reader.whitespace();
	if (reader.peek() != -1) { throw "unexpected trailing JSON data"; }
	return result;
}

func quote(text: string, output: io.TextBuffer) {
	var data = encoding.encodeUtf8(text);
	var digits = encoding.bytes("0123456789abcdef");
	output.write("\"");
	var start = 0;
	foreach (byteValue, index : data) {
		var unit = cast<int32>(byteValue);
		if (unit == 34 || unit == 92 || unit < 32) {
			output.write(encoding.byteSlice(data, start, index));
			if (unit == 34) { output.write("\\\""); }
			else if (unit == 92) { output.write("\\\\"); }
			else {
				var high = cast<int32>(digits[unit / 16]);
				var low = cast<int32>(digits[unit % 16]);
				output.write("\\u00" + encoding.fromCodePoints([high, low]));
			}
			start = index + 1;
		}
	}
	output.write(encoding.byteSlice(data, start, len(data)));
	output.write("\"");
}

func write(value: Value, output: io.TextBuffer, depth: int32) {
	if (value == null || depth > 128) { throw "invalid or excessively nested JSON value"; }
	switch (value.kind()) {
		case Kind.Null: output.write("null"); return;
		case Kind.Boolean: output.write(value.asBoolean() ? "true" : "false"); return;
		case Kind.Number: output.write(value.numberText()); return;
		case Kind.String: quote(value.asString(), output); return;
	}
	var record = value.kind() == Kind.Object;
	output.write(record ? "{" : "[");
	foreach (index : 0..value.length()) {
		if (index != 0) { output.write(","); }
		if (record) {
			quote(value.keyAt(index), output);
			output.write(":");
		}
		write(value.at(index), output, depth + 1);
	}
	output.write(record ? "}" : "]");
}

public func encode(value: Value) -> string {
	var output = io.TextBuffer();
	write(value, output, 0);
	return output.contents();
}
