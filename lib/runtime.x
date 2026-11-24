import "std.internal" as host;

public func reload(path: string) -> bool { return host.reloadModule(path); }
