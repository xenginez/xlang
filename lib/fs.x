import "std.internal" as host;
import "std.encoding" as encoding;
import "std.async" as tasks;

public func readBytes(path: string) -> byte[] { return host.fsRead(path); }
public func writeBytes(path: string, data: byte[]) { host.fsWrite(path, data); }
public func readText(path: string) -> string { return encoding.decodeUtf8(readBytes(path)); }
public func writeText(path: string, text: string) { writeBytes(path, encoding.encodeUtf8(text)); }
public func readBytesAsync(path: string) -> task<byte[]> { return host.fsReadAsync(path); }
public func writeBytesAsync(path: string, data: byte[]) -> task<void> { return host.fsWriteAsync(path, data); }
public func async readTextAsync(path: string) -> string { return encoding.decodeUtf8(await readBytesAsync(path)); }
public func writeTextAsync(path: string, text: string) -> task<void> { return writeBytesAsync(path, encoding.encodeUtf8(text)); }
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
	public func readAsync(maximum: int32) -> task<byte[]> { return host.fileReadAsync(this.handle, maximum); }
	public func seek(offset: int64) { host.fileSeek(this.handle, offset); }
	public func seekAsync(offset: int64) -> task<void> { return host.fileSeekAsync(this.handle, offset); }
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
	public func writeAsync(data: byte[]) -> task<void> { return host.fileWriteAsync(this.handle, data); }
	public func flush() { host.fileFlush(this.handle); }
	public func flushAsync() -> task<void> { return host.fileFlushAsync(this.handle); }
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

public enum ChangeKind { Created, Modified, Deleted }
public struct FileChange { path: string; kind: ChangeKind; }

public class FileSystemWatcher {
	var handle: int32;
	var path: string;
	var singleFile: bool;

	protected construct(path: string, handle: int32, singleFile: bool) {
		this.path = path;
		this.singleFile = singleFile;
		this.handle = handle;
	}

	public func closed() -> bool { return this.handle == 0; }
	public func close() {
		host.fsWatchClose(this.handle);
		this.handle = 0;
	}

	public func poll() -> FileChange[] {
		var events = host.fsWatchPoll(this.handle);
		var changes = new FileChange[](len(events) / 2);
		foreach (index : 0..len(changes)) {
			var event = events[index * 2];
			var kind = event == "create" ? ChangeKind.Created :
				(event == "delete" ? ChangeKind.Deleted : ChangeKind.Modified);
			var path = this.singleFile ? this.path : join(this.path, events[index * 2 + 1]);
			changes[index] = FileChange(path, kind);
		}
		return changes;
	}
}

public class DirectoryWatcher : FileSystemWatcher {
	private construct(path: string, handle: int32) { super(path, handle, false); }
	public func static open(path: string) -> DirectoryWatcher { return DirectoryWatcher.open(path, false); }
	public func static open(path: string, recursive: bool) -> DirectoryWatcher {
		return DirectoryWatcher(path, recursive ? host.fsWatchOpenTree(path) : host.fsWatchOpen(path));
	}
}

public class FileWatcher : FileSystemWatcher {
	private construct(path: string) { super(path, host.fsWatchOpenFile(path), true); }
	public func static open(path: string) -> FileWatcher { return FileWatcher(path); }
}

public func directoryWatchAvailable() -> bool { return host.fsWatchAvailable(); }
public func openDirectoryWatcher(path: string) -> DirectoryWatcher { return DirectoryWatcher.open(path); }
public func openDirectoryWatcher(path: string, recursive: bool) -> DirectoryWatcher {
	return DirectoryWatcher.open(path, recursive);
}
public func openFileWatcher(path: string) -> FileWatcher { return FileWatcher.open(path); }

func async generator watchNative(path: string, intervalMilliseconds: int32, singleFile: bool, recursive: bool) -> FileChange {
	if (intervalMilliseconds <= 0) {
		throw singleFile ? "file watch interval must be positive" : "directory watch interval must be positive";
	}
	var watcher: FileSystemWatcher = null;
	if (singleFile) { watcher = openFileWatcher(path); }
	else { watcher = openDirectoryWatcher(path, recursive); }
	defer { watcher.close(); }
	while (true) {
		var events = watcher.poll();
		if (len(events) != 0) {
			foreach (event : events) { yield event; }
			continue;
		}
		var pause = tasks.sleep(intervalMilliseconds);
		defer { tasks.cancel(pause); }
		await pause;
	}
}

public func watchDirectory(path: string, intervalMilliseconds: int32) -> generator<FileChange> {
	return watchDirectory(path, intervalMilliseconds, false);
}

public func watchDirectory(path: string, intervalMilliseconds: int32, recursive: bool) -> generator<FileChange> {
	return watchNative(path, intervalMilliseconds, false, recursive);
}

public func watchFileEvents(path: string, intervalMilliseconds: int32) -> generator<FileChange> {
	return watchNative(path, intervalMilliseconds, true, false);
}

public func async generator watch(path: string, intervalMilliseconds: int32) -> FileChange {
	if (intervalMilliseconds <= 0) { throw "file watch interval must be positive"; }
	var previous = await host.fsStampAsync(path);
	while (true) {
		var pause = tasks.sleep(intervalMilliseconds);
		defer { tasks.cancel(pause); }
		await pause;
		var current = await host.fsStampAsync(path);
		if (current == previous) { continue; }
		var kind = ChangeKind.Modified;
		if (previous == "") { kind = ChangeKind.Created; }
		else if (current == "") { kind = ChangeKind.Deleted; }
		previous = current;
		yield FileChange(path, kind);
	}
}
