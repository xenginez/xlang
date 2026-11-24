import "std.internal" as host;
import "std.encoding" as encoding;

public func readBytes(path: string) -> byte[] { return host.fsRead(path); }
public func writeBytes(path: string, data: byte[]) { host.fsWrite(path, data); }
public func readText(path: string) -> string { return encoding.decodeUtf8(readBytes(path)); }
public func writeText(path: string, text: string) { writeBytes(path, encoding.encodeUtf8(text)); }
public func exists(path: string) -> bool { return host.fsExists(path); }
public func isFile(path: string) -> bool { return host.fsIsFile(path); }
public func isDirectory(path: string) -> bool { return host.fsIsDirectory(path); }
public func createDirectories(path: string) -> bool { return host.fsCreateDirectories(path); }
public func remove(path: string) -> bool { return host.fsRemove(path); }
public func size(path: string) -> int64 { return host.fsSize(path); }
public func list(path: string) -> string[] { return host.fsList(path); }

public func join(left: string, right: string) -> string { return host.pathJoin(left, right); }
public func parent(path: string) -> string { return host.pathParent(path); }
public func name(path: string) -> string { return host.pathName(path); }
public func extension(path: string) -> string { return host.pathExtension(path); }
public func normalize(path: string) -> string { return host.pathNormalize(path); }
public func absolute(path: string) -> string { return host.pathAbsolute(path); }
public func canonical(path: string) -> string { return host.pathCanonical(path); }
public func isAbsolute(path: string) -> bool { return host.pathIsAbsolute(path); }

public class FileReader {
	var handle: int32;
	private construct(handle: int32) { this.handle = handle; }
	public func static open(path: string) -> FileReader { return FileReader(host.fileOpenRead(path)); }
	public func read(maximum: int32) -> byte[] { return host.fileRead(this.handle, maximum); }
	public func seek(offset: int64) { host.fileSeek(this.handle, offset); }
	public func closed() -> bool { return this.handle == 0; }
	public func close() {
		var handle = this.handle;
		this.handle = 0;
		host.fileClose(handle);
	}
}

public class FileWriter {
	var handle: int32;
	private construct(handle: int32) { this.handle = handle; }
	public func static open(path: string, append: bool) -> FileWriter {
		return FileWriter(host.fileOpenWrite(path, append));
	}
	public func write(data: byte[]) { host.fileWrite(this.handle, data); }
	public func flush() { host.fileFlush(this.handle); }
	public func closed() -> bool { return this.handle == 0; }
	public func close() {
		var handle = this.handle;
		this.handle = 0;
		host.fileClose(handle);
	}
}

public func openRead(path: string) -> FileReader { return FileReader.open(path); }
public func openWrite(path: string) -> FileWriter { return FileWriter.open(path, false); }
public func openAppend(path: string) -> FileWriter { return FileWriter.open(path, true); }
