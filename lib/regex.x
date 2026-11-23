import "std.internal" as host;

public func matches(pattern: string, text: string) -> bool { return host.regexMatches(pattern, text); }
public func search(pattern: string, text: string) -> int32 { return host.regexSearch(pattern, text); }
public func replaceAll(pattern: string, text: string, replacement: string) -> string {
	return host.regexReplace(pattern, text, replacement);
}
