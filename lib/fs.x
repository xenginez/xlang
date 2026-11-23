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
