import "std.internal" as host;

public func find(value: string, needle: string) -> int32 { return host.textFind(value, needle); }
public func contains(value: string, needle: string) -> bool { return find(value, needle) >= 0; }
public func startsWith(value: string, prefix: string) -> bool { return host.textStartsWith(value, prefix); }
public func endsWith(value: string, suffix: string) -> bool { return host.textEndsWith(value, suffix); }
public func split(value: string, separator: string) -> string[] { return host.textSplit(value, separator); }
public func join(values: string[], separator: string) -> string { return host.textJoin(values, separator); }
public func trimAscii(value: string) -> string { return host.textTrimAscii(value); }
