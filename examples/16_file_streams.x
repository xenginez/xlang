import "std.encoding" as encoding;
import "std.fs" as fs;
import "std.io" as io;
import "std.time" as time;

func main() {
	var directory = $"xlang-stream-{time.monotonicNanoseconds()}";
	if (!fs.createDirectories(directory)) {
		throw "could not create a new example directory";
	}
	var path = fs.join(directory, "message.txt");
	defer {
		fs.remove(path);
		fs.remove(directory);
	}

	var writer = fs.openWrite(path);
	defer { writer.close(); }
	writer.write(encoding.encodeUtf8("hello "));
	writer.write(encoding.encodeUtf8("stream"));
	writer.close();

	var reader = fs.openRead(path);
	defer { reader.close(); }
	var prefix = encoding.decodeUtf8(reader.read(6));
	reader.seek(6);
	var suffix = encoding.decodeUtf8(reader.read(6));
	io.println(prefix + suffix);
}
