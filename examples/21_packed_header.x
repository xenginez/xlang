import "std.io" as io;

struct Header {
	version: uint32;
	compressed: bool;
	length: uint32;
}

func pack(header: Header) -> uint32 {
	if (header.version > 7 || header.length > 4095) {
		throw "header fields exceed their bit widths";
	}
	var flag: uint32 = header.compressed ? 1 : 0;
	return (header.version << 13) | (flag << 12) | header.length;
}

func unpack(bits: uint32) -> Header {
	return Header((bits >> 13) & 7, ((bits >> 12) & 1) == 1, bits & 4095);
}

func main() {
	var bits = pack(Header(5, true, 300));
	var header = unpack(bits);
	io.println($"Packed word: {bits}");
	io.println($"Version {header.version}, compressed={header.compressed}, length={header.length}");
}
